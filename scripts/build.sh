#!/usr/bin/env bash
# Configure, build and test. Extra arguments are passed to the CMake configure step.
#   AHS_BUILD_DIR  build directory (default: ./build)
#   AHS_TOOLS      directory with oss-cad-suite/ and venv/ (default: ~/tools)
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="${AHS_BUILD_DIR:-$root/build}"
tools="${AHS_TOOLS:-$HOME/tools}"
# Only CMake and Ninja go on PATH: the suite ships its own compilers and
# libraries, which must not leak into the host build.
if [ -d "$tools/venv/bin" ]; then PATH="$tools/venv/bin:$PATH"; fi

cmake -S "$root" -B "$build" -G Ninja -DAHS_OSS_CAD_ROOT="$tools/oss-cad-suite" "$@"
cmake --build "$build"
ctest --test-dir "$build" --output-on-failure
