# AwesomeHDLSim — a modern Verilog/VHDL simulator with a Qt GUI

> Implementation plan. Intended as the starting point for work in VS Code + Claude Code.
> Every phase has a task list and acceptance criteria. Tick `[x]` as you go.

---

## 0. Project goals

A programmable-logic simulator in which:

1. **Every `.v` / `.sv` / `.vhd` module is compiled to C++ and built as a loadable library (`.so` / `.dll`) with a plain C interface**, from which any number of instances can be created at runtime.
2. **A graphical schematic of the whole design**: module instances, their ports and connections, with drill-down into the hierarchy and live signal values.
3. **A simulation environment with pluggable components**: clock (configurable), push button, switch, LEDs, 7-segment display, RAM/ROM viewer, video output. How a memory is displayed is defined declaratively (format, dimensions, palette).
4. **A Qt 6 GUI.**

---

## 1. Glossary

| Term | Meaning |
|---|---|
| **Module library** | A shared library (`.so` / `.dll`) containing the compiled C++ code of one HDL module for one specific set of parameter values. Internally C++, externally exposes only a C ABI. |
| **Module boundary** | The point where one module library connects to another (or to a component). Signals crossing it go through the AwesomeHDLSim scheduler instead of being inlined C++ code — flexible, but slower. |
| **Specialization** | A module compiled for one concrete set of parameters/generics, e.g. `counter` with `WIDTH=8`. Different parameter sets → different libraries. |
| **Fused subtree** | A part of the hierarchy flattened into a single library (no internal module boundaries) for speed. |
| **Net** | A runtime wire: a value buffer connecting one driver port to one or more reader ports. |
| **Delta cycle** | One `eval` → propagate → `commit` iteration at a fixed simulation time; repeated until no values change. |
| **Component** | A simulated peripheral placed on the board (clock, button, LED, memory viewer, video, UART…). It has a simulation part and a Qt widget part. |
| **Board** | The editable top-level canvas where the HDL top module is wired to components. It plays the role of a testbench. |
| **Snapshot** | A copy of the simulation state that the GUI thread reads, so it never touches live simulation data. |
| **Memory view descriptor** | A declarative description of how to render a memory (hex, ASCII, image, text mode…). |

---

## 2. Architecture overview

```
 ┌──────────────┐   ┌──────────────┐   ┌──────────────┐   ┌──────────────┐
 │ HDL sources  │──▶│    Yosys     │──▶│    RTLIL     │──▶│   Codegen    │
 │ .v .sv .vhd  │   │ slang, ghdl  │   │ (hierarchy)  │   │ CXXRTL → C++ │
 └──────────────┘   └──────────────┘   └──────┬───────┘   └──────┬───────┘
                                              │                  │
                                              ▼                  ▼
                                      ┌──────────────┐   ┌──────────────┐
                                      │ Netlist JSON │   │ Module .so   │
                                      │ports,instanc.│   │C ABI, factory│
                                      └──────┬───────┘   └──────┬───────┘
                                             │                  │
                    ┌──────────────┐  ┌──────▼───────┐   ┌──────▼───────┐
                    │  Components  │  │Schematic view│   │  Simulation  │
                    │clock,LED,RAM │  │  layout + Qt │   │    engine    │
                    └──────┬───────┘  └──────┬───────┘   │eval/commit,  │
                           │                 │           │time, events  │
                           │                 │           └──────┬───────┘
                           ▼                 ▼                  ▼
                 ┌──────────────────────────────────────────────────────┐
                 │                    Qt 6 application                  │
                 │ board with components, schematic, memory/video, waves│
                 └──────────────────────────────────────────────────────┘

   Compilation (top half) runs in the background and uses a cache.
   Runtime (bottom half): engine in its own thread, GUI reads snapshots.
```

### 2.1 Key architectural decisions

