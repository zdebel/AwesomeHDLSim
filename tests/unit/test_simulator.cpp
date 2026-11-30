#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <string>
#include <vector>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/simulator.h"
#include "awesomehdlsim/sources.h"
#include "fake_modules.h"

using namespace ahs;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

template <class Logic>
InstanceId add(Simulator& sim, const std::string& path) {
  static const auto library = ModuleLibrary::adopt(fake::Module<Logic>::vtable());
  return sim.add_instance(library, path);
}

PortRef port(const Simulator& sim, const std::string& path) {
  const auto found = sim.find_port(path);
  REQUIRE(found);
  return *found;
}

void connect(Simulator& sim, const std::string& from, const std::string& to) {
  sim.connect(port(sim, from), port(sim, to));
}

}  // namespace

TEST_CASE("a value travels through a chain of instances") {
  // Longer than the fixed loop limit, and built backwards so that every hop needs
  // its own round.
  constexpr int kLength = 2500;
  Simulator sim;
  for (int i = kLength - 1; i >= 0; --i) add<fake::Buffer>(sim, "b" + std::to_string(i));
  for (int i = 1; i < kLength; ++i)
    connect(sim, "b" + std::to_string(i - 1) + ".y", "b" + std::to_string(i) + ".a");
  sim.poke(port(sim, "b0.a"), Value(1, 1));
  sim.settle();
  CHECK(sim.read(port(sim, "b2499.y")) == Value(1, 1));
}

TEST_CASE("connections are validated") {
  Simulator sim;
  add<fake::Buffer>(sim, "a");
  add<fake::Buffer>(sim, "b");
  add<fake::Register>(sim, "r");
  connect(sim, "a.y", "b.a");
  CHECK_THROWS_MATCHES(connect(sim, "r.q", "b.a"), Error,
                       MessageMatches(ContainsSubstring("width mismatch")));
  CHECK_THROWS_MATCHES(connect(sim, "b.y", "b.a"), Error,
                       MessageMatches(ContainsSubstring("more than one driver")));
  CHECK_THROWS_MATCHES(connect(sim, "a.a", "r.en"), Error,
                       MessageMatches(ContainsSubstring("not an output")));
  CHECK_THROWS_MATCHES(connect(sim, "a.y", "b.y"), Error,
                       MessageMatches(ContainsSubstring("not an input")));
  CHECK_THROWS_AS(sim.poke(port(sim, "b.a"), Value(1, 1)), Error);
  CHECK_THROWS_AS(add<fake::Buffer>(sim, "a"), Error);
  // The rejected attempts must not have left anything behind.
  connect(sim, "b.y", "r.en");
  sim.poke(port(sim, "a.a"), Value(1, 1));
  sim.settle();
  CHECK(sim.read(port(sim, "r.en")) == Value(1, 1));
}

TEST_CASE("a clock routed through an instance does not race with data") {
  Simulator sim;
  add<fake::Register>(sim, "first");
  add<fake::Register>(sim, "second");
  add<fake::Buffer>(sim, "buffer");
  const SourceId clk = sim.add_source("clk", 1);
  sim.connect_source(clk, port(sim, "first.clk"));
  sim.connect_source(clk, port(sim, "buffer.a"));
  connect(sim, "buffer.y", "second.clk");
  connect(sim, "first.q", "second.d");
  sim.poke(port(sim, "first.en"), Value(1, 1));
  sim.poke(port(sim, "second.en"), Value(1, 1));
  for (unsigned n = 1; n <= 20; ++n) {
    sim.poke(port(sim, "first.d"), Value(8, n));
    sim.drive(clk, Value(1, 0));
    sim.settle();
    sim.drive(clk, Value(1, 1));
    sim.settle();
    CHECK(sim.read(port(sim, "first.q")) == Value(8, n));
    CHECK(sim.read(port(sim, "second.q")) == Value(8, n - 1));
  }
}

TEST_CASE("data events settle before clock events of the same instant") {
  Simulator sim;
  add<fake::Register>(sim, "r");
  add<fake::Buffer>(sim, "enable");
  const SourceId clk = sim.add_source("clk", 1);
  const SourceId en = sim.add_source("en", 1);
  sim.connect_source(clk, port(sim, "r.clk"));
  sim.connect_source(en, port(sim, "enable.a"));
  connect(sim, "enable.y", "r.en");
  sim.drive(en, Value(1, 1));
  sim.poke(port(sim, "r.d"), Value(8, 7));
  // Scheduled clock first: the order of the events must not matter. The enable
  // drops on the very instant of the edge, so nothing may be captured.
  sim.schedule(10, EventKind::Clock, [&] { sim.drive(clk, Value(1, 1)); });
  sim.schedule(10, EventKind::Data, [&] { sim.drive(en, Value(1, 0)); });
  sim.run_until(20);
  CHECK(sim.read(port(sim, "r.q")) == Value(8, 0));
}

