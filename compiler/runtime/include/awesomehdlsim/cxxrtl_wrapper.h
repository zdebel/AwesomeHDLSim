// Maps a CXXRTL module class onto the AwesomeHDLSim module ABI. A module wrapper
// includes the generated header and this file, then lists its ports:
//
//   AHS_CXXRTL_MODULE(cxxrtl_design::p_counter, "counter", "WIDTH=8",
//       AHS_PORT_IN("clk", p_clk),
//       AHS_PORT_OUT("q", p_q))
#pragma once
#include <cxxrtl/cxxrtl.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <iterator>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "awesomehdlsim/ahs_module.h"

namespace ahs::cxxrtl_wrapper {

template <class T>
struct Signal;
template <std::size_t Bits>
struct Signal<cxxrtl::value<Bits>> {
  static constexpr uint32_t width = Bits;
  static uint32_t* data(cxxrtl::value<Bits>& v) { return v.data; }
};
template <std::size_t Bits>
struct Signal<cxxrtl::wire<Bits>> {
  static constexpr uint32_t width = Bits;
  static uint32_t* data(cxxrtl::wire<Bits>& w) { return w.curr.data; }
};

template <class Top>
struct Port {
  ahs_port_desc desc;
  uint32_t* (*data)(Top&);
};

// Collects what the design prints during one eval(). CXXRTL's default would
// abort the process on a failed assertion.
struct Performer : cxxrtl::performer {
  std::vector<std::pair<int, std::string>> pending;
  ahs_message_cb handler = nullptr;
  void* user = nullptr;

  void on_print(const cxxrtl::lazy_fmt& text, const cxxrtl::metadata_map&) override {
    pending.emplace_back(AHS_MSG_PRINT, text());
  }
  void on_check(cxxrtl::flavor type, bool condition, const cxxrtl::lazy_fmt& text,
                const cxxrtl::metadata_map&) override {
    if (!condition &&
        (type == cxxrtl::flavor::ASSERT || type == cxxrtl::flavor::ASSUME))
      pending.emplace_back(AHS_MSG_ASSERTION, text());
  }
  void deliver() {
    for (const auto& [kind, text] : pending) {
      if (handler)
        handler(kind, text.c_str(), user);
      else
        std::fprintf(stderr, "%s%s", kind == AHS_MSG_ASSERTION ? "assertion failed: " : "",
                     text.c_str());
    }
    pending.clear();
  }
};

template <class Top>
class Instance {
 public:
  Top top;
  Performer performer;

  // eval() runs again whenever an input changes before commit(); only what the
  // last run printed counts, because it saw the settled values.
  bool eval() {
    performer.pending.clear();
    return top.eval(&performer);
  }
  bool commit() {
    const bool changed = top.commit();
    performer.deliver();
    return changed;
  }

  cxxrtl::debug_items& debug() {
    if (!items_) {
      items_.emplace();
      top.debug_info(&*items_, nullptr, "");
      for (auto& entry : items_->table)
        for (const cxxrtl::debug_item& part : entry.second)
          if (part.outline) outlines_.insert(static_cast<cxxrtl::debug_outline*>(part.outline));
    }
    return *items_;
  }

  void refresh() {
    debug();
    for (cxxrtl::debug_outline* outline : outlines_) outline->eval();
  }

  // CXXRTL's reset() restores memories but not registers, so rebuild in place.
  // Ports are members and keep their addresses; memories are reallocated.
  void reset() {
    items_.reset();
    outlines_.clear();
    performer.pending.clear();
    top.~Top();
    new (&top) Top;
  }

 private:
  std::optional<cxxrtl::debug_items> items_;
  std::set<cxxrtl::debug_outline*> outlines_;
};

template <class Top, const auto& Ports>
struct Module {
  using Self = Instance<Top>;
  static Self& self(void* p) { return *static_cast<Self*>(p); }

  static void* create(const char* /*inst_path*/) { return new Self; }
  static void destroy(void* p) { delete static_cast<Self*>(p); }
  static int eval(void* p) { return self(p).eval() ? 0 : 1; }
  static int commit(void* p) { return self(p).commit() ? 1 : 0; }
  static void set_message_handler(void* p, ahs_message_cb cb, void* user) {
    self(p).performer.handler = cb;
    self(p).performer.user = user;
  }
  static uint32_t* port_ptr(void* p, uint32_t i) {
    return i < std::size(Ports) ? Ports[i].data(self(p).top) : nullptr;
  }
  static void reset(void* p) { self(p).reset(); }
  static void refresh_debug(void* p) { self(p).refresh(); }

  static void enum_debug(void* p, ahs_debug_cb cb, void* user) {
    self(p).refresh();
    for (auto& [name, parts] : self(p).debug().table) {
      std::string path = name;
      std::replace(path.begin(), path.end(), ' ', '.');  // CXXRTL separates scopes by spaces
      for (const cxxrtl::debug_item& part : parts) {
        ahs_debug_item item{};
        item.path = path.c_str();
        item.kind = part.type == cxxrtl::debug_item::MEMORY ? AHS_DBG_MEMORY
                    : part.type == cxxrtl::debug_item::WIRE ? AHS_DBG_REG
                                                            : AHS_DBG_WIRE;
        item.width = static_cast<uint32_t>(part.width);
        item.depth = static_cast<uint32_t>(part.depth);
        item.data = part.curr;
        item.lsb_offset = static_cast<uint32_t>(part.lsb_at);
        item.first_index = static_cast<uint32_t>(part.zero_at);
        cb(&item, user);
      }
    }
  }

  static const ahs_module_vtable* vtable(const char* name, const char* params) {
    static ahs_port_desc descriptions[std::size(Ports)];
    for (std::size_t i = 0; i < std::size(Ports); ++i) descriptions[i] = Ports[i].desc;
    static const ahs_module_vtable table = {
        AHS_ABI_VERSION, name,   params,    static_cast<uint32_t>(std::size(Ports)),
        descriptions,    create, destroy,   eval,
        commit,          port_ptr, enum_debug, reset,
        refresh_debug,   set_message_handler};
    return &table;
  }
};

}  // namespace ahs::cxxrtl_wrapper

#define AHS_PORT_(direction, name, member)                                           \
  {                                                                                  \
    {name, ahs::cxxrtl_wrapper::Signal<decltype(AhsTop::member)>::width, direction}, \
        [](AhsTop& top) -> uint32_t* {                                               \
          return ahs::cxxrtl_wrapper::Signal<decltype(AhsTop::member)>::data(top.member); \
        }                                                                            \
  }
#define AHS_PORT_IN(name, member) AHS_PORT_(AHS_IN, name, member)
#define AHS_PORT_OUT(name, member) AHS_PORT_(AHS_OUT, name, member)

#define AHS_CXXRTL_MODULE(TOP, NAME, PARAMS, ...)                                   \
  namespace {                                                                       \
  using AhsTop = TOP;                                                               \
  const ahs::cxxrtl_wrapper::Port<AhsTop> ahs_ports[] = {__VA_ARGS__};              \
  }                                                                                 \
  extern "C" AHS_EXPORT const ahs_module_vtable* ahs_get_module(void) {             \
    return ahs::cxxrtl_wrapper::Module<AhsTop, ahs_ports>::vtable(NAME, PARAMS);    \
  }
