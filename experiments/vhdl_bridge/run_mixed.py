#!/usr/bin/env python3
"""Mixed-language designs through the bridge and Verilator alone, with the checks of the end to
end tests of the compiler (A to E) and two that cover VHDL instantiating Verilog (F1, F2)."""
import json, os, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
HDL = os.path.join(HERE, '..', '..', 'tests', 'hdl')
WORK = os.path.expanduser('~/nes-sim/verilator/exp3')
VERILATOR = os.path.expanduser('~/tools/oss-cad-suite/bin/verilator')
INTERFACE = os.path.join(WORK, 'interface')
read = lambda f: open(os.path.join(HDL, f)).read()
TICK = 't.clk = 0; t.eval(); t.clk = 1; t.eval();'

S = {}
S['A_mixed_design'] = dict(
    files={'debounce.vhd': read('debounce.vhd'), 'counter.sv': read('counter.sv'),
           'include/settings.svh': '`define COUNT_BITS 4\n', 'table.hex': '10\n20\n30\n40\n',
           'system.sv': '''`include "settings.svh"
module system (input logic clk, input logic button, output logic clean,
               output logic [`COUNT_BITS-1:0] a, b, output logic [7:0] word);
    debounce u_debounce (.clk(clk), .din(button), .dout(clean));
    counter #(.WIDTH(`COUNT_BITS)) u_a (.clk(clk), .rst(1'b0), .q(a));
    counter #(.WIDTH(`COUNT_BITS)) u_b (.clk(clk), .rst(clean), .q(b));
    logic [7:0] table_ [0:3];
    initial $readmemh("table.hex", table_);
    assign word = table_[a[1:0]];
endmodule
'''},
    vhdl=['debounce.vhd'], verilog=['counter.sv', 'system.sv'], inc=['include'], top='system',
    entities=['debounce'],
    body='''CHECK(t.word == 0x10); t.button = 1; for (int i = 0; i < 2; ++i) { %s }
    CHECK(t.a == 2); CHECK(t.word == 0x30); CHECK(t.clean == 0);
    for (int i = 0; i < 3; ++i) { %s } CHECK(t.clean == 1);''' % (TICK, TICK))

S['B_generics_overridden'] = dict(
    files={'debounce.vhd': read('debounce.vhd'),
           'top.sv': '''module top (input logic clk, input logic din, output logic fast, slow);
    debounce u_fast (.clk(clk), .din(din), .dout(fast));
    debounce #(.STABLE(9)) u_slow (.clk(clk), .din(din), .dout(slow));
endmodule
'''},
    vhdl=['debounce.vhd'], verilog=['top.sv'], top='top', entities=['debounce'],
    body='''t.din = 1; for (int i = 0; i < 4; ++i) { %s } CHECK(t.fast == 1); CHECK(t.slow == 0);
    for (int i = 0; i < 5; ++i) { %s } CHECK(t.slow == 1);''' % (TICK, TICK))

ACC = '''library ieee;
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
'''
S['C_generics_of_all_kinds'] = dict(
    files={'acc.vhd': ACC, 'top.sv': '''module stage #(parameter STEP = 1, parameter [7:0] START = 8'd0)
    (input logic clk, en, output logic [7:0] q);
  acc #(STEP, START) u (.clk(clk), .en(en), .q(q));
endmodule
module top (input logic clk, en, output logic [7:0] a, b, c, output logic [3:0] w);
  localparam OFFSET = 10;
  acc #(.STEP(3), .START(8'd1)) u_a (.clk(clk), .en(en), .q(a));
  stage #(.STEP(OFFSET + 2), .START(8'd100)) u_b (.clk(clk), .en(en), .q(b));
  acc #(.STEP(1), .START(8'd200), .NEG(1), .N(8), .TAG("down")) u_c (clk, en, c);
  for (genvar i = 0; i < 1; i++) begin : g
    acc #(.STEP(5), .START(8'd9), .N(4)) u_w (.clk(clk), .en(en), .q(w));
  end
endmodule
'''},
    vhdl=['acc.vhd'], verilog=['top.sv'], top='top', entities=['acc'],
    body='''t.en = 1; t.eval(); CHECK(t.a == 1); CHECK(t.b == 100); CHECK(t.c == 200); CHECK(t.w == 9);
    for (int i = 0; i < 3; ++i) { %s }
    CHECK(t.a == 10); CHECK(t.b == 136); CHECK(t.c == 197); CHECK(t.w == (9 + 15) %% 16);''' % TICK)

