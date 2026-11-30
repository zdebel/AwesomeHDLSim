// Spike only: module loading plus the two ways of simulating a design.
//   Single    one top module (flattened, or a parent with black boxes)
//   Scheduled several module instances connected by our own delta-cycle loop
// All signals used by the spike designs fit in one 32-bit chunk.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "awesomehdlsim/ahs_module.h"

namespace spike {

// A loaded module library. Libraries stay loaded until the process exits.
class Library {
 public:
  explicit Library(const std::string& name);  // looked up in AHS_SPIKE_MODULE_DIR
  const ahs_module_vtable* vtable() const { return vtable_; }
  // For parent libraries with black boxes: select the library behind an instance.
  void bind(const std::string& instance, const Library& child);

 private:
  void* handle_ = nullptr;
  const ahs_module_vtable* vtable_ = nullptr;
};

class Instance {
 public:
  Instance(const Library& lib, const std::string& path);
  ~Instance();
  Instance(const Instance&) = delete;
  Instance& operator=(const Instance&) = delete;

  uint32_t* port(const std::string& name) const;
  int eval() { return vt_->eval(inst_); }
  int commit() { return vt_->commit(inst_); }
  void reset() { vt_->reset(inst_); }
  void enum_debug(ahs_debug_cb cb, void* user) { vt_->enum_debug(inst_, cb, user); }

 private:
  const ahs_module_vtable* vt_;
  void* inst_;
};

class Sim {
 public:
  virtual ~Sim() = default;
  // Port handles are resolved once so that benchmarks measure simulation only.
  virtual int input(const std::string& name) = 0;
  virtual int output(const std::string& name) = 0;
  virtual void set(int input, uint32_t value) = 0;
  virtual uint32_t get(int output) const = 0;
  // Runs delta cycles until the design is stable.
  virtual void settle() = 0;
};

class Single final : public Sim {
 public:
  explicit Single(const Library& lib) : inst_(lib, "top") {}
  int input(const std::string& name) override { return resolve(name); }
  int output(const std::string& name) override { return resolve(name); }
  void set(int h, uint32_t value) override { *ports_[h] = value; }
  uint32_t get(int h) const override { return *ports_[h]; }
  void settle() override;
  Instance& instance() { return inst_; }

 private:
  int resolve(const std::string& name);
  Instance inst_;
  std::vector<uint32_t*> ports_;
};

class Scheduled final : public Sim {
 public:
  int add(const Library& lib, const std::string& path);
  // Connects an output port of one instance to an input port of another.
  void connect(int from, const std::string& out, int to, const std::string& in);
  // Declares a design input that fans out to the given instance ports.
  void expose_input(const std::string& name,
                    const std::vector<std::pair<int, std::string>>& targets);
  void expose_output(const std::string& name, int node, const std::string& port);

  int input(const std::string& name) override;
  int output(const std::string& name) override;
  void set(int h, uint32_t value) override;
  uint32_t get(int h) const override { return *outputs_[h].second; }
  void settle() override;

 private:
  struct Target {
    uint32_t* data;
    int node;
  };
  struct Net {
    const uint32_t* source;
    Target target;
  };
  struct Node {
    std::unique_ptr<Instance> inst;
    std::vector<Net> fanout;
    bool need_eval = true;
    bool evaluated = false;
  };
  void propagate(const Node& from);
  std::vector<Node> nodes_;
  std::vector<std::pair<std::string, std::vector<Target>>> inputs_;
  std::vector<std::pair<std::string, const uint32_t*>> outputs_;
  std::vector<int> active_;
};

}  // namespace spike
