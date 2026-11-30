#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/schematic.h"
#include "json_file.h"

namespace ahs::schematic {

namespace {

using Json = nlohmann::ordered_json;

// A signal bit: a number, or a negative code for a constant.
using Bit = long long;
constexpr Bit kZero = -1, kOne = -2, kUnknown = -3;

Bit to_bit(const Json& j) {
  if (j.is_number()) return j.get<Bit>();
  const std::string s = j.get<std::string>();
  return s == "0" ? kZero : s == "1" ? kOne : kUnknown;
}

std::vector<Bit> to_bits(const Json& j) {
  std::vector<Bit> bits;
  for (const Json& b : j) bits.push_back(to_bit(b));
  return bits;
}

struct NetName {
  std::string name;
  std::vector<Bit> bits;
};

struct RawPort {
  std::string name;
  bool output;
  std::vector<Bit> bits;
};

struct RawCell {
  std::string name;
  std::string type;
  bool instance = false;
  std::vector<RawPort> ports;
};

struct Module {
  std::vector<RawPort> ports;
  std::vector<RawCell> cells;
  std::vector<NetName> names;  // names written in the HDL only
};

// Buffers only join two names for one signal: replace every signal a buffer
// drives by the one it reads.
void remove_buffers(Module& module) {
  std::map<Bit, Bit> source;
  for (const RawCell& c : module.cells) {
    if (c.type != "$buf") continue;
    const RawPort* in = nullptr;
    const RawPort* out = nullptr;
    for (const RawPort& p : c.ports) (p.output ? out : in) = &p;
    if (!in || !out) continue;
    for (std::size_t i = 0; i < std::min(in->bits.size(), out->bits.size()); ++i)
      if (out->bits[i] >= 0) source[out->bits[i]] = in->bits[i];
  }
  if (source.empty()) return;
  auto replace = [&](std::vector<Bit>& bits) {
    for (Bit& b : bits) {
      // A chain cannot be longer than the number of buffered signals.
      for (std::size_t step = 0; step <= source.size(); ++step) {
        const auto it = source.find(b);
        if (it == source.end()) break;
        b = it->second;
      }
    }
  };
  std::erase_if(module.cells, [](const RawCell& c) { return c.type == "$buf"; });
  for (RawPort& p : module.ports) replace(p.bits);
  for (RawCell& c : module.cells)
    for (RawPort& p : c.ports) replace(p.bits);
  for (NetName& n : module.names) replace(n.bits);
}

// Primitives that carry no signal worth drawing.
bool hidden(const std::string& type) {
  return type == "$scopeinfo" || type.starts_with("$meminit") || type == "$print" ||
         type == "$check";
}

std::string operator_label(const std::string& type) {
  static const std::map<std::string, std::string> labels = {
      {"$add", "+"},          {"$sub", "−"},          {"$mul", "×"},
      {"$div", "÷"},          {"$mod", "%"},          {"$and", "&"},
      {"$or", "|"},           {"$xor", "^"},          {"$xnor", "~^"},
      {"$not", "~"},          {"$neg", "−"},          {"$logic_and", "&&"},
      {"$logic_or", "||"},    {"$logic_not", "!"},    {"$eq", "=="},
      {"$ne", "!="},          {"$lt", "<"},           {"$le", "<="},
      {"$gt", ">"},           {"$ge", ">="},          {"$shl", "<<"},
      {"$shr", ">>"},         {"$sshl", "<<<"},       {"$sshr", ">>>"},
      {"$reduce_and", "&…"},  {"$reduce_or", "|…"},   {"$reduce_xor", "^…"},
      {"$reduce_bool", "≠0"}, {"$mux", "MUX"},        {"$pmux", "PMUX"},
      {"$dff", "DFF"},        {"$dffe", "DFF"},       {"$adff", "DFF async"},
      {"$sdff", "DFF"},       {"$aldff", "DFF load"}, {"$dlatch", "LATCH"},
      {"$memrd_v2", "MEM read"}, {"$memwr_v2", "MEM write"}, {"$shiftx", "select"}};
  const auto it = labels.find(type);
  if (it != labels.end()) return it->second;
  return type.starts_with("$") ? type.substr(1) : type;
}

// Control inputs first, so that they sit at the top of a block.
int input_rank(const std::string& port) {
  static const std::vector<std::string> order = {"CLK", "ARST", "ALOAD", "SRST", "EN", "S",
                                                 "ADDR", "A",   "B",     "D",    "AD", "DATA"};
  const auto it = std::find(order.begin(), order.end(), port);
  return static_cast<int>(it - order.begin());
}

std::string constant_label(const std::vector<Bit>& bits) {
  const std::size_t width = bits.size();
  std::string binary;
  bool unknown = false;
  for (std::size_t i = width; i-- > 0;) {
    binary += bits[i] == kOne ? '1' : bits[i] == kZero ? '0' : 'x';
    unknown |= bits[i] != kOne && bits[i] != kZero;
  }
  if (width <= 4 || unknown)
    return std::to_string(width) + "'b" +
           (binary.size() > 16 ? binary.substr(0, 12) + "…" : binary);
  std::string hex;
  for (std::size_t low = 0; low < width; low += 4) {
    int digit = 0;
    for (std::size_t i = low; i < std::min(width, low + 4); ++i)
      if (bits[i] == kOne) digit |= 1 << (i - low);
    hex.insert(hex.begin(), "0123456789abcdef"[digit]);
  }
  if (hex.size() > 16) hex = "…" + hex.substr(hex.size() - 12);
  return std::to_string(width) + "'h" + hex;
}

std::string slice_name(std::uint32_t lsb, std::uint32_t width) {
  return "[" + std::to_string(lsb + width - 1) + (width > 1 ? ":" + std::to_string(lsb) : "") +
         "]";
}

}  // namespace

struct Netlist::Data {
  std::string top;
  std::map<std::string, Module> modules;
};

Netlist Netlist::parse(const std::string& text) {
  try {
    const Json j = Json::parse(text);
    auto data = std::make_shared<Data>();
    const Json& modules = j.at("modules");
    for (const auto& [name, m] : modules.items()) {
      Module& module = data->modules[name];
      if (m.contains("attributes") && m["attributes"].contains("top")) data->top = name;
      if (m.contains("ports"))
        for (const auto& [port, p] : m["ports"].items())
          module.ports.push_back({port, p.at("direction") == "output", to_bits(p.at("bits"))});
      if (m.contains("netnames"))
        for (const auto& [net, n] : m["netnames"].items())
          if (!n.contains("hide_name") || n["hide_name"] == 0)
            module.names.push_back({net, to_bits(n.at("bits"))});
      if (!m.contains("cells")) continue;
      for (const auto& [cell_name, c] : m["cells"].items()) {
        RawCell cell;
        cell.name = cell_name;
        cell.type = c.at("type").get<std::string>();
        cell.instance = modules.contains(cell.type);
        if (!cell.instance && hidden(cell.type)) continue;
        for (const auto& [port, bits] : c.at("connections").items()) {
          const bool output = c.contains("port_directions") &&
                              c["port_directions"].value(port, std::string()) == "output";
          // An unclocked memory port has a dummy clock.
          if (!cell.instance && port == "CLK" && bits.size() == 1 && to_bit(bits[0]) == kUnknown)
            continue;
          cell.ports.push_back({port, output, to_bits(bits)});
        }
        if (!cell.instance)
          std::stable_sort(cell.ports.begin(), cell.ports.end(),
                           [](const RawPort& a, const RawPort& b) {
                             return input_rank(a.name) < input_rank(b.name);
                           });
        module.cells.push_back(std::move(cell));
      }
      remove_buffers(module);
    }
    if (data->top.empty()) throw Error("the netlist has no top module");
    Netlist netlist;
    netlist.data_ = std::move(data);
    return netlist;
  } catch (const nlohmann::json::exception& e) {
    throw Error(std::string("unreadable netlist: ") + e.what());
  }
}

Netlist Netlist::load(const std::filesystem::path& file) {
  return parse(ahs::read_json_file(file).dump());
}

const std::string& Netlist::top() const { return data_->top; }

bool Netlist::has_module(const std::string& module) const {
  return data_->modules.count(module) > 0;
}

std::string Netlist::child_module(const std::string& module,
                                  const std::string& instance) const {
  const auto it = data_->modules.find(module);
  if (it == data_->modules.end()) return {};
  for (const RawCell& cell : it->second.cells)
    if (cell.instance && cell.name == instance) return cell.type;
  return {};
}

std::string Netlist::title(const std::string& module) {
  const std::size_t dollar = module.find('$');
  return dollar == 0 || dollar == std::string::npos ? module : module.substr(0, dollar);
}

std::vector<Port> Netlist::ports(const std::string& module) const {
  std::vector<Port> result;
  const auto it = data_->modules.find(module);
  if (it == data_->modules.end()) return result;
  for (const RawPort& p : it->second.ports)
    result.push_back({p.name, p.output, static_cast<std::uint32_t>(p.bits.size())});
  return result;
}

std::size_t Netlist::cell_count(const std::string& module) const {
  const auto it = data_->modules.find(module);
  if (it == data_->modules.end()) return 0;
  return static_cast<std::size_t>(std::count_if(
      it->second.cells.begin(), it->second.cells.end(),
      [](const RawCell& c) { return !c.instance; }));
}

namespace {

class GraphBuilder {
 public:
  GraphBuilder(const Module& module, bool collapse) : module_(module), collapse_(collapse) {}