| Decision | Choice | Rationale |
|---|---|---|
| Verilog/SV frontend | **Yosys + yosys-slang** (`read_slang`) | slang has good support for the synthesizable subset of SystemVerilog (IEEE 1800-2017/2023); Yosys's built-in `read_verilog` is weaker |
| VHDL frontend | **ghdl-yosys-plugin** (`ghdl`) | handles synthesizable VHDL-2008 well; the plugin is officially labelled experimental. Fallback: `ghdl synth --out=verilog` → Verilog path |
| Intermediate representation | **RTLIL (Yosys)** | one representation for both languages; both the C++ code and the schematic netlist are generated from it |
| C++ generation | **CXXRTL** (`write_cxxrtl`) | one C++ class per module, `eval()`/`commit()` semantics, blackboxes with a `create(name, parameters, attributes)` factory, introspection of signals and memories (`debug_items` / `debug_scopes`) |
| Module boundary | **one `.so` per (module, parameter set)** + a stable **C ABI** | many instances = many `create()` calls; no C++ ABI issues between compilers |
| Schematic | **Yosys netlist JSON (`write_json`, not flattened)** → **own layered layout** (`schematic/`) → **QGraphicsScene** | decided in phase 5 instead of OGDF: ports stay on their sides, wires are orthogonal, no GPL dependency |
| GUI | **Qt 6 Widgets + QGraphicsView** | mature, fast with thousands of items, easy zoom/selection |
| Second backend (later) | **Verilator** behind the same interface | faster for large designs; flattens the design, so it fits the "module = library" model less well |

### 2.2 Known limitations (accepted by design)

- **2-state simulation** (CXXRTL and Verilator): no X/Z. `inout` and tri-state need special handling (e.g. Yosys `tribuf` pass + conflict resolution in runtime nets).
- **Synthesizable HDL subset only**: no `#delay`, no classic HDL testbenches. The board with components takes the testbench role.
- **The CXXRTL debug API is not formally stable**: keep it behind our own abstraction layer and pin the Yosys version (e.g. via OSS CAD Suite).

---

## 3. The "module = loadable library" model

### 3.1 Parameter specialization

Verilog parameters and VHDL generics change a module's structure (port widths, number of instances in `generate`). Therefore:

- **one `.so` = one (module, parameter set) pair**,
- the compiler builds them on demand and caches them under the key
  `hash(module source files and dependencies, parameter values, toolchain version, flags)`,
- optionally: parameters that don't change port widths can be passed at runtime via the CXXRTL `metadata_map` (fewer recompilations).

### 3.2 Stable module C ABI

**No** C++ classes cross the `.so` boundary. Sketch of the SDK header:

```c
// sdk/include/awesomehdlsim/ahs_module.h
#pragma once
#include <stdint.h>

#define AHS_ABI_VERSION 1

#if defined(_WIN32)
  #define AHS_EXPORT __declspec(dllexport)
#else
  #define AHS_EXPORT __attribute__((visibility("default")))
#endif

enum ahs_dir { AHS_IN = 0, AHS_OUT = 1, AHS_INOUT = 2 };

typedef struct {
  const char* name;
  uint32_t    width;     // in bits
  uint8_t     dir;       // ahs_dir
} ahs_port_desc;

// Debug item kinds (signal, register, memory) — for viewers and the schematic.
enum ahs_debug_kind { AHS_DBG_WIRE = 0, AHS_DBG_REG = 1, AHS_DBG_MEMORY = 2 };

typedef struct {
  const char* path;        // hierarchical path relative to the instance, e.g. "cpu.regs"
  uint8_t     kind;        // ahs_debug_kind
  uint32_t    width;       // word width in bits
  uint32_t    depth;       // 1 for signals, number of words for memories
  uint32_t*   data;        // 32-bit chunks, little-endian within each word
} ahs_debug_item;

typedef void (*ahs_debug_cb)(const ahs_debug_item* item, void* user);

typedef struct {
  uint32_t abi_version;
  const char* module_name;
  const char* param_signature;          // e.g. "WIDTH=8,DEPTH=256"
  uint32_t n_ports;
  const ahs_port_desc* ports;

  void*     (*create)(const char* inst_path);
  void      (*destroy)(void* inst);
  int       (*eval)(void* inst);        // returns 1 if something changed (another delta needed)
  int       (*commit)(void* inst);      // returns 1 if state changed
  uint32_t* (*port_ptr)(void* inst, uint32_t port_idx);  // port value buffer (32-bit chunks)
  void      (*enum_debug)(void* inst, ahs_debug_cb cb, void* user);
  void      (*reset)(void* inst);
} ahs_module_vtable;

// The only exported symbol of every module library.
// (The real header wraps the declarations in extern "C".)
AHS_EXPORT const ahs_module_vtable* ahs_get_module(void);
```

