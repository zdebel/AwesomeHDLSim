// The build pipeline on real sources.
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "awesomehdlsim/compiler.h"
#include "awesomehdlsim/design.h"

using namespace ahs;
namespace fs = std::filesystem;

namespace {

// A project in its own directory; the space in its name must not matter.
class Sandbox {
 public:
  explicit Sandbox(const std::string& name) : dir(fs::path(WORK_DIR) / (name + " project")) {
    fs::remove_all(dir);
    fs::create_directories(dir);
  }
  void write(const std::string& file, const std::string& text) const {
    fs::create_directories((dir / file).parent_path());
    std::ofstream(dir / file, std::ios::binary | std::ios::trunc) << text;
  }
  void copy(const std::string& hdl) const {
    fs::copy_file(fs::path(HDL_DIR) / hdl, dir / hdl, fs::copy_options::overwrite_existing);
  }
  void replace(const std::string& file, const std::string& from, const std::string& to) const {
    std::ifstream in(dir / file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    write(file, text.replace(at, from.size(), to));
  }
  BuildResult build() const {
    return ahs::build(load_build_settings(dir / "p.ahs.json"), Toolchain::detect(), {});
  }
  // Builds and requires success, showing the diagnostics otherwise.
  BuildResult succeed() const {
    BuildResult r = build();
    for (const Diagnostic& d : r.diagnostics) UNSCOPED_INFO(d.to_string());
    REQUIRE(r.success);
    return r;
  }

  const fs::path dir;
};

struct Loaded {
  LibraryCache libraries;
  Simulator sim;
  InstanceId root;

  explicit Loaded(const BuildResult& result) {
    root = elaborate(sim, load_design(result.manifest), libraries);
    sim.settle();
  }
  PortRef port(const std::string& name) {
    const auto found = sim.find_port(sim.instance_path(root) + "." + name);
    REQUIRE(found);
    return *found;
  }
  void set(const std::string& name, std::uint64_t value) {
    const PortRef p = port(name);
    sim.poke(p, Value(sim.library(p.instance).vtable().ports[p.port].width, value));
  }
  std::uint64_t get(const std::string& name) { return sim.read(port(name)).to_uint64(); }
  void tick(int times = 1) {
    for (int i = 0; i < times; ++i) {
      set("clk", 0);
      sim.settle();
      set("clk", 1);
      sim.settle();
    }
  }
};

bool has_library(const std::vector<std::string>& libraries, const std::string& module) {
  return std::any_of(libraries.begin(), libraries.end(), [&](const std::string& l) {
    return l.starts_with("lib/" + module + "_");
  });
}

const Diagnostic* first_error(const BuildResult& r) {
  for (const Diagnostic& d : r.diagnostics)
    if (d.severity == Diagnostic::Severity::Error) return &d;
  return nullptr;
}

constexpr const char* kMixedProject = R"({
  "top": "system",
  "sources": [
    {"path": "debounce.vhd"},
    {"path": "rtl/counter.sv"},
    {"path": "rtl/system.sv"}
  ],
  "include_dirs": ["include"]
})";

constexpr const char* kSystem = R"(`include "settings.svh"
module system (
    input  logic                  clk,
    input  logic                  button,
    output logic                  clean,
    output logic [`COUNT_BITS-1:0] a, b,
    output logic [7:0]            word
);
    debounce u_debounce (.clk(clk), .din(button), .dout(clean));
    counter #(.WIDTH(`COUNT_BITS)) u_a (.clk(clk), .rst(1'b0), .q(a));
    counter #(.WIDTH(`COUNT_BITS)) u_b (.clk(clk), .rst(clean), .q(b));

    logic [7:0] table_ [0:3];
    initial $readmemh("table.hex", table_);
    assign word = table_[a[1:0]];
endmodule
)";

Sandbox mixed_sandbox() {
  Sandbox s("mixed");
  s.write("p.ahs.json", kMixedProject);
  s.copy("debounce.vhd");
  fs::create_directories(s.dir / "rtl");
  fs::copy_file(fs::path(HDL_DIR) / "counter.sv", s.dir / "rtl/counter.sv");
  s.write("rtl/system.sv", kSystem);
  s.write("include/settings.svh", "`define COUNT_BITS 4\n");
  s.write("table.hex", "10\n20\n30\n40\n");
  return s;
}

}  // namespace

