#include "awesomehdlsim/simulator.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

// A settle or commit loop that needs more rounds than this does not terminate.
constexpr std::size_t kDeltaLimit = 1000;
// Rounds at the end of a runaway loop whose changing nets are reported.
constexpr std::size_t kReportWindow = 8;
constexpr std::size_t kReportLines = 16;

std::size_t bytes_for(std::uint32_t width) {
  return Value::chunks_for(width) * sizeof(std::uint32_t);
}

struct DebugEntry {
  std::string path;
  std::uint8_t kind;
  std::uint32_t width, depth, lsb_offset, first_index;
  std::uint32_t* data;
  std::uint32_t word_bytes;
};

std::vector<DebugEntry> debug_entries(const ahs_module_vtable& vt, void* handle) {
  std::vector<DebugEntry> entries;
  vt.enum_debug(
      handle,
      [](const ahs_debug_item* i, void* user) {
        static_cast<std::vector<DebugEntry>*>(user)->push_back(
            {i->path, i->kind, i->width, i->depth, i->lsb_offset, i->first_index, i->data,
             i->word_bytes});
      },
      &entries);
  return entries;
}

}  // namespace

Simulator::~Simulator() {
  for (Instance& i : instances_) i.library->vtable().destroy(i.handle);
}

InstanceId Simulator::add_instance(std::shared_ptr<ModuleLibrary> library, std::string path) {
  if (paths_.count(path)) throw Error("duplicate instance path " + path);
  const ahs_module_vtable& vt = library->vtable();
  Instance instance;
  instance.library = std::move(library);
  instance.path = std::move(path);
  instance.handle = vt.create(instance.path.c_str());
  if (!instance.handle) throw Error(instance.path + ": cannot create module instance");
  for (std::uint32_t p = 0; p < vt.n_ports; ++p)
    instance.ports.push_back(vt.port_ptr(instance.handle, p));
  instance.input_driven.assign(vt.n_ports, false);

  const InstanceId id = instances_.size();
  instance.messages = std::make_unique<MessageTarget>(MessageTarget{this, id});
  vt.set_message_handler(instance.handle, &Simulator::deliver_message, instance.messages.get());
  paths_.emplace(instance.path, id);
  instances_.push_back(std::move(instance));
  instances_.back().need_eval = false;
  mark(id);
  return id;
}

void Simulator::deliver_message(int kind, const char* text, void* target) {
  const MessageTarget& t = *static_cast<MessageTarget*>(target);
  Simulator& sim = *t.simulator;
  sim.post_message(
      {sim.now_, sim.instances_[t.instance].path, kind == AHS_MSG_ASSERTION, text, false});
}

void Simulator::post_message(const Message& message) {
  if (message_handler_)
    message_handler_(message);
  else
    std::fprintf(stderr, "%s %s: %s%s\n", format_time(message.time).c_str(),
                 message.instance.c_str(), message.assertion ? "assertion failed " : "",
                 message.text.c_str());
}

const ahs_port_desc& Simulator::port_desc(PortRef p) const {
  const ahs_module_vtable& vt = instances_.at(p.instance).library->vtable();
  if (p.port < 0 || static_cast<std::uint32_t>(p.port) >= vt.n_ports)
    throw Error(instances_[p.instance].path + ": no port " + std::to_string(p.port));
  return vt.ports[p.port];
}

std::string Simulator::port_path(PortRef p) const {
  return instances_.at(p.instance).path + "." + port_desc(p).name;
}

void Simulator::connect(PortRef driver, PortRef reader) {
  const ahs_port_desc& out = port_desc(driver);
  if (out.dir != AHS_OUT) throw Error(port_path(driver) + " is not an output and cannot drive");
  const auto key = std::make_pair(driver.instance, driver.port);
  auto it = driven_nets_.find(key);
  if (it == driven_nets_.end()) {
    nets_.push_back({port_path(driver), out.width,
                     instances_[driver.instance].ports[driver.port], driver, {}});
    attach_reader(nets_.size() - 1, reader);
    // Registered only after the reader was accepted.
    driven_nets_.emplace(key, nets_.size() - 1);
    instances_[driver.instance].output_nets.push_back(nets_.size() - 1);
  } else {
    attach_reader(it->second, reader);
  }
}

