#include "host.h"

#include <dlfcn.h>

#include <cstring>
#include <stdexcept>

namespace spike {

namespace {
constexpr int kDeltaLimit = 1000;
}

Library::Library(const std::string& name) {
  const std::string path = std::string(AHS_SPIKE_MODULE_DIR) + "/" + name + ".so";
  handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!handle_) throw std::runtime_error(dlerror());
  auto get = reinterpret_cast<decltype(&ahs_get_module)>(dlsym(handle_, "ahs_get_module"));
  if (!get) throw std::runtime_error(path + ": ahs_get_module not found");
  vtable_ = get();
  if (vtable_->abi_version != AHS_ABI_VERSION)
    throw std::runtime_error(path + ": ABI version mismatch");
}

void Library::bind(const std::string& instance, const Library& child) {
  using Bind = void (*)(const char*, const ahs_module_vtable*);
  auto fn = reinterpret_cast<Bind>(dlsym(handle_, "ahs_spike_bind"));
  if (!fn) throw std::runtime_error("library has no black boxes to bind");
  fn(instance.c_str(), child.vtable());
}

Instance::Instance(const Library& lib, const std::string& path)
    : vt_(lib.vtable()), inst_(vt_->create(path.c_str())) {}

Instance::~Instance() { vt_->destroy(inst_); }

uint32_t* Instance::port(const std::string& name) const {
  for (uint32_t i = 0; i < vt_->n_ports; ++i)
    if (name == vt_->ports[i].name) return vt_->port_ptr(inst_, i);
  throw std::runtime_error(std::string(vt_->module_name) + ": no port " + name);
}

int Single::resolve(const std::string& name) {
  ports_.push_back(inst_.port(name));
  return static_cast<int>(ports_.size()) - 1;
}

void Single::settle() {
  // Not CXXRTL's step(): that stops when eval() reports convergence, which can
  // leave combinational logic behind a just-committed register stale.
  for (int delta = 0; delta < kDeltaLimit; ++delta) {
    inst_.eval();
    if (!inst_.commit()) return;
  }
  throw std::runtime_error("design did not settle (combinational loop?)");
}

int Scheduled::add(const Library& lib, const std::string& path) {
  nodes_.push_back({std::make_unique<Instance>(lib, path), {}});
  return static_cast<int>(nodes_.size()) - 1;
}

void Scheduled::connect(int from, const std::string& out, int to, const std::string& in) {
  nodes_[from].fanout.push_back(
      {nodes_[from].inst->port(out), {nodes_[to].inst->port(in), to}});
}

void Scheduled::expose_input(const std::string& name,
                             const std::vector<std::pair<int, std::string>>& targets) {
  std::vector<Target> list;
  for (const auto& [node, port] : targets) list.push_back({nodes_[node].inst->port(port), node});
  inputs_.push_back({name, std::move(list)});
}

void Scheduled::expose_output(const std::string& name, int node, const std::string& port) {
  outputs_.push_back({name, nodes_[node].inst->port(port)});
}

int Scheduled::input(const std::string& name) {
  for (size_t i = 0; i < inputs_.size(); ++i)
    if (inputs_[i].first == name) return static_cast<int>(i);
  throw std::runtime_error("no design input " + name);
}

int Scheduled::output(const std::string& name) {
  for (size_t i = 0; i < outputs_.size(); ++i)
    if (outputs_[i].first == name) return static_cast<int>(i);
  throw std::runtime_error("no design output " + name);
}

void Scheduled::set(int h, uint32_t value) {
  for (const Target& t : inputs_[h].second) {
    if (*t.data != value) {
      *t.data = value;
      nodes_[t.node].need_eval = true;
    }
  }
}

void Scheduled::settle() {
  for (int delta = 0; delta < kDeltaLimit; ++delta) {
    // 1. Let combinational signals settle across instances while all registers
    //    are frozen, so that a clock passing through a module reaches its
    //    readers before anyone's state changes.
    int passes = 0;
    for (bool progressed = true; progressed;) {
      progressed = false;
      for (size_t i = 0; i < nodes_.size(); ++i) {
        Node& n = nodes_[i];
        if (!n.need_eval) continue;
        n.need_eval = false;
        n.inst->eval();
        if (!n.evaluated) {
          n.evaluated = true;
          active_.push_back(static_cast<int>(i));
        }
        propagate(n);
        progressed = true;
      }
      if (++passes > kDeltaLimit)
        throw std::runtime_error("combinational loop between instances");
    }
    if (active_.empty()) return;

    // 2. Commit everything that was evaluated, then publish registered outputs.
    for (int i : active_) {
      Node& n = nodes_[i];
      // New state may feed logic that only the next eval() recomputes.
      n.need_eval = n.inst->commit() != 0;
      n.evaluated = false;
    }
    for (int i : active_) propagate(nodes_[i]);
    active_.clear();
  }
  throw std::runtime_error("design did not settle (combinational loop?)");
}

void Scheduled::propagate(const Node& from) {
  for (const Net& net : from.fanout) {
    if (*net.target.data != *net.source) {
      *net.target.data = *net.source;
      nodes_[net.target.node].need_eval = true;
    }
  }
}

}  // namespace spike