  Graph build() {
    graph_.logic_collapsed = collapse_;
    add_nodes();
    for (const Pending& p : sinks_) connect(p);
    for (Net& net : graph_.nets) name(net);
    return std::move(graph_);
  }

 private:
  struct Source {
    Terminal terminal;
    std::uint32_t index;  // of the bit within the port
  };
  struct Pending {
    Terminal terminal;
    std::vector<Bit> bits;
  };

  std::size_t add(Node node) {
    graph_.nodes.push_back(std::move(node));
    return graph_.nodes.size() - 1;
  }

  void drive(std::size_t node, std::size_t port, const std::vector<Bit>& bits) {
    for (std::size_t i = 0; i < bits.size(); ++i)
      if (bits[i] >= 0)
        sources_.emplace(bits[i], Source{{node, port}, static_cast<std::uint32_t>(i)});
  }

  void add_nodes() {
    auto width = [](const std::vector<Bit>& bits) {
      return static_cast<std::uint32_t>(bits.size());
    };
    for (const RawPort& p : module_.ports) {
      const std::size_t n = add({p.output ? NodeKind::Output : NodeKind::Input, p.name, p.name,
                                 "", {{p.name, !p.output, width(p.bits)}}});
      if (p.output)
        sinks_.push_back({{n, 0}, p.bits});
      else
        drive(n, 0, p.bits);
    }
    for (const RawCell& c : module_.cells) {
      if (!c.instance && collapse_) continue;
      Node node{c.instance ? NodeKind::Instance : NodeKind::Cell, c.name,
                c.instance ? Netlist::title(c.type) : operator_label(c.type),
                c.instance ? c.type : "", {}};
      for (const RawPort& p : c.ports) node.ports.push_back({p.name, p.output, width(p.bits)});
      const std::size_t n = add(std::move(node));
      for (std::size_t i = 0; i < c.ports.size(); ++i) {
        if (c.ports[i].output)
          drive(n, i, c.ports[i].bits);
        else
          sinks_.push_back({{n, i}, c.ports[i].bits});
      }
    }
    if (collapse_) add_logic_block();
  }