Inside the `.so`: generated CXXRTL code + a thin wrapper generated by `compiler/` that maps this ABI onto the CXXRTL class.

> **C++ inside, C outside.** The module *implementation* is C++ — CXXRTL (and Verilator) only generate C++, and its templates (`value<N>`, `wire<N>`) are what make the generated code fast. Only the *exported interface* is plain C (`extern "C"`, POD structs, function pointers), so libraries built with different compilers/flags can be loaded safely and the ABI could later be consumed from other languages (Python, Rust).

### 3.3 Hierarchy and composition

**Decided in phase 1** (details and measurements: `docs/phase1-spike.md`):

- Each `.so` contains only the module's **own logic**. Child instances are cut out and their connections become extra ports (Yosys `expose -evert`).
- All instance composition and propagation between instances is done by the AwesomeHDLSim scheduler (section 4), the same mechanism as at the board level (top module + components).
- CXXRTL blackboxes are **not** used: a clock routed through a blackbox arrives one delta late (wrong results), they were 1.3–4× slower than our scheduler, and the generated `reset()` of a parent does not reset its registers.

### 3.4 Cost of module boundaries and "fused" mode

Every module boundary means propagation through the scheduler instead of inlined code. For tiny modules (e.g. a full adder) this can be 10–100× slower.

- **Default**: a boundary at every module (as per the project goal).
- **"Fuse" optimization**: in the project file a hierarchy subtree can be marked as `fused` → Yosys runs `flatten` on that subtree and produces a single `.so`. The schematic still shows the hierarchy (from the pre-flatten netlist JSON), and signal viewing still works thanks to CXXRTL `debug_scopes`.

---

## 4. Simulation engine (`core/`, no Qt dependency)

### 4.1 Time and events

- Time: `int64_t` in **femtoseconds** (decided in phase 2; headroom for high frequencies, `INT64_MAX` fs ≈ 2.5 h of simulated time). Clock edges are computed from the edge number, so rounding does not accumulate.
- Event queue: binary heap to start with, possibly a time wheel later.
- Events come mostly from components: clock edges, button changes (with contact bounce), timers.

### 4.2 Delta-cycle loop

At a given simulation time:

1. Apply queued events (components set values on nets). Events of one instant are ordered: **data events first**, then settle, then **clock events**, so a register sampling on that edge sees the new data.
2. **Settle** (registers frozen): `eval()` dirty instances and propagate their outputs to nets, repeating until no net changes.
3. `commit()` every instance evaluated in step 2, then propagate registered outputs.
4. Instances whose `commit()` reported a change, or whose inputs changed, are dirty: repeat from 2 until none are.
5. **Iteration limit** (e.g. 1000), for both loops → combinational loop detected; report the nets/instances in the cycle.

Step 2 must be complete before any `commit()`, otherwise a clock passing through a module races with data.

**Known limitation (confirmed in phase 2):** a module is evaluated as a whole, so when a clock reconverges with a copy of itself that passed through another module (`clk & inv(clk)`), the settle loop can create a pulse that the flattened design does not have. Ordering instances cannot fix this, because the parent must run both before and after the child. Workaround: fuse such modules. A possible fix is to discard pending register and memory writes before a final `eval()`.

### 4.3 Nets

- Net = value buffer (32-bit chunks) + list of driver ports + list of reader ports.
- An instance's output port writes to the net; input ports read from it.
- Optimization (later): input ports point directly at the net buffer (zero copy); change detection via `memcmp` on chunks.
- Multiple drivers on one net = elaboration error (except tri-state — see limitations).

### 4.4 Threading and GUI communication

