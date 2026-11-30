// Parts of the compiler that need no HDL toolchain.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/project_document.h"
#include "internal.h"

using namespace ahs;
using namespace ahs::detail;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
namespace fs = std::filesystem;

namespace {

struct Directory {
  fs::path path;
  explicit Directory(const std::string& name)
      : path(fs::temp_directory_path() / ("ahs-compiler-" + name)) {
    fs::remove_all(path);
    fs::create_directories(path);
  }
  ~Directory() { fs::remove_all(path); }
  fs::path write(const std::string& file, const std::string& text) const {
    fs::create_directories((path / file).parent_path());
    std::ofstream(path / file) << text;
    return path / file;
  }
};

}  // namespace

TEST_CASE("build settings come from the project file") {
  const Directory dir("settings");
  const BuildSettings s = load_build_settings(dir.write("p.ahs.json", R"({
    "top": "top",
    "sources": [
      {"path": "rtl/top.sv"},
      {"path": "rtl/old.v"},
      {"path": "x/uart.vhd", "library": "io", "std": "93"},
      {"path": "odd.txt", "lang": "verilog"}
    ],
    "include_dirs": ["inc"],
    "defines": {"FAST": true, "N": 3},
    "parameters": {"NAME": "x"},
    "fused": ["top.cpu"],
    "board": {}
  })"));
  CHECK(s.project_dir == dir.path);
  REQUIRE(s.sources.size() == 4);
  CHECK(s.sources[0].path == dir.path / "rtl/top.sv");
  CHECK(s.sources[0].language == Language::SystemVerilog);
  CHECK(s.sources[1].language == Language::Verilog);
  CHECK(s.sources[2].language == Language::Vhdl);
  CHECK(s.sources[2].library == "io");
  CHECK(s.sources[3].language == Language::Verilog);
  CHECK(s.vhdl_standard == "93");
  CHECK(s.defines ==
        std::vector<std::pair<std::string, std::string>>{{"FAST", "1"}, {"N", "3"}});
  CHECK(s.include_dirs == std::vector<fs::path>{dir.path / "inc"});

  auto load = [&](const std::string& text) {
    return load_build_settings(dir.write("bad.ahs.json", text));
  };
  CHECK_THROWS_MATCHES(load(R"({"top": "t"})"), Error,
                       MessageMatches(ContainsSubstring("sources")));
  CHECK_THROWS_AS(load(R"({"top": "t", "sources": [{"path": "a.txt"}]})"), Error);
  CHECK_THROWS_AS(load(R"({"sources": [{"path": "a.sv"}]})"), Error);
  CHECK_THROWS_AS(load(R"({"top": "t", "sources": [
      {"path": "a.vhd", "std": "08"}, {"path": "b.vhd", "std": "93"}]})"),
                  Error);
}

TEST_CASE("dependencies are found through string literals") {
  const Directory dir("dependencies");
  BuildSettings s;
  s.project_dir = dir.path;
  s.include_dirs = {dir.path / "inc"};
  s.sources = {{dir.write("rtl/top.sv", "`include \"a.svh\"\n"
                                        "initial $readmemh(\"rom.hex\", m);\n"
                                        "string s = \"not a file\";\n"),
                Language::SystemVerilog, "work"}};
  const fs::path a = dir.write("inc/a.svh", "`include \"b.svh\"\n");
  const fs::path b = dir.write("inc/b.svh", "`include \"a.svh\"\n");
  const fs::path rom = dir.write("rom.hex", "\"ignored.hex\"\n");
  dir.write("ignored.hex", "");
  CHECK(find_dependencies(s) == std::set<fs::path>{a, b, rom});
}

TEST_CASE("names in HDL text") {
  CHECK(declared_entities("-- entity no is\nENTITY Foo IS\nend entity;\n"
                          "/* entity neither is */ entity bar\nis port(); end;\n"
                          "u : entity work.baz port map ();") ==
        std::vector<std::string>{"Foo", "bar"});
  const std::string endless(1'000'000, 'x');
  CHECK(declared_entities("/*" + endless + "*/ --" + endless + "\nentity a is") ==
        std::vector<std::string>{"a"});
  CHECK(verilog_mentions("  Debounce u (.a(a));", "debounce"));
  CHECK_FALSE(verilog_mentions("// debounce\n/* debounce */ \"debounce\" debounce2 my_debounce",
                               "debounce"));
}

