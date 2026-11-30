#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <ctime>
#include <string>
#include <thread>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/runner.h"
#include "fake_modules.h"

using namespace ahs;
using namespace std::chrono_literals;

namespace {

template <class Logic>
InstanceId add(Simulator& sim, const std::string& path) {
  static const auto library = ModuleLibrary::adopt(fake::Module<Logic>::vtable());
  return sim.add_instance(library, path);
}

// A register with a clock of 100 MHz that captures the constant 5.
SessionInfo clocked_design(Simulator& sim) {
  add<fake::Register>(sim, "top");
  const SourceId clk = sim.add_source("clk0.out", 1);
  sim.connect_source(clk, *sim.find_port("top.clk"));
  sim.poke(*sim.find_port("top.en"), Value(1, 1));
  sim.poke(*sim.find_port("top.d"), Value(8, 5));
  const ClockParams clock{100e6, 0.5, 0};
  start_clock(sim, clk, clock);
  return {clock, {"clk0.out", "top.q"}};
}

// Waits until the runner has processed every command and `done` holds.
template <class Predicate>
Snapshot wait_for(SimulationRunner& runner, Predicate done) {
  const auto deadline = std::chrono::steady_clock::now() + 20s;
  while (std::chrono::steady_clock::now() < deadline) {
    const Snapshot& s = runner.snapshot();
    if (s.commands == runner.commands_sent() && done(s)) return s;
    std::this_thread::sleep_for(1ms);
  }
  FAIL("the runner did not reach the expected state");
  return {};
}

Snapshot paused(SimulationRunner& runner) {
  return wait_for(runner, [](const Snapshot& s) { return s.state != RunState::Running; });
}

}  // namespace

TEST_CASE("the queue is first in, first out and bounded") {
  SpscQueue<int, 3> queue;
  int item = -1;
  CHECK_FALSE(queue.pop(item));
  CHECK(item == -1);
  for (int i = 0; i < 3; ++i) CHECK(queue.push(int(i)));
  CHECK_FALSE(queue.push(9));
  CHECK((queue.pop(item) && item == 0));
  CHECK(queue.push(3));
  for (int i = 1; i < 4; ++i) CHECK((queue.pop(item) && item == i));
  CHECK_FALSE(queue.pop(item));
}

TEST_CASE("queue and triple buffer work across threads") {
  constexpr int kCount = 200000;
  SpscQueue<int, 16> queue;
  struct Pair {
    int a = 0, b = 0;
  };
  TripleBuffer<Pair> buffer;
  std::jthread producer([&] {
    for (int i = 1; i <= kCount; ++i) {
      buffer.back() = {i, -i};
      buffer.publish();
      while (!queue.push(int(i))) std::this_thread::yield();
    }
  });
  int expected = 1, newest = 0;
  bool consistent = true;
  while (expected <= kCount) {
    const Pair& p = buffer.front();
    consistent &= p.a == -p.b && p.a >= newest;
    newest = p.a;
    if (int item = 0; queue.pop(item)) {
      consistent &= item == expected;
      ++expected;
    }
  }
  CHECK(consistent);
  CHECK(buffer.front().a == kCount);
}

TEST_CASE("clock edge counts agree with edge times") {
  for (const ClockParams p : {ClockParams{3e6, 0.5, 0}, ClockParams{50e6, 0.25, 3 * kNanosecond}}) {
    CHECK(clock_edges(p, 0) == 0);
    for (std::uint64_t k : {0ull, 1ull, 2ull, 3ull, 999ull, 1000ull, 123456789ull}) {
      const Time edge = clock_edge_time(p, k);
      CHECK(clock_edges(p, edge - 1) == k);
      CHECK(clock_edges(p, edge) == k + 1);
    }
  }
}

