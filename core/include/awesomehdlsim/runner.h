// A simulation running in a thread of its own. One other thread (the GUI) sends
// it commands and reads snapshots of its state; neither ever blocks the other.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <semaphore>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "awesomehdlsim/board.h"
#include "awesomehdlsim/design.h"
#include "awesomehdlsim/memory_view.h"
#include "awesomehdlsim/simulator.h"
#include "awesomehdlsim/sources.h"
#include "awesomehdlsim/spsc_queue.h"
#include "awesomehdlsim/triple_buffer.h"
#include "awesomehdlsim/wave.h"

namespace ahs {

// What a session factory tells the runner about the simulator it has set up.
struct SessionInfo {
  // The reference clock: cycles are counted and steps are made by it.
  std::optional<ClockParams> clock;
  // Paths of the signals whose values every snapshot carries.
  std::vector<std::string> watch;
  // The board, if there is one: snapshots carry the states of its components.
  std::shared_ptr<Board> board = nullptr;
};

// Sets up a design in an empty simulator. Called for the first run and for every
// reset, and must produce the same signals each time. May throw Error.
using SessionFactory = std::function<SessionInfo(Simulator&)>;

// The factory for a built project: elaborates the manifest, builds the board and
// watches the top module's ports and the component outputs. The registry
// defaults to the built-in components.
SessionFactory project_session(const std::filesystem::path& manifest,
                               const std::filesystem::path& project_file,
                               std::shared_ptr<const ComponentRegistry> registry = nullptr);

struct WatchedSignal {
  std::string path;
  std::uint32_t width = 0;
};

// Words of a memory to be copied into snapshots.
struct MemoryRegion {
  std::string path;
  std::uint64_t first = 0;
  std::uint64_t count = 0;
};

struct WatchedMemory {
  std::string path;
  std::uint32_t width = 0;
  std::uint32_t depth = 0;
};

enum class RunState { Paused, Running, Failed };

struct Snapshot {
  RunState state = RunState::Paused;
  Time time = 0;
  std::uint64_t cycles = 0;       // rising edges of the reference clock so far
  std::uint64_t edges = 0;        // its edges of both directions; odd while it is high
  double cycles_per_second = 0;   // of wall clock time, while running
  double time_per_second = 0;     // simulated seconds per wall clock second
  std::vector<Value> values;      // in the order of SimulationRunner::signals()
  // The values asked for with probe(): which request, and one value per path, of
  // width 0 where there is no such signal.
  std::uint64_t probe_set = 0;
  std::vector<Value> probes;
  // In the order of SimulationRunner::components().
  std::vector<ComponentState> components;
  std::vector<std::shared_ptr<const ComponentFrame>> frames;  // as components
  // The regions asked for with watch_memory(): which request, and the words of
  // each, of width 0 where there is no such memory.
  std::uint64_t memory_set = 0;
  std::vector<MemoryWords> memories;
  std::string message;            // why the state is Failed, or why it paused
  std::uint64_t commands = 0;     // commands processed so far
};

class SimulationRunner {
 public:
  // Builds the first session in the calling thread (throws Error), then starts
  // the simulation thread, paused at time 0.
  explicit SimulationRunner(SessionFactory factory);
  ~SimulationRunner();
  SimulationRunner(const SimulationRunner&) = delete;
  SimulationRunner& operator=(const SimulationRunner&) = delete;

  // Constant after construction.
  const std::vector<WatchedSignal>& signals() const { return signals_; }
  bool has_clock() const { return has_clock_; }
  // The frequency of the reference clock, 0 without one.
  double clock_hz() const { return clock_hz_; }
  const std::vector<Board::ComponentInfo>& components() const { return components_; }
  // Every signal of the design that can be probed or recorded, including those
  // inside modules, except the names the synthesis made up (_123_, $...). Constant
  // after construction.
  const std::vector<WatchedSignal>& all_signals() const { return all_signals_; }

  // Commands, all from one thread. They return false if the command queue is
  // full. They take effect between time steps.
  bool run();
  bool pause();
  bool step_cycles(std::uint64_t count);  // until `count` more rising edges
  // Until `count` more edges, rising or falling: half a cycle each. This is how
  // logic on both edges (DDR) is followed.
  bool step_edges(std::uint64_t count);
  bool step_time(Time duration);
  bool reset();
  // Simulated seconds per wall clock second; 0 runs as fast as possible, though
  // not faster than kFastest, which only a nearly idle design reaches.
  bool set_speed(double ratio);
  // The memories of the design. Constant after construction.
  const std::vector<WatchedMemory>& memories() const { return memory_list_; }
  // Copies these regions into every snapshot, replacing the previous request.
  // Returns the number Snapshot::memory_set will carry, or 0 if the queue is full.
  std::uint64_t watch_memory(std::vector<MemoryRegion> regions);

