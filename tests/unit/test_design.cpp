// Design manifest, netlist elaboration and project file, using a fake library.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <filesystem>
#include <fstream>
#include <string>

#include "awesomehdlsim/design.h"
#include "awesomehdlsim/error.h"
#include "awesomehdlsim/project.h"

using namespace ahs;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  explicit TempDir(const std::string& name)
      : path(fs::temp_directory_path() / ("ahs-unit-" + name)) {
    fs::remove_all(path);
    fs::create_directories(path);
  }
  ~TempDir() { fs::remove_all(path); }
  fs::path write(const std::string& file, const std::string& text) const {
    std::ofstream(path / file) << text;
    return path / file;
  }
};

const std::string kLibrary = GOOD_LIBRARY;
const std::string kManifest =
    R"({"netlist": "netlist.json", "libraries": {"buffer": ")" + kLibrary + R"("}})";
const std::string kNetlist = R"({"modules": {"buffer": {
    "attributes": {"top": "00000000000000000000000000000001"},
    "cells": {"gate": {"type": "$and"}}}}})";

}  // namespace

TEST_CASE("a design is loaded and elaborated from its manifest") {
  const TempDir dir("design");
  dir.write("netlist.json", kNetlist);
  const Design design = load_design(dir.write("design.json", kManifest));
  CHECK(design.top == "buffer");
  CHECK(design.modules.at("buffer").children.empty());

  LibraryCache libraries;
  Simulator sim;
  const InstanceId root = elaborate(sim, design, libraries);
  CHECK(sim.instance_path(root) == "buffer");
  CHECK(sim.find_port("buffer.y"));
}

TEST_CASE("inconsistent designs are rejected") {
  const TempDir dir("bad-design");
  const auto manifest = dir.write("design.json", kManifest);
  CHECK_THROWS_AS(load_design(manifest), Error);  // netlist missing
  dir.write("netlist.json", "{ not json");
  CHECK_THROWS_AS(load_design(manifest), Error);
  dir.write("netlist.json", R"({"modules": {"buffer": {}}})");
  CHECK_THROWS_MATCHES(load_design(manifest), Error,
                       MessageMatches(ContainsSubstring("no top module")));
  dir.write("netlist.json", R"({"modules": {"other": {"attributes": {"top": 1}}}})");
  CHECK_THROWS_MATCHES(load_design(manifest), Error,
                       MessageMatches(ContainsSubstring("no library for module other")));
  dir.write("netlist.json",
            R"({"modules": {"buffer": {"attributes": {"top": 1, "blackbox": 1}}}})");
  CHECK_THROWS_MATCHES(load_design(manifest), Error,
                       MessageMatches(ContainsSubstring("black box")));
}

TEST_CASE("a project describes a board") {
  const TempDir dir("project");
  dir.write("netlist.json", kNetlist);
  const Design design = load_design(dir.write("design.json", kManifest));
  const Project project = load_project(dir.write("p.ahs.json", R"({
    "top": "buffer",   // comments are allowed
    "board": {
      "components": [
        {"id": "clk0", "type": "clock", "params": {"freq_hz": 1e6, "duty": 0.5}},
        {"id": "rst0", "type": "reset", "params": {"duration": "2us", "active_low": true}}
      ],
      "wires": [{"from": "clk0.out", "to": "buffer.a"}]
    }
  })"));
  CHECK(project.name == "p.ahs");
  REQUIRE(project.components.size() == 2);
  CHECK(std::get<ResetParams>(project.components[1].params).duration == 2 * kMicrosecond);

  LibraryCache libraries;
  Simulator sim;
  const InstanceId root = elaborate(sim, design, libraries);
  CHECK(build_board(sim, project, root).empty());
  sim.run_until(600 * kNanosecond);
  CHECK(sim.read(*sim.find_port("buffer.y")) == Value(1, 1));
}

TEST_CASE("unconnected inputs are listed") {
  const TempDir dir("unconnected");
  dir.write("netlist.json", kNetlist);
  const Design design = load_design(dir.write("design.json", kManifest));
  LibraryCache libraries;
  Simulator sim;
  const InstanceId root = elaborate(sim, design, libraries);
  CHECK(build_board(sim, Project{}, root) == std::vector<std::string>{"buffer.a"});
}

TEST_CASE("project mistakes are reported") {
  const TempDir dir("bad-project");
  auto board = [&](const std::string& components, const std::string& wires) {
    return dir.write("p.ahs.json", R"({"top": "buffer", "board": {"components": [)" + components +
                                       R"(], "wires": [)" + wires + "]}}");
  };
  const std::string clock = R"({"id": "c", "type": "clock", "params": {"freq_hz": 1}})";
  CHECK_THROWS_MATCHES(load_project(board(R"({"id": "l", "type": "led_bar"})", "")), Error,
                       MessageMatches(ContainsSubstring("not supported yet")));
  CHECK_THROWS_MATCHES(
      load_project(board(
          R"({"id": "c", "type": "clock", "params": {"freq_hz": 1, "dutty": 0.5}})", "")),
      Error, MessageMatches(ContainsSubstring("unknown parameter 'dutty'")));
  CHECK_THROWS_AS(load_project(board(R"({"id": "c", "type": "clock"})", "")), Error);

  dir.write("netlist.json", kNetlist);
  const Design design = load_design(dir.write("design.json", kManifest));
  auto build = [&](const fs::path& path) {
    LibraryCache libraries;
    Simulator sim;
    const InstanceId root = elaborate(sim, design, libraries);
    build_board(sim, load_project(path), root);
  };
  CHECK_THROWS_MATCHES(build(board(clock + "," + clock, "")), Error,
                       MessageMatches(ContainsSubstring("duplicate component id")));
  CHECK_THROWS_MATCHES(build(board(clock, R"({"from": "x.out", "to": "buffer.a"})")), Error,
                       MessageMatches(ContainsSubstring("no such component output")));
  CHECK_THROWS_MATCHES(build(board(clock, R"({"from": "c.out", "to": "buffer.nope"})")), Error,
                       MessageMatches(ContainsSubstring("not a port of the top module")));
  CHECK_THROWS_MATCHES(build(board(clock, R"({"from": "c.out", "to": "buffer.y"})")), Error,
                       MessageMatches(ContainsSubstring("not an input")));
}
