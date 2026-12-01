#include "awesomehdlsim/board.h"

#include <algorithm>
#include <charconv>
#include <map>
#include <set>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

// Copies `count` bits between values.
void copy_bits(Value& to, std::uint32_t to_low, const Value& from, std::uint32_t from_low,
               std::uint32_t count) {
  for (std::uint32_t i = 0; i < count; ++i) to.set_bit(to_low + i, from.bit(from_low + i));
}

struct Range {
  std::uint32_t low, width;
};

Range range_of(const Endpoint& e, const std::string& text, std::uint32_t port_width) {
  if (!e.bits) return {0, port_width};
  const auto [high, low] = *e.bits;
  if (high >= port_width)
    throw Error("wire end " + text + ": the port has only " + std::to_string(port_width) +
                " bit(s)");
  return {low, high - low + 1};
}

}  // namespace

Endpoint parse_endpoint(const std::string& text) {
  auto fail = [&]() -> Error {
    return Error("bad wire end '" + text + "': expected name.port or name.port[high:low]");
  };
  Endpoint e;
  std::string name = text;
  // A bit range is a trailing "[n]" or "[n:m]"; port names may hold brackets of
  // their own ("g[0].x"), but not at the end.
  if (!name.empty() && name.back() == ']') {
    const std::size_t open = name.rfind('[');
    if (open == std::string::npos) throw fail();
    const std::string inside = name.substr(open + 1, name.size() - open - 2);
    const char* end = inside.data() + inside.size();
    std::uint32_t high = 0, low = 0;
    auto first = std::from_chars(inside.data(), end, high);
    if (first.ec != std::errc()) throw fail();
    low = high;
    if (first.ptr != end) {
      if (*first.ptr != ':') throw fail();
      const auto second = std::from_chars(first.ptr + 1, end, low);
      if (second.ec != std::errc() || second.ptr != end || low > high) throw fail();
    }
    e.bits = {high, low};
    name.erase(open);
  }
  const std::size_t dot = name.find('.');
  if (dot == std::string::npos || dot == 0 || dot + 1 == name.size()) throw fail();
  if (std::count(name.begin(), name.end(), '[') != std::count(name.begin(), name.end(), ']'))
    throw fail();
  e.name = name.substr(0, dot);
  e.port = name.substr(dot + 1);
  return e;
}

struct Board::Link {
  Range from, to;
};

struct Board::Output {
  SourceId source;  // the signal "<id>.<port>"
  Value value;
  // Top-level inputs fed by parts of this output.
  std::vector<std::pair<Driven*, Link>> parts;
};

struct Board::Driven {
  SourceId source;
  Value value;
};

struct Board::Watched {
  // Where the value comes from: a port of the top module, or an output.
  std::optional<PortRef> port;
  const Output* output = nullptr;
  Value last;
  struct Reader {
    Instance* instance;
    std::size_t input;
    Link link;
  };
  std::vector<Reader> readers;
};

class Board::Instance final : public ComponentContext {
 public:
  Instance(Board& board, const BoardComponent& config) : board_(board), id(config.id) {
    type = board.registry_->find(config.type);
    if (!type)
      throw Error("component " + id + ": unknown component type '" + config.type + "'");
    try {
      params = ComponentRegistry::parse(*type, config.params);
      ports = type->ports(params);
      component = type->create(params);
    } catch (const std::exception& e) {
      throw Error("component " + id + ": " + e.what());
    }
    outputs.assign(ports.size(), nullptr);
    inputs.reserve(ports.size());
    for (const ComponentPort& p : ports) inputs.emplace_back(p.width);
    input_sources.assign(ports.size(), std::nullopt);
  }
  ~Instance() { type->destroy(component); }
  Instance(const Instance&) = delete;
  Instance& operator=(const Instance&) = delete;

  Time now() const override { return board_.simulator_.now(); }
  void schedule(Time when, EventKind kind, std::function<void()> action) override {
    board_.simulator_.schedule(when, kind, std::move(action));
  }
  void set_output(std::size_t port, const Value& value) override {
    Output* out = port < outputs.size() ? outputs[port] : nullptr;
    if (!out) throw Error("component " + id + ": drives something that is not an output");
    if (value.width() != out->value.width())
      throw Error("component " + id + ": output of the wrong width");
    out->value = value;
    board_.simulator_.drive(out->source, value);
    for (const auto& [driven, link] : out->parts) {
      copy_bits(driven->value, link.to.low, value, link.from.low, link.to.width);
      board_.simulator_.drive(driven->source, driven->value);
    }
  }
  const Value& input(std::size_t port) const override { return inputs.at(port); }
  Time visual_window() const override { return board_.visual_window_; }
  std::string resolve_path(const std::string& file) const override {
    return (board_.directory_ / file).lexically_normal().string();
  }
  MemoryShape memory(const std::string& path) const override {
    const MemoryInfo& m = board_.memory_at(path);
    return {m.width, m.depth};
  }
  void write_memory(const std::string& path,
                    const std::vector<std::uint32_t>& chunks) override {
    const MemoryInfo& m = board_.memory_at(path);
    if (chunks.size() != Value::chunks_for(m.width) * m.depth)
      throw Error("component " + id + ": wrong amount of data for " + path);
    if (m.word_bytes == 0) {
      std::copy(chunks.begin(), chunks.end(), m.data);
    } else {
      // The model keeps its words in the bytes of its own: the low bytes of each chunked word.
      const std::size_t stride = Value::chunks_for(m.width);
      const std::size_t take = std::min<std::size_t>(m.word_bytes, stride * sizeof(std::uint32_t));
      auto* bytes = reinterpret_cast<unsigned char*>(m.data);
      for (std::size_t i = 0; i < m.depth; ++i)
        std::memcpy(bytes + i * m.word_bytes, &chunks[i * stride], take);
    }
    board_.simulator_.touch(m.instance);
  }
  void output_text(const std::string& text) override {
    board_.simulator_.post_message({board_.simulator_.now(), id, false, text, true});
  }