TEST_CASE("processes on both edges are located in the source") {
  const std::string text =
      "module m;\n"                                    // 1
      "  always @(edge clk)\n"                         // 2
      "    if (x) mem[a] <= d;\n"                      // 3
      "  /* always @(edge clk) */\n"                   // 4
      "  always_ff @(posedge edge_clk) mem[a] <= d;\n"  // 5
      "  always @ ( edge a ) begin\n"                  // 6
      "    mem[a] <= d;\n"                             // 7
      "  end\n"                                        // 8
      "  initial $display(\"edge\");\n"                 // 9
      "endmodule\n";
  CHECK(in_dual_edge_process(text, 3, 12));
  CHECK_FALSE(in_dual_edge_process(text, 5, 33));
  CHECK(in_dual_edge_process(text, 7, 5));
  CHECK_FALSE(in_dual_edge_process(text, 9, 11));
}

TEST_CASE("both edges written separately are joined, in place") {
  const auto joined = [](const std::string& text) {
    return join_both_edges(text).value_or("unchanged");
  };
  CHECK(joined("always @(posedge clk or negedge clk) q <= d;") ==
        "always @(edge    clk               ) q <= d;");
  CHECK(joined("always_ff @ (negedge u.clk[0],\nposedge u.clk[0] or posedge rst)") ==
        "always_ff @ (edge    u.clk[0] \n                 or posedge rst)");
  CHECK(joined("@(posedge rst or posedge clk or negedge clk)") ==
        "@(posedge rst or edge    clk               )");
  CHECK(joined("@(posedge clk or negedge rst_n)") == "unchanged");
  CHECK(joined("@(posedge a or posedge a)") == "unchanged");
  CHECK(joined("// @(posedge clk or negedge clk)\n\"@(posedge c or negedge c)\"") ==
        "unchanged");
  CHECK(joined("@(posedge clk or") == "unchanged");
}

TEST_CASE("effects in a process on both edges get a port for the other edge") {
  const std::string netlist = R"({"modules": {"m": {"cells": {
    "w0": {"type": "$memwr_v2", "parameters": {"MEMID": "\\mem", "PORTID": "0",
           "PRIORITY_MASK": "", "CLK_POLARITY": "0"}, "connections": {}},
    "w1": {"type": "$memwr_v2", "parameters": {"MEMID": "\\mem", "PORTID": "1",
           "PRIORITY_MASK": "1", "CLK_POLARITY": "0"}, "connections": {}},
    "p": {"type": "$print", "parameters": {"TRG_POLARITY": "0"}, "connections": {}}}}}})";
  const DualEdgeResult r = lower_dual_edge(
      netlist, {{"m", "w1", "", 0, 0}, {"m", "w0", "", 0, 0}, {"m", "p", "", 0, 0}});
  CHECK(r.effects == 3);
  const std::string zero(30, '0');
  // The copy of port 1 is port 3, with priority over the copy of port 0, port 2.
  CHECK_THAT(r.netlist, ContainsSubstring("\"PORTID\":\"" + zero + "11\",\"PRIORITY_MASK\":\"100\""));
  CHECK_THAT(r.netlist, ContainsSubstring("\"PORTID\":\"" + zero + "10\",\"PRIORITY_MASK\":\"00\""));
  CHECK_THAT(r.netlist, ContainsSubstring(R"("p$other_edge":{"type":"$print","parameters":{"TRG_POLARITY":"1"})"));
}

