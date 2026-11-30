// Self-checking tests of the phase 1 questions.
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "designs.h"

namespace {

using spike::Variant;
int failures = 0;

#define CHECK(cond, ...)                                      \
  do {                                                        \
    if (!(cond)) {                                            \
      ++failures;                                             \
      std::printf("FAIL %s:%d  ", __FILE__, __LINE__);        \
      std::printf(__VA_ARGS__);                               \
      std::printf("\n");                                      \
      return;                                                 \
    }                                                         \
  } while (0)

void tick(spike::Sim& sim, int clk) {
  sim.set(clk, 0);
  sim.settle();
  sim.set(clk, 1);
  sim.settle();
}

// Several instances of one library keep independent state.
void test_instances() {
  spike::Library lib("counter_w4");
  spike::Single a(lib), b(lib);
  const int ac = a.input("clk"), aq = a.output("q");
  const int bc = b.input("clk"), bq = b.output("q");
  for (int i = 0; i < 5; ++i) tick(a, ac);
  for (int i = 0; i < 2; ++i) tick(b, bc);
  CHECK(a.get(aq) == 5 && b.get(bq) == 2, "got %u and %u", a.get(aq), b.get(bq));
  a.instance().reset();
  a.settle();
  CHECK(a.get(aq) == 0 && b.get(bq) == 2, "after reset: %u and %u", a.get(aq), b.get(bq));
  (void)bc;
}

// Two specializations of counter, checked against their expected wrap-around.
void test_hierarchy(Variant v) {
  auto sim = spike::make_hier(v);
  const int clk = sim->input("clk"), rst = sim->input("rst");
  const int qa = sim->output("q_a"), qb = sim->output("q_b");
  sim->set(rst, 1);
  tick(*sim, clk);
  sim->set(rst, 0);
  for (unsigned n = 1; n <= 600; ++n) {
    tick(*sim, clk);
    CHECK(sim->get(qa) == (n & 15) && sim->get(qb) == (n & 255), "%s cycle %u: %u %u",
          to_string(v), n, sim->get(qa), sim->get(qb));
  }
}

// Combinational path through two child modules, checked against a C++ model.
void test_comb(Variant v) {
  auto sim = spike::make_comb(v);
  const int clk = sim->input("clk"), a = sim->input("a"), b = sim->input("b");
  const int out = sim->output("out"), out_q = sim->output("out_q");
  std::mt19937 rng(1);
  for (int n = 0; n < 5000; ++n) {
    const uint32_t va = rng() & 255, vb = rng() & 255;
    const uint32_t mid = ((va ^ 0x5a) + vb) & 255;
    const uint32_t expected = ((((mid ^ 0x0f) + va) & 255) ^ 0xc3);
    sim->set(clk, 0);
    sim->set(a, va);
    sim->set(b, vb);
    sim->settle();
    CHECK(sim->get(out) == expected, "%s step %d: out %u, expected %u", to_string(v), n,
          sim->get(out), expected);
    sim->set(clk, 1);
    sim->settle();
    CHECK(sim->get(out_q) == expected, "%s step %d: out_q %u, expected %u", to_string(v), n,
          sim->get(out_q), expected);
  }
}

// A clock routed through a child module must not let data race through.
void test_clock_through_child(Variant v) {
  auto sim = spike::make_race(v);
  const int clk = sim->input("clk"), d = sim->input("d");
  const int qa = sim->output("q_a"), qb = sim->output("q_b");
  uint32_t previous = 0;
  for (uint32_t n = 1; n <= 200; ++n) {
    sim->set(d, n);
    tick(*sim, clk);
    CHECK(sim->get(qa) == n && sim->get(qb) == previous, "%s cycle %u: q_a %u q_b %u",
          to_string(v), n, sim->get(qa), sim->get(qb));
    previous = n;
  }
}

// Known limitation of the black box variant: CXXRTL samples edge detectors at
// the start of eval(), before the box that produces the clock has run, so the
// edge arrives a delta late. This test pins that down; if it starts failing,
// section 3.3 of PLAN.md needs another look.
void test_blackbox_clock_race() {
  auto sim = spike::make_race(Variant::BlackBox);
  const int clk = sim->input("clk"), d = sim->input("d");
  const int qb = sim->output("q_b");
  uint32_t shoot_through = 0, other = 0;
  for (uint32_t n = 1; n <= 200; ++n) {
    sim->set(d, n);
    tick(*sim, clk);
    if (sim->get(qb) != n - 1) ++(sim->get(qb) == n ? shoot_through : other);
  }
  CHECK(shoot_through + other > 0, "black boxes no longer race on a routed clock");
  std::printf("     known limitation: q_b wrong in %u of 200 cycles\n", shoot_through + other);
}

// VHDL entity under a SystemVerilog top, checked against a C++ model.
void test_mixed(Variant v) {
  auto sim = spike::make_mixed(v);
  const int clk = sim->input("clk"), button = sim->input("button");
  const int clean = sim->output("clean");
  std::mt19937 rng(2);
  uint32_t level = 0, state = 0, count = 0, toggles = 0;
  for (int n = 0; n < 5000; ++n) {
    if (rng() % 5 == 0) level ^= 1;
    sim->set(button, level);
    tick(*sim, clk);
    if (level == state) {
      count = 0;
    } else if (count == 3) {
      state = level;
      count = 0;
      ++toggles;
    } else {
      ++count;
    }
    CHECK(sim->get(clean) == state, "%s cycle %d: %u, expected %u", to_string(v), n,
          sim->get(clean), state);
  }
  CHECK(toggles > 10, "stimulus too weak: %u output changes", toggles);
}

// A second set of VHDL generics yields a separately built library.
void test_vhdl_generic() {
  spike::Library lib("debounce_s9");
  spike::Single sim(lib);
  const int clk = sim.input("clk"), din = sim.input("din"), dout = sim.output("dout");
  sim.set(din, 1);
  for (int i = 1; i <= 8; ++i) tick(sim, clk);
  CHECK(sim.get(dout) == 0, "output changed too early");
  tick(sim, clk);
  CHECK(sim.get(dout) == 1, "output did not change after 9 cycles");
}

// The pipeline has no closed-form model: every variant must match the flat one,
// including the combinational output read between clock edges.
void test_pipe(Variant v, int rounds) {
  auto ref = spike::make_pipe(Variant::Flat, rounds);
  auto sim = spike::make_pipe(v, rounds);
  const int rc = ref->input("clk"), rd = ref->input("d"), rq = ref->output("q");
  const int sc = sim->input("clk"), sd = sim->input("d"), sq = sim->output("q");
  std::mt19937 rng(3);
  uint32_t distinct = 0, last = 0;
  for (int n = 0; n < 2000; ++n) {
    const uint32_t d = rng();
    ref->set(rd, d);
    sim->set(sd, d);
    for (uint32_t level : {0u, 1u}) {
      ref->set(rc, level);
      sim->set(sc, level);
      ref->settle();
      sim->settle();
      CHECK(ref->get(rq) == sim->get(sq), "%s r%d cycle %d clk %u: %08x != %08x", to_string(v),
            rounds, n, level, sim->get(sq), ref->get(rq));
    }
    if (ref->get(rq) != last) ++distinct;
    last = ref->get(rq);
  }
  CHECK(distinct > 1900, "reference output barely changes (%u)", distinct);
}

struct Memory {
  uint32_t* data = nullptr;
  uint32_t width = 0, depth = 0;
};

// Memory contents are readable (and writable) from outside through debug items.
void test_memory() {
  spike::Library lib("ram");
  spike::Single sim(lib);
  Memory mem;
  sim.instance().enum_debug(
      [](const ahs_debug_item* item, void* user) {
        if (item->kind == AHS_DBG_MEMORY && std::strcmp(item->path, "mem") == 0)
          *static_cast<Memory*>(user) = {item->data, item->width, item->depth};
      },
      &mem);
  CHECK(mem.data && mem.width == 8 && mem.depth == 256, "mem not found (%ux%u)", mem.depth,
        mem.width);
  for (uint32_t i = 0; i < 256; ++i)
    CHECK(mem.data[i] == 255 - i, "initial mem[%u] = %u", i, mem.data[i]);

  const int clk = sim.input("clk"), we = sim.input("we"), addr = sim.input("addr");
  const int wdata = sim.input("wdata"), rdata = sim.output("rdata");
  sim.set(we, 1);
  sim.set(addr, 42);
  sim.set(wdata, 99);
  tick(sim, clk);
  CHECK(mem.data[42] == 99, "write not visible: %u", mem.data[42]);

  mem.data[7] = 123;  // external write, as a ROM loader would do
  sim.set(we, 0);
  sim.set(addr, 7);
  tick(sim, clk);
  CHECK(sim.get(rdata) == 123, "design did not see external write: %u", sim.get(rdata));
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::pair<std::string, std::function<void()>>> tests = {
      {"instances", test_instances},
      {"vhdl_generic", test_vhdl_generic},
      {"memory", test_memory},
  };
  for (Variant v : {Variant::Flat, Variant::BlackBox, Variant::Scheduled}) {
    const std::string s = std::string("_") + to_string(v);
    tests.push_back({"hierarchy" + s, [v] { test_hierarchy(v); }});
    tests.push_back({"comb" + s, [v] { test_comb(v); }});
    tests.push_back({"mixed" + s, [v] { test_mixed(v); }});
    if (v == Variant::BlackBox)
      tests.push_back({"clock_through_child_blackbox_races", test_blackbox_clock_race});
    else
      tests.push_back({"clock_through_child" + s, [v] { test_clock_through_child(v); }});
    if (v == Variant::Flat) continue;
    for (int r : {1, 16})
      tests.push_back({"pipe_r" + std::to_string(r) + s, [v, r] { test_pipe(v, r); }});
  }

  int ran = 0;
  for (auto& [name, fn] : tests) {
    if (argc > 1 && name != argv[1]) continue;
    const int before = failures;
    try {
      fn();
    } catch (const std::exception& e) {
      ++failures;
      std::printf("FAIL %s\n", e.what());
    }
    std::printf("%-4s %s\n", failures == before ? "ok" : "FAIL", name.c_str());
    ++ran;
  }
  std::printf("%d tests, %d failures\n", ran, failures);
  return failures || !ran ? 1 : 0;
}