TEST_CASE("a mixed design is built from scratch and rebuilt incrementally", "[compiler]") {
  const Sandbox s = mixed_sandbox();

  const BuildResult first = s.succeed();
  CHECK_FALSE(first.up_to_date);
  // system, counter (two equal instances share it), debounce
  CHECK(first.compiled.size() == 3);
  CHECK(first.reused == 0);
  {
    Loaded d(first);
    CHECK(d.sim.instance_count() == 4);
    CHECK(d.get("word") == 0x10);
    d.set("button", 1);
    d.tick(2);
    CHECK(d.get("a") == 2);
    CHECK(d.get("word") == 0x30);
    CHECK(d.get("clean") == 0);
    d.tick(3);
    CHECK(d.get("clean") == 1);
  }

  const auto start = std::chrono::steady_clock::now();
  const BuildResult again = s.succeed();
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  CHECK(again.up_to_date);
  CHECK(again.compiled.empty());
  CHECK(seconds < 1.0);

  // A comment changes the sources but no generated module.
  s.replace("rtl/counter.sv", "module counter", "// a comment\n\nmodule counter");
  const BuildResult comment = s.succeed();
  CHECK_FALSE(comment.up_to_date);
  CHECK(comment.compiled.empty());
  CHECK(comment.reused == 3);

  s.replace("rtl/counter.sv", "q + 1'b1", "q + 2'd2");
  const BuildResult leaf = s.succeed();
  CHECK(leaf.compiled.size() == 1);
  CHECK(has_library(leaf.compiled, "counter"));
  {
    Loaded d(leaf);
    d.tick(3);
    CHECK(d.get("a") == 6);
  }

  // VHDL change: only the entity's library.
  s.replace("debounce.vhd", "dout <= state;", "dout <= not state;");
  const BuildResult vhdl = s.succeed();
  CHECK(vhdl.compiled.size() == 1);
  CHECK(has_library(vhdl.compiled, "debounce"));

  // A file read by $readmemh is a dependency of the module that reads it.
  s.write("table.hex", "11\n22\n33\n44\n");
  const BuildResult memory = s.succeed();
  CHECK(memory.compiled.size() == 1);
  CHECK(has_library(memory.compiled, "system"));
  CHECK(Loaded(memory).get("word") == 0x11);

  // So is an included header. It widens the counters and the ports around them.
  s.write("include/settings.svh", "`define COUNT_BITS 6\n");
  const BuildResult header = s.succeed();
  CHECK(header.compiled.size() == 2);
  CHECK(has_library(header.compiled, "system"));
  CHECK(has_library(header.compiled, "counter"));
  {
    Loaded d(header);
    d.tick(20);
    CHECK(d.get("a") == 40);
  }
}

TEST_CASE("errors point to the source line and keep the last good build", "[compiler]") {
  const Sandbox s = mixed_sandbox();
  const BuildResult good = s.succeed();

  s.replace("rtl/counter.sv", "q <= '0;", "q <= '0");  // line 9
  BuildResult bad = s.build();
  CHECK_FALSE(bad.success);
  const Diagnostic* d = first_error(bad);
  REQUIRE(d);
  CHECK(d->file == s.dir / "rtl/counter.sv");
  CHECK(d->line == 9);
  CHECK(d->column > 0);
  CHECK(d->message.find("';'") != std::string::npos);
  CHECK(Loaded(good).sim.instance_count() == 4);
  s.replace("rtl/counter.sv", "q <= '0", "q <= '0;");
  CHECK(s.succeed().compiled.empty());

  s.replace("debounce.vhd", "dout <= state;", "dout <= nothing;");  // line 35
  bad = s.build();
  CHECK_FALSE(bad.success);
  d = first_error(bad);
  REQUIRE(d);
  CHECK(d->file == s.dir / "debounce.vhd");
  CHECK(d->line == 35);
  CHECK(d->message.find("nothing") != std::string::npos);
}

