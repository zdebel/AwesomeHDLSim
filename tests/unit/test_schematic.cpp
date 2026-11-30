#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/schematic.h"
#include "awesomehdlsim/schematic_layout.h"

using namespace ahs::schematic;

namespace {

// top: a, b -> child u (two inputs, one output) -> adder with u's own output
// feeding back; outputs y and a concatenation z = {a, 2'b10}.
const char* const kNetlist = R"({"modules": {
  "child$top.u": {"ports": {"i": {"direction": "input", "bits": [2, 3]},
                            "o": {"direction": "output", "bits": [4, 5]}}, "cells": {}},
  "top": {"attributes": {"top": "1"},
    "ports": {
      "a": {"direction": "input", "bits": [2, 3]},
      "b": {"direction": "input", "bits": [4, 5]},
      "y": {"direction": "output", "bits": [8, 9]},
      "z": {"direction": "output", "bits": ["0", "1", 2, 3]},
      "low": {"direction": "output", "bits": [6]}},
    "cells": {
      "u": {"type": "child$top.u",
            "port_directions": {"i": "input", "o": "output"},
            "connections": {"i": [2, 3], "o": [6, 7]}},
      "$add$1": {"type": "$add",
            "port_directions": {"A": "input", "B": "input", "Y": "output"},
            "connections": {"A": [6, 7], "B": [8, 9], "Y": [8, 9]}},
      "$meminit$2": {"type": "$meminit_v2", "connections": {"DATA": ["0"]}}},
    "netnames": {
      "a": {"hide_name": 0, "bits": [2, 3]},
      "mid": {"hide_name": 0, "bits": [6, 7]},
      "sum": {"hide_name": 0, "bits": [8, 9]},
      "$hidden": {"hide_name": 1, "bits": [8]}}}}})";

const Node& node(const Graph& g, std::string_view name) {
  for (const Node& n : g.nodes)
    if (n.name == name) return n;
  FAIL("no node " << name);
  return g.nodes.front();
}

const Net& driven_by(const Graph& g, std::string_view name) {
  for (const Net& n : g.nets)
    if (g.nodes[n.driver.node].name == name) return n;
  FAIL("no net driven by " << name);
  return g.nets.front();
}

bool near(double a, double b) { return std::abs(a - b) < 0.01; }

bool horizontal(const Line& l) { return near(l.from.y, l.to.y); }

bool on(const Point& p, const Line& l) {
  return p.x >= std::min(l.from.x, l.to.x) - 0.01 && p.x <= std::max(l.from.x, l.to.x) + 0.01 &&
         p.y >= std::min(l.from.y, l.to.y) - 0.01 && p.y <= std::max(l.from.y, l.to.y) + 0.01;
}

// Whether two axis parallel lines share at least a point.
bool touch(const Line& a, const Line& b) {
  return std::max(std::min(a.from.x, a.to.x), std::min(b.from.x, b.to.x)) <=
             std::min(std::max(a.from.x, a.to.x), std::max(b.from.x, b.to.x)) + 0.01 &&
         std::max(std::min(a.from.y, a.to.y), std::min(b.from.y, b.to.y)) <=
             std::min(std::max(a.from.y, a.to.y), std::max(b.from.y, b.to.y)) + 0.01;
}

// The length two parallel lines run on top of each other.
double shared_length(const Line& a, const Line& b) {
  if (horizontal(a) != horizontal(b)) return 0;
  if (horizontal(a)) {
    if (!near(a.from.y, b.from.y)) return 0;
    return std::min(std::max(a.from.x, a.to.x), std::max(b.from.x, b.to.x)) -
           std::max(std::min(a.from.x, a.to.x), std::min(b.from.x, b.to.x));
  }
  if (!near(a.from.x, b.from.x)) return 0;
  return std::min(std::max(a.from.y, a.to.y), std::max(b.from.y, b.to.y)) -
         std::max(std::min(a.from.y, a.to.y), std::min(b.from.y, b.to.y));
}

