// Real compiled designs on the engine.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "awesomehdlsim/board.h"
#include "awesomehdlsim/design.h"
#include "awesomehdlsim/error.h"
#include "awesomehdlsim/memory_view.h"
#include "awesomehdlsim/project.h"
#include "awesomehdlsim/runner.h"
#include "awesomehdlsim/sources.h"

using namespace ahs;

namespace {

nlohmann::json read_json(const std::string& file) {
  std::ifstream in(file);
  return nlohmann::json::parse(in, nullptr, true, true);
}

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

// Data changes while the clock is stable, then an edge arrives.
TEST_CASE("logic on both clock edges (DDR)", "[designs]") {
  for (const char* name : {"ddr", "ddr_flat"}) {
    INFO(name);
    Loaded d(name);
    const SourceId clk = d.sim.add_source("board_clk", 1);
    d.sim.connect_source(clk, d.port("clk"));
    start_clock(d.sim, clk, {100e6, 0.5, 0});  // an edge every 5 ns from 5 ns on
    std::mt19937 rng(11);
    std::uint64_t rise = 0, fall = 0, pair = 0;
    for (std::uint64_t edge = 1; edge <= 400; ++edge) {
      const std::uint64_t data = rng() & 0xff;
      d.set("d", data);
      d.sim.run_until(static_cast<Time>(edge) * 5 * kNanosecond);
      const bool rising = edge % 2 == 1;
      if (rising) {
        rise = data;
      } else {
        pair = rise << 8 | data;
        fall = data;
      }
      INFO("edge " << edge);
      REQUIRE(d.get("clk") == rising);
      REQUIRE(d.get("rise_q") == rise);
      REQUIRE(d.get("fall_q") == fall);
      REQUIRE(d.get("serial") == (rising ? rise : fall));
      REQUIRE(d.get("edges") == edge);
      REQUIRE(d.get("pair") == pair);
    }
  }
}

// Every register of dual_top against a model, over random inputs. Inputs change
// while the clock is stable; the asynchronous ones act at once.
TEST_CASE("processes on both clock edges", "[designs]") {
  for (const char* name : {"dual", "dual_flat"}) {
    INFO(name);
    Loaded d(name);
    std::mt19937 rng(23);
    std::uint8_t count = 5, acc = 0, with_rst = 0, with_set = 0, split = 0, looked_up = 0,
                 child = 1, feedback = 0, seen_rise = 0, seen_fall = 0;
    std::uint8_t ram[8] = {}, spelled_out = 0;
    std::uint8_t data = 0;
    auto compare = [&](int half, const char* when) {
      INFO("half cycle " << half << " " << when);
      REQUIRE(d.get("count") == count);
      REQUIRE(d.get("acc") == acc);
      REQUIRE(d.get("with_rst") == with_rst);
      REQUIRE(d.get("with_set") == with_set);
      REQUIRE(d.get("split") == split);
      REQUIRE(d.get("looked_up") == looked_up);
      REQUIRE(d.get("child_q") == child);
      REQUIRE(d.get("feedback") == feedback);
      REQUIRE(d.get("seen_rise") == seen_rise);
      REQUIRE(d.get("seen_fall") == seen_fall);
      REQUIRE(d.get("stored") == ram[(data >> 3) & 7]);
      REQUIRE(d.get("spelled_out") == spelled_out);
    };
    d.set("clk", 0);
    d.set("set_n", 1);
    d.sim.settle();
    compare(0, "initially");
    for (int half = 1; half <= 3000; ++half) {
      const bool rst = rng() % 11 == 0, set_n = rng() % 13 != 0;
      const bool clear = rng() % 17 == 0, en = rng() % 3 != 0;
      data = static_cast<std::uint8_t>(rng());
      d.set("rst", rst);
      d.set("set_n", set_n);
      d.set("clear", clear);
      d.set("en", en);
      d.set("d", data);
      d.sim.settle();
      if (rst) with_rst = 3;
      if (!set_n) with_set = 0xf0;
      compare(half, "before the edge");

      const bool rising = half % 2 == 1;
      d.set("clk", rising);
      d.sim.settle();
      // All right hand sides are read before any register changes.
      const std::uint8_t old_count = count, old_child = child, old_feedback = feedback,
                         old_split = split;
      count = static_cast<std::uint8_t>(old_count + 1);
      if (clear)
        acc = 0;
      else if (en)
        acc = static_cast<std::uint8_t>(acc + data);
      if (!rst) with_rst = static_cast<std::uint8_t>(with_rst + data);
      if (set_n) with_set = static_cast<std::uint8_t>(with_set ^ data);
      split = static_cast<std::uint8_t>(((old_split & 0x0f) << 4) |
                                        ((old_split + data) & 0x0f));
      looked_up = static_cast<std::uint8_t>((old_count & 15) * (old_count & 15));
      child = static_cast<std::uint8_t>(old_child + old_feedback);
      feedback = static_cast<std::uint8_t>(old_child ^ data);
      (rising ? seen_rise : seen_fall) = old_count;
      if (en) ram[data & 7] = data;
      if (clear) ram[old_count & 7] = old_count;
      spelled_out = static_cast<std::uint8_t>(spelled_out + 3);
      compare(half, "after the edge");
    }
  }
}

// A real multiplexed display driver on the board components.
TEST_CASE("a multiplexed display shows both digits of a running design", "[designs]") {
  Loaded d("scan_test");
  const Project project = load_project(std::string(PROJECT_DIR) + "/scan_test.ahs.json");
  Board board(d.sim, project, d.root, ComponentRegistry::load_default());
  CHECK(board.unconnected().empty());
  auto segments = [&](std::size_t digit) {
    std::vector<ComponentState> states;
    board.snapshot(states);
    unsigned bits = 0;
    for (unsigned i = 0; i < 8; ++i)
      bits |= static_cast<unsigned>(states.at(2).at(digit * 8 + i) == 1) << i;
    return bits;
  };
  // 1 MHz: the high digit counts every 4096 us.
  d.sim.run_until(3 * 4096 * kMicrosecond + 100 * kMicrosecond);
  CHECK(segments(0) == 0x4f);  // "3" on the left
  CHECK(segments(1) == 0x07);  // "7" on the right
  board.command("button0", {"press", 1});
  d.sim.run_until(d.sim.now() + 100 * kMicrosecond);
  // Held in reset the scan stands still on the right digit; the left one fades.
  CHECK(segments(0) == 0);
  CHECK(segments(1) == 0x07);
  board.command("button0", {"press", 0});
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

// Known limitation: instances are evaluated one at a time while signals settle,
// so reconverging clock paths through different modules can create a pulse that
// the flattened design does not have. If this test starts failing, the
// limitation is gone: update docs/project-file.md.
TEST_CASE("known limitation: a gated clock through a module can glitch", "[designs]") {
  Loaded hier("glitch"), flat("glitch_flat");
  for (int i = 0; i < 10; ++i) {
    hier.tick();
    flat.tick();
  }
  CHECK(flat.get("pulses") == 0);
  CHECK(hier.get("pulses") != 0);
}

// --- Memory and video, on the examples. --------------------------------------

namespace {

// An example as the application runs it.
struct Example {
  explicit Example(const std::string& name)
      : runner(project_session(std::string(DESIGN_DIR) + "/" + name + "/design.json",
                               std::string(EXAMPLES_DIR) + "/" + name + "/" + name +
                                   ".ahs.json")) {}
  SimulationRunner runner;
  std::string text;  // received by components

  // The state after the commands sent so far have been carried out and the
  // simulation has paused again.
  const Snapshot& settled() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (true) {
      const Snapshot& s = runner.snapshot();
      for (const Message& m : runner.take_messages().list)
        if (m.from_component) text += m.text;
      if (s.commands == runner.commands_sent() && s.state != RunState::Running) {
        INFO(s.message);
        REQUIRE(s.state == RunState::Paused);
        return s;
      }
      REQUIRE(std::chrono::steady_clock::now() < deadline);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
  std::size_t component(const std::string& id) const {
    for (std::size_t i = 0; i < runner.components().size(); ++i)
      if (runner.components()[i].id == id) return i;
    FAIL("no component " << id);
    return 0;
  }
};

}  // namespace

TEST_CASE("a design draws a picture into video memory", "[designs]") {
  Example e("framebuffer");
  const Project project = load_project(std::string(EXAMPLES_DIR) +
                                       "/framebuffer/framebuffer.ahs.json");
  const auto overview = read_json(std::string(EXAMPLES_DIR) +
                                  "/framebuffer/framebuffer.ahs.json");
  const MemoryView view = parse_memory_view(overview.at("memory_views").at(0).dump());
  e.runner.watch_memory({{view.memory, view.base, words_shown(view, 8)}});
  e.runner.step_time(4 * kMillisecond);
  const Snapshot& s = e.settled();
  REQUIRE(s.memories.size() == 1);
  REQUIRE(s.memories[0].width == 8);
  const Image image = render_image(view, s.memories[0]);
  REQUIRE(image.width == 64);
  REQUIRE(image.height == 48);
  auto expand = [](unsigned v, unsigned most) { return v * 255 / most; };
  int wrong = 0;
  for (unsigned y = 0; y < 48; ++y)
    for (unsigned x = 0; x < 64; ++x) {
      const std::uint32_t expected = 0xff000000 | expand(x >> 3, 7) << 16 |
                                     expand(y >> 3, 7) << 8 | (x == y ? 255u : 0u);
      wrong += image.pixels[y * 64 + x] != expected;
    }
  CHECK(wrong == 0);
}

TEST_CASE("a 640x480 VGA design shows a stable picture", "[designs]") {
  Example e("vga_pattern");
  const std::size_t monitor = e.component("vga0");
  // Frames of 800 x 525 pixels at 25 MHz last 16.8 ms.
  e.runner.step_time(40 * kMillisecond);
  const std::shared_ptr<const ComponentFrame> first = e.settled().frames.at(monitor);
  REQUIRE(first);
  REQUIRE(first->width == 640);
  REQUIRE(first->height == 480);
  const std::uint32_t bars[] = {0xffffffff, 0xffffff00, 0xff00ffff, 0xff00ff00,
                                0xffff00ff, 0xffff0000, 0xff0000ff, 0xff000000};
  int wrong = 0;
  for (unsigned y = 0; y < 480; ++y)
    for (unsigned x = 0; x < 640; ++x) {
      std::uint32_t expected = bars[x / 80];
      if (y >= 360) expected = 0xff000000 | (x / 40) * 17 * 0x010101;
      if (x == 0 || x == 639 || y == 0 || y == 479) expected = 0xffffffff;
      wrong += first->pixels[y * 640 + x] != expected;
    }
  CHECK(wrong == 0);
  e.runner.step_time(40 * kMillisecond);
  const Snapshot& s = e.settled();
  const std::shared_ptr<const ComponentFrame> later = s.frames.at(monitor);
  REQUIRE(later);
  CHECK(later->serial > first->serial);
  CHECK(later->pixels == first->pixels);
  CHECK(s.components.at(monitor).at(1) == Catch::Approx(25e6 / (800 * 525)));
}

TEST_CASE("a UART echoes in both directions", "[designs]") {
  Example e("uart_echo");
  e.runner.step_time(3 * kMillisecond);
  e.settled();
  CHECK(e.text == "Hello from HDL!\n");
  e.text.clear();
  const std::string sent = "The quick brown fox jumps over the lazy dog 0123456789\n";
  e.runner.command_component("uart0", {"send", 0, sent});
  e.runner.step_time(8 * kMillisecond);
  const Snapshot& s = e.settled();
  CHECK(e.text == sent);
  const ComponentState& state = s.components.at(e.component("uart0"));
  CHECK(state.at(0) == 16 + sent.size());  // received
  CHECK(state.at(1) == 0);                 // nothing left to send
  CHECK(state.at(2) == 0);                 // no errors
}

TEST_CASE("a ROM component fills a memory of the design", "[designs]") {
  Example e("rom_leds");
  std::size_t port = 0;
  for (std::size_t i = 0; i < e.runner.signals().size(); ++i)
    if (e.runner.signals()[i].path == "rom_leds.leds") port = i;
  auto shown = [&] { return e.settled().values.at(port).to_uint64(); };
  // Filled before time 0; the rising edge at time 0 falls into the reset.
  CHECK(shown() == 1);
  std::vector<std::uint64_t> seen;
  for (int cycle = 0; cycle < 5; ++cycle) {
    e.runner.step_cycles(1);
    seen.push_back(shown());
  }
  CHECK(seen == std::vector<std::uint64_t>{2, 4, 8, 16, 32});
  e.runner.reset();
  CHECK(shown() == 1);
}

TEST_CASE("unread memories stay, and addresses outside a memory do no harm", "[designs]") {
  SimulationRunner runner(
      project_session(std::string(DESIGN_DIR) + "/memory_edges/design.json",
                      std::string(PROJECT_DIR) + "/memory_edges.ahs.json"));
  std::vector<std::string> names;
  for (const WatchedMemory& m : runner.memories()) names.push_back(m.path);
  REQUIRE(names == std::vector<std::string>{"memory_edges.log_mem", "memory_edges.small_mem"});
  runner.watch_memory({{names[0], 0, 100}, {names[1], 8, 4}});
  runner.step_cycles(40);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
  const Snapshot* s = nullptr;
  do {
    REQUIRE(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    s = &runner.snapshot();
  } while (s->commands != runner.commands_sent() || s->state == RunState::Running);
  REQUIRE(s->state == RunState::Paused);
  // A request beyond the end of a memory is cut short.
  REQUIRE(s->memories.at(0).size() == 16);
  for (std::uint64_t i = 0; i < 16; ++i)
    CHECK(s->memories[0].word(i).to_uint64() == 0xa0 + i);
  REQUIRE(s->memories.at(1).size() == 2);
  CHECK(s->memories[1].first == 8);
  CHECK(s->memories[1].word(9).to_uint64() == 0x59);
  // The 40th cycle leaves the address at 8; reads further on give 0.
  auto value = [&](const char* path) {
    for (std::size_t i = 0; i < runner.signals().size(); ++i)
      if (runner.signals()[i].path == path) return s->values[i].to_uint64();
    FAIL("no signal " << path);
    return std::uint64_t{0};
  };
  CHECK(value("memory_edges.count") == 8);
  CHECK(value("memory_edges.q") == 0x58);
  runner.step_cycles(4);
  do {
    REQUIRE(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    s = &runner.snapshot();
  } while (s->commands != runner.commands_sent() || s->state == RunState::Running);
  CHECK(value("memory_edges.count") == 12);
  CHECK(value("memory_edges.q") == 0);
}

TEST_CASE("a 65C02 draws sprites through a TMS9918 on a VGA monitor", "[designs]") {
  Example e("sprites");
  const std::size_t monitor = e.component("monitor");
  e.runner.watch_memory({{"computer.ram", 0, 64}, {"computer.vdp.vram", 0x1800, 768}});
  e.runner.step_time(120 * kMillisecond);
  const Snapshot& first = e.settled();
  REQUIRE(first.memories.size() == 2);
  // The program has put its title on the second line of the name table.
  std::string title;
  for (std::uint64_t i = 0; i < 13; ++i)
    title += static_cast<char>(first.memories[1].word(0x1800 + 32 + 9 + i).to_uint64());
  CHECK(title == "AWESOMEHDLSIM");
  const std::shared_ptr<const ComponentFrame> frame = first.frames.at(monitor);
  REQUIRE(frame);
  // Chip pixel (x, y) covers the monitor pixels (64 + 2x, 48 + 2y) and around.
  auto pixel = [&](int x, int y) {
    return frame->pixels.at(static_cast<std::size_t>((48 + 2 * y) * 640 + 64 + 2 * x));
  };
  const std::uint32_t white = 0xffffffff, black = 0xff000000;
  CHECK(frame->pixels.at(0) == black);                 // the border
  CHECK(pixel(9 * 8 + 2, 8) == white);                 // the top of the "A"
  CHECK(pixel(9 * 8 + 0, 8) == black);
  CHECK(pixel(8, 23 * 8) == 0xffff7777);               // a brick, light red
  // The ship starts at (120, 150); its twelfth row is solid.
  CHECK(first.memories[0].word(0x10).to_uint64() == 120);
  int solid = 0;
  for (int x = 0; x < 16; ++x) solid += pixel(120 + x, 161) == white;
  CHECK(solid == 16);

  // Holding the left button flies the ship there.
  e.runner.command_component("left", {"press", 1});
  e.runner.step_time(200 * kMillisecond);
  const Snapshot& later = e.settled();
  const std::uint64_t x = later.memories[0].word(0x10).to_uint64();
  CHECK(x < 90);
  CHECK(x > 40);
  CHECK(later.frames.at(monitor)->serial > frame->serial);
}