  // Passes an action of the user to a component of the board.
  bool command_component(std::string id, ComponentCommand command);
  // Reports further signals in every snapshot, replacing the previous request.
  // Returns the number Snapshot::probe_set will carry, or 0 if the queue is full.
  std::uint64_t probe(std::vector<std::string> paths);
  // Records the changes of these signals at every time step from now on,
  // replacing the previous request; the history of signals in both is kept until a
  // reset. Unknown paths are listed with width 0.
  bool record(std::vector<std::string> paths);
  // What has been recorded. Thread safe.
  const WaveStore& wave() const { return wave_; }
  // Commands accepted so far; compare with Snapshot::commands.
  std::uint64_t commands_sent() const { return sent_; }

  // The messages of the design since the last call, oldest first, and how many
  // had to be dropped because nobody collected them in time.
  struct Messages {
    std::vector<Message> list;
    std::uint64_t dropped = 0;
  };
  static constexpr std::size_t kMessageLimit = 1000;
  // With a slow clock an unlimited run would use up the range of simulated time
  // (2.5 hours) within a blink.
  static constexpr double kFastest = 100;
  Messages take_messages();

  // The latest state. Same thread as the commands; the reference stays valid
  // until the next call.
  const Snapshot& snapshot() { return snapshots_.front(); }

 private:
  struct Run {};
  struct Pause {};
  struct StepCycles {
    std::uint64_t count;
  };
  struct StepEdges {
    std::uint64_t count;
  };
  struct StepTime {
    Time duration;
  };
  struct Reset {};
  struct SetSpeed {
    double ratio;
  };
  struct ToComponent {
    std::string id;
    ComponentCommand command;
  };
  struct Probe {
    std::vector<std::string> paths;
    std::uint64_t id = 0;
  };
  struct WatchMemory {
    std::vector<MemoryRegion> regions;
    std::uint64_t id = 0;
  };
  struct Record {
    std::vector<std::string> paths;
  };
  using Command =
      std::variant<Run, Pause, StepCycles, StepEdges, StepTime, Reset, SetSpeed, Probe,
                   ToComponent, WatchMemory, Record>;
  using Clock = std::chrono::steady_clock;

  struct Session {
    std::unique_ptr<Simulator> simulator;
    SessionInfo info;
    std::vector<Signal> watched;
    std::map<std::string, Signal> all;  // filled when first probed
    std::map<std::string, MemoryInfo> memories;
  };

  Session make_session();
  bool send(Command command);
  void thread_main(std::stop_token stop);
  void apply(const Command& command);
  void resolve_probes();
  const Signal* find_signal(const std::string& path);
  // Resolves the recorded paths in the current session; `keep` as for WaveStore::start().
  void resolve_wave(bool keep);
  void sample_wave(Time time);
  // For a new session: starts a new recording and hooks into the simulator.
  void attach_wave();
  void advance();
  void rebase_pacing();
  void fail(const std::string& message);
  void publish();

  SessionFactory factory_;
  std::vector<WatchedSignal> signals_;
  std::vector<WatchedSignal> all_signals_;
  bool has_clock_ = false;
  double clock_hz_ = 0;
  std::vector<Board::ComponentInfo> components_;
  std::vector<WatchedMemory> memory_list_;

  std::mutex message_mutex_;  // guards messages_
  Messages messages_;

  // Simulation thread only (after construction).
  Session session_;
  RunState state_ = RunState::Paused;
  std::string message_;
  std::optional<Time> target_;  // end of the current step
  double speed_ = 0;
  Clock::time_point pace_wall_;
  Time pace_time_ = 0;
  Clock::time_point rate_wall_;
  Time rate_time_ = 0;
  std::uint64_t rate_cycles_ = 0;
  std::uint64_t cycles_at(Time time) const;
  double cycles_per_second_ = 0, time_per_second_ = 0;
  std::uint64_t commands_done_ = 0;
  std::vector<std::string> probe_paths_;
  std::uint64_t probe_set_ = 0;
  std::vector<std::optional<Signal>> probed_;
  std::vector<InstanceId> probe_instances_;  // to refresh before reading
  std::vector<MemoryRegion> regions_;
  std::uint64_t memory_set_ = 0;

  WaveStore wave_;
  std::vector<std::string> wave_paths_;
  std::vector<const Signal*> wave_signals_;  // null where there is no such signal
  std::vector<InstanceId> wave_instances_;
  std::vector<std::uint64_t> wave_values_;

  std::uint64_t sent_ = 0;  // command thread only
  std::uint64_t probes_sent_ = 0;
  std::uint64_t memories_sent_ = 0;
  SpscQueue<Command, 256> commands_;
  std::counting_semaphore<> wake_{0};
  TripleBuffer<Snapshot> snapshots_;
  std::jthread thread_;  // last: joined before the members it uses go away
};

}  // namespace ahs