- Simulation runs in a **dedicated thread**.
- GUI → sim: a **lock-free command queue** (SPSC), applied at time-step boundaries (e.g. "button pressed", "change clock frequency", "pause").
- Sim → GUI: state **snapshots** (values of watched nets, component state, selected memories) through a double/triple buffer, read by the GUI 30–60 times per second.
- Large memories (framebuffers): the GUI gets a copy of only the region it actually renders, or a versioned pointer + generation counter.

### 4.5 Run modes

- `run`, `pause`, `step N` (N clock **edges** or cycles of a chosen clock, or N time units), `run-until <signal condition>`. Stepping by edges is the default, because designs may use both edges (DDR). Choosing the clock is still to do: the first clock of the board is used.
- Pacing: real-time with a ratio (e.g. 1 s simulated = 1 s wall clock; 1 µs simulated = 1 s wall clock) or "as fast as possible".
- Statistics: cycles/s, deltas/step, time spent in `eval` per module (profiling).

### 4.6 Waveforms

- **VCD** output (initially; CXXRTL ships a VCD writer) and **FST** (later) for selected signals.
- Initially view them in external GTKWave/Surfer; a built-in Qt viewer in phase 8.

---

## 5. Components (simulated peripherals)

### 5.1 API

Each component is a plugin (`.so`) with two parts: **simulation logic** (sim thread) and a **Qt widget** (GUI thread), linked by a versioned state snapshot. Built-in components are loaded as plugins through the same interface — so the API is "real" from day one.

The interfaces are `sdk/include/awesomehdlsim/component.h` and `component_view.h`:

- A `ComponentType` describes parameters (which also drive the property panel) and ports, and creates the `Component`.
- `Component` (sim thread): `start`, `input_changed`, `command`, `snapshot` (a vector of numbers), `frame` (a picture, for video).
- `ComponentContext`: time and event scheduling, ports, files of the project, memories of the design, text output.
- `ComponentView` (GUI thread, a plugin of its own): paints the state and frame, sends mouse actions back as commands.

Note: the component API is C++ (components are built with the same compiler as the application). If third-party plugins are ever needed, add a C ABI layer analogous to the module one.

### 5.2 Initial component set

| Component | Parameters / behaviour |
|---|---|
| **Clock** | frequency, duty cycle, phase, start/stop, optional jitter |
| **Reset / POR** | duration, polarity |
| **Push button / switch** | momentary or toggle, polarity, contact-bounce simulation (ms) |
| **LED / LED bar** | color; brightness computed from duty cycle (PWM averaged over a time window) |
| **7-segment display** | common anode/cathode, multiplexing (with persistence — brightness decay) |
| **ROM** | `.hex` / `.bin` / `.mif` file, width, depth; attached as a port or via `debug_items` (fills a memory in the HDL) |
| **Memory viewer** | points at any memory in the hierarchy; view format: hex / ASCII / bits / numbers / image |
| **Video (framebuffer)** | memory + base address, width, height, stride, pixel format (1bpp, RGB332, RGB565, RGB888, palette), text mode (character memory + font ROM + attributes) |
| **Video (VGA)** | decodes hsync/vsync/RGB from ports; timing auto-detected or from a preset (640×480@60 etc.) |
| **UART terminal** | baud rate, frame format (8N1 etc.), console window, sending characters into the FPGA |

### 5.3 Memory view descriptor

The memory viewer and video output share one mechanism: **memory source** + **view descriptor**. The descriptor is stored in the project; the renderer is chosen by its type:

```jsonc
{
  "id": "fb0",
  "source": { "kind": "debug_item", "path": "top.video.vram" },   // or { "kind": "port", ... }
  "view": {
    "type": "image",              // "hex" | "ascii" | "bits" | "numbers" | "image" | "text_mode"
    "base": 0,
    "width": 320,
    "height": 240,
    "stride_words": 320,
    "pixel_format": "RGB565",     // "1bpp" | "RGB332" | "RGB565" | "RGB888" | "palette8"
    "palette": null,
    "scale": 2
  }
}
```

---

## 6. Qt 6 GUI (`gui/`)

### 6.1 Windows and panels

