// Hand-written modules for testing the engine without the HDL toolchain. They
// follow CXXRTL's behaviour: eval() computes combinational outputs and the next
// register values, commit() makes the registers visible.
#pragma once
#include <string>
#include <vector>

#include "awesomehdlsim/ahs_module.h"

namespace fake {

// One module of up to 4 one-chunk ports. Logic supplies State, ports and eval().
template <class Logic>
struct Module {
  struct Instance {
    uint32_t port[4] = {};
    typename Logic::State state{};
    ahs_message_cb message = nullptr;
    void* user = nullptr;
  };
  static Instance& self(void* p) { return *static_cast<Instance*>(p); }
  static const ahs_module_vtable* vtable() {
    static const ahs_module_vtable table = {
        AHS_ABI_VERSION,
        Logic::name,
        "",
        static_cast<uint32_t>(sizeof(Logic::ports) / sizeof(Logic::ports[0])),
        Logic::ports,
        [](const char*) -> void* { return new Instance; },
        [](void* p) { delete static_cast<Instance*>(p); },
        [](void* p) -> int {
          Logic::eval(self(p).port, self(p).state);
          return 0;
        },
        [](void* p) -> int {
          if constexpr (requires { Logic::kMessage; })
            if (self(p).message) self(p).message(Logic::kMessage, Logic::name, self(p).user);
          return Logic::commit(self(p).port, self(p).state);
        },
        [](void* p, uint32_t i) -> uint32_t* { return &self(p).port[i]; },
        [](void*, ahs_debug_cb, void*) {},
        [](void* p) { self(p) = Instance(); },
        [](void*) {},
        [](void* p, ahs_message_cb cb, void* user) {
          self(p).message = cb;
          self(p).user = user;
        }};
    return &table;
  }
};

struct NoState {
  struct State {};
  static int commit(uint32_t*, State&) { return 0; }
};

// y = a
struct Buffer : NoState {
  static constexpr const char* name = "buffer";
  static constexpr ahs_port_desc ports[] = {{"a", 1, AHS_IN}, {"y", 1, AHS_OUT}};
  static void eval(uint32_t* p, State&) { p[1] = p[0]; }
};

// y = en & !a
struct Inverter : NoState {
  static constexpr const char* name = "inverter";
  static constexpr ahs_port_desc ports[] = {{"a", 1, AHS_IN}, {"en", 1, AHS_IN}, {"y", 1, AHS_OUT}};
  static void eval(uint32_t* p, State&) { p[2] = p[1] & (p[0] ^ 1u); }
};

// On each rising edge of clk: if en, q <= d. Like CXXRTL, a disabled register
// leaves its pending value alone.
struct Register {
  struct State {
    uint32_t previous_clk = 0, next = 0;
  };
  static constexpr const char* name = "register";
  static constexpr ahs_port_desc ports[] = {
      {"clk", 1, AHS_IN}, {"en", 1, AHS_IN}, {"d", 8, AHS_IN}, {"q", 8, AHS_OUT}};
  static void eval(uint32_t* p, State& s) {
    if (p[0] && !s.previous_clk && p[1]) s.next = p[2];
  }
  static int commit(uint32_t* p, State& s) {
    s.previous_clk = p[0];
    const bool changed = p[3] != s.next;
    p[3] = s.next;
    return changed;
  }
};

// y = a, eight bits wide
struct Wide : NoState {
  static constexpr const char* name = "wide";
  static constexpr ahs_port_desc ports[] = {{"a", 8, AHS_IN}, {"y", 8, AHS_OUT}};
  static void eval(uint32_t* p, State&) { p[1] = p[0]; }
};

// Reports a failed assertion at every commit.
struct Complainer : NoState {
  static constexpr const char* name = "complainer";
  static constexpr int kMessage = AHS_MSG_ASSERTION;
  static constexpr ahs_port_desc ports[] = {{"a", 1, AHS_IN}};
  static void eval(uint32_t*, State&) {}
};

// A register that inverts itself on every delta: never settles.
struct Oscillator {
  struct State {};
  static constexpr const char* name = "oscillator";
  static constexpr ahs_port_desc ports[] = {{"y", 1, AHS_OUT}};
  static void eval(uint32_t*, State&) {}
  static int commit(uint32_t* p, State&) {
    p[0] ^= 1u;
    return 1;
  }
};

}  // namespace fake
