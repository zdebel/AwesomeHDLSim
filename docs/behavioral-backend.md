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

### Experiment 1b: where the time goes (done)

The NES at 800 ms of simulated time, one thread, the same Mario title screen, which was
compared byte for byte every time:

| | time | clocks/s | against the old pipeline |
|---|---|---|---|
| old pipeline (CXXRTL, `-O2`) | 196 s | 0.095 million | 1x |
| Verilator, as first built | 40.9 s | 0.42 million | 4.8x |
| + the always block of `cart.sv:2517` split in two | 25.8 s | 0.67 million | 7.6x |
| + C++ profile guided optimization (GCC) | 18.2 s | 0.94 million | 10.8x |

What was found, in the order it was found:

- **Verilator compiles with `-Os`** (`OPT_FAST = -Os` in `verilated.mk`), and `-CFLAGS -O3` is
  overridden by it; `OPT_FAST` has to be given with `-MAKEFLAGS`. With `-O2`, `-O3` or
  `-march=native` the speed did not change, so the model is bound by the amount of work, not
  by what the compiler does with it. (The old pipeline already compiles with `-O2`.)
- **One false loop.** All 55 `UNOPTFLAT` warnings are one loop: `me` (the one-hot choice of
  the mapper, a function of `flags` alone) is computed in the same `always @*` as
  `prg_conflict`, which comes from the bus `flags_out_b`, which depends on `me`. At the
  granularity of the block that is a loop; at that of the signals it is not. Verilator then
  repeats a part of the evaluation until it settles (4 trigger evaluations per clock instead of
  2). Giving `me` an `always @*` of its own removed it and gained 50 to 60 percent. The
  warning names the block; the repair is one line, but it is a change of the source.
- **After that the profile is flat.** No function stands out; about a thousand small blocks
  `always @(posedge clk)` run at every master clock (the PPU enables every fourth, the CPU
  every twelfth, but the blocks are evaluated all the same) and one large function,
  `eval_body__nba`. The rest of the time is the sheer number of them.
- **Profile guided optimization** gave 30 percent: build with `-fprofile-generate`, run
  100 ms, build again with `-fprofile-use`. It means a build in two steps.

What this says for the architecture:

- A Verilator backend is about **ten times faster on this design and builds twenty times
  faster**, and the Verilog side needs far fewer repairs. The NES would run at about 11
  frames per second of simulated time per second of real time, not at 60: the core has about
  360,000 clocks to the frame, and no tool here comes close to 21 million a second on one
  thread.
- A false loop of this kind decides a part of the speed and is invisible to the user; a
  backend should show the warning, and perhaps repair such blocks itself.
- Not tried: threads (the design has one clock domain, and the loop of `UNOPTFLAT` kind
  would limit it), cutting the clock-enable structure, and any tuning of the old pipeline
  other than its flags. A part of the gap to the old pipeline may be that CXXRTL evaluates
  every cell, with no notion of a branch not taken.

### Experiment 2: VHDL (done)

**(a) `ghdl --synth --out=verilog` and Verilator: works.** The prototype is
`experiments/vhdl_bridge/bridge.py`. For every VHDL entity that Verilog instantiates it writes
a Verilog module of the same name, with the parameters and the ports as the Verilog code
uses them, and the Verilog sources are not touched:

1. Stand-ins (empty modules with the parameters and ports of the entities) go in the place of
   the entities and Verilator elaborates the design with `--json-only`. Its output names every
   specialization with the exact values of the parameters (`Adr 32'h3`, `def 64'h9`), also
   those that come from `generate` loops, from localparams and from parameters of the module
   around. So the first step needs neither Yosys nor slang.
2. GHDL synthesizes the entity once for every distinct set (`-gAdr=3 -gdef=...`).
3. The module of the entity chooses among them with `generate if (Adr == 3 && def == ...)`.
   It takes the ports in the order of the declaration and the names in the spelling of the
   Verilog code, which settles the case of the names and the positional connections. Names
   that are keywords in SystemVerilog (`break`) are renamed in the output of GHDL.