- Project tree (files, modules, instances).
- Source editor: QScintilla or KSyntaxHighlighting (Verilog/SV/VHDL highlighting).
- Build log with **clickable errors** → jump to the source line.
- Property panel (generated from a component's `ParamSchema` or a module's parameters).
- Simulation controls: run / pause / step / run-until, pacing, simulation time, cycles/s.

### 6.2 Hierarchy schematic (read-only, generated)

- `QGraphicsView` / `QGraphicsScene`.
- Own layered layout with orthogonal routing (`schematic/`, no Qt): columns by signal flow, crossing reduction, one vertical track per net and channel.
- **Drill-down**: double-click an instance → its contents; breadcrumb shows the hierarchy path.
- Buses drawn as thick lines labelled with their width `[7:0]`.
- **Live**: values on nets, 0/1 coloring, hover → hex/dec value.
- Manually adjusted positions are saved per module in `<project>.ahs.layout.json` (a file of its own, so that moving a block does not rewrite the project file). Wires of moved blocks are routed directly.

### 6.3 Board (editable)

- The top module shown as a single block with ports.
- Component palette → drag onto the board, wire components to top-level ports.
- This is effectively the testbench. It can be integrated with the schematic as "level 0" of the hierarchy.

### 6.4 Project file

A single `project.ahs.json` (or TOML) + a `.cache/` directory:

```jsonc
{
  "name": "demo",
  "top": "top",
  "sources": [
    { "path": "rtl/top.sv", "lang": "sv" },
    { "path": "rtl/uart.vhd", "lang": "vhdl", "library": "work", "std": "08" }
  ],
  "fused": ["top.cpu"],                    // subtrees flattened into a single .so
  "board": {
    "components": [
      { "id": "clk0", "type": "clock", "params": { "freq_hz": 50000000, "duty": 0.5 } },
      { "id": "btn0", "type": "button", "params": { "active_low": true, "bounce_ms": 5 } },
      { "id": "led0", "type": "led_bar", "params": { "count": 8, "color": "red" } }
    ],
    "wires": [
      { "from": "clk0.out", "to": "top.clk" },
      { "from": "btn0.out", "to": "top.rst_n" },
      { "from": "top.led", "to": "led0.in" }
    ]
  },
  "memory_views": [ /* descriptors from section 5.3 */ ],
  "layout": { /* positions of board items; schematic positions: see 6.2 */ }
}
```

---

## 7. Build pipeline (`compiler/`)

1. **Change detection**: hash of sources, the files they name, settings and toolchain. Unchanged → nothing runs.
2. **Elaboration** (one Yosys run): `ghdl` for VHDL (each unit in its own design, then merged), `read_slang --keep-hierarchy`, `hierarchy`, `proc`; writes RTLIL and the unflattened netlist JSON.
   Before step 3, processes on both clock edges are rewritten (`dual_edge.cpp`): the frontend selects between two flip-flops with the clock, which simulates wrongly, and performs memory writes and `$display` on one edge only. `posedge x or negedge x` is turned into `edge x` in a copy of the source.
3. **Code generation** (one Yosys run), per module: flatten if fused, cut out children (`expose -evert`), strip source attributes, renumber private names, `write_cxxrtl`. Equal modules produce equal bytes.
4. **ABI wrapper** generated from the module's port list.
5. **Compilation**: libraries named by the hash of their code; Ninja builds the missing ones.
6. **Diagnostics**: slang JSON, GHDL, Yosys and C++ compiler messages → (file, line, column, message).
7. **Publish** netlist and manifest only on success. **Hot reload** (later): stop simulation → load changed libraries → rebuild the instance graph → reset.

---

## 8. Repository layout

