# AwesomeHDLSim

A Verilog/VHDL simulator with a Qt GUI. See [PLAN.md](PLAN.md) for the design and phases.

Status: phases 1 (proof of concept, see [docs/phase1-spike.md](docs/phase1-spike.md)),
2 (simulation engine), 3 (compiler), 4 (GUI), 5 (schematic), 6 (components and board) and
7 (memory and video) are done: projects are built and simulated with `ahs-run` or in the
application `ahs-gui`. Linux only for now.

## Building (Linux or WSL)

Requirements: a C++20 compiler, CMake 3.24 or newer, Ninja, and for simulating HDL
[OSS CAD Suite](https://github.com/YosysHQ/oss-cad-suite-build) release `2026-11-30`.
The GUI needs Qt 6.4 or newer and KSyntaxHighlighting; without them it is skipped
(or configure with `-DAHS_BUILD_GUI=OFF`). On Arch or Manjaro:
`sudo pacman -S --needed qt6-base qt6-wayland syntax-highlighting ttf-dejavu`.

`scripts/build.sh` expects this layout (override with `AHS_TOOLS`):

```
~/tools/oss-cad-suite/    unpacked release archive
~/tools/venv/             optional: python -m venv, pip install cmake ninja
```

```sh
bash scripts/build.sh                   # configure, build, test
build/spike/spike-loader                # blinky in the console
build/spike/spike-tests
build/spike/spike-bench
```

Do not `source oss-cad-suite/environment` in the shell used for building: the suite ships
its own compiler tools and libraries.

On `/mnt/c` under WSL, a build directory on the Linux file system is faster:
`AHS_BUILD_DIR=~/ahs-build bash scripts/build.sh`.

Without the HDL toolchain, configure with `-DAHS_BUILD_SPIKE=OFF -DAHS_HDL_TESTS=OFF`; the
engine and its unit tests still build.

nlohmann/json and Catch2 are taken from the system if installed, otherwise downloaded at
configure time.

## The application

```sh
export AHS_NINJA=~/tools/venv/bin/ninja     # only if ninja is not on the PATH
build/gui/ahs-gui tests/e2e/projects/blinky.ahs.json
```

Build with F7, then Run (F5), Pause (F6), Step (F10) and Reset (Shift+F5). Step advances by
clock edges (half cycles, so that logic on both edges can be followed), by whole cycles, which
end after a rising edge, or by time; with several clocks it is the first one of the board.
The step size and
the speed (from as fast as possible down to 20 ns of simulation per second) are in the
toolbar; the Signals panel shows the top ports and component outputs. Double-click a problem
to go to its source line. The toolchain can also be set under File → Settings.

New projects and adding or removing files rewrite the project file, which drops its comments.

### Board

The Board tab is the testbench: the top module and the components around it.

- Drag a component from the list onto the board, or double-click it. Drag from pin to pin to
  wire it; when the widths differ you are asked which bits to use. Select a wire or a
  component and press Delete to remove it.
- Select a component to edit its parameters in the Properties panel.
- While a simulation is loaded: hold the red cap of a button, click a switch. Drag a block by
  its frame or title.
- Every change is written to the project file at once and restarts a loaded simulation.

To start from nothing: New Project, Project → Add Files, Project → Set Top Module, Build, then
place and wire components.

| Component (`type`) | Ports | Parameters |
|---|---|---|
| Clock (`clock`) | `out` | `freq_hz`, `duty`, `phase` |
| Power-on reset (`reset`) | `out` | `duration`, `active_low` |
| Push button (`button`) | `out` | `active_low`, `bounce` |
| Switch (`switch`) | `out` | `on`, `active_low`, `bounce` |
| LEDs (`led_bar`) | `in[count]` | `count`, `color`, `active_low` |
| 7-segment (`seven_segment`) | `seg[8]`, `sel[digits]`, or `value[4·digits]` in hex mode | `digits`, `mode` (`segments`, `hex`), `active_low`, `persistence` |
| ROM (`rom`) | none when filling a memory, else `addr`, `data[width]` | `file`, `memory`, `width`, `depth` |
| UART terminal (`uart`) | `rx` (from the design), `tx` (to the design) | `baud`, `data_bits`, `parity`, `stop_bits` |
| VGA monitor (`vga`) | `hsync`, `vsync`, `rgb[color_bits]` | `timing` (`640x480@60`, `800x600@60`, `1024x768@60`), `color_bits` (3, 6, 8, 12, 16, 24), `zoom` |

A ROM reads a memory file (see [docs/project-file.md](docs/project-file.md)) named relative to
the project. With `memory` set to the path of a memory in the design (as in the Memory tab) it
fills that memory before the simulation starts; otherwise it is a ROM on the board that answers
its address without delay. Editing the file takes effect at the next build or board change, not
at Reset.

The VGA monitor needs no pixel clock: it measures the length of a pixel from the distance of
the horizontal syncs, so a 25 MHz design works with the 25.175 MHz timing. `rgb` holds red in
its highest bits; with 8 bits it is RGB332, with 16 RGB565. The picture appears after the first
complete frame.

LED brightness is the share of time lit over what looks like one moment at the current speed;
paused or stepping, LEDs show the present level. Components are plugins in `build/components/`
(`AHS_COMPONENT_DIR` overrides it).

### Schematic

After a build the Schematic tab shows the top module: child instances, operators, registers and
the wires between them, updated while the simulation runs.

- Green and blue-gray wires are single bits at 1 and 0; buses are thick and labelled with width
  and value; hover a wire for its name and value. Gray wires have no value: the HDL gave the
  signal no name, so the simulation does not expose it.
- Double-click an instance to open it; the path above the drawing leads back. The Design tree
  of the project panel opens any instance directly.
- The wheel zooms, dragging the background pans, Fit shows everything.
- "Show logic" off draws all logic of the module as one block. Modules with more than 600
  operators and registers are always drawn that way.
- Blocks can be dragged. Positions are saved per module in `<project>.ahs.layout.json` next to
  the project; "Reset Layout" forgets those of the module shown. Wires of moved blocks are
  routed simply and may cross other blocks.

### Memory

The Memory tab shows any memory of the design while it is loaded; only what is on screen is
read from the simulation.

- **hex, ASCII, bits, numbers**: the whole memory as a table. Words that changed in the last
  step (or, while running, since the previous refresh) are highlighted. "Address" scrolls to a
  word.
- **image**: words as pixels, from "Address" on, in 1bpp, RGB332, RGB565, RGB888 or an 8-bit
  palette. Several pixels of a word run from its low bits up ("high bits first" reverses
  this); a pixel wider than a word takes consecutive words, low bits first.
- **text screen**: every word is a character (code in bits 7:0; with 16-bit words also the
  foreground color in bits 11:8 and the background in 15:12, the 16 PC colors). The font is a
  memory of the design or a memory file next to the project: 256 glyphs, "Glyph height" words
  each, top row first, the highest bit leftmost.

"Save View" keeps the settings in the project under a name; the first saved view is shown when
the project is opened. A palette can only be given in the project file.

### Terminal

The Terminal panel (bottom, beside the log) shows what UART components receive from the
design and sends text to it.

## Examples

Open one with `build/gui/ahs-gui examples/<name>/<name>.ahs.json`, press F7, then F5.

| Example | Shows |
|---|---|
| `uart_echo` | a UART that greets and echoes: type in the Terminal panel |
| `vga_pattern` | a 640×480 test picture on a VGA monitor on the board |
| `framebuffer` | a picture drawn into video memory: see the Memory tab |
| `rom_leds` | LEDs following a pattern that a ROM component loads into the design |

A VGA frame is 420,000 clock cycles, so the picture refreshes a few times per second on a
typical machine; set the speed to maximum.

## Running a simulation

```sh
export AHS_NINJA=~/tools/venv/bin/ninja     # only if ninja is not on the PATH
build/cli/ahs-run tests/e2e/projects/hier.ahs.json --build --cache build/demo \
    --time 1us --vcd out.vcd
```

`--build` compiles the project's sources; leave it out to simulate the last build again.
`--list-signals` shows what can be recorded; select signals with `--trace 'hier_top.u_a.*'`.

`ahs-run` finds the toolchain through `--toolchain` or `AHS_OSS_CAD_ROOT` (default
`~/tools/oss-cad-suite`), the C++ compiler through `CXX` (default `c++`). It compiles
modules against headers in this source tree. What UART components receive is printed line by
line.

The project file is described in [docs/project-file.md](docs/project-file.md). `ahs-run`
runs the board's components too; buttons and switches stay as the project sets them.