TEST_CASE("a combinational loop is reported with its nets") {
  Simulator sim;
  add<fake::Inverter>(sim, "top.inv");
  add<fake::Buffer>(sim, "top.buf");
  connect(sim, "top.inv.y", "top.buf.a");
  connect(sim, "top.buf.y", "top.inv.a");
  sim.settle();  // disabled: stable
  const SourceId en = sim.add_source("en", 1);
  sim.connect_source(en, port(sim, "top.inv.en"));
  sim.schedule(5 * kNanosecond, EventKind::Data, [&] { sim.drive(en, Value(1, 1)); });
  CHECK_THROWS_MATCHES(
      sim.run_until(kMicrosecond), Error,
      MessageMatches(ContainsSubstring("combinational loop") && ContainsSubstring("at 5 ns") &&
                     ContainsSubstring("top.inv.y  (top.inv -> top.buf)") &&
                     ContainsSubstring("top.buf.y  (top.buf -> top.inv)")));
}

TEST_CASE("an instance that never settles is reported") {
  Simulator sim;
  add<fake::Oscillator>(sim, "top.osc");
  CHECK_THROWS_MATCHES(sim.settle(), Error, MessageMatches(ContainsSubstring("top.osc")));
}

TEST_CASE("events run in time order and cannot be scheduled in the past") {
  Simulator sim;
  std::vector<int> order;
  std::vector<Time> steps;
  sim.on_step([&](Time t) { steps.push_back(t); });
  sim.schedule(20, EventKind::Data, [&] { order.push_back(3); });
  sim.schedule(10, EventKind::Data, [&] {
    order.push_back(1);
    sim.schedule(10, EventKind::Data, [&] { order.push_back(2); });
  });
  sim.schedule(30, EventKind::Data, [&] { order.push_back(4); });
  sim.run_until(25);
  CHECK(order == std::vector<int>{1, 2, 3});
  CHECK(steps == std::vector<Time>{0, 10, 20});
  CHECK(sim.now() == 25);
  CHECK_THROWS_AS(sim.schedule(24, EventKind::Data, [] {}), Error);
  CHECK_THROWS_AS(sim.run_until(24), Error);
  sim.run_until(30);
  CHECK(order.back() == 4);
}

TEST_CASE("clock edges follow frequency, duty cycle and phase without drift") {
  Simulator sim;
  const SourceId clk = sim.add_source("clk", 1);
  std::vector<std::pair<Time, int>> edges;
  int level = 0;
  const auto signals = sim.signals();
  REQUIRE(signals.size() == 1);
  sim.on_step([&](Time t) {
    const int now = static_cast<int>(sim.read(signals[0]).to_uint64());
    if (now != level) edges.push_back({t, level = now});
  });

  SECTION("50 MHz, 25 % duty, 3 ns phase") {
    start_clock(sim, clk, {50e6, 0.25, 3 * kNanosecond});
    sim.run_until(45 * kNanosecond);
    CHECK(edges == std::vector<std::pair<Time, int>>{{18 * kNanosecond, 1},
                                                     {23 * kNanosecond, 0},
                                                     {38 * kNanosecond, 1},
                                                     {43 * kNanosecond, 0}});
  }
  SECTION("a period that is not a whole number of femtoseconds") {
    start_clock(sim, clk, {3e6, 0.5, 0});
    sim.run_until(kMillisecond);
    REQUIRE(edges.size() == 6000);
    CHECK(edges.back() == std::pair<Time, int>{kMillisecond, 0});
  }
  SECTION("impossible parameters") {
    CHECK_THROWS_AS(start_clock(sim, clk, {0, 0.5, 0}), Error);
    CHECK_THROWS_AS(start_clock(sim, clk, {1e6, 0, 0}), Error);
    CHECK_THROWS_AS(start_clock(sim, clk, {1e6, 1, 0}), Error);
    CHECK_THROWS_AS(start_clock(sim, clk, {1e16, 0.5, 0}), Error);
    CHECK_THROWS_AS(start_clock(sim, clk, {1e6, 0.5, -1}), Error);
  }
}

TEST_CASE("reset is active from time 0 and released after its duration") {
  Simulator sim;
  add<fake::Buffer>(sim, "high");
  add<fake::Buffer>(sim, "low");
  const SourceId high = sim.add_source("high_reset", 1), low = sim.add_source("low_reset", 1);
  sim.connect_source(high, port(sim, "high.a"));
  sim.connect_source(low, port(sim, "low.a"));
  start_reset(sim, high, {100, false});
  start_reset(sim, low, {200, true});
  sim.run_until(50);
  CHECK(sim.read(port(sim, "high.y")) == Value(1, 1));
  CHECK(sim.read(port(sim, "low.y")) == Value(1, 0));
  sim.run_until(100);
  CHECK(sim.read(port(sim, "high.y")) == Value(1, 0));
  CHECK(sim.read(port(sim, "low.y")) == Value(1, 0));
  sim.run_until(200);
  CHECK(sim.read(port(sim, "low.y")) == Value(1, 1));
}