  // One block standing for all primitives: its ports are the signals that cross
  // between the primitives and everything else.
  void add_logic_block() {
    std::set<Bit> inside;  // driven by a primitive
    for (const RawCell& c : module_.cells)
      if (!c.instance)
        for (const RawPort& p : c.ports)
          if (p.output)
            for (Bit b : p.bits)
              if (b >= 0) inside.insert(b);
    if (std::none_of(module_.cells.begin(), module_.cells.end(),
                     [](const RawCell& c) { return !c.instance; }))
      return;
    Node node{NodeKind::Logic, "logic", "logic", "", {}};
    const std::size_t n = graph_.nodes.size();

    // Inputs: what primitives read from outside the block, once per source port.
    std::vector<std::vector<Bit>> inputs;
    std::set<Bit> taken;
    for (const RawCell& c : module_.cells) {
      if (c.instance) continue;
      for (const RawPort& p : c.ports) {
        if (p.output) continue;
        for (Bit b : p.bits) {
          const auto source = sources_.find(b);
          if (b < 0 || inside.count(b) || source == sources_.end() || taken.count(b)) continue;
          // The whole source port becomes one input of the block.
          const Terminal t = source->second.terminal;
          const std::vector<Bit> bits = port_bits(t);
          for (Bit x : bits) taken.insert(x);
          inputs.push_back(bits);
        }
      }
    }
    for (const auto& bits : inputs) {
      sinks_.push_back({{n, node.ports.size()}, bits});
      node.ports.push_back(
          {bit_name(bits), false, static_cast<std::uint32_t>(bits.size())});
    }
    // Outputs: what is read from the block by a port or an instance.
    std::vector<std::vector<Bit>> reads;
    for (const Pending& p : sinks_)
      if (p.terminal.node != n) reads.push_back(p.bits);
    std::set<Bit> offered;
    for (const auto& bits : reads) {
      std::vector<Bit> from_logic;
      for (Bit b : bits)
        if (inside.count(b) && !offered.count(b)) from_logic.push_back(b);
      if (from_logic.empty()) continue;
      for (Bit b : from_logic) offered.insert(b);
      drive(n, node.ports.size(), from_logic);
      node.ports.push_back(
          {bit_name(from_logic), true, static_cast<std::uint32_t>(from_logic.size())});
    }
    add(std::move(node));
  }