  Board& board_;
  const std::string id;
  const ComponentType* type = nullptr;
  ParamValues params;
  std::vector<ComponentPort> ports;
  Component* component = nullptr;
  std::vector<Output*> outputs;                         // per port, null for inputs
  std::vector<Value> inputs;                            // per port
  std::vector<std::optional<SourceId>> input_sources;  // the signals "<id>.<port>"
};

Board::Board(Simulator& simulator, const Project& project, InstanceId root,
             std::shared_ptr<const ComponentRegistry> registry)
    : simulator_(simulator), registry_(std::move(registry)), directory_(project.directory) {
  // Scheduled actions of components live in the simulator.
  simulator.retain(registry_);
  const std::string top = simulator.instance_path(root);
  std::map<std::string, Instance*> by_id;
  for (const BoardComponent& config : project.components) {
    if (config.id == top)
      throw Error("component id " + config.id + " collides with the top module name");
    if (config.id.empty() || config.id.find_first_of(".[] ") != std::string::npos)
      throw Error("bad component id '" + config.id + "'");
    instances_.push_back(std::make_unique<Instance>(*this, config));
    Instance& i = *instances_.back();
    if (!by_id.emplace(i.id, &i).second) throw Error("duplicate component id " + i.id);
    info_.push_back({i.id, config.type, i.ports});
    for (std::size_t p = 0; p < i.ports.size(); ++p) {
      const std::string name = i.id + "." + i.ports[p].name;
      const SourceId source = simulator.add_source(name, i.ports[p].width);
      if (i.ports[p].output) {
        outputs_.push_back(
            std::make_unique<Output>(Output{source, Value(i.ports[p].width), {}}));
        i.outputs[p] = outputs_.back().get();
      } else {
        i.input_sources[p] = source;
      }
    }
    if (config.type == "clock" && !clock_)
      clock_ = ClockParams{i.params.real("freq_hz"), i.params.real("duty"),
                           i.params.time("phase")};
  }

  // --- Wires. ---
  const ahs_module_vtable& module = simulator.library(root).vtable();
  std::map<int, std::vector<std::pair<Output*, Link>>> into_top;  // top port -> parts
  std::map<std::string, std::set<std::uint32_t>> taken;          // destination bits
  std::map<std::pair<const Output*, int>, std::size_t> watch_index;
  for (const BoardWire& wire : project.wires) {
    const std::string what = "wire " + wire.from + " -> " + wire.to;
    const Endpoint from = parse_endpoint(wire.from), to = parse_endpoint(wire.to);

    // The source: an output of a component or of the top module.
    Output* output = nullptr;
    int top_output = -1;
    std::uint32_t from_width = 0;
    if (from.name == top) {
      top_output = simulator.library(root).find_port(from.port);
      if (top_output < 0 || module.ports[top_output].dir != AHS_OUT)
        throw Error("wire from " + wire.from + ": not an output of the top module");
      from_width = module.ports[top_output].width;
    } else {
      const auto it = by_id.find(from.name);
      if (it != by_id.end())
        for (std::size_t p = 0; p < it->second->ports.size(); ++p)
          if (it->second->ports[p].output && it->second->ports[p].name == from.port) {
            output = it->second->outputs[p];
            from_width = it->second->ports[p].width;
          }
      if (!output) throw Error("wire from " + wire.from + ": no such component output");
    }
    const Range source = range_of(from, wire.from, from_width);

    // The destination: an input of the top module or of a component.
    Instance* reader = nullptr;
    std::size_t input = 0;
    int top_input = -1;
    std::uint32_t to_width = 0;
    if (to.name == top) {
      top_input = simulator.library(root).find_port(to.port);
      if (top_input < 0 || module.ports[top_input].dir != AHS_IN)
        throw Error("wire to " + wire.to + ": not an input of the top module");
      to_width = module.ports[top_input].width;
    } else {
      const auto it = by_id.find(to.name);
      if (it != by_id.end())
        for (std::size_t p = 0; p < it->second->ports.size(); ++p)
          if (!it->second->ports[p].output && it->second->ports[p].name == to.port) {
            reader = it->second;
            input = p;
            to_width = it->second->ports[p].width;
          }
      if (!reader) throw Error("wire to " + wire.to + ": not an input of a component or the top");
    }
    const Range target = range_of(to, wire.to, to_width);
    if (source.width != target.width)
      throw Error(what + ": width mismatch, " + std::to_string(source.width) + " bit(s) into " +
                  std::to_string(target.width));
    for (std::uint32_t b = 0; b < target.width; ++b)
      if (!taken[to.name + "." + to.port].insert(target.low + b).second)
        throw Error(what + ": the destination has more than one driver");

    if (top_input >= 0) {
      if (!output)
        throw Error(what + ": connecting the top module to itself on the board is not supported");
      into_top[top_input].push_back({output, {source, target}});
    } else {
      const auto key = std::make_pair(static_cast<const Output*>(output), top_output);
      auto it = watch_index.find(key);
      if (it == watch_index.end()) {
        it = watch_index.emplace(key, watched_.size()).first;
        Watched w;
        if (output)
          w.output = output;
        else
          w.port = PortRef{root, top_output};
        w.last = Value(from_width);
        watched_.push_back(std::move(w));
      }
      watched_[it->second].readers.push_back({reader, input, {source, target}});
    }
  }

  // Top-level inputs: directly from an output that matches, else composed.
  for (auto& [port, parts] : into_top) {
    const std::uint32_t width = module.ports[port].width;
    const PortRef ref{root, port};
    if (parts.size() == 1 && parts[0].second.to.width == width &&
        parts[0].first->value.width() == width) {
      simulator.connect_source(parts[0].first->source, ref);
      continue;
    }
    const std::string name = top + "." + module.ports[port].name;
    driven_.push_back(std::make_unique<Driven>(
        Driven{simulator.add_source("board:" + name, width), Value(width)}));
    simulator.connect_source(driven_.back()->source, ref);
    for (const auto& [output, link] : parts) output->parts.push_back({driven_.back().get(), link});
  }
  for (std::uint32_t p = 0; p < module.n_ports; ++p) {
    if (module.ports[p].dir != AHS_IN) continue;
    const std::string name = module.ports[p].name;
    // "<child>.<port>" names are connections to children, not ports of the design.
    const std::size_t dot = name.rfind('.');
    if (dot != std::string::npos && simulator.find_instance(top + "." + name.substr(0, dot)))
      continue;
    if (taken[top + "." + name].size() < module.ports[p].width)
      unconnected_.push_back(top + "." + name);
  }

  for (const auto& i : instances_) {
    try {
      i->component->start(*i);
    } catch (const std::exception& e) {
      throw Error("component " + i->id + ": " + e.what());
    }
  }
  simulator.on_step([this](Time) { deliver(); });
}