TEST_CASE("design errors found after elaboration are reported", "[compiler]") {
  Sandbox s("design-errors");
  s.copy("counter.sv");
  s.copy("hier_top.sv");
  const std::string sources = R"("sources": [{"path": "counter.sv"}, {"path": "hier_top.sv"}])";
  auto error_of = [&](const std::string& project) {
    s.write("p.ahs.json", project);
    const BuildResult r = s.build();
    REQUIRE_FALSE(r.success);
    const Diagnostic* d = first_error(r);
    REQUIRE(d);
    return d->message;
  };
  CHECK(error_of(R"({"top": "hier_top", "fused": ["hier_top.nope"], )" + sources + "}")
            .find("no instance") != std::string::npos);
  CHECK(error_of(R"({"top": "nope", )" + sources + "}").find("nope") != std::string::npos);
  CHECK(error_of(R"({"top": "hier_top", "sources": [{"path": "hier_top.sv"}]})")
            .find("counter") != std::string::npos);
  s.write("io.sv", "module io (inout wire pad, input logic en); assign pad = en ? 1'b0 : 1'bz; "
                   "endmodule\n");
  CHECK(error_of(R"({"top": "io", "sources": [{"path": "io.sv"}]})").find("inout") !=
        std::string::npos);
}

TEST_CASE("fused subtrees become one library and keep their signal paths", "[compiler]") {
  Sandbox s("fused");
  s.copy("counter.sv");
  s.copy("deep_top.sv");
  const std::string rest =
      R"("top": "deep_top", "sources": [{"path": "counter.sv"}, {"path": "deep_top.sv"}])";
  s.write("p.ahs.json", "{" + rest + "}");
  CHECK(Loaded(s.succeed()).sim.instance_count() == 5);

  s.write("p.ahs.json", "{" + rest + R"(, "fused": ["deep_top.u_x"]})");
  const BuildResult r = s.succeed();
  Loaded d(r);
  CHECK(d.sim.instance_count() == 4);  // u_x swallowed its counter
  CHECK(r.compiled.size() == 1);       // only the fused u_x is new
  const auto signals = d.sim.signals();
  CHECK(std::any_of(signals.begin(), signals.end(), [](const Signal& sig) {
    return sig.path == "deep_top.u_x.u_c.q";
  }));
}

TEST_CASE("parameters of the top module", "[compiler]") {
  Sandbox s("parameters");
  s.copy("counter.sv");
  s.write("p.ahs.json", R"({"top": "counter", "sources": [{"path": "counter.sv"}],
                            "parameters": {"WIDTH": 12}})");
  Loaded d(s.succeed());
  d.tick(3);
  CHECK(d.sim.library(d.root).vtable().ports[d.port("q").port].width == 12);
  CHECK(d.get("q") == 3);
}

TEST_CASE("Verilog instantiates VHDL with generics through named units", "[compiler]") {
  Sandbox s("units");
  s.copy("debounce.vhd");
  s.write("top.sv", R"(module top (input logic clk, input logic din, output logic fast, slow);
    debounce u_fast (.clk(clk), .din(din), .dout(fast));
    debounce_slow u_slow (.clk(clk), .din(din), .dout(slow));
endmodule
)");
  s.write("p.ahs.json", R"({"top": "top",
    "sources": [{"path": "debounce.vhd"}, {"path": "top.sv"}],
    "vhdl_units": [
      {"entity": "debounce"},
      {"entity": "debounce", "name": "debounce_slow", "generics": {"STABLE": 9}}
    ]})");
  Loaded d(s.succeed());
  d.set("din", 1);
  d.tick(4);
  CHECK(d.get("fast") == 1);
  CHECK(d.get("slow") == 0);
  d.tick(5);
  CHECK(d.get("slow") == 1);
}

