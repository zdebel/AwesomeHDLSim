// Spike only: each test design assembled in all three variants.
#pragma once
#include <memory>
#include <string>

#include "host.h"

namespace spike {

enum class Variant { Flat, BlackBox, Scheduled };

inline const char* to_string(Variant v) {
  switch (v) {
    case Variant::Flat: return "flat";
    case Variant::BlackBox: return "blackbox";
    default: return "scheduler";
  }
}

inline std::unique_ptr<Sim> make_hier(Variant v) {
  static Library flat("hier_flat"), parent("hier_bb"), w4("counter_w4"), w8("counter_w8");
  if (v == Variant::Flat) return std::make_unique<Single>(flat);
  if (v == Variant::BlackBox) {
    parent.bind("u_a", w4);
    parent.bind("u_b", w8);
    return std::make_unique<Single>(parent);
  }
  auto s = std::make_unique<Scheduled>();
  const int a = s->add(w4, "top.u_a");
  const int b = s->add(w8, "top.u_b");
  s->expose_input("clk", {{a, "clk"}, {b, "clk"}});
  s->expose_input("rst", {{a, "rst"}, {b, "rst"}});
  s->expose_output("q_a", a, "q");
  s->expose_output("q_b", b, "q");
  return s;
}

inline std::unique_ptr<Sim> make_comb(Variant v) {
  static Library flat("comb_flat"), parent("comb_bb"), cut("comb_cut"), adder("adder");
  if (v == Variant::Flat) return std::make_unique<Single>(flat);
  if (v == Variant::BlackBox) {
    parent.bind("u_first", adder);
    parent.bind("u_second", adder);
    return std::make_unique<Single>(parent);
  }
  auto s = std::make_unique<Scheduled>();
  const int top = s->add(cut, "top");
  for (const std::string child : {"u_first", "u_second"}) {
    const int n = s->add(adder, "top." + child);
    s->connect(top, child + ".a", n, "a");
    s->connect(top, child + ".b", n, "b");
    s->connect(n, "sum", top, child + ".sum");
  }
  s->expose_input("clk", {{top, "clk"}});
  s->expose_input("a", {{top, "a"}});
  s->expose_input("b", {{top, "b"}});
  s->expose_output("out", top, "out");
  s->expose_output("out_q", top, "out_q");
  return s;
}

inline std::unique_ptr<Sim> make_race(Variant v) {
  static Library flat("race_flat"), parent("race_bb"), cut("race_cut"), buf("clkbuf");
  if (v == Variant::Flat) return std::make_unique<Single>(flat);
  if (v == Variant::BlackBox) {
    parent.bind("u_buf", buf);
    return std::make_unique<Single>(parent);
  }
  auto s = std::make_unique<Scheduled>();
  const int top = s->add(cut, "top");
  const int n = s->add(buf, "top.u_buf");
  s->connect(top, "u_buf.clk_in", n, "clk_in");
  s->connect(n, "clk_out", top, "u_buf.clk_out");
  s->expose_input("clk", {{top, "clk"}});
  s->expose_input("d", {{top, "d"}});
  s->expose_output("q_a", top, "q_a");
  s->expose_output("q_b", top, "q_b");
  return s;
}

inline std::unique_ptr<Sim> make_mixed(Variant v) {
  static Library flat("mixed_flat"), parent("mixed_bb"), child("debounce_s4");
  if (v == Variant::Flat) return std::make_unique<Single>(flat);
  if (v == Variant::BlackBox) {
    parent.bind("u_debounce", child);
    return std::make_unique<Single>(parent);
  }
  auto s = std::make_unique<Scheduled>();
  const int n = s->add(child, "top.u_debounce");
  s->expose_input("clk", {{n, "clk"}});
  s->expose_input("button", {{n, "din"}});
  s->expose_output("clean", n, "dout");
  return s;
}

inline std::unique_ptr<Sim> make_pipe(Variant v, int rounds) {
  const std::string suffix = "_r" + std::to_string(rounds);
  // Libraries are intentionally kept for the lifetime of the process.
  auto* top = new Library((v == Variant::BlackBox ? "pipe_bb" : "pipe_flat") + suffix);
  auto* stage = new Library("stage" + suffix);
  if (v == Variant::Flat) return std::make_unique<Single>(*top);
  if (v == Variant::BlackBox) {
    for (int i = 0; i < 8; ++i) top->bind("u" + std::to_string(i), *stage);
    return std::make_unique<Single>(*top);
  }
  auto s = std::make_unique<Scheduled>();
  std::vector<std::pair<int, std::string>> clocks;
  for (int i = 0; i < 8; ++i) {
    const int n = s->add(*stage, "top.u" + std::to_string(i));
    clocks.push_back({n, "clk"});
    if (i > 0) s->connect(n - 1, "q", n, "d");
  }
  s->expose_input("clk", clocks);
  s->expose_input("d", {{0, "d"}});
  s->expose_output("q", 7, "q");
  return s;
}

}  // namespace spike