// What every automatic layout must satisfy. Returns the pairs of nets drawn on
// top of each other, which should be none.
std::size_t check_layout(const Graph& g, const Layout& l) {
  REQUIRE(l.nodes.size() == g.nodes.size());
  REQUIRE(l.wires.size() == g.nets.size());
  for (std::size_t i = 0; i < l.nodes.size(); ++i) {
    const Rect& a = l.nodes[i].box;
    REQUIRE(l.nodes[i].ports.size() == g.nodes[i].ports.size());
    CHECK(a.right() <= l.bounds.right() + 0.01);
    CHECK(a.bottom() <= l.bounds.bottom() + 0.01);
    for (std::size_t j = i + 1; j < l.nodes.size(); ++j) {
      const Rect& b = l.nodes[j].box;
      INFO("blocks " << g.nodes[i].name << " and " << g.nodes[j].name);
      REQUIRE_FALSE((a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom()));
    }
  }
  for (std::size_t n = 0; n < g.nets.size(); ++n) {
    const Net& net = g.nets[n];
    const Wire& wire = l.wires[n];
    INFO("net " << n << " from " << g.nodes[net.driver.node].name);
    for (const Line& line : wire.lines) {
      REQUIRE((near(line.from.x, line.to.x) || near(line.from.y, line.to.y)));
      // No wire runs through the inside of a block.
      for (const PlacedNode& p : l.nodes) {
        const Rect& r = p.box;
        const bool through = std::max(line.from.x, line.to.x) > r.x + 0.5 &&
                             std::min(line.from.x, line.to.x) < r.right() - 0.5 &&
                             std::max(line.from.y, line.to.y) > r.y + 0.5 &&
                             std::min(line.from.y, line.to.y) < r.bottom() - 0.5;
        REQUIRE_FALSE(through);
      }
    }
    if (net.sinks.empty()) continue;
    // All lines hang together and reach every port of the net.
    std::vector<std::size_t> group(wire.lines.size());
    std::iota(group.begin(), group.end(), 0);
    auto find = [&](std::size_t i) {
      while (group[i] != i) i = group[i] = group[group[i]];
      return i;
    };
    for (std::size_t i = 0; i < wire.lines.size(); ++i)
      for (std::size_t j = i + 1; j < wire.lines.size(); ++j)
        if (touch(wire.lines[i], wire.lines[j])) group[find(i)] = find(j);
    for (std::size_t i = 0; i < wire.lines.size(); ++i) REQUIRE(find(i) == find(0));
    std::vector<Terminal> terminals{net.driver};
    for (const Sink& s : net.sinks) terminals.push_back(s.terminal);
    for (const Terminal& t : terminals) {
      const Point p = l.nodes[t.node].ports[t.port];
      REQUIRE(std::any_of(wire.lines.begin(), wire.lines.end(),
                          [&](const Line& line) { return on(p, line); }));
    }
  }
  std::size_t overlaps = 0;
  for (std::size_t i = 0; i < l.wires.size(); ++i)
    for (std::size_t j = i + 1; j < l.wires.size(); ++j) {
      bool shared = false;
      for (const Line& a : l.wires[i].lines)
        for (const Line& b : l.wires[j].lines) shared |= shared_length(a, b) > 1;
      overlaps += shared;
    }
  return overlaps;
}

Graph random_graph(unsigned seed) {
  std::mt19937 rng(seed);
  Graph g;
  const std::size_t inputs = 1 + rng() % 4, blocks = 2 + rng() % 14, outputs = 1 + rng() % 4;
  for (std::size_t i = 0; i < inputs; ++i)
    g.nodes.push_back({NodeKind::Input, "i" + std::to_string(i), "in", "", {{"p", true, 1}}});
  for (std::size_t b = 0; b < blocks; ++b) {
    Node n{NodeKind::Cell, "c" + std::to_string(b), "op", "", {}};
    for (std::size_t p = 0, k = 1 + rng() % 4; p < k; ++p) n.ports.push_back({"x", false, 1});
    for (std::size_t p = 0, k = 1 + rng() % 2; p < k; ++p) n.ports.push_back({"y", true, 1});
    g.nodes.push_back(std::move(n));
  }
  for (std::size_t i = 0; i < outputs; ++i)
    g.nodes.push_back({NodeKind::Output, "o" + std::to_string(i), "out", "", {{"p", false, 1}}});
  std::vector<std::size_t> net_of;
  std::vector<Terminal> drivers;
  for (std::size_t n = 0; n < g.nodes.size(); ++n)
    for (std::size_t p = 0; p < g.nodes[n].ports.size(); ++p)
      if (g.nodes[n].ports[p].output) drivers.push_back({n, p});
  for (const Terminal& d : drivers) g.nets.push_back({"", 1, d, {}, {}});
  for (std::size_t n = 0; n < g.nodes.size(); ++n)
    for (std::size_t p = 0; p < g.nodes[n].ports.size(); ++p)
      if (!g.nodes[n].ports[p].output)
        g.nets[rng() % g.nets.size()].sinks.push_back({{n, p}, 0, 1});
  return g;
}

}  // namespace

