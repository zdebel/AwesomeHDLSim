// The board and the built-in components, around hand-written modules.
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "awesomehdlsim/board.h"
#include "awesomehdlsim/error.h"
#include "awesomehdlsim/runner.h"
#include "fake_modules.h"

using namespace ahs;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

std::shared_ptr<const ComponentRegistry> registry() {
  static const auto loaded = ComponentRegistry::load_default();
  return loaded;
}

// A top module "top" with an 8-bit input "a" copied to the output "y".
struct Bench {
  Simulator sim;
  InstanceId root;
  std::unique_ptr<Board> board;

  Bench() {
    static const auto library = ModuleLibrary::adopt(fake::Module<fake::Wide>::vtable());
    root = sim.add_instance(library, "top");
  }
  Board& build(const Project& project) {
    board = std::make_unique<Board>(sim, project, root, registry());
    sim.run_until(0);
    return *board;
  }
  std::uint64_t get(const std::string& path) {
    for (const Signal& s : sim.signals())
      if (s.path == path) return sim.read(s).to_uint64();
    FAIL("no signal " << path);
    return 0;
  }
  ComponentState state(const std::string& id) {
    std::vector<ComponentState> states;
    board->snapshot(states);
    for (std::size_t i = 0; i < states.size(); ++i)
      if (board->components()[i].id == id) return states[i];
    FAIL("no component " << id);
    return {};
  }
  void press(const std::string& id, bool down) { board->command(id, {"press", down ? 1.0 : 0}); }
  void set(const std::string& id, bool on) { board->command(id, {"set", on ? 1.0 : 0}); }
};

BoardComponent part(const std::string& id, const std::string& type, ParamTexts params = {}) {
  return {id, type, std::move(params)};
}

}  // namespace

TEST_CASE("the built-in components are plugins") {
  std::vector<std::string> names;
  for (const ComponentType* t : registry()->types()) names.push_back(t->type);
  CHECK(names == std::vector<std::string>{"button", "clock", "dip", "led_bar", "led_matrix",
                                          "reset", "rom", "seven_segment", "slider", "switch",
                                          "uart", "vga"});
  ComponentRegistry other;
  CHECK_THROWS_AS(other.load_directory("/nonexistent"), Error);
}

TEST_CASE("parameters are checked against their description") {
  const ComponentType& leds = *registry()->find("led_bar");
  const ParamValues defaults = ComponentRegistry::parse(leds, {});
  CHECK(defaults.integer("count") == 1);
  CHECK(defaults.text("color") == "red");
  CHECK_FALSE(defaults.boolean("active_low"));
  CHECK(ComponentRegistry::parse(leds, {{"count", "8"}, {"active_low", "true"}})
            .integer("count") == 8);
  auto rejects = [&](const ParamTexts& texts, const char* why) {
    CHECK_THROWS_MATCHES(ComponentRegistry::parse(leds, texts), Error,
                         MessageMatches(ContainsSubstring(why)));
  };
  rejects({{"colour", "red"}}, "unknown parameter 'colour'");
  rejects({{"count", "0"}}, "between");
  rejects({{"count", "65"}}, "between");
  rejects({{"count", "2.5"}}, "whole number");
  rejects({{"color", "pink"}}, "one of");
  rejects({{"active_low", "yes"}}, "true or false");
  const ComponentType& clock = *registry()->find("clock");
  CHECK_THROWS_MATCHES(ComponentRegistry::parse(clock, {}), Error,
                       MessageMatches(ContainsSubstring("missing parameter 'freq_hz'")));
  CHECK_THROWS_AS(ComponentRegistry::parse(clock, {{"freq_hz", "fast"}}), Error);
  CHECK(ComponentRegistry::parse(clock, {{"freq_hz", "5e6"}, {"phase", "3ns"}}).time("phase") ==
        3 * kNanosecond);
}

TEST_CASE("wire ends name ports and bit ranges") {
  const Endpoint plain = parse_endpoint("top.g[0].u.clk");
  CHECK(plain.name == "top");
  CHECK(plain.port == "g[0].u.clk");
  CHECK_FALSE(plain.bits);
  CHECK(parse_endpoint("sw0.out[3]").bits == std::pair<std::uint32_t, std::uint32_t>{3, 3});
  CHECK(parse_endpoint("top.y[7:4]").bits == std::pair<std::uint32_t, std::uint32_t>{7, 4});
  for (const char* bad : {"", "top", ".a", "top.", "top.y[", "top.y[]", "top.y[a]",
                          "top.y[1:2]", "top.y[1-2]", "y[3]"})
    CHECK_THROWS_AS(parse_endpoint(bad), Error);
}