  std::vector<Bit> port_bits(const Terminal& t) const {
    std::vector<std::pair<std::uint32_t, Bit>> found;
    for (const auto& [bit, source] : sources_)
      if (source.terminal == t) found.push_back({source.index, bit});
    std::sort(found.begin(), found.end());
    std::vector<Bit> bits;
    for (const auto& f : found) bits.push_back(f.second);
    return bits;
  }

  std::string bit_name(const std::vector<Bit>& bits) const {
    for (const NetName& n : module_.names)
      if (n.bits == bits) return n.name;
    return {};
  }

  Net& net_of(const Terminal& driver) {
    const auto key = std::make_pair(driver.node, driver.port);
    auto it = nets_.find(key);
    if (it == nets_.end()) {
      it = nets_.emplace(key, graph_.nets.size()).first;
      graph_.nets.push_back(
          {"", graph_.nodes[driver.node].ports[driver.port].width, driver, {}, {}});
    }
    return graph_.nets[it->second];
  }

  // Splits an input into pieces: runs of consecutive bits of one source port, and
  // runs of constants.
  struct Piece {
    bool constant;
    Terminal driver;
    std::uint32_t lsb, width;
    std::vector<Bit> bits;
  };
  std::vector<Piece> pieces(const std::vector<Bit>& bits) const {
    std::vector<Piece> result;
    for (Bit b : bits) {
      const auto source = sources_.find(b);
      const bool constant = source == sources_.end();
      if (!result.empty()) {
        Piece& last = result.back();
        if (constant && last.constant) {
          ++last.width;
          last.bits.push_back(b);
          continue;
        }
        if (!constant && !last.constant && last.driver == source->second.terminal &&
            source->second.index == last.lsb + last.width) {
          ++last.width;
          last.bits.push_back(b);
          continue;
        }
      }
      // A signal nothing drives reads as unknown.
      const Bit shown = constant && b >= 0 ? kUnknown : b;
      if (constant)
        result.push_back({true, {}, 0, 1, {shown}});
      else
        result.push_back(
            {false, source->second.terminal, source->second.index, 1, {shown}});
    }
    return result;
  }