Result on the NES core, with no hand written module in place of any VHDL (the T65, the
savestates, `statemanager`, and `eReg_SavestateV` in 27 sets of generics): the bridge runs in
3.4 s, Verilator builds without an error or a warning, and the picture of the Mario title
screen is the same, byte for byte, as with the hand written replacements. The original
`nes.v` is used, with `statemanager #(58720256, 33554432)`.

What it does not do, and what is open:

- Only VHDL that GHDL can synthesize. `wait for`, `after`, `textio`, protected types, anything
  that makes a testbench is out. For that VHDL the way is another simulator in its own
  process (see (b)), at the cost of speed.
- The prototype has the generics of the entities in its configuration. A real one reads them
  from the VHDL (the parser of `compiler/src/vhdl_interface.cpp` does it, with the types that
  Verilog can set) and must take care of a port whose width depends on a generic: the
  interface of the stand-in comes from a synthesis with zero generics.
- Types of generics beyond integer, vector and boolean (strings, enumerations, real).
- The direction VHDL above Verilog is not tried (experiment 3).
- The renaming of keywords is a regular expression over the text of GHDL, not a parse.

**(b) The native LLVM backend of GHDL as a library: not pursued.** GHDL 7.0-dev with LLVM
elaborates a design into a program of its own, linked with its runtime and its scheduler
(`libgrt`), not into a module with an `eval` and a `commit`. The VPI/VHPI interface lets a
plugin into that scheduler only in callbacks, which is how cocotb drives GHDL, so every value
that crosses the boundary needs a hand-over between two threads or processes at every delta.
At a clock of 21 MHz that cannot compete with the bridge. The cost was not measured; this is
a reading of the interface, not a result. It stays an option for VHDL that cannot be
synthesized.

### Experiment 3: mixed hierarchies (done)

`experiments/vhdl_bridge/run_mixed.py` builds seven designs with the bridge and Verilator
alone and runs them with a C++ driver. A to E are the designs of the end to end tests of the
compiler, with the same sources and the same functional checks (not the checks that count
compiled libraries or time a rebuild: those belong to the old pipeline). F1 and F2 are new.

| | design | |
|---|---|---|
| A | Verilog above a VHDL `debounce` and an SV `counter`, with an `include` and a `$readmemh` | passes |
| B | the same entity twice, once with its default generic and once with `#(.STABLE(9))` | passes |
| C | generics of every kind (integer, vector, boolean, string), from constants, `generate`, a module around, by name and by position; a port whose width is a generic | passes |
| D | positional ports of an entity whose outputs are between its inputs | passes |
| E | a VHDL top with generics (`W=10`) and a second library | passes |
| F1 | a VHDL top over a Verilog module (a component), names in another case | passes |
| F2 | Verilog above VHDL above Verilog, the VHDL entity in two widths | passes |

Each takes about 5 s from the sources to a run. The NES still gives the same picture after
the changes made on the way.

What it took, and what it showed:

- **A fixpoint.** A VHDL entity inside a Verilog module that is inside a VHDL entity is not
  seen by the first elaboration. Where no synthesis is known yet, the module of the entity
  instantiates an empty `<entity>_probe` whose parameters Verilator reports; this is repeated
  until nothing new turns up (two rounds for the NES, one for the small designs).
- **Verilator escapes names.** A double underscore in a name becomes `___05F` in the tree, and
  string constants come with escaped quotes. Both made the first versions find nothing, and
  the empty modules were built without a word: the `$error` of the branch for "no synthesis
  of this entity for these parameters" is only a warning (`USERERROR`) unless it is made an
  error with `-Werror-USERERROR`. A real tool must.
- **VHDL above Verilog works with a component.** GHDL leaves an instance of a component that
  has no entity as an instance of a module of that name, with the generic map as parameters.
  The names of the module, its ports and its parameters have to be put into the spelling of
  the Verilog module, because VHDL does not tell the cases apart; the bridge does that on the
  synthesized text.
- **VHDL above Verilog does not work with a direct instantiation** (`entity work.vcounter`):
  GHDL wants an entity with an architecture. An empty architecture gives a module whose name
  carries the generics in a form that cannot be undone (large values become a hash). It is
  not supported; a component declaration, which is what Quartus and others ask for, is.
