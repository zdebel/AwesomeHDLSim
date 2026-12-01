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
  "ghdl_flags": ["-fsynopsys", "-C"],    // further options of GHDL
  "slang_flags": ["--single-unit"],      // further options of read_slang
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
  "trace": ["top.*"],                    // default signals for ahs-run --vcd

  // --- written by the GUI ---
  "memory_views": [
    { "id": "screen", "source": { "kind": "debug_item", "path": "top.video.vram" },
      "view": { "type": "image", "base": 0, "width": 320, "height": 240,
                "stride_words": 320, "pixel_format": "RGB565", "scale": 2 } }
  ]
}
```

## Board wires

A wire goes from an output (of a component or of the top module) to an input (of a component or
of the top module); widths must match. `name.port[high:low]` or `name.port[bit]` selects bits.
Each input bit has at most one driver. The top module cannot be wired to itself on the board.
Components and their parameters are listed in the README. The GUI keeps the positions of the
blocks under `"layout": { "board": { ... } }`.

## Memory views

`view.type` is `hex`, `ascii`, `bits`, `numbers`, `image` or `text_mode`. `width` is the number
of words per row of a table, of pixels per row of an image, or of characters per row of a text
screen; `height` the rows of an image or screen. Further keys: `signed` (numbers),
`stride_words` (words from one image row to the next, 0 = packed), `pixel_format` (`1bpp`,
`RGB332`, `RGB565`, `RGB888`, `palette8`), `msb_first`, `palette` (a list of `"#rrggbb"`, for
`1bpp` and `palette8`), `scale`, `font` (a memory path or a file), `glyph_width`,
`glyph_height`.

## Memories and memory files

- Every memory of the design can be viewed and filled, also one the design only writes or only
  reads.
- A read at an address beyond the end of a memory gives 0, a write there does nothing.

Memory files (ROM component, fonts) hold one value per word, by their extension:

| Extension | Content |
|---|---|
| `.bin` | raw bytes, `(width + 7) / 8` per word, least significant first |
| `.mif` | Altera memory initialization file |
| any other | text as for `$readmemh`: hexadecimal words, `@address`, `//` and `/* */` comments; unknown digits (`x`, `z`) read as 0 |

Words the file does not give are 0. A file with more words than the memory, or a value that
does not fit, is an error.

## Mixing languages

- The top may be Verilog/SystemVerilog with VHDL entities below it, or VHDL with VHDL only.
  A VHDL top with Verilog children is not supported.
- Without `vhdl_units`, every entity whose name appears in the Verilog code is made available
  under its declared name.
- Verilog may give parameters to a VHDL entity: `acc #(.STEP(3), .START(8'd1)) u (...)`. The
  entity is elaborated once for every distinct set of generics, whatever expressions the
  Verilog uses to compute them (localparams, `generate` indices, parameters of the enclosing
  module). The generics may be `integer`/`natural`/`positive`, `boolean`, `std_logic`,
  `std_logic_vector` and the like, and `string`; the ports `std_logic`, vectors, `integer` and
  `boolean`, with widths that use the generics and integer constants of VHDL packages. Anything
  else in an interface (a record port, a `real` generic) is reported and can be handled with
  `vhdl_units` instead, which also switches this off. A port of an unsupported type that no
  instance connects by name is left out.
- VHDL does not tell upper and lower case apart: an instance may write `.res_n` for a port
  declared `Res_n`.
- Otherwise give each set of generics its own `name` in `vhdl_units` and instantiate that name.

## Tool options and leniency

- `ghdl_flags` and `slang_flags` pass further options to GHDL (`-fsynopsys`, `-fexplicit`, `-C`
  for older code) and to the SystemVerilog frontend (`--single-unit`, which makes all files one
  compilation unit as Quartus does, `--allow-use-before-declare`, `--compat vcs`).
- A `wire` or plain `output` port that is written to in `always` or `initial` code is accepted,
  as Quartus and other tools do: the frontend rejects it, so the compiler declares such nets as
  variables in a copy of the source (the same copy that handles both clock edges). So are a
  variable written with both `=` and `<=` in one process (every assignment takes the kind of the
  process: non-blocking in a clocked one, blocking in any other), a `(* ramstyle *)` memory the
  frontend cannot infer, and `tri0`/`tri1` nets.

## Tri-state buses

The simulation has two states, so a bus several modules drive with `assign o = en ? v : 8'hZ`
is turned into logic: each such output gets a second output carrying its enable, and where
they meet the net becomes `any_enabled ? OR(enable & data) : pull`. The pull is that of a
`tri0` (0) or `tri1` (1) net, else 0. Drivers enabled at the same time are combined with OR
instead of giving an unknown value. An `inout` port of a module inside the design is taken as
an input if the module does not drive it and as an output if it does; a driven `inout` port
of the top module is an error, since a board has no floating pins.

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
- A clock gated or multiplexed along paths through several modules can show a pulse that the
  flattened design does not have. List the module that contains those paths under `fused`.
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
