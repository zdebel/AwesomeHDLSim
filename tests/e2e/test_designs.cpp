// Real compiled designs on the engine.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "awesomehdlsim/design.h"
#include "awesomehdlsim/error.h"

using namespace ahs;

namespace {

struct Loaded {
  LibraryCache libraries;
  Simulator sim;
  InstanceId root;

  explicit Loaded(const std::string& name) {
    const Design design =
        load_design(std::string(DESIGN_DIR) + "/" + name + "/design.json");
    root = elaborate(sim, design, libraries);
  }
  PortRef port(const std::string& name) {
    const auto found = sim.find_port(sim.instance_path(root) + "." + name);
    REQUIRE(found);
    return *found;
  }
  void set(const std::string& name, std::uint64_t value) {
    const PortRef p = port(name);
    const std::uint32_t width = sim.library(p.instance).vtable().ports[p.port].width;
    sim.poke(p, Value(width, value));
  }
  std::uint64_t get(const std::string& name) { return sim.read(port(name)).to_uint64(); }
  void tick() {
    set("clk", 0);
    sim.settle();
    set("clk", 1);
    sim.settle();
  }
};

struct Pin {
  const char* name;
  std::uint32_t mask;  // 0 marks a reset-like bit
  int hold = 1;        // cycles each value is kept
};

// Drives the hierarchical and the flattened build of a design with the same
// random inputs and compares every output after every clock level.
void compare_with_flat(const std::string& name, std::size_t instances,
                       const std::vector<Pin>& inputs, const std::vector<const char*>& outputs) {
  Loaded hier(name), flat(name + "_flat");
  REQUIRE(hier.sim.instance_count() == instances);
  REQUIRE(flat.sim.instance_count() == 1);
  std::mt19937 rng(7);
  std::size_t changes = 0;
  std::vector<std::uint64_t> last(outputs.size(), 0);
  std::vector<std::uint32_t> values(inputs.size(), 0);
  for (int cycle = 0; cycle < 3000; ++cycle) {
    for (std::size_t i = 0; i < inputs.size(); ++i) {
      if (cycle % inputs[i].hold) continue;
      // Reset-like bits are mostly low, so that state can build up.
      const std::uint32_t r = rng();
      values[i] = inputs[i].mask == 0 ? (r % 17 == 0) : (r & inputs[i].mask);
    }
    for (std::uint64_t clk : {0u, 1u}) {
      for (Loaded* d : {&hier, &flat}) {
        // Data changes with the falling edge only.
        if (clk == 0)
          for (std::size_t i = 0; i < inputs.size(); ++i) d->set(inputs[i].name, values[i]);
        if (d->sim.find_port(d->sim.instance_path(d->root) + ".clk")) d->set("clk", clk);
        d->sim.settle();
      }
      for (std::size_t i = 0; i < outputs.size(); ++i) {
        INFO(name << " cycle " << cycle << " clk " << clk << " output " << outputs[i]);
        const std::uint64_t value = flat.get(outputs[i]);
        REQUIRE(hier.get(outputs[i]) == value);
        changes += value != last[i];
        last[i] = value;
      }
    }
  }
  CHECK(changes > 100);  // the stimulus exercises the design
}

}  // namespace

TEST_CASE("two counters of different width", "[designs]") {
  compare_with_flat("hier", 3, {{"rst", 0}}, {"q_a", "q_b"});
}

TEST_CASE("combinational paths through two children", "[designs]") {
  compare_with_flat("comb", 3, {{"a", 0xff}, {"b", 0xff}}, {"out", "out_q"});
}

TEST_CASE("a clock routed through a child", "[designs]") {
  compare_with_flat("race", 2, {{"d", 0xff}}, {"q_a", "q_b"});
}

TEST_CASE("a pipeline of eight instances", "[designs]") {
  compare_with_flat("pipe", 9, {{"d", 0xffffffff}}, {"q"});
}

TEST_CASE("three levels of hierarchy sharing libraries", "[designs]") {
  compare_with_flat("deep", 5, {{"rst", 0}, {"in", 0xf}}, {"mix_x", "mix_y", "total"});
}

TEST_CASE("a VHDL entity under SystemVerilog", "[designs]") {
  compare_with_flat("mixed", 2, {{"button", 1, 6}}, {"clean"});
}

TEST_CASE("internal signals are found by hierarchical path", "[designs]") {
  Loaded d("deep");
  d.set("rst", 0);
  for (int i = 0; i < 5; ++i) d.tick();
  const std::vector<Signal> signals = d.sim.signals();
  auto find = [&](const std::string& path) -> const Signal& {
    for (const Signal& s : signals)
      if (s.path == path) return s;
    FAIL("no signal " << path);
    return signals.front();
  };
  std::size_t seen = 0;
  for (const Signal& s : signals) seen += s.path == "deep_top.u_x.u_c.q";
  CHECK(seen == 1);  // a connection is not listed again under its parent

  const Signal& previous = find("deep_top.u_x.previous");
  CHECK(previous.width == 4);
  d.sim.refresh(previous.instance);
  CHECK(d.sim.read(previous).to_uint64() == 4);
  CHECK(d.sim.read(find("deep_top.u_x.u_c.q")).to_uint64() == 5);
}

TEST_CASE("memories are listed and can be read and written", "[designs]") {
  Loaded d("ram");
  const auto memories = d.sim.memories();
  REQUIRE(memories.size() == 1);
  const MemoryInfo& mem = memories[0];
  CHECK(mem.path == "ram.mem");
  CHECK(mem.width == 8);
  CHECK(mem.depth == 256);
  CHECK(mem.data[3] == 252);
  mem.data[3] = 17;
  d.set("addr", 3);
  d.tick();
  CHECK(d.get("rdata") == 17);
}

TEST_CASE("a combinational loop through a module boundary is reported", "[designs]") {
  Loaded d("loop");
  d.sim.settle();
  d.set("en", 1);
  CHECK_THROWS_MATCHES(d.sim.settle(), Error,
                       Catch::Matchers::MessageMatches(
                           Catch::Matchers::ContainsSubstring("loop_top.u_inv.y")));
}

// Known limitation, see section 4.2 of PLAN.md: instances are evaluated one at a
// time while signals settle, so reconverging clock paths through different
// modules can create a pulse that the flattened design does not have. If this
// test starts failing, the limitation is gone: update the plan.
TEST_CASE("known limitation: a gated clock through a module can glitch", "[designs]") {
  Loaded hier("glitch"), flat("glitch_flat");
  for (int i = 0; i < 10; ++i) {
    hier.tick();
    flat.tick();
  }
  CHECK(flat.get("pulses") == 0);
  CHECK(hier.get("pulses") != 0);
}