TEST_CASE("a register on both edges is rewritten without the clock in its data path") {
  // The shape read_slang produces for "always @(edge clk) q <= q + 1'b1".
  const std::string netlist = R"({"modules": {"m": {
    "netnames": {
      "clk": {"bits": [2]},
      "q": {"bits": [3], "attributes": {"init": "1"}},
      "d": {"bits": [4]},
      "$driver$q$pos$q": {"bits": [5], "attributes": {}},
      "$driver$q$neg$q": {"bits": [6], "attributes": {}}},
    "cells": {
      "$driver$q$pos": {"type": "$dff", "parameters": {"CLK_POLARITY": "1", "WIDTH": 1},
                        "connections": {"CLK": [2], "D": [4], "Q": [5]}},
      "$driver$q$neg": {"type": "$dff", "parameters": {"CLK_POLARITY": "0", "WIDTH": 1},
                        "connections": {"CLK": [2], "D": [4], "Q": [6]}},
      "$driver$q$mux": {"type": "$mux", "parameters": {"WIDTH": 1},
                        "connections": {"A": [6], "B": [5], "S": [2], "Y": [3]}}}}}})";
  const DualEdgeResult r = lower_dual_edge(netlist);
  CHECK(r.registers == 1);
  CHECK_THAT(r.netlist, !ContainsSubstring("\"type\":\"$mux\""));
  CHECK_THAT(r.netlist, ContainsSubstring("$driver$q$into_pos"));
  CHECK_THAT(r.netlist, ContainsSubstring("$driver$q$into_neg"));
  // The initial value moved from q to the rising edge register.
  CHECK_THAT(r.netlist, ContainsSubstring(
                            R"("q":{"bits":[3],"attributes":{}})"));
  CHECK_THAT(r.netlist, ContainsSubstring(
                            R"("$driver$q$pos$q":{"bits":[5],"attributes":{"init":"1"}})"));
  CHECK_THAT(r.netlist, ContainsSubstring(
                            R"("$driver$q$neg$q":{"bits":[6],"attributes":{"init":"0"}})"));

  // Nothing to do, and nothing rewritten.
  CHECK(lower_dual_edge(R"({"modules": {"m": {}}})").netlist.empty());
  // Two such halves that are not joined as expected must not pass silently.
  std::string odd = netlist;
  const std::size_t select = odd.find(R"("S": [2])");
  REQUIRE(select != std::string::npos);
  odd.replace(select, 8, R"("S": [4])");
  CHECK_THROWS_MATCHES(lower_dual_edge(odd), Error,
                       MessageMatches(ContainsSubstring("unrecognised")));
}

TEST_CASE("diagnostics of all tools are understood") {
  Diagnostic d;
  REQUIRE(parse_diagnostic_line("rtl/v.vhd:6:8:error: no declaration for \"zz\"", "/p", d));
  CHECK(d.file == "/p/rtl/v.vhd");
  CHECK(d.line == 6);
  CHECK(d.column == 8);
  CHECK(d.severity == Diagnostic::Severity::Error);
  CHECK(d.to_string() == "/p/rtl/v.vhd:6:8: error: no declaration for \"zz\"");
  REQUIRE(parse_diagnostic_line("/a/v.vhd:6:9: ';' expected", "/p", d));
  CHECK(d.file == "/a/v.vhd");
  CHECK(d.severity == Diagnostic::Severity::Error);
  REQUIRE(parse_diagnostic_line("m.cc:3:1: warning: unused", "/p", d));
  CHECK(d.severity == Diagnostic::Severity::Warning);
  REQUIRE(parse_diagnostic_line("bad.sv:2: ERROR: expected ';'", "/p", d));
  CHECK(d.line == 2);
  CHECK(d.column == 0);
  REQUIRE(parse_diagnostic_line("ERROR: Bad command", "/p", d));
  CHECK(d.file.empty());
  CHECK(d.to_string() == "error: Bad command");
  CHECK_FALSE(parse_diagnostic_line("m.cc:3:1: note: here", "/p", d));
  CHECK_FALSE(parse_diagnostic_line("  b <= zz;", "/p", d));
  CHECK_FALSE(parse_diagnostic_line("-- Running command `proc' --", "/p", d));

  REQUIRE(parse_diagnostic_line("m.cc:3:1: error: " + std::string(1'000'000, 'x'), "/p", d));
  CHECK(d.line == 3);

  const auto list = parse_slang_json(R"([
    {"severity": "error", "message": "expected ';'", "location": "bad.sv:2:15"},
    {"severity": "note", "message": "n", "location": "bad.sv:1:1"},
    {"severity": "warning", "message": "w"}])",
                                     "/p");
  REQUIRE(list.size() == 2);
  CHECK(list[0].file == "/p/bad.sv");
  CHECK(list[0].line == 2);
  CHECK(list[0].column == 15);
  CHECK(list[1].file.empty());
  CHECK(parse_slang_json("garbage", "/p").empty());
}

TEST_CASE("paths in Yosys scripts avoid characters Yosys cannot read") {
  const Directory dir("paths");
  const fs::path project = dir.path / "my project";
  fs::create_directories(project / "other dir");
  fs::create_directories(dir.path / "out side");
  ScriptPaths paths(project, project / ".cache/links");
  CHECK(paths.file(project / "rtl/a.sv") == "rtl/a.sv");
  CHECK(paths.file("/usr/share/x.sv") == "/usr/share/x.sv");
  const std::string inside = paths.file(project / "other dir/b.sv");
  CHECK(inside == ".cache/links/d0/b.sv");
  CHECK(paths.directory(dir.path / "out side") == ".cache/links/d1");
  CHECK(paths.directory(project / "other dir") == ".cache/links/d0");
  CHECK(paths.real(project / ".cache/links/d0/b.sv") == project / "other dir/b.sv");
  CHECK(paths.real(project / "rtl/a.sv") == project / "rtl/a.sv");
  CHECK_THROWS_AS(paths.file(project / "a file.sv"), Error);
}

