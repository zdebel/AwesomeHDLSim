// Spike only: maps a CXXRTL module class onto the AwesomeHDLSim C ABI.
// A hand-written wrapper includes the generated header and this file, declares
// its port table and port accessor, and ends with AHS_SPIKE_MODULE(...).
#pragma once
#include <cxxrtl/cxxrtl.h>

#include <algorithm>
#include <memory>
#include <new>
#include <string>

#include "awesomehdlsim/ahs_module.h"

namespace spike {

template <size_t Bits>
uint32_t* raw(cxxrtl::value<Bits>& v) {
  return v.data;
}
template <size_t Bits>
uint32_t* raw(cxxrtl::wire<Bits>& w) {
  return w.curr.data;
}

template <class Top>
struct Module {
  static void* create(const char* /*inst_path*/) { return new Top; }
  static void destroy(void* p) { delete static_cast<Top*>(p); }
  static int eval(void* p) { return static_cast<Top*>(p)->eval() ? 0 : 1; }
  static int commit(void* p) { return static_cast<Top*>(p)->commit() ? 1 : 0; }

  // CXXRTL's reset() does not restore registers of modules that contain black
  // boxes, so rebuild in place. Port pointers stay valid.
  static void reset(void* p) {
    Top* top = static_cast<Top*>(p);
    top->~Top();
    new (top) Top;
  }

  // Multi-part items are skipped: ahs_debug_item cannot describe bit offsets.
  static void enum_debug(void* p, ahs_debug_cb cb, void* user) {
    cxxrtl::debug_items items;
    static_cast<Top*>(p)->debug_info(&items, nullptr, "");
    for (auto& [name, parts] : items.table) {
      if (parts.size() != 1) continue;
      const cxxrtl::debug_item& part = parts.front();
      if (part.outline) static_cast<cxxrtl::debug_outline*>(part.outline)->eval();
      std::string path = name;
      std::replace(path.begin(), path.end(), ' ', '.');
      ahs_debug_item item{};
      item.path = path.c_str();
      item.kind = part.type == cxxrtl::debug_item::MEMORY ? AHS_DBG_MEMORY
                  : part.type == cxxrtl::debug_item::WIRE ? AHS_DBG_REG
                                                          : AHS_DBG_WIRE;
      item.width = static_cast<uint32_t>(part.width);
      item.depth = static_cast<uint32_t>(part.depth);
      item.data = part.curr;
      cb(&item, user);
    }
  }
};

}  // namespace spike

#define AHS_SPIKE_MODULE(TOP, NAME, PARAMS, PORTS, PORT_PTR)                            \
  extern "C" AHS_EXPORT const ahs_module_vtable* ahs_get_module(void) {                 \
    static const ahs_module_vtable vtable = {                                           \
        AHS_ABI_VERSION,                                                                \
        NAME,                                                                           \
        PARAMS,                                                                         \
        static_cast<uint32_t>(sizeof(PORTS) / sizeof(PORTS[0])),                        \
        PORTS,                                                                          \
        &spike::Module<TOP>::create,                                                    \
        &spike::Module<TOP>::destroy,                                                   \
        &spike::Module<TOP>::eval,                                                      \
        &spike::Module<TOP>::commit,                                                    \
        [](void* p, uint32_t i) -> uint32_t* { return PORT_PTR(*static_cast<TOP*>(p), i); }, \
        &spike::Module<TOP>::enum_debug,                                                \
        &spike::Module<TOP>::reset,                                                     \
        [](void*) {}, /* enum_debug above already evaluates outlines */                 \
        [](void*, ahs_message_cb, void*) {}};                                          \
    return &vtable;                                                                     \
  }