TEST_CASE("a runner starts paused at time 0 and steps exactly") {
  SimulationRunner runner(clocked_design);
  REQUIRE(runner.signals().size() == 2);
  CHECK(runner.signals()[1].path == "top.q");
  CHECK(runner.signals()[1].width == 8);
  CHECK(runner.has_clock());
  CHECK(runner.snapshot().state == RunState::Paused);
  CHECK(runner.snapshot().time == 0);

  REQUIRE(runner.step_cycles(1));
  Snapshot s = paused(runner);
  CHECK(s.time == 5 * kNanosecond);
  CHECK(s.cycles == 1);
  CHECK(s.values[0] == Value(1, 1));
  CHECK(s.values[1] == Value(8, 5));

  runner.step_cycles(1000);
  s = paused(runner);
  CHECK(s.cycles == 1001);
  CHECK(s.time == 10005 * kNanosecond);

  runner.step_time(7 * kNanosecond);
  s = paused(runner);
  CHECK(s.time == 10012 * kNanosecond);

  runner.reset();
  s = paused(runner);
  CHECK(s.time == 0);
  CHECK(s.cycles == 0);
  CHECK(s.values[1] == Value(8, 0));
}

TEST_CASE("stepping by edges stops after rising and falling edges alike") {
  SimulationRunner runner(clocked_design);  // rises at 5, 15, ... falls at 10, 20, ...
  for (std::uint64_t edge = 1; edge <= 6; ++edge) {
    runner.step_edges(1);
    const Snapshot s = paused(runner);
    CHECK(s.time == static_cast<Time>(edge) * 5 * kNanosecond);
    CHECK(s.edges == edge);
    CHECK(s.cycles == (edge + 1) / 2);
    CHECK(s.values[0] == Value(1, edge % 2));  // the clock
  }
  // From the low phase and from the middle of a high phase.
  runner.step_edges(3);
  CHECK(paused(runner).time == 45 * kNanosecond);
  runner.step_time(2 * kNanosecond);
  paused(runner);
  runner.step_edges(1);
  CHECK(paused(runner).time == 50 * kNanosecond);
  // A step in cycles ends after a rising edge, wherever it starts.
  runner.step_cycles(1);
  Snapshot s = paused(runner);
  CHECK(s.time == 55 * kNanosecond);
  CHECK(s.values[0] == Value(1, 1));
  runner.step_cycles(2);
  CHECK(paused(runner).time == 75 * kNanosecond);
}

TEST_CASE("a running simulation reports progress and can be paused and reset") {
  SimulationRunner runner(clocked_design);
  runner.run();
  const Snapshot early =
      wait_for(runner, [](const Snapshot& s) { return s.cycles > 100; });
  CHECK(early.state == RunState::Running);
  wait_for(runner, [&](const Snapshot& s) {
    return s.cycles_per_second > 0 && s.time > early.time;
  });
  runner.pause();
  const Snapshot stopped = paused(runner);
  std::this_thread::sleep_for(50ms);
  CHECK(runner.snapshot().time == stopped.time);
  runner.reset();
  CHECK(paused(runner).time == 0);
}

TEST_CASE("pacing limits simulated time to the wall clock") {
  SimulationRunner runner(clocked_design);
  runner.set_speed(1e-3);  // one millisecond of simulation per second
  const auto start = std::chrono::steady_clock::now();
  runner.run();
  std::this_thread::sleep_for(400ms);
  runner.pause();
  const Snapshot s = paused(runner);
  const double wall =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  CHECK(static_cast<double>(s.time) <= wall * 1e-3 * kSecond);
  // Generous, because instrumented builds are several times slower: only that
  // it moved by a good part of the requested 400 us.
  CHECK(s.time >= 20 * kMicrosecond);
}

TEST_CASE("a paced simulation sleeps between events, also after commands") {
  SimulationRunner runner(clocked_design);
  runner.set_speed(1e-9);
  runner.run();
  // Commands arriving while it runs must not keep the thread awake afterwards.
  for (int i = 0; i < 5; ++i) {
    runner.set_speed(1e-9);
    std::this_thread::sleep_for(10ms);
  }
  wait_for(runner, [](const Snapshot& s) { return s.state == RunState::Running; });
  const std::clock_t before = std::clock();  // processor time of all threads
  std::this_thread::sleep_for(500ms);
  const double busy = static_cast<double>(std::clock() - before) / CLOCKS_PER_SEC;
  CHECK(busy < 0.2);
}

TEST_CASE("a step ignores pacing and a pause interrupts it") {
  SimulationRunner runner(clocked_design);
  runner.set_speed(1e-12);
  runner.step_cycles(500);
  CHECK(paused(runner).cycles == 500);
  runner.step_time(3600 * kSecond);
  wait_for(runner, [](const Snapshot& s) { return s.cycles > 1000; });
  runner.pause();
  CHECK(paused(runner).time < 3600 * kSecond);
}