```
AwesomeHDLSim/
  CMakeLists.txt
  sdk/
    include/awesomehdlsim/
      ahs_module.h         # module C ABI
      component.h          # component API
      value.h              # multi-bit value representation
  core/                    # libahs_core: loader, nets, scheduler, time, VCD (no Qt)
  compiler/                # Yosys/GHDL driver, ABI wrapper generator, cache, Ninja
  schematic/               # netlist -> graph -> layout (no Qt)
  components/              # built-in components (sim part + Qt widgets)
    clock/ reset/ button/ switch/ led/ sevenseg/ rom/ uart/ vga/
  gui/                     # Qt application
    app/ schematic/ board/ memview/ editor/
  cli/                     # ahs-run: headless simulation (CI, tests)
  examples/                # projects to open: UART echo, VGA, framebuffer, ROM
  tests/
    hdl/                   # HDL designs of the tests
    unit/                  # core/compiler unit tests
    golden/                # golden VCD files for regression tests
  docs/
```

### 8.1 Technical conventions

- **Naming**: product name **AwesomeHDLSim**; short prefix **`ahs`** in code — C ABI: `ahs_*` / `AHS_*`, C++ namespace: `ahs::`, libraries: `libahs_*`, CLI: `ahs-run`, header directory: `awesomehdlsim/`, project file: `*.ahs.json`.
- **Language**: code, comments, commit messages and docs in English.
- **C++20**, CMake ≥ 3.24, Ninja.
- Qt 6 (Widgets, Concurrent).
- Tests: Catch2 or GoogleTest; end-to-end tests via `cli/ahs-run` comparing VCD output against golden files.
- HDL toolchain: a pinned OSS CAD Suite release (Yosys + yosys-slang + GHDL + plugin) — path configurable in application settings.
- `core/` and `compiler/` do not depend on Qt (testable headless).
- Formatting: clang-format; static analysis: clang-tidy.
- Primary platform: Linux; Windows/macOS later (differences: `dlopen` vs `LoadLibrary`, library extensions, runtime compiler availability).

---

## 9. Implementation phases

Rough estimates for one person working in their spare time.

### Phase 1 — Spike / proof of concept (1–2 weeks)

Goal: validate the whole concept before writing production code.

- [x] Install OSS CAD Suite (Yosys + yosys-slang + GHDL + ghdl-yosys-plugin); check `plugin -i slang` and `plugin -i ghdl`.
- [x] `blinky.sv` (counter + LED) → Yosys → `write_cxxrtl` → hand-written wrapper → `blinky.so`.
- [x] Small C++ program: `dlopen`, `create()`, toggle the clock in a loop, print LED state to the console.
- [x] Hierarchy: `top` with two `counter` instances (different `WIDTH`), `counter` as a blackbox loaded from a separate `.so`.
- [x] Combinational path across a module boundary (e.g. `top` → `adder` → `top`) — check how CXXRTL blackbox `eval`/`commit` behaves.
- [x] One VHDL module (e.g. `debounce.vhd`) instantiated from Verilog.
- [x] Memory access via `debug_items` (read the contents of `reg [7:0] mem [0:255]`).
- [x] Benchmark: cycles/s for the flattened variant vs. with `.so` boundaries.

**Status**: done on 2026-11-30, see `docs/phase1-spike.md`.

**Acceptance criteria**: blinky blinks in the console; two instances with different parameters work; memory is readable from outside; a written note records the decision (CXXRTL blackboxes vs. our own scheduler between instances, section 3.3) and the benchmark results.

### Phase 2 — Core + CLI (3–4 weeks)

- [x] `sdk/`: `ahs_module.h`, `value.h`.
- [x] Extend `ahs_debug_item`: multi-part signals (bit offset), memory start index, refresh of computed ("outline") values.
- [x] Module library loader (`abi_version` check, cache of loaded `.so` files, refcounting).
- [x] Instance and net graph; elaboration from the netlist JSON + board description.
- [x] Scheduler: event queue, delta-cycle loop, combinational loop detection with a report.
- [x] Built-in clock and reset (no GUI yet).
- [x] VCD output for selected signals.
- [x] `cli/ahs-run project.ahs.json --time 1ms --vcd out.vcd`.
- [x] Unit tests (scheduler, nets, loader) + an end-to-end test with a golden VCD.

**Status**: done on 2026-11-30. The module libraries are still built by CMake with hand-written Yosys scripts and wrappers; the golden waveforms were checked once against Icarus Verilog.

**Acceptance criteria**: `ahs-run` simulates blinky and a hierarchical counter; VCD matches the golden file; a combinational loop produces a readable error.