TEST_CASE("Verilog gives parameters to a VHDL entity", "[compiler]") {
  Sandbox s("vhdl_parameters");
  // The generics have no defaults, are of several types and size the ports.
  s.write("acc.vhd", R"(library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity acc is
  generic (STEP : integer; START : std_logic_vector(7 downto 0); N : natural := 8;
           NEG : boolean := false; TAG : string := "none");
  port (clk : in std_logic; en : in std_logic;
        q : out std_logic_vector(N - 1 downto 0));
end entity;
architecture rtl of acc is
  signal r : unsigned(N - 1 downto 0) := resize(unsigned(START), N);
begin
  process (clk) begin
    if rising_edge(clk) then
      if en = '1' then
        if NEG then r <= r - to_unsigned(STEP, N); else r <= r + to_unsigned(STEP, N); end if;
      end if;
    end if;
  end process;
  q <= std_logic_vector(r);
end architecture;
)");
  s.write("top.sv", R"(module stage #(parameter STEP = 1, parameter [7:0] START = 8'd0)
    (input logic clk, en, output logic [7:0] q);
  acc #(STEP, START) u (.clk(clk), .en(en), .q(q));
endmodule

module top (input logic clk, en, output logic [7:0] a, b, c, output logic [3:0] w);
  localparam OFFSET = 10;
  // Parameters from constants, from another module, from generate and by name.
  acc #(.STEP(3), .START(8'd1)) u_a (.clk(clk), .en(en), .q(a));
  stage #(.STEP(OFFSET + 2), .START(8'd100)) u_b (.clk(clk), .en(en), .q(b));
  acc #(.STEP(1), .START(8'd200), .NEG(1), .N(8), .TAG("down")) u_c (clk, en, c);
  for (genvar i = 0; i < 1; i++) begin : g
    acc #(.STEP(5), .START(8'd9), .N(4)) u_w (.clk(clk), .en(en), .q(w));
  end
endmodule
)");
  s.write("p.ahs.json", R"({"top": "top",
    "sources": [{"path": "acc.vhd"}, {"path": "top.sv"}]})");
  Loaded d(s.succeed());
  d.set("en", 1);
  CHECK(d.get("a") == 1);
  CHECK(d.get("b") == 100);
  CHECK(d.get("c") == 200);
  CHECK(d.get("w") == 9);
  d.tick(3);
  CHECK(d.get("a") == 1 + 3 * 3);
  CHECK(d.get("b") == 100 + 3 * 12);
  CHECK(d.get("c") == 200 - 3);
  CHECK(d.get("w") == (9 + 3 * 5) % 16);

  // A change of one instance's parameter changes only that one, and the unit is
  // elaborated only once for equal parameters.
  s.replace("top.sv", ".STEP(3), .START(8'd1)", ".STEP(4), .START(8'd1)");
  Loaded e(s.succeed());
  e.set("en", 1);
  e.tick(2);
  CHECK(e.get("a") == 1 + 2 * 4);
  CHECK(e.get("c") == 200 - 2);
}