TEST_CASE("a design without events pauses with an explanation") {
  SimulationRunner runner([](Simulator& sim) {
    add<fake::Buffer>(sim, "top");
    return SessionInfo{std::nullopt, {"top.y"}};
  });
  CHECK_FALSE(runner.has_clock());
  runner.run();
  Snapshot s = paused(runner);
  CHECK(s.state == RunState::Paused);
  CHECK(s.message.find("nothing is left") != std::string::npos);
  runner.step_cycles(1);
  CHECK(paused(runner).message.find("no clock") != std::string::npos);
  runner.step_time(kNanosecond);
  CHECK(paused(runner).time == kNanosecond);
}

TEST_CASE("a failing simulation reports the error until it is reset") {
  SimulationRunner runner([](Simulator& sim) {
    add<fake::Inverter>(sim, "top.inv");
    add<fake::Buffer>(sim, "top.buf");
    sim.connect(*sim.find_port("top.inv.y"), *sim.find_port("top.buf.a"));
    sim.connect(*sim.find_port("top.buf.y"), *sim.find_port("top.inv.a"));
    const SourceId en = sim.add_source("en.out", 1);
    sim.connect_source(en, *sim.find_port("top.inv.en"));
    start_reset(sim, en, {5 * kNanosecond, true});
    return SessionInfo{std::nullopt, {"top.buf.y"}};
  });
  runner.run();
  Snapshot s = paused(runner);
  CHECK(s.state == RunState::Failed);
  CHECK(s.message.find("combinational loop") != std::string::npos);
  runner.run();
  CHECK(paused(runner).state == RunState::Failed);
  runner.reset();
  s = paused(runner);
  CHECK(s.state == RunState::Paused);
  CHECK(s.message.empty());
}

TEST_CASE("probed signals are reported and survive a reset") {
  SimulationRunner runner(clocked_design);
  const std::uint64_t first = runner.probe({"top.q", "nothing", "top.d"});
  REQUIRE(first != 0);
  Snapshot s = paused(runner);
  CHECK(s.probe_set == first);
  REQUIRE(s.probes.size() == 3);
  CHECK(s.probes[0] == Value(8, 0));
  CHECK(s.probes[1].width() == 0);
  CHECK(s.probes[2] == Value(8, 5));
  runner.step_cycles(1);
  CHECK(paused(runner).probes[0] == Value(8, 5));
  runner.reset();
  s = paused(runner);
  CHECK(s.probe_set == first);
  CHECK(s.probes[0] == Value(8, 0));
  const std::uint64_t second = runner.probe({});
  CHECK(second > first);
  s = paused(runner);
  CHECK(s.probe_set == second);
  CHECK(s.probes.empty());
}

TEST_CASE("messages of the design are collected, up to a limit") {
  SimulationRunner runner([](Simulator& sim) {
    add<fake::Complainer>(sim, "top");
    const SourceId clk = sim.add_source("clk0.out", 1);
    sim.connect_source(clk, *sim.find_port("top.a"));
    const ClockParams clock{100e6, 0.5, 0};
    start_clock(sim, clk, clock);
    return SessionInfo{clock, {}};
  });
  runner.take_messages();  // the initial settle already produced some
  runner.step_cycles(1);
  paused(runner);
  auto messages = runner.take_messages();
  REQUIRE_FALSE(messages.list.empty());
  CHECK(messages.list[0].assertion);
  CHECK(messages.list[0].instance == "top");
  CHECK(messages.list[0].text == "complainer");
  CHECK(messages.dropped == 0);
  runner.step_cycles(5000);
  paused(runner);
  messages = runner.take_messages();
  CHECK(messages.list.size() == SimulationRunner::kMessageLimit);
  CHECK(messages.dropped > 0);
  CHECK(runner.take_messages().list.empty());
}

TEST_CASE("setup errors are thrown by the constructor") {
  CHECK_THROWS_AS(SimulationRunner([](Simulator&) {
                    return SessionInfo{std::nullopt, {"nothing"}};
                  }),
                  Error);
}
