# Phase 1 spike: findings and decision

Date: 2026-11-30. Code: [`spike/`](../spike), test designs: [`tests/hdl/`](../tests/hdl).

## Decision

**Use our own scheduler between module instances. Use CXXRTL only inside each library.**
Do not implement child modules as CXXRTL black boxes.

Each library contains a module's own logic. Its child instances are cut out and their
connections become extra ports (Yosys `expose -evert`). The engine connects instances
with nets and runs the delta cycles.

| | CXXRTL black boxes | Own scheduler |
|---|---|---|
| Clock routed through a child module | **Wrong result** (199 of 200 cycles) | Correct |
| Speed relative to flattened | 3.6x to 30x slower | 1.9x to 8x slower |
| `reset()` of a parent | Generated `reset()` only resets the boxes, not the parent's registers; the library must be rebuilt in place | Reset every instance |
| Parent library | One C++ class and factory per child instance, plus an adapter and a way to reach the runtime from inside the library (not in the ABI) | Only the ABI of section 3.2 |
| Board level (top + components) | Needs the scheduler anyway | Same mechanism |

The clock failure comes from the generated code: `posedge_*()` is evaluated at the start
of the parent's `eval()`, before the black box that drives that clock has run. By the next
delta the other registers have already changed. A host that calls `eval()` repeatedly
before `commit()` might avoid it; this was not tried.

## Scheduler algorithm

The loop in section 4.2 of the plan (eval, propagate, commit) is not enough. What works
([`spike/host/host.cpp`](../spike/host/host.cpp)):

1. **Settle:** evaluate every instance that needs it and propagate its outputs at once.
   Repeat until no net changes. Nothing is committed, so all registers are frozen.
2. **Commit** every instance evaluated in step 1, then propagate registered outputs.
3. An instance whose `commit()` reported a change, or whose input changed, goes back to
   step 1. Stop when there is none.

Without step 1 as a separate loop, a clock passing through a child arrives one delta late.

Step 3 matters for a single flattened library too: CXXRTL's own `step()` loop
(`while (commit() && !converged)`) left combinational outputs behind a register stale until
the next call. The host must evaluate again whenever `commit()` reports a change.

## Benchmark

Million clock cycles per second, best of five runs of 200,000 cycles, pinned to one core.
Ryzen 9 5900X, WSL2, GCC 15.2.1, modules built with `-O2`. Three repetitions agreed within
5%; the table is the last one. Both variants produced the same output checksums as the
flattened build.

| Design | flat | black boxes | scheduler | flat / black boxes | flat / scheduler |
|---|---:|---:|---:|---:|---:|
| `hier_top` (2 counters) | 51.72 | 6.82 | 18.27 | 7.6x | 2.8x |
| `comb_top` (2 adders) | 25.58 | 7.05 | 9.01 | 3.6x | 2.8x |
| `mixed_top` (1 VHDL entity) | 50.21 | 8.83 | 26.28 | 5.7x | 1.9x |
| `pipe_top` ROUNDS=1 (8 stages) | 39.13 | 1.29 | 4.85 | 30.5x | 8.1x |
| `pipe_top` ROUNDS=16 (8 stages) | 13.24 | 1.12 | 3.64 | 11.9x | 3.6x |

Both host loops are unoptimized: nets are copied, the scheduler scans all instances, and
the designs are tiny. Read the ratios as an order of magnitude. The cost falls as modules
get larger (`ROUNDS=16`), which supports fusing small leaf modules (risk 3).

## Toolchain

OSS CAD Suite `2026-11-30` (linux-x64): Yosys 0.71+140 (`0aea618d4`), GHDL 7.0.0-dev,
both `plugin -i slang` and `plugin -i ghdl` load. CMake 4.4.5 and Ninja 1.13.2 from pip.

## Findings that affect later phases

### Elaboration and specialization (phase 3)

- `read_slang` flattens by default. `--keep-hierarchy` (documented as "experimental; may
  crash") gives **one module per instance**, named `<module>$<instance path>`, with correct
  widths but **no recorded parameter values** on the module or the cell. Instances must be
  deduplicated, for example by hashing the module's RTLIL without names and source
  attributes. The parameter signature has to come from somewhere else (untested idea:
  `read_slang --ast-json`). None of this deduplication is implemented in the spike.
- Do not use `read_slang --blackboxed-module` for parameterized modules. With two values of
  `WIDTH` it kept a single 4-bit box and truncated the 8-bit port of the second instance,
  reporting only `Warning: Resizing cell port`.
- A single module can be built on its own with `--top <module> -G NAME=value`
  (VHDL: `ghdl -gNAME=value`).
- **SystemVerilog cannot override a VHDL generic:** `read_slang` rejects
  `debounce #(.STABLE(9))` with "parameter 'STABLE' does not exist". Mixed designs with
  non-default generics need the compiler to elaborate the VHDL specialization and handle
  the parameterized instantiation itself. Not solved.
- `ghdl` must run before `read_slang` so that the VHDL entity is known.

### Yosys script details

- `write_cxxrtl` fails on `$buf` cells left by `read_slang`; run `proc; opt_clean` first.
- (Black boxes only) `rename` does not retarget instances, so `chtype -map` is also needed,
  and without `select =*` the backend omits the black box declarations from its output.

### ABI and debug access (phase 2)

- `ahs_get_module` needed `extern "C"` in the header; added.
- `eval()` returning 0/1 and `commit()` returning 0/1 are sufficient for the scheduler.
- Memories are readable **and writable** through `ahs_debug_item.data`; the design sees
  external writes, so a ROM component can fill HDL memories at runtime. Initial contents
  from an `initial` loop work. `$readmemh` was not tested.
- `ahs_debug_item` cannot express CXXRTL's multi-part items (`lsb_at`) or a memory's first
  index (`zero_at`). The spike skips multi-part items. Extend the struct in phase 2.
- Some debug values are "outlines" that must be evaluated before reading, so a pointer
  cached from `enum_debug` can go stale. The ABI needs a way to refresh them.

## Open questions

- **Glitches during settle.** `eval()` runs several times before `commit()`. With a gated or
  muxed clock whose path crosses several modules, an intermediate value could create a false
  edge, leaving a pending register or memory write behind. Evaluating instances in
  combinational dependency order should prevent it. Not implemented or tested.
- Black-box behaviour through more than one level of hierarchy was not tested, and neither
  was the scheduler on a design with more than one level of children.
- Cutting a module that has both its own logic and children was tested on `comb_top` and
  `race_top` only, with one library per parent.
- VHDL coverage (records, packages, functions, type generics) was not explored.
- Only GCC on Linux was used.