TEST_CASE("fused paths and the modules to build") {
  const Netlist n = parse_netlist(R"({"modules": {
    "top": {"attributes": {"top": 1}, "cells": {
        "g[0].u": {"type": "mid$a"}, "g": {"type": "leaf"}, "x": {"type": "$add"}}},
    "mid$a": {"cells": {"c": {"type": "leaf2"}}},
    "leaf": {}, "leaf2": {},
    "unused": {}}})");
  CHECK(n.top == "top");
  CHECK(n.modules.at("top").children.size() == 2);
  CHECK(fused_modules(n, {"top.g[0].u"}) == std::set<std::string>{"mid$a"});
  CHECK(fused_modules(n, {"top.g[0].u.c", "top"}) == std::set<std::string>{"leaf2", "top"});
  CHECK_THROWS_AS(fused_modules(n, {"top.g[0]"}), Error);
  CHECK_THROWS_AS(fused_modules(n, {"mid"}), Error);
  CHECK_THROWS_AS(fused_modules(n, {"top."}), Error);
  CHECK(modules_to_build(n, {}) ==
        std::vector<std::string>{"leaf", "leaf2", "mid$a", "top"});
  CHECK(modules_to_build(n, {"mid$a"}) == std::vector<std::string>{"leaf", "mid$a", "top"});
  Netlist broken = n;
  broken.modules["leaf2"].blackbox = true;
  CHECK_THROWS_AS(modules_to_build(broken, {}), Error);
  CHECK_THROWS_AS(modules_to_build(broken, {"mid$a"}), Error);
  const Netlist pads = parse_netlist(R"({"modules": {
    "top": {"attributes": {"top": 1}, "ports": {"pad": {"direction": "inout"}}}}})");
  CHECK_THROWS_MATCHES(modules_to_build(pads, {}), Error,
                       MessageMatches(ContainsSubstring("inout port 'pad'")));
  CHECK(base_name("counter$top.u_a") == "counter");
  CHECK(base_name("cnt_Br_4") == "cnt_Br_4");
}

TEST_CASE("wrappers use CXXRTL's names") {
  CHECK(cxxrtl_name("q_a") == "p_q__a");
  CHECK(cxxrtl_name("g[0].u.clk") == "p_g_5b_0_5d__2e_u_2e_clk");
  const auto ports = parse_ports(R"({"modules": {"m": {"ports": {
      "z": {"direction": "input", "bits": [2]},
      "a.q": {"direction": "output", "bits": [3, 4]}}}}})",
                                 "m");
  REQUIRE(ports.size() == 2);
  CHECK(ports[0].name == "z");
  CHECK(ports[1].width == 2);
  const std::string wrapper = wrapper_source("m\"x", ports);
  CHECK_THAT(wrapper, ContainsSubstring("\"m\\\"x\""));
  CHECK_THAT(wrapper, ContainsSubstring("AHS_PORT_OUT(\"a.q\", p_a_2e_q))"));
  CHECK_THROWS_AS(parse_ports(R"({"modules": {"m": {"ports": {
      "p": {"direction": "inout", "bits": [2]}}}}})",
                              "m"),
                  Error);
}

TEST_CASE("processes report their output and can be cancelled") {
  const Directory dir("process");
  std::vector<std::string> lines;
  auto collect = [&](const std::string& line) { lines.push_back(line); };
  ProcessResult r =
      run_process({"sh", "-c", "pwd; echo err >&2; printf tail; exit 3"}, dir.path, collect);
  CHECK(r.exit_code == 3);
  CHECK_FALSE(r.cancelled);
  CHECK(lines == std::vector<std::string>{dir.path.string(), "err", "tail"});
  CHECK_THROWS_AS(run_process({"/nonexistent"}, dir.path, collect), Error);

  std::stop_source stop;
  std::jthread canceller([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stop.request_stop();
  });
  const auto start = std::chrono::steady_clock::now();
  // A grandchild keeps the pipe open: it has to be killed too.
  r = run_process({"sh", "-c", "sleep 30 & wait"}, dir.path, collect, stop.get_token());
  CHECK(r.cancelled);
  CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
}