SourceId Simulator::add_source(std::string name, std::uint32_t width) {
  if (width == 0) throw Error(name + ": a net needs at least one bit");
  sources_.push_back({Value(width), nets_.size()});
  // Moving a Value keeps its buffer, so the pointer survives later additions.
  nets_.push_back({std::move(name), width, sources_.back().value.data(), std::nullopt, {}});
  return sources_.size() - 1;
}

void Simulator::connect_source(SourceId source, PortRef reader) {
  attach_reader(sources_.at(source).net, reader);
}

void Simulator::attach_reader(std::size_t net_index, PortRef reader) {
  Net& net = nets_[net_index];
  const ahs_port_desc& in = port_desc(reader);
  const std::string name = port_path(reader);
  auto fail = [&](const std::string& why) {
    // A net created for this connection must not stay behind.
    if (net.driver && net.readers.empty()) nets_.pop_back();
    throw Error(why);
  };
  if (in.dir != AHS_IN) fail(name + " is not an input and cannot be driven");
  if (in.width != net.width)
    fail("width mismatch: " + net.name + " has " + std::to_string(net.width) + " bits, " + name +
         " has " + std::to_string(in.width));
  Instance& instance = instances_[reader.instance];
  if (instance.input_driven[reader.port]) fail(name + " has more than one driver");
  instance.input_driven[reader.port] = true;
  net.readers.push_back({reader.instance, reader.port});
  std::memcpy(instance.ports[reader.port], net.data, bytes_for(net.width));
  mark(reader.instance);
}

std::optional<InstanceId> Simulator::find_instance(const std::string& path) const {
  const auto it = paths_.find(path);
  if (it == paths_.end()) return std::nullopt;
  return it->second;
}

std::optional<PortRef> Simulator::find_port(const std::string& path) const {
  // Port names may contain dots themselves, so try every split point.
  for (std::size_t dot = path.rfind('.'); dot != std::string::npos && dot > 0;
       dot = path.rfind('.', dot - 1)) {
    const auto instance = find_instance(path.substr(0, dot));
    if (!instance) continue;
    const int port = instances_[*instance].library->find_port(path.substr(dot + 1));
    if (port >= 0) return PortRef{*instance, port};
  }
  return std::nullopt;
}

bool Simulator::is_driven(PortRef input) const {
  port_desc(input);
  return instances_[input.instance].input_driven[input.port];
}

void Simulator::mark(InstanceId id) {
  if (!instances_[id].need_eval) {
    instances_[id].need_eval = true;
    queue_.push_back(id);
  }
}

void Simulator::drive(SourceId source, const Value& value) {
  Source& s = sources_.at(source);
  if (value.width() != s.value.width())
    throw Error(nets_[s.net].name + ": driven with a value of the wrong width");
  if (value == s.value) return;
  std::copy_n(value.data(), value.size(), s.value.data());
  propagate(s.net, nullptr);
}

void Simulator::poke(PortRef input, const Value& value) {
  const ahs_port_desc& port = port_desc(input);
  const std::string name = port_path(input);
  if (port.dir != AHS_IN) throw Error(name + " is not an input");
  if (instances_[input.instance].input_driven[input.port])
    throw Error(name + " is driven by a net and cannot be set directly");
  if (value.width() != port.width) throw Error(name + ": value of the wrong width");
  std::uint32_t* data = instances_[input.instance].ports[input.port];
  if (std::memcmp(data, value.data(), bytes_for(port.width)) == 0) return;
  std::memcpy(data, value.data(), bytes_for(port.width));
  mark(input.instance);
}

Value Simulator::read(PortRef port) const {
  return Value::from_chunks(port_desc(port).width, instances_[port.instance].ports[port.port]);
}

void Simulator::propagate(std::size_t net_index, std::vector<std::size_t>* changed) {
  const Net& net = nets_[net_index];
  const std::size_t bytes = bytes_for(net.width);
  bool moved = false;
  for (const Reader& r : net.readers) {
    std::uint32_t* target = instances_[r.instance].ports[r.port];
    if (std::memcmp(target, net.data, bytes) == 0) continue;
    std::memcpy(target, net.data, bytes);
    mark(r.instance);
    moved = true;
  }
  if (moved && changed) changed->push_back(net_index);
}

