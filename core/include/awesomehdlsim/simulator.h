// Module instances, the nets between them, and the event-driven scheduler.
// Not thread safe: one thread owns a Simulator.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <vector>

#include "awesomehdlsim/library.h"
#include "awesomehdlsim/time.h"
#include "awesomehdlsim/value.h"

namespace ahs {

using InstanceId = std::size_t;
using SourceId = std::size_t;

struct PortRef {
  InstanceId instance;
  int port;
};

// A readable signal or port, identified by its hierarchical path.
struct Signal {
  struct Part {
    const std::uint32_t* data;
    std::uint32_t lsb_offset;
    std::uint32_t width;
    std::uint32_t word_bytes = 0;  // as ahs_debug_item
  };
  std::string path;
  std::uint32_t width = 0;
  InstanceId instance = 0;
  bool is_port = false;
  std::vector<Part> parts;  // empty for a net driven from outside: see source
  std::optional<SourceId> source;
};

struct MemoryInfo {
  std::string path;
  InstanceId instance;
  std::uint32_t width;
  std::uint32_t depth;
  std::uint32_t first_index;
  std::uint32_t* data;  // depth words of Value::chunks_for(width) chunks, or of word_bytes bytes
  std::uint32_t word_bytes = 0;  // as ahs_debug_item
};

// Something the design printed, an assertion that failed, or text of a component.
struct Message {
  Time time = 0;
  std::string instance;  // or the component id
  bool assertion = false;
  std::string text;  // as written, including any newline
  bool from_component = false;
};

struct Statistics {
  std::uint64_t time_steps = 0;
  std::uint64_t deltas = 0;  // commit phases
  std::uint64_t evals = 0;
};

class Simulator {
 public:
  Simulator() = default;
  ~Simulator();
  Simulator(const Simulator&) = delete;
  Simulator& operator=(const Simulator&) = delete;

  // --- Building the design. Throws Error. ---

  InstanceId add_instance(std::shared_ptr<ModuleLibrary> library, std::string path);
  // Connects an output port to an input port of the same width. An input has at
  // most one driver; an output may have any number of readers.
  void connect(PortRef driver, PortRef reader);
  // A net driven from outside the design, e.g. by a component.
  SourceId add_source(std::string name, std::uint32_t width);
  void connect_source(SourceId source, PortRef reader);

  std::size_t instance_count() const { return instances_.size(); }
  const std::string& instance_path(InstanceId id) const { return instances_.at(id).path; }
  const ModuleLibrary& library(InstanceId id) const { return *instances_.at(id).library; }
  std::optional<InstanceId> find_instance(const std::string& path) const;
  // "<instance path>.<port name>"
  std::optional<PortRef> find_port(const std::string& path) const;
  bool is_driven(PortRef input) const;

  // --- Running. Throws Error on a combinational loop. ---

  // Sets the value of a source. Takes effect at the next settle().
  void drive(SourceId source, const Value& value);
  // Sets an input port that has no driver. Takes effect at the next settle().
  void poke(PortRef input, const Value& value);
  Value read(PortRef port) const;

  // Keeps an object alive until after pending events and observers are gone:
  // whoever schedules code of a plugin passes the plugin here.
  void retain(std::shared_ptr<const void> object) { retained_.push_back(std::move(object)); }

  Time now() const { return now_; }
  // Time of the earliest pending event.
  std::optional<Time> next_event() const {
    if (events_.empty()) return std::nullopt;
    return events_.top().when;
  }
  // `when` must not lie in the past.
  void schedule(Time when, EventKind kind, std::function<void()> action);
  // Runs delta cycles until nothing changes.
  void settle();
  // Processes all events up to and including `end`, then advances time to `end`.
  void run_until(Time end);
  // Called after each time step that had events, and once when the first
  // run_until() has settled the initial state.
  void on_step(std::function<void(Time)> observer);

  // Marks an instance for evaluation after its state was changed from outside,
  // e.g. through a memory pointer. Takes effect at the next settle().
  void touch(InstanceId id) { mark(id); }

  // --- Observation. ---

  // Passes a message to the handler, as the instances' own messages are.
  void post_message(const Message& message);

  // Receives the messages of all instances. Without a handler they go to stderr.
  void on_message(std::function<void(const Message&)> handler) {
    message_handler_ = std::move(handler);
  }

  // All ports of all instances plus the internal signals the modules report.
  std::vector<Signal> signals();
  std::vector<MemoryInfo> memories();
  // refresh(id) must be called after the design changed and before read() of a
  // signal of that instance.
  void refresh(InstanceId id);
  Value read(const Signal& signal) const;

  const Statistics& statistics() const { return statistics_; }

 private:
  struct Net;
  // What a module library is given to call back with; its address must not move.
  struct MessageTarget {
    Simulator* simulator;
    InstanceId instance;
  };
  static void deliver_message(int kind, const char* text, void* target);
  struct Instance {
    std::shared_ptr<ModuleLibrary> library;
    std::unique_ptr<MessageTarget> messages;
    std::string path;
    void* handle = nullptr;
    std::vector<std::uint32_t*> ports;
    std::vector<std::size_t> output_nets;  // nets this instance drives
    std::vector<bool> input_driven;
    bool need_eval = true;
    bool evaluated = false;
    std::uint32_t evals_in_settle = 0;
  };
  struct Reader {
    InstanceId instance;
    int port;
  };
  struct Net {
    std::string name;
    std::uint32_t width;
    const std::uint32_t* data;     // driver port buffer or the source buffer
    std::optional<PortRef> driver;  // empty for a source
    std::vector<Reader> readers;
  };
  struct Source {
    Value value;
    std::size_t net;
  };
  struct Event {
    Time when;
    EventKind kind;
    std::uint64_t order;
    std::function<void()> action;
  };
  struct Later {
    bool operator()(const Event& a, const Event& b) const {
      if (a.when != b.when) return a.when > b.when;
      if (a.kind != b.kind) return a.kind > b.kind;
      return a.order > b.order;
    }
  };

  const ahs_port_desc& port_desc(PortRef p) const;
  std::string port_path(PortRef p) const;
  void attach_reader(std::size_t net, PortRef reader);
  void mark(InstanceId id);
  void propagate(std::size_t net, std::vector<std::size_t>* changed);
  void evaluate(InstanceId id, std::vector<std::size_t>* changed);
  [[noreturn]] void report_loop(const std::string& what,
                                const std::vector<std::size_t>& changed,
                                const std::vector<InstanceId>& busy) const;
  void notify();

  std::vector<std::shared_ptr<const void>> retained_;  // first: destroyed last
  std::vector<Instance> instances_;
  std::vector<Net> nets_;
  std::vector<Source> sources_;
  std::map<std::string, InstanceId> paths_;
  std::map<std::pair<InstanceId, int>, std::size_t> driven_nets_;

  std::vector<InstanceId> queue_;      // instances waiting for eval()
  std::vector<InstanceId> evaluated_;  // instances waiting for commit()

  std::priority_queue<Event, std::vector<Event>, Later> events_;
  std::uint64_t event_order_ = 0;
  Time now_ = 0;
  bool started_ = false;
  std::vector<std::function<void(Time)>> observers_;
  std::function<void(const Message&)> message_handler_;
  Statistics statistics_;
};

}  // namespace ahs