  void connect(const Pending& pending) {
    const std::vector<Piece> parts = pieces(pending.bits);
    if (parts.empty()) return;
    auto constant = [&](const Piece& piece) {
      const std::size_t n =
          add({NodeKind::Constant, "$const" + std::to_string(graph_.nodes.size()),
               constant_label(piece.bits), "", {{"", true, piece.width}}});
      return Terminal{n, 0};
    };
    // Feeds one input from one piece.
    auto feed = [&](const Piece& piece, const Terminal& to) {
      if (piece.constant)
        net_of(constant(piece)).sinks.push_back({to, 0, piece.width});
      else
        net_of(piece.driver).sinks.push_back({to, piece.lsb, piece.width});
    };
    if (parts.size() == 1) {
      feed(parts[0], pending.terminal);
      return;
    }
    Node join{NodeKind::Join, "$join" + std::to_string(graph_.nodes.size()), "{ }", "", {}};
    const auto total = static_cast<std::uint32_t>(pending.bits.size());
    // Most significant first, as in a Verilog concatenation.
    std::uint32_t high = total;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
      high -= it->width;
      join.ports.push_back({slice_name(high, it->width), false, it->width});
    }
    join.ports.push_back({"", true, total});
    const std::size_t n = add(std::move(join));
    std::size_t port = 0;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) feed(*it, {n, port++});
    Net& out = net_of({n, port});
    out.sinks.push_back({pending.terminal, 0, total});
  }

  // Finds the HDL name of a net and the places its value can be read.
  void name(Net& net) {
    const Node& node = graph_.nodes[net.driver.node];
    const std::string& port = node.ports[net.driver.port].name;
    if (node.kind == NodeKind::Constant) return;
    if (node.kind == NodeKind::Input) {
      net.name = port;
      net.probes.push_back({port, 0});
      return;
    }
    if (node.kind == NodeKind::Instance) net.probes.push_back({node.name + "." + port, 0});

    // The bits of the net: what the driver offers, or for a join, what it feeds.
    std::vector<Bit> bits = port_bits(net.driver);
    if (node.kind == NodeKind::Join) {
      for (const Pending& p : sinks_)
        if (p.terminal == net.sinks.front().terminal) bits = p.bits;
    }
    if (!bits.empty()) {
      const NetName* exact = nullptr;
      const NetName* containing = nullptr;
      std::size_t offset = 0;
      for (const NetName& n : module_.names) {
        const auto at = std::search(n.bits.begin(), n.bits.end(), bits.begin(), bits.end());
        if (at == n.bits.end()) continue;
        if (n.bits.size() == bits.size()) {
          exact = &n;
          break;
        }
        if (!containing) {
          containing = &n;
          offset = static_cast<std::size_t>(at - n.bits.begin());
        }
      }
      if (exact) {
        net.name = exact->name;
        net.probes.push_back({exact->name, 0});
      } else if (containing) {
        net.name = containing->name +
                   slice_name(static_cast<std::uint32_t>(offset),
                              static_cast<std::uint32_t>(bits.size()));
        net.probes.push_back({containing->name, static_cast<std::uint32_t>(offset)});
      }
    }
    // An output of the module or an input of a child that takes the whole net.
    for (const Sink& s : net.sinks) {
      const Node& to = graph_.nodes[s.terminal.node];
      if (s.width != net.width || s.lsb != 0 || to.ports[s.terminal.port].width != net.width)
        continue;
      if (to.kind == NodeKind::Output) net.probes.push_back({to.name, 0});
      if (to.kind == NodeKind::Instance)
        net.probes.push_back({to.name + "." + to.ports[s.terminal.port].name, 0});
    }
  }

  const Module& module_;
  const bool collapse_;
  Graph graph_;
  std::map<Bit, Source> sources_;
  std::vector<Pending> sinks_;
  std::map<std::pair<std::size_t, std::size_t>, std::size_t> nets_;
};

}  // namespace

Graph Netlist::graph(const std::string& module, bool show_logic) const {
  const auto it = data_->modules.find(module);
  if (it == data_->modules.end()) throw Error("no module " + module + " in the netlist");
  const bool collapse = !show_logic || cell_count(module) > kCellLimit;
  return GraphBuilder(it->second, collapse && cell_count(module) > 0).build();
}

}  // namespace ahs::schematic