TEST_CASE("wires join bits of components and the top module") {
  Bench b;
  Project p;
  p.components = {part("sw0", "switch"), part("sw1", "switch", {{"on", "true"}}),
                  part("sw2", "switch", {{"active_low", "true"}}),
                  part("high", "led_bar", {{"count", "2"}}), part("one", "led_bar"),
                  part("button0", "button"), part("direct", "led_bar")};
  p.wires = {{"sw0.out", "top.a[0]"},  {"sw1.out", "top.a[1]"},
             {"sw2.out", "top.a[7]"},  {"top.y[1:0]", "high.in"},
             {"top.y[7]", "one.in"},   {"button0.out", "direct.in"}};
  Board& board = b.build(p);
  CHECK(board.unconnected() == std::vector<std::string>{"top.a"});  // bits 2 to 6
  REQUIRE(board.components().size() == 7);
  CHECK(board.components()[3].ports[0].width == 2);
  CHECK(b.get("top.a") == 0x82);
  CHECK(b.state("high") == ComponentState{0, 1});
  CHECK(b.state("one") == ComponentState{1});
  CHECK(b.get("high.in") == 2);

  b.set("sw0", true);
  b.board->command("sw1", {"toggle", 0});
  b.set("sw2", true);
  CHECK(b.get("top.a") == 0x01);
  CHECK(b.state("high") == ComponentState{1, 0});
  CHECK(b.state("one") == ComponentState{0});
  CHECK(b.state("sw2") == ComponentState{1});  // closed, although the output is low

  b.press("button0", true);
  CHECK(b.state("direct") == ComponentState{1});
  b.press("button0", false);
  CHECK(b.state("direct") == ComponentState{0});
  b.board->command("nobody", {"press", 1});  // ignored
  for (const Signal& s : b.sim.signals()) CHECK_FALSE(s.path.starts_with("board:"));
}

TEST_CASE("one output may feed a whole input and several readers") {
  Bench b;
  Project p;
  p.components = {part("leds", "led_bar", {{"count", "8"}}),
                  part("again", "led_bar", {{"count", "4"}})};
  p.wires = {{"top.y", "leds.in"}, {"top.y[7:4]", "again.in"}};
  b.build(p);
  b.sim.poke(*b.sim.find_port("top.a"), Value(8, 0xa5));
  b.sim.schedule(kNanosecond, EventKind::Data, [] {});
  b.sim.run_until(kNanosecond);
  CHECK(b.state("leds") == ComponentState{1, 0, 1, 0, 0, 1, 0, 1});
  CHECK(b.state("again") == ComponentState{0, 1, 0, 1});
}

TEST_CASE("board mistakes are reported") {
  auto error = [](std::vector<BoardComponent> components, std::vector<BoardWire> wires,
                  const char* expected) {
    Bench b;
    Project p;
    p.components = std::move(components);
    p.wires = std::move(wires);
    CHECK_THROWS_MATCHES(b.build(p), Error, MessageMatches(ContainsSubstring(expected)));
  };
  const BoardComponent sw = part("s", "switch"), led = part("l", "led_bar", {{"count", "2"}});
  error({part("x", "toaster")}, {}, "unknown component type 'toaster'");
  error({sw, sw}, {}, "duplicate component id");
  error({part("top", "switch")}, {}, "collides");
  error({part("a.b", "switch")}, {}, "bad component id");
  error({part("c", "clock", {{"freq_hz", "0"}})}, {}, "component c");
  error({sw}, {{"x.out", "top.a[0]"}}, "no such component output");
  error({sw}, {{"s.out", "top.nope"}}, "not an input of the top module");
  error({sw}, {{"top.a", "s.out"}}, "not an output of the top module");
  error({sw, led}, {{"s.out", "l.out"}}, "not an input");
  error({sw}, {{"s.out", "top.a"}}, "width mismatch");
  error({sw}, {{"s.out", "top.a[8]"}}, "only 8 bit");
  error({sw, part("t", "switch")}, {{"s.out", "top.a[1]"}, {"t.out", "top.a[1]"}},
        "more than one driver");
  error({}, {{"top.y", "top.a"}}, "to itself");
}

TEST_CASE("clock and reset components drive a design") {
  Simulator sim;
  static const auto library = ModuleLibrary::adopt(fake::Module<fake::Register>::vtable());
  const InstanceId root = sim.add_instance(library, "top");
  Project p;
  p.components = {part("clk0", "clock", {{"freq_hz", "100e6"}}),
                  part("rst0", "reset", {{"duration", "20ns"}, {"active_low", "true"}})};
  p.wires = {{"clk0.out", "top.clk"}, {"rst0.out", "top.en"}};
  Board board(sim, p, root, registry());
  REQUIRE(board.reference_clock());
  CHECK(board.reference_clock()->freq_hz == 100e6);
  CHECK(board.unconnected() == std::vector<std::string>{"top.d"});
  sim.poke(*sim.find_port("top.d"), Value(8, 9));
  sim.run_until(15 * kNanosecond);  // the first rising edge, still in reset
  CHECK(sim.read(*sim.find_port("top.q")) == Value(8, 0));
  sim.run_until(25 * kNanosecond);
  CHECK(sim.read(*sim.find_port("top.q")) == Value(8, 9));
}

