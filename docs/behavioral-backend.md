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

(to be filled in as the experiments are done)
