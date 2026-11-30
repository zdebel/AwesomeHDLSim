# AwesomeHDLSim

A Verilog/VHDL simulator with a Qt GUI. See [PLAN.md](PLAN.md) for the design and phases.

Status: phases 1 (proof of concept, see [docs/phase1-spike.md](docs/phase1-spike.md)),
2 (simulation engine) and 3 (compiler) are done: `ahs-run` builds a project and simulates it.
There is no GUI yet. Linux only for now.

## Building (Linux or WSL)

Requirements: a C++20 compiler, CMake 3.24 or newer, Ninja, and for simulating HDL
[OSS CAD Suite](https://github.com/YosysHQ/oss-cad-suite-build) release `2026-11-30`.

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
modules against headers in this source tree.

The project file is described in [docs/project-file.md](docs/project-file.md). The board
can currently use the `clock` and `reset` components.