TEST_CASE("positional connections to a VHDL entity follow its declaration", "[compiler]") {
  Sandbox s("vhdl_positional");
  // An output between inputs: GHDL itself puts the outputs after the inputs.
  s.write("mix.vhd", R"(library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity mix is
  port (a : in std_logic_vector(7 downto 0);
        sum : out std_logic_vector(7 downto 0);
        b : in std_logic_vector(7 downto 0);
        diff : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of mix is
begin
  sum <= std_logic_vector(unsigned(a) + unsigned(b));
  diff <= std_logic_vector(unsigned(a) - unsigned(b));
end architecture;
)");
  s.write("top.sv", R"(module top (input logic [7:0] x, y, output logic [7:0] s, d);
  mix u (x, s, y, d);
endmodule
)");
  s.write("p.ahs.json", R"({"top": "top", "sources": [{"path": "mix.vhd"}, {"path": "top.sv"}]})");
  Loaded l(s.succeed());
  l.set("x", 9);
  l.set("y", 4);
  l.sim.settle();
  CHECK(l.get("s") == 13);
  CHECK(l.get("d") == 5);
}

TEST_CASE("a VHDL entity with generics that Verilog cannot set is explained", "[compiler]") {
  Sandbox s("vhdl_parameters_bad");
  s.write("rec.vhd", R"(library ieee;
use ieee.std_logic_1164.all;
entity rec is
  generic (SCALE : real);
  port (clk : in std_logic; q : out std_logic);
end entity;
architecture a of rec is begin q <= clk; end architecture;
)");
  s.write("top.sv", R"(module top (input logic clk, output logic q);
  rec #(.SCALE(1)) u (.clk(clk), .q(q));
endmodule
)");
  s.write("p.ahs.json", R"({"top": "top",
    "sources": [{"path": "rec.vhd"}, {"path": "top.sv"}]})");
  const BuildResult r = s.build();
  CHECK_FALSE(r.success);
  REQUIRE_FALSE(r.diagnostics.empty());
  CHECK(r.diagnostics.front().message.find("vhdl_units") != std::string::npos);
}

TEST_CASE("nets written to in procedural code work as in other tools", "[compiler]") {
  Sandbox s("net_promotion");
  // Valid in Verilog-2001 tools such as Quartus, rejected by the standard-following frontend.
  s.write("lax.sv", R"(module lax (input logic clk, input logic [3:0] a,
                   output [3:0] sum, output wire [3:0] twice, output [3:0] count);
  wire [3:0] mid;
  always_comb begin
    mid = a + 4'd1;
  end
  always_comb twice = a << 1;
  always @(posedge clk) count <= count + a;
  assign sum = mid;
endmodule
)");
  s.write("p.ahs.json", R"({"top": "lax", "sources": [{"path": "lax.sv"}]})");
  Loaded d(s.succeed());
  d.set("a", 3);
  d.sim.settle();
  CHECK(d.get("sum") == 4);
  CHECK(d.get("twice") == 6);
  d.tick(2);
  CHECK(d.get("count") == 6);
}