TEST_CASE("a button bounces and settles at its new level") {
  Bench b;
  Project p;
  p.components = {part("k", "button", {{"bounce", "1us"}})};
  p.wires = {{"k.out", "top.a[0]"}};
  b.build(p);
  std::vector<std::pair<Time, int>> changes;
  int level = 0;
  b.sim.on_step([&](Time t) {
    const int now = static_cast<int>(b.get("k.out"));
    if (now != level) changes.push_back({t, level = now});
  });
  b.sim.run_until(10 * kNanosecond);
  b.press("k", true);
  CHECK(b.get("top.a") == 1);  // the first contact is immediate
  b.sim.run_until(5 * kMicrosecond);
  CHECK(b.get("k.out") == 1);
  CHECK(changes.size() >= 5);
  CHECK(changes.size() % 2 == 1);
  for (const auto& [time, value] : changes) CHECK(time <= 10 * kNanosecond + kMicrosecond);
  // Releasing while still bouncing cancels the rest.
  changes.clear();
  b.press("k", false);
  b.press("k", true);
  b.press("k", false);
  b.sim.run_until(10 * kMicrosecond);
  CHECK(b.get("k.out") == 0);
}

TEST_CASE("LEDs blend fast signals as an eye would") {
  Bench b;
  Project p;
  p.components = {part("pwm", "clock", {{"freq_hz", "1e6"}, {"duty", "0.25"}}),
                  part("l", "led_bar", {{"active_low", "false"}}),
                  part("inverted", "led_bar", {{"active_low", "true"}})};
  p.wires = {{"pwm.out", "l.in"}, {"pwm.out", "inverted.in"}};
  Board& board = b.build(p);
  board.set_visual_window(100 * kMicrosecond);
  b.sim.run_until(2 * kMillisecond + 100 * kNanosecond);
  CHECK(b.state("l")[0] == Approx(0.25).margin(0.02));
  CHECK(b.state("inverted")[0] == Approx(0.75).margin(0.02));
  // Standing still: the present level. The output is high in the last quarter.
  board.set_visual_window(0);
  CHECK(b.state("l")[0] == 0);
  b.sim.run_until(2 * kMillisecond + 900 * kNanosecond);
  CHECK(b.state("l")[0] == 1);
}

TEST_CASE("a multiplexed 7-segment display keeps its digits visible") {
  Bench b;
  Project p;
  p.components = {part("d", "seven_segment", {{"digits", "2"}, {"persistence", "1us"}}),
                  part("a", "switch"), part("s0", "switch"), part("s1", "switch")};
  p.wires = {{"a.out", "d.seg[0]"}, {"s0.out", "d.sel[0]"}, {"s1.out", "d.sel[1]"}};
  b.build(p);
  CHECK(b.state("d") == ComponentState(16, 0));
  auto segment_a = [&](int digit) { return b.state("d")[static_cast<std::size_t>(digit) * 8]; };
  b.set("a", true);
  b.set("s1", true);  // bit 1 of "sel" is the left digit
  CHECK(segment_a(0) == 1);
  CHECK(segment_a(1) == 0);
  b.sim.run_until(100 * kNanosecond);
  b.set("s1", false);
  b.set("s0", true);
  CHECK(segment_a(0) == 1);  // still glowing
  CHECK(segment_a(1) == 1);
  b.sim.run_until(1500 * kNanosecond);
  CHECK(segment_a(0) < 0.5);
  CHECK(segment_a(0) > 0);
  CHECK(segment_a(1) == 1);
  b.sim.run_until(20 * kMicrosecond);
  CHECK(segment_a(0) == 0);
}

TEST_CASE("a 7-segment display can decode binary values") {
  Bench b;
  Project p;
  p.components = {part("d", "seven_segment", {{"digits", "2"}, {"mode", "hex"}})};
  p.wires = {{"top.y", "d.value"}};
  b.build(p);
  b.sim.poke(*b.sim.find_port("top.a"), Value(8, 0x18));
  b.sim.run_until(kNanosecond);
  b.sim.schedule(2 * kNanosecond, EventKind::Data, [] {});
  b.sim.run_until(kSecond);
  auto segments = [&](std::size_t digit) {
    const ComponentState s = b.state("d");
    unsigned bits = 0;
    for (unsigned i = 0; i < 8; ++i) bits |= static_cast<unsigned>(s[digit * 8 + i] == 1) << i;
    return bits;
  };
  CHECK(segments(0) == 0x06);  // "1" on the left
  CHECK(segments(1) == 0x7f);  // "8" on the right
}

