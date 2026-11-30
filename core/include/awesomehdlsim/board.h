// The board around a design: its components and the wires between them and the
// top module.
#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "awesomehdlsim/clock.h"
#include "awesomehdlsim/components.h"
#include "awesomehdlsim/project.h"
#include "awesomehdlsim/simulator.h"

namespace ahs {

// One end of a wire.
struct Endpoint {
  std::string name;  // component id or top module
  std::string port;
  std::optional<std::pair<std::uint32_t, std::uint32_t>> bits;  // high, low
};

// Parses "name.port", "name.port[7:4]" or "name.port[3]". Throws Error.
Endpoint parse_endpoint(const std::string& text);

class Board {
 public:
  struct ComponentInfo {
    std::string id;
    std::string type;
    std::vector<ComponentPort> ports;
  };

  // Creates the components, wires them to the instance `root` and starts them.
  // Component outputs appear as signals "<id>.<port>" of the simulator. The
  // board must be destroyed before the simulator, and after its last run.
  // Throws Error.
  Board(Simulator& simulator, const Project& project, InstanceId root,
        std::shared_ptr<const ComponentRegistry> registry);
  ~Board();
  Board(const Board&) = delete;
  Board& operator=(const Board&) = delete;

  const std::vector<ComponentInfo>& components() const { return info_; }
  // Paths of the top-level inputs that no wire reaches completely.
  const std::vector<std::string>& unconnected() const { return unconnected_; }
  // The first component of type "clock".
  const std::optional<ClockParams>& reference_clock() const { return clock_; }

  // Passes a command to a component at the present time and lets the design
  // react. Unknown ids are ignored.
  void command(const std::string& id, const ComponentCommand& command);
  void set_visual_window(Time window) { visual_window_ = window; }
  // One state per component, in the order of components().
  void snapshot(std::vector<ComponentState>& states);
  // The latest picture of each component, null where there is none. Pictures are
  // copied only when they change, and never altered afterwards.
  void frames(std::vector<std::shared_ptr<const ComponentFrame>>& frames);

 private:
  class Instance;
  struct Link;     // bits from a source to a destination
  struct Output;   // of a component
  struct Driven;   // a top-level input composed from component outputs
  struct Watched;  // something whose changes components must hear about

  void deliver();

  Simulator& simulator_;
  std::shared_ptr<const ComponentRegistry> registry_;
  std::vector<std::unique_ptr<Instance>> instances_;
  std::vector<ComponentInfo> info_;
  std::vector<std::unique_ptr<Output>> outputs_;
  std::vector<std::unique_ptr<Driven>> driven_;
  std::vector<Watched> watched_;
  std::vector<std::string> unconnected_;
  std::optional<ClockParams> clock_;
  Time visual_window_ = 0;
  std::filesystem::path directory_;
  std::vector<std::shared_ptr<const ComponentFrame>> frames_;
  std::map<std::string, MemoryInfo> memories_;  // filled when first asked for
  const MemoryInfo& memory_at(const std::string& path);
};

}  // namespace ahs