TEST_CASE("the schematic graph of a module") {
  const Netlist netlist = Netlist::parse(kNetlist);
  CHECK(netlist.top() == "top");
  CHECK(netlist.child_module("top", "u") == "child$top.u");
  CHECK(netlist.child_module("top", "nothing").empty());
  CHECK(Netlist::title("child$top.u") == "child");
  CHECK(netlist.cell_count("top") == 1);

  const Graph g = netlist.graph("top", true);
  CHECK_FALSE(g.logic_collapsed);
  CHECK(node(g, "u").kind == NodeKind::Instance);
  CHECK(node(g, "u").label == "child");
  CHECK(node(g, "u").module == "child$top.u");
  CHECK(node(g, "$add$1").label == "+");

  const Net& mid = driven_by(g, "u");
  CHECK(mid.name == "mid");
  REQUIRE(mid.probes.size() >= 2);
  CHECK(mid.probes[0].signal == "u.o");
  CHECK(mid.probes[1].signal == "mid");
  // The adder, and the output "low" which takes bit 0 only.
  REQUIRE(mid.sinks.size() == 2);
  CHECK(std::any_of(mid.sinks.begin(), mid.sinks.end(),
                    [](const Sink& s) { return s.width == 1 && s.lsb == 0; }));

  const Net& sum = driven_by(g, "$add$1");
  CHECK(sum.name == "sum");
  CHECK(sum.sinks.size() == 2);  // feedback into itself, and y
  CHECK(sum.probes.back().signal == "y");

  // z = {a, 2'b10}: a join of the port and a constant.
  const auto join = std::find_if(g.nodes.begin(), g.nodes.end(),
                                 [](const Node& n) { return n.kind == NodeKind::Join; });
  REQUIRE(join != g.nodes.end());
  REQUIRE(join->ports.size() == 3);
  CHECK(join->ports[0].name == "[3:2]");
  CHECK(join->ports[1].name == "[1:0]");
  const auto constant = std::find_if(g.nodes.begin(), g.nodes.end(),
                                     [](const Node& n) { return n.kind == NodeKind::Constant; });
  REQUIRE(constant != g.nodes.end());
  CHECK(constant->label == "2'b10");
  CHECK(check_layout(g, layout(g)) == 0);
}

TEST_CASE("logic can be drawn as one block") {
  const Netlist netlist = Netlist::parse(kNetlist);
  const Graph g = netlist.graph("top", false);
  CHECK(g.logic_collapsed);
  const Node& logic = node(g, "logic");
  CHECK(logic.kind == NodeKind::Logic);
  // It reads the instance output and drives the sum.
  REQUIRE(logic.ports.size() == 2);
  CHECK(logic.ports[0].name == "mid");
  CHECK(logic.ports[1].name == "sum");
  CHECK(driven_by(g, "logic").sinks.size() == 1);
  CHECK(check_layout(g, layout(g)) == 0);
  // A module without logic has no such block.
  const Graph empty = netlist.graph("child$top.u", false);
  CHECK_FALSE(empty.logic_collapsed);
  CHECK(std::none_of(empty.nodes.begin(), empty.nodes.end(),
                     [](const Node& n) { return n.kind == NodeKind::Logic; }));
  CHECK_THROWS_AS(netlist.graph("nothing", true), ahs::Error);
  CHECK_THROWS_AS(Netlist::parse("{}"), ahs::Error);
  CHECK_THROWS_AS(Netlist::parse("["), ahs::Error);
}

TEST_CASE("layouts of random graphs keep wires apart from blocks and connected") {
  std::size_t overlaps = 0, nets = 0;
  for (unsigned seed = 0; seed < 400; ++seed) {
    INFO("seed " << seed);
    const Graph g = random_graph(seed);
    const Layout l = layout(g);
    overlaps += check_layout(g, l);
    nets += g.nets.size();
  }
  INFO(overlaps << " overlapping pairs among " << nets << " nets");
  CHECK(overlaps == 0);
}