TEST_CASE("buses with tri-state drivers and pulls", "[compiler]") {
  Sandbox s("tristate");
  s.write("bus.sv", R"(// "inout" for what is an output (o) and for what is an input (x), as Quartus allows
module drv (input enable, input [3:0] v, inout [3:0] o, output flag);
  assign o = enable ? v : 4'hZ;
  assign flag = enable ? 1'b0 : 1'bz;
endmodule

module rd (inout [3:0] x, output [3:0] y);
  assign y = x;
endmodule

module top (input [1:0] sel, input [3:0] a, b, output [3:0] r, output f, output [3:0] r1,
            output [3:0] r2);
  tri0 [3:0] bus;     // pulled down
  tri1 flagnet;       // pulled up
  tri1 [3:0] hi;
  drv d0 (.enable(sel[0]), .v(a), .o(bus), .flag(flagnet));
  drv d1 (.enable(sel[1]), .v(b), .o(bus), .flag(flagnet));
  drv d2 (.enable(sel[1]), .v(4'h5), .o(hi), .flag());
  assign r = bus;
  assign f = flagnet;
  assign r1 = hi;
  rd reader (.x(hi), .y(r2));
endmodule
)");
  s.write("p.ahs.json", R"({"top": "top", "sources": [{"path": "bus.sv"}]})");
  Loaded d(s.succeed());
  auto look = [&](unsigned sel) {
    d.set("sel", sel);
    d.set("a", 0xA);
    d.set("b", 0x3);
    d.sim.settle();
  };
  look(0);  // nobody drives: the pulls
  CHECK(d.get("r") == 0x0);
  CHECK(d.get("f") == 1);
  CHECK(d.get("r1") == 0xF);
  look(1);  // d0 only
  CHECK(d.get("r") == 0xA);
  CHECK(d.get("f") == 0);  // driven low
  CHECK(d.get("r1") == 0xF);
  look(2);  // d1 and d2
  CHECK(d.get("r") == 0x3);
  CHECK(d.get("f") == 0);
  CHECK(d.get("r1") == 0x5);
  CHECK(d.get("r2") == 0x5);  // what an inout "input" sees
}

TEST_CASE("a VHDL hierarchy with generics and a second library", "[compiler]") {
  Sandbox s("vhdl");
  s.write("lib/cnt.vhd", R"(library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity cnt is
  generic (N : positive := 4);
  port (clk : in std_logic; q : out std_logic_vector(N - 1 downto 0));
end entity;
architecture rtl of cnt is
  signal c : unsigned(N - 1 downto 0) := (others => '0');
begin
  process (clk) begin
    if rising_edge(clk) then c <= c + 1; end if;
  end process;
  q <= std_logic_vector(c);
end architecture;
)");
  s.write("pair.vhd", R"(library ieee;
use ieee.std_logic_1164.all;
library parts;
entity pair is
  generic (W : positive := 8);
  port (clk : in std_logic;
        a, b : out std_logic_vector(3 downto 0);
        w_out : out std_logic_vector(W - 1 downto 0));
end entity;
architecture rtl of pair is
begin
  u0 : entity parts.cnt port map (clk => clk, q => a);
  u1 : entity parts.cnt port map (clk => clk, q => b);
  u2 : entity parts.cnt generic map (N => W) port map (clk => clk, q => w_out);
end architecture;
)");
  s.write("p.ahs.json", R"({"top": "pair", "parameters": {"W": 10}, "sources": [
    {"path": "lib/cnt.vhd", "library": "parts"}, {"path": "pair.vhd"}]})");
  const BuildResult r = s.succeed();
  CHECK(r.compiled.size() == 3);  // pair and two widths of cnt
  Loaded d(r);
  CHECK(d.sim.instance_count() == 4);
  d.tick(20);
  CHECK(d.get("a") == 4);
  CHECK(d.get("b") == 4);
  CHECK(d.get("w_out") == 20);
}

TEST_CASE("generate blocks and a source directory with a space", "[compiler]") {
  Sandbox s("generate");
  fs::create_directories(s.dir / "my sources");
  fs::copy_file(fs::path(HDL_DIR) / "counter.sv", s.dir / "my sources/counter.sv");
  s.write("my sources/top.sv", R"(module top (input logic clk, output logic [11:0] q);
    for (genvar i = 0; i < 3; i++) begin : g
        counter #(.WIDTH(4)) u (.clk(clk), .rst(1'b0), .q(q[4*i +: 4]));
    end
endmodule
)");
  s.write("p.ahs.json", R"({"top": "top", "sources": [
    {"path": "my sources/counter.sv"}, {"path": "my sources/top.sv"}]})");
  const BuildResult r = s.succeed();
  CHECK(r.compiled.size() == 2);
  Loaded d(r);
  CHECK(d.sim.find_instance("top.g[1].u"));
  d.tick(5);
  CHECK(d.get("q") == 0x555);
}