void Simulator::evaluate(InstanceId id, std::vector<std::size_t>* changed) {
  Instance& instance = instances_[id];
  instance.need_eval = false;
  instance.library->vtable().eval(instance.handle);
  ++statistics_.evals;
  if (!instance.evaluated) {
    instance.evaluated = true;
    evaluated_.push_back(id);
  }
  for (std::size_t net : instance.output_nets) propagate(net, changed);
}

void Simulator::settle() {
  // Every round moves a value at least one instance further, so a path through
  // all instances fits within the limit.
  const std::size_t round_limit = kDeltaLimit + 2 * instances_.size();
  std::vector<std::size_t> changed;
  std::vector<InstanceId> batch;
  std::vector<InstanceId> busy;

  for (std::size_t delta = 0;; ++delta) {
    // 1. Let signals settle across instances while all registers are frozen, so
    //    that a clock passing through a module arrives before any state changes.
    for (std::size_t round = 0; !queue_.empty(); ++round) {
      const bool reporting = round + kReportWindow >= round_limit;
      if (round >= round_limit)
        report_loop("combinational loop between module instances", changed, {});
      batch.clear();
      batch.swap(queue_);
      for (InstanceId id : batch) evaluate(id, reporting ? &changed : nullptr);
    }
    if (evaluated_.empty()) return;

    // 2. Commit, then publish what the registers changed.
    const bool reporting = delta + kReportWindow >= kDeltaLimit;
    ++statistics_.deltas;
    busy.clear();
    for (InstanceId id : evaluated_) {
      Instance& instance = instances_[id];
      instance.evaluated = false;
      // New state may feed logic that only the next eval() recomputes.
      if (instance.library->vtable().commit(instance.handle)) {
        mark(id);
        busy.push_back(id);
      }
    }
    for (InstanceId id : evaluated_)
      for (std::size_t net : instances_[id].output_nets)
        propagate(net, reporting ? &changed : nullptr);
    evaluated_.clear();
    if (delta >= kDeltaLimit && !queue_.empty())
      report_loop("design does not settle (combinational loop or oscillation)", changed, busy);
  }
}

void Simulator::report_loop(const std::string& what, const std::vector<std::size_t>& changed,
                            const std::vector<InstanceId>& busy) const {
  std::string message = what + " at " + format_time(now_);
  const std::set<std::size_t> nets(changed.begin(), changed.end());
  if (!nets.empty()) {
    message += "\nnets that keep changing:";
    std::size_t lines = 0;
    for (std::size_t n : nets) {
      if (++lines > kReportLines) {
        message += "\n  ... and " + std::to_string(nets.size() - kReportLines) + " more";
        break;
      }
      // A connection between parent and child has the same path on both sides,
      // so name the instances that drive and read it.
      const Net& net = nets_[n];
      message += "\n  " + net.name + "  (" +
                 (net.driver ? instances_[net.driver->instance].path : "external") + " -> ";
      for (std::size_t r = 0; r < net.readers.size(); ++r)
        message += (r ? ", " : "") + instances_[net.readers[r].instance].path;
      message += ")";
    }
  }
  if (!busy.empty()) {
    message += "\ninstances whose state keeps changing:";
    for (std::size_t i = 0; i < busy.size() && i < kReportLines; ++i)
      message += "\n  " + instances_[busy[i]].path + " (" + instances_[busy[i]].library->name() + ")";
  }
  throw Error(message);
}

void Simulator::schedule(Time when, EventKind kind, std::function<void()> action) {
  if (when < now_) throw Error("event scheduled in the past");
  events_.push({when, kind, event_order_++, std::move(action)});
}

void Simulator::notify() {
  for (const auto& observer : observers_) observer(now_);
}

void Simulator::run_until(Time end) {
  if (end < now_) throw Error("cannot run backwards");
  if (!started_ && (events_.empty() || events_.top().when > now_)) {
    settle();
    notify();
  }
  started_ = true;
  while (!events_.empty() && events_.top().when <= end) {
    now_ = events_.top().when;
    while (!events_.empty() && events_.top().when == now_) {
      const EventKind kind = events_.top().kind;
      while (!events_.empty() && events_.top().when == now_ && events_.top().kind == kind) {
        // The action may schedule further events, so take it off the queue first.
        const std::function<void()> action = events_.top().action;
        events_.pop();
        action();
      }
      settle();
    }
    ++statistics_.time_steps;
    notify();
  }
  now_ = end;
  // Values set from outside since the last event.
  settle();
}

