// Spike only: implements a CXXRTL black box by forwarding to a child module
// library. The host binds child vtables to instance names before creating the
// parent, using the extra export ahs_spike_bind (not part of the module ABI).
#pragma once
#include <cxxrtl/cxxrtl.h>

#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "awesomehdlsim/ahs_module.h"

namespace spike {

inline std::map<std::string, const ahs_module_vtable*>& bindings() {
  static std::map<std::string, const ahs_module_vtable*> map;
  return map;
}

struct Port {
  const char* name;         // port name in the child's port table
  const uint32_t* in;       // parent value feeding a child input, or null
  uint32_t* out_curr;       // parent wire driven by a child output, or null
  uint32_t* out_next;
};

template <size_t Bits>
Port input(const char* name, const cxxrtl::value<Bits>& v) {
  return {name, v.data, nullptr, nullptr};
}
template <size_t Bits>
Port output(const char* name, cxxrtl::wire<Bits>& w) {
  return {name, nullptr, w.curr.data, w.next.data};
}

template <class Base>
class Child final : public Base {
 public:
  explicit Child(const std::string& name) {
    auto it = bindings().find(name);
    if (it == bindings().end()) throw std::runtime_error("unbound child instance: " + name);
    vt_ = it->second;
    inst_ = vt_->create(name.c_str());
  }
  ~Child() override { vt_->destroy(inst_); }

  // Called once from create(), after construction, when port addresses are final.
  void connect(const std::vector<Port>& ports) {
    for (const Port& p : ports) {
      uint32_t i = 0;
      while (i < vt_->n_ports && std::strcmp(vt_->ports[i].name, p.name) != 0) ++i;
      if (i == vt_->n_ports) throw std::runtime_error(std::string("no child port ") + p.name);
      const size_t bytes = (vt_->ports[i].width + 31) / 32 * sizeof(uint32_t);
      links_.push_back({p, vt_->port_ptr(inst_, i), bytes});
    }
  }

  void reset() override {
    vt_->reset(inst_);
    dirty_ = true;
    evaluated_ = published_change_ = false;
  }

  // Outputs are made visible during eval(), not at commit(). CXXRTL evaluates
  // the parent logic behind a black box after the box, so a clock or data signal
  // passing through the child arrives in the same delta, as in a flat design.
  // Registered child outputs cannot change here: the child has not committed.
  bool eval(cxxrtl::performer*) override {
    for (const Link& l : links_) {
      if (l.port.in && std::memcmp(l.child, l.port.in, l.bytes) != 0) {
        std::memcpy(l.child, l.port.in, l.bytes);
        dirty_ = true;
      }
    }
    if (!dirty_) return true;
    more_ = vt_->eval(inst_) != 0;
    evaluated_ = true;
    published_change_ |= publish();
    return !more_;
  }

  bool commit(cxxrtl::observer&) override { return commit(); }
  bool commit() override {
    // Report outputs that moved in eval(), so the host runs another delta.
    bool changed = published_change_;
    published_change_ = false;
    if (evaluated_) {
      const bool state_changed = vt_->commit(inst_) != 0;
      changed |= publish() || state_changed;
      dirty_ = state_changed || more_;
      evaluated_ = false;
    }
    return changed;
  }

 private:
  struct Link {
    Port port;
    uint32_t* child;
    size_t bytes;
  };

  bool publish() {
    bool changed = false;
    for (const Link& l : links_) {
      if (!l.port.out_next) continue;
      if (std::memcmp(l.port.out_curr, l.child, l.bytes) == 0) continue;
      std::memcpy(l.port.out_curr, l.child, l.bytes);
      std::memcpy(l.port.out_next, l.child, l.bytes);
      changed = true;
    }
    return changed;
  }

  const ahs_module_vtable* vt_ = nullptr;
  void* inst_ = nullptr;
  std::vector<Link> links_;
  bool dirty_ = true;              // the child needs eval()
  bool evaluated_ = false;         // eval() ran since the last commit()
  bool more_ = false;              // the last eval() did not converge
  bool published_change_ = false;  // outputs moved since the last commit()
};

}  // namespace spike

// Exported by every parent library that contains black boxes.
#define AHS_SPIKE_PARENT                                                             \
  extern "C" AHS_EXPORT void ahs_spike_bind(const char* name,                        \
                                            const ahs_module_vtable* child) {        \
    spike::bindings()[name] = child;                                                 \
  }