TEST_CASE("messages and assertions of a design reach the host", "[compiler]") {
  Sandbox s("both edges messages");
  // Included file and $readmemh next to a source that is rewritten.
  s.write("rtl/limit.svh", "`define LIMIT 4\n");
  s.write("rtl/start.hex", "2\n");
  s.write("rtl/talker.sv", R"(`include "limit.svh"
module talker (input logic clk, output logic [3:0] n);
  logic [3:0] start [0:0];
  initial $readmemh("start.hex", start);
  initial n = 0;
  always @(posedge clk or negedge clk) begin
    n <= n + 1;
    $display("n=%0d from %0d", n, start[0]);
    assert (n < `LIMIT) else $error("too big");
  end
endmodule
)");
  s.write("rtl/top.sv", R"(module top (input logic clk, output logic [3:0] n, output logic [3:0] m);
  talker u (.clk(clk), .n(n));
  // Settles across the boundary in several evaluations: still printed once.
  logic [3:0] copy;
  passer p (.in(n), .out(copy));
  always @(posedge clk) begin m <= copy; $display("top %0d", copy); end
endmodule
module passer (input logic [3:0] in, output logic [3:0] out);
  assign out = in;
endmodule
)");
  s.write("p.ahs.json", R"({"top": "top",
    "sources": [{"path": "rtl/talker.sv"}, {"path": "rtl/top.sv"}]})");
  Loaded d(s.succeed());
  std::vector<Message> messages;
  d.sim.on_message([&](const Message& m) { messages.push_back(m); });
  d.tick(3);  // six edges, three of them rising
  auto count = [&](const std::string& instance, bool assertion) {
    return std::count_if(messages.begin(), messages.end(), [&](const Message& m) {
      return m.instance == instance && m.assertion == assertion;
    });
  };
  CHECK(d.get("n") == 5);  // the first tick starts with the clock already low
  CHECK(count("top.u", false) == 5);
  CHECK(count("top", false) == 3);
  CHECK(count("top.u", true) == 1);  // n == 4; the simulation went on
  const auto first = std::find_if(messages.begin(), messages.end(), [](const Message& m) {
    return m.instance == "top.u";
  });
  REQUIRE(first != messages.end());
  CHECK(first->text == "n=0 from 2\n");
}

TEST_CASE("errors in a rewritten source point into the original", "[compiler]") {
  Sandbox s("both edges error");
  s.write("m.sv",
          "module m (input logic clk, output logic q);\n"
          "  always @(posedge clk or negedge clk) q <= ~q;\n"
          "  assign q2 = nothing;\n"
          "endmodule\n");
  s.write("p.ahs.json", R"({"top": "m", "sources": [{"path": "m.sv"}]})");
  const BuildResult r = s.build();
  CHECK_FALSE(r.success);
  const Diagnostic* d = first_error(r);
  REQUIRE(d);
  CHECK(d->file == s.dir / "m.sv");
  CHECK(d->line == 3);
}

TEST_CASE("a VHDL process on both edges is explained", "[compiler]") {
  Sandbox s("vhdl both edges");
  s.write("v.vhd", R"(library ieee;
use ieee.std_logic_1164.all;
entity v is port (clk, a, b : in std_logic; q : out std_logic); end entity;
architecture r of v is signal c : std_logic := '0'; begin
  process (clk) begin
    if rising_edge(clk) then c <= a; elsif falling_edge(clk) then c <= b; end if;
  end process;
  q <= c;
end architecture;
)");
  s.write("p.ahs.json", R"({"top": "v", "sources": [{"path": "v.vhd"}]})");
  const BuildResult r = s.build();
  CHECK_FALSE(r.success);
  const Diagnostic* d = first_error(r);
  REQUIRE(d);
  CHECK(d->message.find("another for falling_edge") != std::string::npos);
}

TEST_CASE("a cancelled build leaves nothing half done", "[compiler]") {
  const Sandbox s = mixed_sandbox();
  const BuildSettings settings = load_build_settings(s.dir / "p.ahs.json");
  std::stop_source stop;
  BuildOptions options;
  options.stop = stop.get_token();
  // Cancel as soon as compilation begins.
  options.progress = [&](const Progress& p) {
    if (p.stage == "compile") stop.request_stop();
  };
  const BuildResult cancelled = ahs::build(settings, Toolchain::detect(), options);
  CHECK(cancelled.cancelled);
  CHECK_FALSE(cancelled.success);
  CHECK_FALSE(fs::exists(s.dir / ".cache/design.json"));
  const BuildResult r = s.succeed();
  CHECK(Loaded(r).sim.instance_count() == 4);
}