Board::~Board() = default;

const MemoryInfo& Board::memory_at(const std::string& path) {
  if (memories_.empty())
    for (MemoryInfo& m : simulator_.memories()) {
      std::string key = m.path;
      memories_.emplace(std::move(key), std::move(m));
    }
  const auto it = memories_.find(path);
  if (it == memories_.end()) throw Error("the design has no memory " + path);
  return it->second;
}

void Board::frames(std::vector<std::shared_ptr<const ComponentFrame>>& frames) {
  frames_.resize(instances_.size());
  for (std::size_t i = 0; i < instances_.size(); ++i) {
    const ComponentFrame* latest = instances_[i]->component->frame();
    if (!latest)
      frames_[i] = nullptr;
    else if (!frames_[i] || frames_[i]->serial != latest->serial)
      frames_[i] = std::make_shared<const ComponentFrame>(*latest);
  }
  frames = frames_;
}

// Hands changed values to the components that read them.
void Board::deliver() {
  std::vector<std::pair<Instance*, std::size_t>> changed;
  for (Watched& w : watched_) {
    const Value value = w.output ? w.output->value : simulator_.read(*w.port);
    if (value == w.last) continue;
    w.last = value;
    for (const Watched::Reader& r : w.readers) {
      Value next = r.instance->inputs[r.input];
      copy_bits(next, r.link.to.low, value, r.link.from.low, r.link.to.width);
      if (next == r.instance->inputs[r.input]) continue;
      // The component hears about it once, whatever number of wires changed it.
      const auto key = std::make_pair(r.instance, r.input);
      if (std::find(changed.begin(), changed.end(), key) == changed.end()) changed.push_back(key);
      r.instance->inputs[r.input] = next;
    }
  }
  for (const auto& [instance, input] : changed) {
    simulator_.drive(*instance->input_sources[input], instance->inputs[input]);
    instance->component->input_changed(input);
  }
}

void Board::command(const std::string& id, const ComponentCommand& command) {
  for (const auto& i : instances_) {
    if (i->id != id) continue;
    // As an event, so that the design settles and observers hear of the effects.
    Component* component = i->component;
    simulator_.schedule(simulator_.now(), EventKind::Data,
                        [component, command] { component->command(command); });
    simulator_.run_until(simulator_.now());
    return;
  }
}

void Board::snapshot(std::vector<ComponentState>& states) {
  states.resize(instances_.size());
  for (std::size_t i = 0; i < instances_.size(); ++i) {
    states[i].clear();
    instances_[i]->component->snapshot(states[i]);
  }
}

}  // namespace ahs