S['D_positional_ports'] = dict(
    files={'mix.vhd': '''library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity mix is
  port (a : in std_logic_vector(7 downto 0); sum : out std_logic_vector(7 downto 0);
        b : in std_logic_vector(7 downto 0); diff : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of mix is
begin
  sum <= std_logic_vector(unsigned(a) + unsigned(b));
  diff <= std_logic_vector(unsigned(a) - unsigned(b));
end architecture;
''', 'top.sv': '''module top (input logic [7:0] x, y, output logic [7:0] s, d);
  mix u (x, s, y, d);
endmodule
'''},
    vhdl=['mix.vhd'], verilog=['top.sv'], top='top', entities=['mix'],
    body='t.x = 9; t.y = 4; t.eval(); CHECK(t.s == 13); CHECK(t.d == 5);')

S['E_vhdl_top_with_libraries'] = dict(
    files={'lib/cnt.vhd': '''library ieee;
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
''', 'pair.vhd': '''library ieee;
use ieee.std_logic_1164.all;
library parts;
entity pair is
  generic (W : positive := 8);
  port (clk : in std_logic; a, b : out std_logic_vector(3 downto 0);
        w_out : out std_logic_vector(W - 1 downto 0));
end entity;
architecture rtl of pair is
begin
  u0 : entity parts.cnt port map (clk => clk, q => a);
  u1 : entity parts.cnt port map (clk => clk, q => b);
  u2 : entity parts.cnt generic map (N => W) port map (clk => clk, q => w_out);
end architecture;
'''},
    vhdl=['--work=parts', 'lib/cnt.vhd', '--work=work', 'pair.vhd'], verilog=[], top='pair',
    vhdl_top={'entity': 'pair', 'generics': {'W': '10'}},
    body='''for (int i = 0; i < 20; ++i) { %s } CHECK(t.a == 4); CHECK(t.b == 4); CHECK(t.w_out == 20);''' % TICK)

VCOUNTER = '''module vcounter #(parameter WIDTH = 8) (input clk, output reg [WIDTH-1:0] q);
  initial q = 0;
  always @(posedge clk) q <= q + 1'b1;
endmodule
'''
S['F1_vhdl_top_over_verilog'] = dict(
    files={'vcounter.v': VCOUNTER, 'wrap.vhd': '''library ieee;
use ieee.std_logic_1164.all;
entity wrap is
  generic (W : integer := 8);
  port (Clk : in std_logic; Q : out std_logic_vector(W - 1 downto 0));
end entity;
architecture a of wrap is
  component VCounter is
    generic (Width : integer := 8);
    port (CLK : in std_logic; Q : out std_logic_vector(Width - 1 downto 0));
  end component;
begin
  u : VCounter generic map (Width => W) port map (CLK => Clk, Q => Q);
end architecture;
'''},
    vhdl=['wrap.vhd'], verilog=['vcounter.v'], top='wrap',
    vhdl_top={'entity': 'wrap', 'generics': {'W': '6'}},
    body='''t.Clk = 0; t.eval(); for (int i = 0; i < 70; ++i) { t.Clk = 1; t.eval(); t.Clk = 0; t.eval(); }
    CHECK(t.Q == 70 % 64);''')

