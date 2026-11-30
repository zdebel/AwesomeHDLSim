# AwesomeHDLSim

A Verilog/VHDL simulator with a Qt GUI. See [PLAN.md](PLAN.md) for the design and phases.

Status: phase 1 (proof of concept) done, see [docs/phase1-spike.md](docs/phase1-spike.md).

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

Without the HDL toolchain, configure with `-DAHS_BUILD_SPIKE=OFF`.