void Simulator::on_step(std::function<void(Time)> observer) {
  observers_.push_back(std::move(observer));
}

std::vector<Signal> Simulator::signals() {
  // A parent also sees the connections of its children ("child.port"). Those
  // paths belong to the child, which is the instance with the longest prefix.
  auto owner = [&](const std::string& path) -> std::optional<InstanceId> {
    for (std::size_t dot = path.rfind('.'); dot != std::string::npos && dot > 0;
         dot = path.rfind('.', dot - 1))
      if (auto id = find_instance(path.substr(0, dot))) return id;
    return std::nullopt;
  };

  std::map<std::string, Signal> found;
  for (InstanceId id = 0; id < instances_.size(); ++id) {
    const Instance& instance = instances_[id];
    const ahs_module_vtable& vt = instance.library->vtable();
    for (std::uint32_t p = 0; p < vt.n_ports; ++p) {
      Signal s;
      s.path = instance.path + "." + vt.ports[p].name;
      if (owner(s.path) != id) continue;
      s.width = vt.ports[p].width;
      s.instance = id;
      s.is_port = true;
      s.parts = {{instance.ports[p], 0, s.width}};
      found.emplace(s.path, std::move(s));
    }

    std::map<std::string, std::vector<DebugEntry>> by_path;
    for (DebugEntry& e : debug_entries(vt, instance.handle))
      if (e.kind != AHS_DBG_MEMORY && e.width > 0) by_path[e.path].push_back(std::move(e));
    for (const auto& [relative, entries] : by_path) {
      Signal s;
      s.path = instance.path + "." + relative;
      if (owner(s.path) != id || found.count(s.path)) continue;
      // Offsets are HDL bit indices: a signal declared [15:8] starts at 8.
      std::uint32_t low = entries.front().lsb_offset, high = 0;
      for (const DebugEntry& e : entries) {
        low = std::min(low, e.lsb_offset);
        high = std::max(high, e.lsb_offset + e.width);
      }
      s.width = high - low;
      s.instance = id;
      for (const DebugEntry& e : entries)
        s.parts.push_back({e.data, e.lsb_offset - low, e.width, e.word_bytes});
      found.emplace(s.path, std::move(s));
    }
  }
  for (SourceId id = 0; id < sources_.size(); ++id) {
    // Nets named "board:..." only join wires on the board; their signal is the
    // port they drive.
    if (nets_[sources_[id].net].name.starts_with("board:")) continue;
    Signal s;
    s.path = nets_[sources_[id].net].name;
    s.width = sources_[id].value.width();
    s.source = id;
    found.emplace(s.path, std::move(s));
  }

  std::vector<Signal> result;
  result.reserve(found.size());
  for (auto& entry : found) result.push_back(std::move(entry.second));
  return result;
}

std::vector<MemoryInfo> Simulator::memories() {
  std::vector<MemoryInfo> result;
  for (InstanceId id = 0; id < instances_.size(); ++id) {
    const Instance& instance = instances_[id];
    for (const DebugEntry& e : debug_entries(instance.library->vtable(), instance.handle))
      if (e.kind == AHS_DBG_MEMORY)
        result.push_back(
            {instance.path + "." + e.path, id, e.width, e.depth, e.first_index, e.data,
             e.word_bytes});
  }
  return result;
}

void Simulator::refresh(InstanceId id) {
  const Instance& instance = instances_.at(id);
  instance.library->vtable().refresh_debug(instance.handle);
}

Value Simulator::read(const Signal& signal) const {
  if (signal.source) return sources_.at(*signal.source).value;
  if (signal.parts.size() == 1 && signal.parts[0].width == signal.width)
    return Value::from_native(signal.width, signal.parts[0].data, signal.parts[0].word_bytes);
  Value value(signal.width);
  for (const Signal::Part& part : signal.parts) {
    const Value piece = Value::from_native(part.width, part.data, part.word_bytes);
    value.insert(part.lsb_offset, piece.data(), part.width);
  }
  return value;
}

}  // namespace ahs
