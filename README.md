# AwesomeHDLSim

A Verilog/VHDL simulator with a Qt GUI. See [PLAN.md](PLAN.md) for the design and phases.

Status: phases 1 (proof of concept, see [docs/phase1-spike.md](docs/phase1-spike.md)) and
2 (simulation engine and `ahs-run`) are done. Building module libraries from a project file
is phase 3; until then the CMake scripts of the tests do it.

## Building (Linux or WSL)

Requirements: a C++20 compiler, CMake 3.24 or newer, Ninja, and for the spike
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
build/cli/ahs-run tests/e2e/projects/hier.ahs.json \
    --design build/tests/e2e/designs/hier/design.json \
    --time 1us --vcd out.vcd
```

`--list-signals` shows what can be recorded; select signals with `--trace 'hier_top.u_a.*'`.
The board of a project can currently use the `clock` (`freq_hz`, `duty`, `phase`) and
`reset` (`duration`, `active_low`) components. Times are written like `"50ns"`.

The design manifest and netlist format is described in
[core/include/awesomehdlsim/design.h](core/include/awesomehdlsim/design.h).