TEST_CASE("only one build uses a cache at a time") {
  const Directory dir("lock");
  {
    const FileLock first(dir.path / "lock");
    CHECK_THROWS_AS(FileLock(dir.path / "lock"), Error);
  }
  CHECK_NOTHROW(FileLock(dir.path / "lock"));
}

TEST_CASE("files are rewritten only when they change") {
  const Directory dir("write");
  const fs::path file = dir.path / "f";
  write_if_changed(file, "one");
  const auto old = fs::last_write_time(file) - std::chrono::hours(1);
  fs::last_write_time(file, old);
  write_if_changed(file, "one");
  CHECK(fs::last_write_time(file) == old);
  write_if_changed(file, "two");
  CHECK(read_file(file) == "two");
  CHECK(Hash().add("ab").add("c").hex() != Hash().add("a").add("bc").hex());
  CHECK(Hash().add("x").hex() == Hash().add("x").hex());
  CHECK(Hash().add("x").hex().size() == 32);
}

TEST_CASE("a project file can be created and edited") {
  const Directory dir("document");
  const fs::path file = dir.path / "p.ahs.json";
  create_project(file);
  CHECK(read_project_overview(file).sources.empty());

  const fs::path a = dir.write("rtl/a.sv", ""), b = dir.write("b.sv", "");
  add_project_sources(file, {a, b, a});
  set_project_top(file, "a");
  ProjectOverview overview = read_project_overview(file);
  CHECK(overview.top == "a");
  CHECK(overview.sources == std::vector<fs::path>{a, b});
  CHECK_THAT(read_file(file), ContainsSubstring("\"rtl/a.sv\""));

  remove_project_source(file, a);
  CHECK(read_project_overview(file).sources == std::vector<fs::path>{b});

  // Other keys survive an edit, in their order.
  dir.write("q.ahs.json", R"({"zeta": 1, // comment
    "top": "t", "board": {"components": [
      {"id": "c", "type": "clock", "params": {"freq_hz": 5, "phase": "1ns"}}]}})");
  set_project_top(dir.path / "q.ahs.json", "u");
  const std::string text = read_file(dir.path / "q.ahs.json");
  CHECK(text.find("zeta") < text.find("top"));
  overview = read_project_overview(dir.path / "q.ahs.json");
  REQUIRE(overview.components.size() == 1);
  CHECK(overview.components[0].params ==
        std::vector<std::pair<std::string, std::string>>{{"freq_hz", "5"}, {"phase", "1ns"}});

  CHECK_THROWS_AS(read_project_overview(dir.write("bad.ahs.json", "[")), Error);
  CHECK_THROWS_AS(read_project_overview(dir.path / "missing"), Error);
}

TEST_CASE("the board of a project can be edited") {
  const Directory dir("board-document");
  const fs::path file = dir.path / "p.ahs.json";
  create_project(file);
  add_board_component(file, "clk0", "clock", {{"freq_hz", "1000"}});
  add_board_component(file, "led1", "led_bar", {});
  add_board_component(file, "led10", "led_bar", {});
  add_board_wire(file, "clk0.out", "led1.in");
  add_board_wire(file, "clk0.out", "led10.in");
  set_board_parameter(file, "led1", "color", "green");
  set_board_parameter(file, "led1", "active_low", "true");
  set_board_position(file, "led1", 10.6, -4);
  CHECK_THROWS_AS(set_board_parameter(file, "none", "x", "1"), Error);
  ProjectOverview o = read_project_overview(file);
  REQUIRE(o.components.size() == 3);
  CHECK(o.wires.size() == 2);
  CHECK(o.positions.at("led1") == std::pair<double, double>{11, -4});
  const std::string text = read_file(file);
  CHECK_THAT(text, ContainsSubstring("\"freq_hz\": 1000"));
  CHECK_THAT(text, ContainsSubstring("\"active_low\": true"));
  CHECK_THAT(text, ContainsSubstring("\"color\": \"green\""));
  // Removing "led1" takes its wire along, not those of "led10".
  remove_board_component(file, "led1");
  o = read_project_overview(file);
  CHECK(o.components.size() == 2);
  CHECK(o.wires ==
        std::vector<std::pair<std::string, std::string>>{{"clk0.out", "led10.in"}});
  CHECK(o.positions.empty());
  remove_board_wire(file, "clk0.out", "led10.in");
  CHECK(read_project_overview(file).wires.empty());
}