- **A Verilog module has one spelling of its ports.** The bridge takes the first one that the
  Verilog code uses for an entity; an instance that spells them otherwise fails with a clear
  message from Verilator. That is as it should be for Verilog, not for the VHDL entity.
- The interface of every entity comes from the parser of the compiler
  (`experiments/vhdl_bridge/interface.cpp` is a small program around it), which also leaves
  out ports of types that Verilog cannot say if nobody connects them by name (the record
  port of the T65).

Not covered: the build with the project file of the engine (the bridge is a script, with its
own configuration), incremental builds and a cache, mapping an error to the source line of
the VHDL, `fused` subtrees, and whatever a Verilog `inout` or a record port would need.


### Experiment 4: a module is still a library (done)

Question: does the module ABI (`ahs_module.h`) survive a model made by Verilator, and what does
looking inside cost? `experiments/verilator_module/make_module.py` reads the ports from the
header of a Verilator model (`V<model>.h`), writes the `ahs_get_module()` around it and links
`.so` with the model and the Verilator runtime. `eval` copies the port buffers in, calls
`model->eval()`, copies the outputs back; `commit` has nothing to do, because the model settles
its own registers inside one `eval()`.

- **The unmodified engine loads it.** The sprites computer as a Verilator library in place of
  the CXXRTL one: the 7 ports are identical over 60 ms of simulated time (VCD compared
  line by line), the board (buttons, LEDs, VGA) is none the wiser.
- **Speed through the engine (sprites).** 2.77 against 1.79 M clk/s with the board, 4.4 against
  2.95 clock-only. Not the 3.5x of the bare models: the engine costs ~60 ns per step, the
  board is ~37% of what is left. A small design is limited by the engine and the board, a
  big one (the NES) by the model.
- **What looking inside costs.** `--public-flat-rw` makes every variable visible and the model
  slow: sprites 11.8 -> 6.15 M clk/s (1.9x), the NES 0.50 -> 0.02 M clk/s (25x). A selective
  `.vlt` (`public_flat_rw -module M -var V`) for the memories and the registers one wants costs
  nothing measurable (NES 0.62 M clk/s with the memories public). So the viewer must ask
  for what it shows, not for everything, as it would with CXXRTL, where everything is there.
- **The layout of the debug data differed.** The ABI says a memory word is `(width+31)/32`
  chunks of 32 bits; Verilator keeps 8 bits in a byte, 9..16 in two, and so on (and
  `VlUnpacked` is a plain array). ABI **4** adds `word_bytes` to `ahs_debug_item` (0 is the old
  layout, so CXXRTL modules say nothing). The engine has four places that read or write such
  data: `Simulator::read(Signal)`, `Board::write_memory` (ROM images, with the iNES parts),
  the runner's memory snapshots and `Value::from_native`. All four are in this change.
- **Checked end to end.** With `make_module.py --export '^ram$' --export '^rom$'
  --export '^vdp\.vram$' --export '^cpu\.pc$'` the viewer sees the same things in both
  modules: the 16 K RAM, the VRAM and the ROM have the same checksum after 30 ms, `cpu.pc` has
  the same 332 666 lines of VCD over 20 ms. All unit tests pass (94 cases); the two golden e2e
  tests that failed before still do.
- **Not done:** messages (`$display` of a Verilator model goes to stdout; it should go to
  `set_message_handler` through `Verilated::...` printing hooks, or `vl_print` replacement),
  `refresh_debug` (nothing is computed on demand, so it is empty and free), a debug view of
  the signals that Verilator removed or merged (they are not there, which the viewer must
  say), hierarchical instances inside one library (all one `fused` subtree, as now),
  and the schematic, which reads the RTLIL netlist and so needs a netlist from Yosys next
  to the Verilator build.

**Conclusion of the four experiments.** Verilator is 3-5x faster than the old pipeline on
real designs (NES 0.095 -> 0.67..0.94 M clk/s), reads SystemVerilog and Verilog, and VHDL can be
put through it with GHDL and a bridge, in both directions of a mixed hierarchy. The module
ABI needs one small field to carry it. What is left is engineering rather than research:
the bridge into the project build and cache, messages, the schematic's netlist, and the
selection of what is public from what the GUI shows.