TEST_CASE("a runner passes commands to components and reports their states") {
  SimulationRunner runner([](Simulator& sim) {
    static const auto library = ModuleLibrary::adopt(fake::Module<fake::Wide>::vtable());
    const InstanceId root = sim.add_instance(library, "top");
    Project p;
    p.components = {part("k", "button"), part("l", "led_bar")};
    p.wires = {{"k.out", "top.a[3]"}, {"top.y[3]", "l.in"}};
    SessionInfo info;
    info.board = std::make_shared<Board>(sim, p, root, registry());
    info.watch = {"top.y"};
    return info;
  });
  REQUIRE(runner.components().size() == 2);
  CHECK(runner.components()[0].id == "k");
  auto settled = [&] {
    for (int i = 0; i < 5000; ++i) {
      const Snapshot& s = runner.snapshot();
      if (s.commands == runner.commands_sent()) return s;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    FAIL("no snapshot");
    return Snapshot();
  };
  REQUIRE(runner.command_component("k", {"press", 1}));
  Snapshot s = settled();
  REQUIRE(s.components.size() == 2);
  CHECK(s.components[1] == ComponentState{1});
  CHECK(s.values[0] == Value(8, 8));
  runner.reset();
  s = settled();
  CHECK(s.components[1] == ComponentState{0});
}

TEST_CASE("switch banks and sliders drive buses") {
  Bench b;
  Project p;
  p.components = {part("dip0", "dip", {{"count", "4"}, {"value", "5"}}),
                  part("knob", "slider", {{"width", "4"}, {"value", "99"}}),
                  part("low", "dip", {{"count", "2"}, {"active_low", "true"}})};
  p.wires = {{"dip0.out", "top.a[3:0]"}, {"knob.out", "top.a[7:4]"}};
  b.build(p);
  CHECK(b.get("top.a") == 0xf5);  // a value too large is cut to the largest
  CHECK(b.get("low.out") == 3);
  b.board->command("dip0", {"toggle", 1});
  b.board->command("dip0", {"toggle", 7});  // there is no such switch
  b.board->command("knob", {"set", 0.4});
  b.board->command("low", {"set", 1});
  CHECK(b.get("top.a") == 0x67);
  CHECK(b.get("low.out") == 2);
  CHECK(b.state("dip0") == ComponentState{1, 1, 1, 0});
  CHECK(b.state("knob") == ComponentState{6, 0.4});
  b.board->command("knob", {"set", 7});
  CHECK(b.get("knob.out") == 15);
}

TEST_CASE("an LED matrix keeps what was scanned") {
  Bench b;
  Project p;
  p.components = {part("row", "dip", {{"count", "2"}}), part("col", "dip", {{"count", "2"}}),
                  part("m", "led_matrix",
                       {{"rows", "2"}, {"cols", "2"}, {"persistence", "10us"}})};
  p.wires = {{"row.out", "m.row"}, {"col.out", "m.col"}};
  b.build(p);
  CHECK(b.state("m") == ComponentState{0, 0, 0, 0});
  b.board->command("row", {"set", 1});
  b.board->command("col", {"set", 2});
  CHECK(b.state("m") == ComponentState{0, 1, 0, 0});
  // The next row: the first one fades.
  b.board->command("col", {"set", 0});
  b.board->command("row", {"set", 2});
  b.board->command("col", {"set", 1});
  b.sim.run_until(b.sim.now() + 10 * kMicrosecond);
  const ComponentState later = b.state("m");
  CHECK(later[1] == Approx(0.368).margin(0.01));
  CHECK(later[2] == 1);
  CHECK(later[0] == 0);
}

TEST_CASE("an unlimited run of a slow clock does not race to the end of time") {
  auto library = std::make_shared<std::shared_ptr<ModuleLibrary>>(
      ModuleLibrary::adopt(fake::Module<fake::Wide>::vtable()));
  SimulationRunner runner([library](Simulator& sim) {
    const InstanceId root = sim.add_instance(*library, "top");
    Project p;
    p.components = {{"clk0", "clock", {{"freq_hz", "10"}}}};
    p.wires = {{"clk0.out", "top.a[0]"}};
    SessionInfo info;
    info.board = std::make_shared<Board>(sim, p, root, registry());
    info.clock = info.board->reference_clock();
    return info;
  });
  CHECK(runner.clock_hz() == 10);
  runner.run();
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  const Snapshot& s = runner.snapshot();
  CHECK(s.state == RunState::Running);
  // At most 100 times real time, with room for a loaded machine.
  CHECK(s.time > kSecond);
  CHECK(s.time < 60 * kSecond);
}