S['F2_verilog_vhdl_verilog'] = dict(
    files={'vcounter.v': VCOUNTER, 'wrapper.vhd': '''library ieee;
use ieee.std_logic_1164.all;
entity Wrapper is
  generic (W : integer := 8);
  port (Clk : in std_logic; Q : out std_logic_vector(W - 1 downto 0));
end entity;
architecture a of Wrapper is
  component VCounter is
    generic (Width : integer := 8);
    port (CLK : in std_logic; Q : out std_logic_vector(Width - 1 downto 0));
  end component;
begin
  u : VCounter generic map (Width => W) port map (CLK => Clk, Q => Q);
end architecture;
''', 'top.sv': '''module top (input logic clk, output logic [7:0] q8, output logic [3:0] q4);
  wrapper #(.W(8)) u8 (.clk(clk), .q(q8));
  wrapper #(.W(4)) u4 (.clk(clk), .q(q4));
endmodule
'''},
    vhdl=['wrapper.vhd'], verilog=['vcounter.v', 'top.sv'], top='top', entities=['Wrapper'],
    body='''for (int i = 0; i < 20; ++i) { %s } CHECK(t.q8 == 20); CHECK(t.q4 == 20 %% 16);''' % TICK)


def run(cmd, cwd, label):
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if r.returncode != 0:
        return False, '%s failed:\n%s' % (label, (r.stderr + r.stdout)[-1800:])
    return True, r.stdout


def scenario(name, s):
    d = os.path.join(WORK, name)
    subprocess.run(['rm', '-rf', d])
    for f, content in s['files'].items():
        os.makedirs(os.path.dirname(os.path.join(d, f)) or d, exist_ok=True)
        open(os.path.join(d, f), 'w').write(content)
    flags = ['--top-module', s['top'], '-Wno-TIMESCALEMOD'] + ['-I' + os.path.join(d, i) for i in s.get('inc', [])]
    cfg = {'ghdl': {'std': '93', 'flags': ['-fsynopsys'],
                    'files': [x if x.startswith('--') else os.path.join(d, x) for x in s['vhdl']]},
           'verilog': [os.path.join(d, f) for f in s['verilog']], 'verilator': flags,
           'entities': s.get('entities', []), 'interface': INTERFACE}
    if 'vhdl_top' in s:
        cfg['vhdl_top'] = s['vhdl_top']
    json.dump(cfg, open(os.path.join(d, 'bridge.json'), 'w'), indent=1)
    t0 = time.time()
    ok, out = run([sys.executable, os.path.join(HERE, 'bridge.py'), 'bridge.json', 'bridge.v'], d, 'bridge')
    if not ok:
        return False, out, 0
    cpp = '''#include "V%s.h"
#include <cstdio>
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("  FAIL line %%d: %%s\\n", __LINE__, #c); ++failures; } } while (0)
int main() { V%s t; t.eval();
  %s
  return failures; }
''' % (s['top'], s['top'], s['body'])
    open(os.path.join(d, 'main.cpp'), 'w').write(cpp)
    srcs = cfg['verilog'] + ['bridge.v', 'main.cpp']
    ok, out = run([VERILATOR, '--cc', '--exe', '--build', '-j', '0', '-Wno-fatal', '-Werror-USERERROR',
                   '-Wno-lint', '-Wno-style', '-o', 'sim'] + flags + srcs, d, 'verilator')
    if not ok:
        return False, out, 0
    r = subprocess.run(['./obj_dir/sim'], cwd=d, capture_output=True, text=True)
    return r.returncode == 0, r.stdout, time.time() - t0


names = sys.argv[1:] or list(S)
results = []
for n in names:
    ok, out, secs = scenario(n, S[n])
    results.append((n, ok))
    print('%-28s %s  (%.1f s)' % (n, 'passes' if ok else 'FAILS', secs))
    if not ok:
        print(out)
print('\n%d of %d pass' % (sum(ok for _, ok in results), len(results)))
sys.exit(0 if all(ok for _, ok in results) else 1)
