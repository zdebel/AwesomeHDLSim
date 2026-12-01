# A behavioral backend: why, and what to find out first

Status: experiments on the branch `behavioral-backend`. The pipeline that came before is kept
at the tag `yosys-cxxrtl-final`.

## What exists

HDL is turned into a word-level netlist by Yosys (the frontend slang for Verilog and
SystemVerilog, the GHDL plugin for VHDL) and run as one CXXRTL library per module under the
engine in `core/`. After `proc` an `always` block is no longer a procedure but a network of
`$add`, `$mux`, `$dff` and memories, all of which are evaluated at every step; both branches of
an `if` are computed.

## Why look elsewhere

Most of the work of getting a real design (NES_MiSTer: Verilog, SystemVerilog and VHDL, a
hundred mappers, Quartus idioms) through was the consequence of this one choice:

- The frontend follows the standard and refuses what other tools accept. Four kinds of source
  had to be rewritten after the fact: a `wire` written in an `always` block, a variable written
  with both `=` and `<=`, a `ramstyle` memory, `tri0`/`tri1` nets.
- Two states and one driver per net: tri-state buses and `inout` ports had to be lowered into
  logic by a pass of our own (`compiler/src/tristate.cpp`).
- VHDL enters through a second frontend. Verilog cannot hand it parameters, so a two-step
  elaboration with stubs was built (`vhdl_interface.cpp`). GHDL keeps the options `-g` between
  commands, does not keep the order of the ports (a positional connection was wrong), and does
  not tell the cases of names apart.
- Every instance is evaluated at every step, so the logic of all mappers runs while one is
  selected. Fixing the mapper in the generated bench cut the build from over 30 minutes to 4
  and made it much faster; that is a trick, not a design.
- Delays, `initial` blocks with timing, `$display` order, tasks and functions with state have
  no place in a netlist. "The simulation has no delays" is documented.

Measured here, for reference (the numbers of the old pipeline):

| design | clocks per second (real time) | build |
|---|---|---|
| `examples/sprites` (65C02 + TMS9918, fused) | about 1.8 million | seconds |
| NES_MiSTer core (fused, mapper fixed) | about 95 thousand | 4 minutes |

A frame of the NES needs about 360,000 master clocks, hence 4 frames a second of simulated time.
The code generator was not tuned or profiled; a part of the gap may be options.

## The idea

Translate the code as written: variables hold values, statements run when their process wakes,
arithmetic is arithmetic, a branch not taken costs nothing. This is what Verilator and Icarus
do.

## Requirements

- SystemVerilog, Verilog **and VHDL**, mixed in one hierarchy with generics and parameters in
  both directions. Real projects use all three at once.
- The engine, the components, the GUI and the tests stay. A backend produces libraries with
  the interface of `sdk/include/awesomehdlsim/ahs_module.h`; what is below it may change.
- Introspection stays: any signal can be probed, memories are viewed and filled, the schematic
  can be drawn, a design can be stepped by clock edges.

## Experiments, in this order

Each has a criterion; one that fails is dropped.

1. **A baseline with Verilator** (it is in the OSS CAD Suite). Build the SystemVerilog
   examples and then the NES core with Verilator alone and measure speed and build time.
   Passes if the NES shows the title screen of a cartridge. Shows what is lost today and which
   of the workarounds above disappear. Verilator takes no VHDL: where the NES needs it
   (T65, savestates) it is replaced for this experiment only, and says so.
2. **VHDL.** (a) `ghdl --synth` to Verilog, then Verilator. (b) The native LLVM backend of
   GHDL as a shared library with an interface of our own. Passes if the T65 runs a test
   program, with generics.
3. **Mixed hierarchies.** Verilog above VHDL and the other way round, generics, positional
   ports, names in any case. Passes if the mixed projects of `tests/e2e` build and run
   unchanged.
4. **The module ABI.** Whether "a module is a library" survives (Verilator's hierarchical
   mode against flattening) and what introspection costs in speed.

## Log

### Experiment 1: Verilator alone (done)

Verilator 5.055 from the OSS CAD Suite, `-O3`, no tracing, a bare C++ loop as the driver. The
old numbers are from `ahs-run` without tracing, so they include the engine and the components
of the board (VGA, buttons); the gap is therefore not that of the two backends alone.

| | old pipeline | Verilator |
|---|---|---|
| `examples/sprites` build | 7.6 s | 5.5 s |
| `examples/sprites` speed | 2.0 million clocks/s | 9.5 million clocks/s (4.7x) |
| NES build | 247 s | 10.6 s (23x) |
| NES speed (800 ms of the Mario title screen) | 0.095 million clocks/s | 0.42 to 0.47 million clocks/s (4.4x to 4.9x) |

- The picture of the NES is the same, pixel for pixel (the same count of every color). The
  vsync of `sprites` comes every 210,000 clocks, as it should.
- The gain in speed is about four to five times, not the order of magnitude that was guessed
  before measuring. `-march=native` and `--flatten` changed nothing. Verilator warns of 55
  `UNOPTFLAT`: combinational paths that loop through the hierarchy, which the NES core has.
- The gain in build time is the larger one.
- Nothing was profiled; the old pipeline was not tuned either.

What Verilator did **not** need, and the old pipeline did: lowering of tri-state buses
(`tri0`, `tri1`, `'z` driven by a hundred modules; Verilator took them as they are), the
rewriting of `=` and `<=` in one process, of `ramstyle`, of `inout` ports driven inside a
module. What it needed instead:

- `-Wno-USEBEFOREDECL -Wno-PROCASSWIRE`, the same two Quartus habits that slang refused;
- `inout [1:0] sys_type` of the PPU made an `input` (an error here, `ASSIGNIN`);
- **VHDL**, which it does not read. `ghdl --synth --out=verilog` turned the T65, `savestates`
  and `statemanager` into Verilog in seconds. The same troubles as before showed up: the
  names of the ports keep the case of the declaration (`Res_n`, the instance says `.res_n`),
  a VHDL signal called `break` is a keyword in SystemVerilog, and Verilog cannot give the
  generics of `statemanager` (they are fixed with `-g` when the VHDL is synthesized and the
  `#(...)` is removed) or those of `eReg_SavestateV`, which is instantiated a hundred times
  with other values. The latter was written once more as a Verilog module with parameters
  (a faithful copy of the VHDL). The VRC7 sound chip is a silent stand-in, as before.
- a quirk: a source named with a relative path is also looked for in the `-I` directories,
  and found there instead of the patched copy next to the build.

Reproduce: `~/nes-sim/verilator/nes/build.sh -Wno-USEBEFOREDECL -Wno-PROCASSWIRE`, then
`obj_dir/sim 800 shot.ppm`; for `sprites`, the same with `verilator --cc --exe --build`.

Conclusion: the criterion is met (the title screen). Verilator is clearly better at what the
experiment measured (build time most of all) and needs far fewer repairs of the source for the
Verilog side. It does not solve the mixed-language problem: that came back in the same four
forms, and is what experiments 2 and 3 are for.