TEST_CASE("the largest module that is drawn in detail is laid out quickly") {
  std::mt19937 rng(5);
  Graph g;
  const std::size_t blocks = Netlist::kCellLimit;
  for (std::size_t i = 0; i < blocks; ++i)
    g.nodes.push_back({NodeKind::Cell, "c" + std::to_string(i), "op", "",
                       {{"a", false, 8}, {"b", false, 8}, {"y", true, 8}}});
  for (std::size_t i = 0; i < blocks; ++i) g.nets.push_back({"", 8, {i, 2}, {}, {}});
  // Mostly neighbours, some feedback and long reaches, as in real logic.
  for (std::size_t i = 0; i < blocks; ++i)
    for (std::size_t port = 0; port < 2; ++port) {
      const std::size_t from = rng() % 20 == 0 ? rng() % blocks
                                               : (i + blocks - 1 - rng() % 12) % blocks;
      g.nets[from].sinks.push_back({{i, port}, 0, 8});
    }
  const auto start = std::chrono::steady_clock::now();
  const Layout l = layout(g);
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  WARN(blocks << " blocks laid out in " << seconds << " s");
  CHECK(seconds < 20);
  CHECK(check_layout(g, l) == 0);
}

TEST_CASE("buffers are drawn as plain connections") {
  const Graph g = Netlist::parse(R"({"modules": {"m": {"attributes": {"top": 1},
    "ports": {"a": {"direction": "input", "bits": [2]},
              "y": {"direction": "output", "bits": [4]}},
    "cells": {
      "b1": {"type": "$buf", "port_directions": {"A": "input", "Y": "output"},
             "connections": {"A": [2], "Y": [3]}},
      "b2": {"type": "$buf", "port_directions": {"A": "input", "Y": "output"},
             "connections": {"A": [3], "Y": [4]}}},
    "netnames": {"mid": {"bits": [3]}}}}})").graph("m", true);
  REQUIRE(g.nodes.size() == 2);
  REQUIRE(g.nets.size() == 1);
  CHECK(g.nodes[g.nets[0].driver.node].name == "a");
  REQUIRE(g.nets[0].sinks.size() == 1);
  CHECK(g.nodes[g.nets[0].sinks[0].terminal.node].name == "y");
}

TEST_CASE("an empty module and unconnected blocks can be laid out") {
  CHECK(layout(Graph{}).nodes.empty());
  Graph g;
  for (int i = 0; i < 3; ++i)
    g.nodes.push_back({NodeKind::Cell, "c" + std::to_string(i), "op", "", {}});
  check_layout(g, layout(g));
}

TEST_CASE("a moved block takes its wires with it") {
  const Netlist netlist = Netlist::parse(kNetlist);
  const Graph g = netlist.graph("top", true);
  Layout l = layout(g);
  for (std::size_t i = 0; i < g.nodes.size(); ++i) {
    // Far left and below, so that wires have to run backwards too.
    move_node(g, l, i, {-300.0 - 40.0 * static_cast<double>(i), 500});
    CHECK(l.nodes[i].box.y == 500);
    for (std::size_t n = 0; n < g.nets.size(); ++n) {
      const Point from = l.nodes[g.nets[n].driver.node].ports[g.nets[n].driver.port];
      if (g.nets[n].sinks.empty()) continue;
      CHECK(std::any_of(l.wires[n].lines.begin(), l.wires[n].lines.end(),
                        [&](const Line& line) { return on(from, line); }));
      for (const Line& line : l.wires[n].lines)
        CHECK((near(line.from.x, line.to.x) || near(line.from.y, line.to.y)));
    }
    CHECK(l.bounds.x <= l.nodes[i].box.x);
  }
}

TEST_CASE("chosen positions are saved and read back") {
  const auto file = std::filesystem::temp_directory_path() / "ahs-positions.json";
  std::filesystem::remove(file);
  CHECK(load_positions(file).empty());
  save_positions(file, {{"mid", {{"u_c", {10.4, -3}}}}});
  const Positions p = load_positions(file);
  CHECK(p.at("mid").at("u_c").x == 10);
  CHECK(p.at("mid").at("u_c").y == -3);
  std::ofstream(file) << "{broken";
  CHECK(load_positions(file).empty());
  std::ofstream(file) << R"({"modules": {"m": {"n": [1]}, "k": 3}})";
  CHECK(load_positions(file).empty());
  std::filesystem::remove(file);
  CHECK_THROWS_AS(save_positions("/nonexistent/x.json", {}), ahs::Error);
}