### Phase 3 — Compiler (2–3 weeks)

- [x] Project file parser (`docs/project-file.md`).
- [x] Yosys script generator (Verilog/SV and VHDL, mixed-language designs). VHDL top with Verilog children is not supported.
- [x] Parameter specialization: every instance is generated, and equal generated code is compiled once. The ABI's `param_signature` stays empty (see below).
- [x] VHDL generics set for Verilog instantiations: declared as named `vhdl_units` in the project.
- [x] Cut child instances out of each parent module (`expose -evert`).
- [x] ABI wrapper generator.
- [x] Write the netlist and design manifest that the engine loads.
- [x] Cache (`.cache/`) with hash keys; rebuild only changed modules.
- [x] Ninja generator + C++ compilation, progress reporting, cancellation. `build()` is synchronous: the GUI runs it in a worker thread.
- [x] Parse Yosys/slang/GHDL/C++ compiler errors → structured (file, line, message).
- [x] `fused` mode for subtrees.

**Status**: done on 2026-11-30. Open for later phases: parameter values of module instances (for the UI; `read_slang --keep-hierarchy` does not record them), pruning of the cache.

**Acceptance criteria**: `ahs-run --build` builds a mixed SV+VHDL design from scratch; a rebuild with no changes takes < 1 s; changing one file rebuilds only dependent modules; a syntax error points to the correct line.

### Phase 4 — GUI skeleton (2 weeks)

- [x] Main window with docks: project tree, editor, log, properties.
- [x] Open/save project.
- [x] Build from the GUI (background), clickable errors.
- [x] Simulation thread, command queue, snapshots.
- [x] Run / pause / step / reset controls, simulation time and cycles/s display.

**Status**: done on 2026-11-30. The simulation thread is in `core/` (`runner.h`, testable without Qt). The editor is `QPlainTextEdit` with KSyntaxHighlighting. A signals table stands in for the board and schematic. The properties panel shows instance ports but no parameter values (the ABI does not carry them yet); component parameters are read-only until phase 6. Not included: run-until a signal condition (4.5).

**Acceptance criteria**: blinky can be built and run from the GUI; the GUI stays responsive during builds and simulation.

### Phase 5 — Schematic (3–4 weeks)

- [x] Netlist JSON import → graph model (modules, ports, instances, nets, buses).
- [x] Layered layout + orthogonal routing (own implementation instead of OGDF).
- [x] Rendering in `QGraphicsScene`: blocks, ports, wires, buses with widths.
- [x] Drill-down + breadcrumb.
- [x] Live values (coloring, hover).
- [x] Persist manual layout adjustments.

**Status**: done on 2026-11-30. Open: values of signals the HDL does not name; routing around other blocks for manually moved ones; incremental layout.

**Acceptance criteria**: the schematic of a design with ≥ 3 hierarchy levels is readable; drilling into instances works; values update during simulation without hurting GUI smoothness.

### Phase 6 — Components and board (3 weeks)

- [x] `sdk/component.h`, component plugin loading.
- [x] Property panel generated from `ParamSchema`.
- [x] Components: clock, reset, button (with bounce), switch, LED/LED bar (brightness from PWM), 7-segment (multiplexed).
- [x] Board editor: palette, drag & drop, wiring, width validation.
- [x] Save the board in the project.

**Status**: done on 2026-11-30. A component is two plugins: simulation (`ahs_comp_<type>`, no Qt; `sdk/include/awesomehdlsim/component.h`) and view (`ahs_view_<type>`; `component_view.h`). Open: wiring the top module to itself on the board; component ids cannot be renamed in the GUI.

**Acceptance criteria**: a "counter on a 7-segment display with a reset button" design can be assembled entirely in the GUI and runs in real time.

### Phase 7 — Memory and video (2–3 weeks)

- [x] Pick a memory from the hierarchy (list of `debug_items` of kind MEMORY).
- [x] Memory viewer: hex / ASCII / bits / numbers, with change highlighting.
- [x] ROM from a `.hex` / `.bin` / `.mif` file.
- [x] Framebuffer with a descriptor (pixel formats, palette, scale).
- [x] Text mode (character memory + font ROM).
- [x] VGA decoder (hsync/vsync/RGB).
- [x] UART terminal.

