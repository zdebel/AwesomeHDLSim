# Project file (`*.ahs.json`)

JSON; `//` comments are allowed. Relative paths start at the project file's directory.

```jsonc
{
  "name": "demo",
  "top": "top",                          // module or VHDL entity

  // --- read by the compiler ---
  "sources": [
    { "path": "rtl/top.sv" },            // "lang": "sv" | "verilog" | "vhdl", else by extension
    { "path": "rtl/pkg.vhd", "library": "parts", "std": "08" },
    { "path": "rtl/uart.vhd" }           // VHDL files in analysis order
  ],
  "include_dirs": ["include"],
  "defines": { "FAST": true },
  "parameters": { "WIDTH": 12 },         // parameters or generics of the top module
  "fused": ["top.cpu"],                  // subtrees flattened into one library
  "vhdl_units": [                        // VHDL entities that Verilog instantiates
    { "entity": "uart" },
    { "entity": "uart", "name": "uart_fast", "generics": { "DIVIDER": 4 } }
  ],
  "dependencies": ["data/table.bin"],    // extra files whose change must trigger a rebuild

  // --- read by the engine ---
  "board": {
    "components": [
      { "id": "clk0", "type": "clock", "params": { "freq_hz": 50000000, "duty": 0.5, "phase": "0ns" } },
      { "id": "rst0", "type": "reset", "params": { "duration": "100ns", "active_low": false } }
    ],
    "wires": [
      { "from": "clk0.out", "to": "top.clk" },
      { "from": "sw0.out", "to": "top.mode[2]" },       // one bit of an input
      { "from": "top.leds[7:4]", "to": "led0.in" }      // part of an output
    ]
  },
  "trace": ["top.*"]                     // default signals for ahs-run --vcd
}
```

## Board wires

A wire goes from an output (of a component or of the top module) to an input (of a component or
of the top module); widths must match. `name.port[high:low]` or `name.port[bit]` selects bits.
Each input bit has at most one driver. The top module cannot be wired to itself on the board.
Components and their parameters are listed in the README. The GUI keeps the positions of the
blocks under `"layout": { "board": { ... } }`.

## Mixing languages

- The top may be Verilog/SystemVerilog with VHDL entities below it, or VHDL with VHDL only.
  A VHDL top with Verilog children is not supported.
- Without `vhdl_units`, every entity whose name appears in the Verilog code is made available
  under its declared name.
- Verilog cannot override VHDL generics. Give each set of generics its own `name` in
  `vhdl_units` and instantiate that name.

## Both clock edges (DDR)

All of these work:

- separate `posedge` and `negedge` (`rising_edge` / `falling_edge`) processes, if needed
  joined by a multiplexer on the clock;
- one SystemVerilog process on both edges, `always @(edge clk)` or
  `always @(posedge clk or negedge clk)`, with registers, memory writes, `$display` and
  assertions, also with an asynchronous set or reset (`... or posedge rst`).

Not possible: a single VHDL process on both edges. GHDL cannot synthesize it; use one
process per edge.

A file that writes `posedge x or negedge x` is compiled from a rewritten copy in the build
cache. An `include` that leaves the file's directory (`"../x.svh"`) may then not be found:
add its directory to `include_dirs` or write `@(edge x)`.

The simulation has no delays. A register that samples logic using its own clock as data
(such as a DDR output multiplexer) sees the clock already changed; event-driven simulators
such as Icarus Verilog do the same, hardware does not.

## Messages of the design

`$display`, `$write` and failed assertions appear in the log of the application and in the
output of `ahs-run`, with the simulation time and instance. A failed assertion does not stop
the simulation. `$time` inside a message reads 0. The text of an assertion's `else $error(...)`
branch does not appear, and the report does not say which assertion of the instance failed.

## Limits

- Hierarchical references into another module (`u_sub.signal`) are rejected: modules are
  compiled separately.
- `inout` ports and tri-state logic are not supported.
- Names of source files must not contain spaces or other special characters; directory
  names may.
- `fused` names instances, but the flattening applies to their module. Where one module
  serves several instances (VHDL), all of them are flattened.

## Build cache

`ahs-run --build` writes to `.cache/` next to the project (change with `--cache`). A build
with unchanged inputs runs no tool. Otherwise the design is elaborated again and only the
modules whose generated code changed are compiled.

Inputs are the sources, every existing file named by a string literal in them (includes,
`$readmemh` files, VHDL file names), and `dependencies`. A file whose name is assembled at
elaboration time must be listed in `dependencies`.

Old libraries are never removed; delete the directory to reclaim space.
