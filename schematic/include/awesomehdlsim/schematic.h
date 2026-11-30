// The graph behind the schematic of one module, read from the unflattened
// netlist the compiler leaves in the build directory (netlist_full.json).
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ahs::schematic {

enum class NodeKind {
  Input,     // an input port of the module
  Output,    // an output port of the module
  Instance,  // a child module
  Cell,      // a logic primitive: adder, multiplexer, register ...
  Constant,
  Join,      // concatenates several signals into one bus
  Logic      // all primitives of the module drawn as one block
};

struct Port {
  std::string name;
  bool output = false;  // inputs are drawn on the left, outputs on the right
  std::uint32_t width = 0;
};

struct Node {
  NodeKind kind = NodeKind::Cell;
  // Instance, cell or port name, unique among the nodes of a graph.
  std::string name;
  std::string label;   // module name, operator or constant value
  std::string module;  // of an Instance: its module in the netlist
  std::vector<Port> ports;
};

struct Terminal {
  std::size_t node = 0;
  std::size_t port = 0;
  bool operator==(const Terminal&) const = default;
};

struct Sink {
  Terminal terminal;
  // The bits of the driving port that reach this input.
  std::uint32_t lsb = 0;
  std::uint32_t width = 0;
};

// Where the value of a net can be read: a signal of the simulation, relative to
// the instance shown, and the bit of it that is bit 0 of the net.
struct Probe {
  std::string signal;
  std::uint32_t lsb = 0;
};

// Everything driven by one output port.
struct Net {
  std::string name;  // empty if the HDL gave it none
  std::uint32_t width = 0;
  Terminal driver;
  std::vector<Sink> sinks;
  std::vector<Probe> probes;  // best first; some may not exist in the simulation
};

struct Graph {
  std::vector<Node> nodes;
  std::vector<Net> nets;
  bool logic_collapsed = false;
};

class Netlist {
 public:
  // Throw Error.
  static Netlist parse(const std::string& json);
  static Netlist load(const std::filesystem::path& file);

  const std::string& top() const;
  bool has_module(const std::string& module) const;
  // The module of a child instance, or empty.
  std::string child_module(const std::string& module, const std::string& instance) const;
  // The HDL name of a module ("counter" for "counter$top.u_a").
  static std::string title(const std::string& module);
  // The ports of a module.
  std::vector<Port> ports(const std::string& module) const;
  // Logic primitives in the module.
  std::size_t cell_count(const std::string& module) const;

  // Modules with more primitives than this are always collapsed.
  static constexpr std::size_t kCellLimit = 600;
  // `show_logic` false draws all primitives as one block.
  Graph graph(const std::string& module, bool show_logic) const;

 private:
  struct Data;
  std::shared_ptr<const Data> data_;
};

}  // namespace ahs::schematic