**Acceptance criteria**: a sample design drawing a pattern into VRAM shows the correct image; a 640×480 VGA design produces a stable frame; UART echo works in both directions.

**Status**: done on 2026-11-30. Memory files and view renderers are in `core/` (no Qt); the memory viewer and framebuffer are one panel (Memory tab), the VGA decoder, UART and ROM are components (API version 2). Building this phase fixed two engine problems: an out-of-range memory access aborted the process, and memories the design never reads were optimized away. Open: no text-mode example (a font file has to be supplied); the VGA timing is chosen, not detected; the `port` source of view descriptors is not supported.

### Phase 8 — Further development

- [ ] Built-in Qt waveform viewer (add signals from the schematic, cursors, formats).
- [ ] Conditional breakpoints (`top.cpu.pc == 0x100`).
- [ ] FST instead of / alongside VCD.
- [ ] Verilator backend behind the same interface.
- [ ] Multithreading for independent clock domains.
- [ ] State transfer on hot reload.
- [ ] Tri-state / `inout` support.
- [ ] Windows / macOS.

---

## 10. Risks and open questions

1. ~~**Combinational paths through CXXRTL blackboxes**~~ — resolved in phase 1: own instance scheduler, CXXRTL only inside each `.so` (see 3.3).
2. **VHDL coverage of ghdl-yosys-plugin** for common constructs (records, packages, functions, type generics). Only a simple entity with an integer generic has been tried. SystemVerilog cannot override VHDL generics.
3. **Performance with many module boundaries** — measured in phase 1: our scheduler is 1.9–8× slower than flattened on small designs. Consider fusing leaf modules below a size threshold by default.
4. **CXXRTL API stability** (`debug_items`, `debug_scopes`) — own abstraction layer + pinned Yosys version (OSS CAD Suite 2026-11-30).
5. **C++ compiler at runtime** — requires g++/clang on the user's machine; on Windows consider bundling clang/MinGW with the installer.
6. ~~**Time resolution**~~ — femtoseconds (see 4.1).
7. ~~**Memory initialization**~~ — `initial` loops, `$readmemh` and external writes through debug items work.
8. **`read_slang --keep-hierarchy` is marked experimental** ("may crash") and the design depends on it. It also rejects hierarchical references across modules.
9. **Glitches during the settle loop** on gated clocks that cross modules — confirmed, see 4.2; pinned by a test in `tests/e2e`.

---

## 11. Getting started with Claude Code

Suggested first prompts:

1. "Read `PLAN.md`. Create the repository skeleton per section 8 (CMake, empty libraries, `sdk/include/awesomehdlsim/ahs_module.h` from section 3.2)."
2. "Implement phase 1: create `tests/hdl/blinky.sv`, a Yosys script that generates CXXRTL, a hand-written ABI wrapper and a `spike/loader.cpp` program that loads the `.so` and simulates 100 cycles."
3. "Add a hierarchy test with two `counter` instances of different `WIDTH`, loaded as blackboxes from separate `.so` files."
4. After the spike: update sections 3.3 and 10 of this file with the findings, then start phase 2.

---

## 12. References

- yosys-slang (SystemVerilog frontend for Yosys): https://github.com/povik/yosys-slang
- ghdl-yosys-plugin (VHDL for Yosys): https://github.com/ghdl/ghdl-yosys-plugin
- `write_cxxrtl` documentation (blackboxes, `create()`, parameters): https://yosyshq.readthedocs.io/projects/yosys/en/latest/cmd/write_cxxrtl.html
- CXXRTL runtime (headers, C API, VCD): `backends/cxxrtl/runtime` in the Yosys repository — https://github.com/YosysHQ/yosys
- OSS CAD Suite (toolchain bundle): https://github.com/YosysHQ/oss-cad-suite-build
- Verilator (optional backend): https://verilator.org/
- GTKWave / Surfer (waveform viewers): https://gtkwave.sourceforge.net/ , https://surfer-project.org/
