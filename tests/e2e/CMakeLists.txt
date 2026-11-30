include(${PROJECT_SOURCE_DIR}/cmake/AhsHdl.cmake)

set(HDL ${PROJECT_SOURCE_DIR}/tests/hdl)
set(W ${CMAKE_CURRENT_SOURCE_DIR}/wrappers)
set(SLANG "plugin -i slang")
set(GHDL "plugin -i ghdl")

# A module without children, elaborated on its own.
#   ahs_leaf(<target> <module> <file> [<parameter>=<value>])
function(ahs_leaf target module file)
  set(generics)
  set(params "")
  foreach(p IN LISTS ARGN)
    string(APPEND generics " -G ${p}")
    set(params "${p}")
  endforeach()
  ahs_module(${target} WRAPPER ${W}/${module}.cpp SOURCES ${HDL}/${file}
    DEFINES AHS_PARAMS="${params}"
    SCRIPT "${SLANG}" "read_slang ${HDL}/${file} --top ${module}${generics}")
endfunction()

# A design twice over: <name> with one library per module, and <name>_flat as a
# single flattened library to compare against.
#   ahs_both(<name> TOP <module> SOURCES <files>... READ <commands>... LIBRARIES ...)
function(ahs_both name)
  cmake_parse_arguments(A "" "TOP" "SOURCES;READ;LIBRARIES;CHILDREN" ${ARGN})
  list(TRANSFORM A_SOURCES PREPEND ${HDL}/)
  set(files)
  foreach(f IN LISTS A_SOURCES)
    if(NOT f MATCHES "\\.vhd$")
      string(APPEND files " ${f}")
    endif()
  endforeach()
  set(read "${SLANG}" ${A_READ} "read_slang${files} --top ${A_TOP}")
  set(hier "${SLANG}" ${A_READ} "read_slang${files} --top ${A_TOP} --keep-hierarchy"
      "hierarchy -top ${A_TOP}" "proc")

  # The top module with its child instances cut out.
  ahs_module(${name}_top WRAPPER ${W}/${A_TOP}.cpp SOURCES ${A_SOURCES}
    DEFINES AHS_CUT
    SCRIPT ${hier} "expose -evert ${A_TOP}/t:${A_CHILDREN}" "hierarchy -top ${A_TOP}")
  ahs_design(${name} SOURCES ${A_SOURCES} SCRIPT ${hier}
    LIBRARIES ${A_TOP}=${name}_top ${A_LIBRARIES})

  ahs_module(${name}_flat_top WRAPPER ${W}/${A_TOP}.cpp SOURCES ${A_SOURCES} SCRIPT ${read})
  # read_slang flattens what it elaborates; flatten also covers imported VHDL.
  ahs_design(${name}_flat SOURCES ${A_SOURCES}
    SCRIPT ${read} "hierarchy -top ${A_TOP}" "proc" "flatten"
    LIBRARIES ${A_TOP}=${name}_flat_top)
endfunction()

# --- Leaf modules ---
ahs_leaf(counter_w4 counter counter.sv WIDTH=4)
ahs_leaf(counter_w8 counter counter.sv WIDTH=8)
ahs_leaf(adder adder adder.sv)
ahs_leaf(clkbuf clkbuf clkbuf.sv)
ahs_leaf(stage_r1 stage stage.sv ROUNDS=1)
ahs_leaf(gated_inverter gated_inverter loop_top.sv)
ahs_leaf(inverter inverter glitch_top.sv)
ahs_leaf(blinky blinky blinky.sv)
ahs_leaf(ram ram ram.sv)
ahs_module(debounce WRAPPER ${W}/debounce.cpp SOURCES ${HDL}/debounce.vhd
  DEFINES AHS_PARAMS="STABLE=4"
  SCRIPT "${GHDL}" "ghdl --std=08 ${HDL}/debounce.vhd -e debounce")

# --- Designs without hierarchy ---
foreach(m blinky ram)
  ahs_design(${m} SOURCES ${HDL}/${m}.sv
    SCRIPT "${SLANG}" "read_slang ${HDL}/${m}.sv --top ${m}" "hierarchy -top ${m}"
    LIBRARIES ${m}=${m})
endforeach()

# --- Hierarchical designs ---
ahs_both(hier TOP hier_top SOURCES counter.sv hier_top.sv CHILDREN "counter*"
  LIBRARIES "counter$hier_top.u_a=counter_w4" "counter$hier_top.u_b=counter_w8")
ahs_both(comb TOP comb_top SOURCES adder.sv comb_top.sv CHILDREN "adder*"
  LIBRARIES "adder$comb_top.u_first=adder" "adder$comb_top.u_second=adder")
ahs_both(race TOP race_top SOURCES clkbuf.sv race_top.sv CHILDREN "clkbuf*"
  LIBRARIES "clkbuf$race_top.u_buf=clkbuf")
set(stages)
foreach(i RANGE 7)
  list(APPEND stages "stage$pipe_top.u${i}=stage_r1")
endforeach()
ahs_both(pipe TOP pipe_top SOURCES stage.sv pipe_top.sv CHILDREN "stage*" LIBRARIES ${stages})
ahs_both(loop TOP loop_top SOURCES loop_top.sv CHILDREN "gated_inverter*"
  LIBRARIES "gated_inverter$loop_top.u_inv=gated_inverter")
ahs_both(glitch TOP glitch_top SOURCES glitch_top.sv CHILDREN "inverter*"
  LIBRARIES "inverter$glitch_top.u_inv=inverter")
ahs_both(mixed TOP mixed_top SOURCES debounce.vhd mixed_top.sv CHILDREN "debounce"
  READ "${GHDL}" "ghdl --std=08 ${HDL}/debounce.vhd -e debounce"
  LIBRARIES debounce=debounce)

# The middle level of deep_top: one library serves both of its instances.
set(deep_files counter.sv deep_top.sv)
list(TRANSFORM deep_files PREPEND ${HDL}/)
list(JOIN deep_files " " deep_files_arg)
ahs_module(deep_mid WRAPPER ${W}/mid.cpp SOURCES ${deep_files}
  SCRIPT "${SLANG}" "read_slang ${deep_files_arg} --top deep_top --keep-hierarchy"
    "hierarchy -top deep_top" "proc"
    "expose -evert mid$deep_top.u_x/t:counter*"
    "hierarchy -top mid$deep_top.u_x"
    "rename mid$deep_top.u_x mid")
ahs_both(deep TOP deep_top SOURCES counter.sv deep_top.sv CHILDREN "mid*"
  LIBRARIES "mid$deep_top.u_x=deep_mid" "mid$deep_top.u_y=deep_mid"
    "counter$deep_top.u_x.u_c=counter_w4" "counter$deep_top.u_y.u_c=counter_w4")

add_executable(ahs-e2e-tests test_designs.cpp)
target_link_libraries(ahs-e2e-tests PRIVATE ahs::core Catch2::Catch2WithMain)
target_compile_options(ahs-e2e-tests PRIVATE ${AHS_WARNINGS})
target_compile_definitions(ahs-e2e-tests PRIVATE
  DESIGN_DIR="${CMAKE_CURRENT_BINARY_DIR}/designs")
add_test(NAME e2e.designs COMMAND ahs-e2e-tests)

# ahs-run against golden waveforms, and its diagnostics.
function(ahs_golden name design time)
  add_test(NAME e2e.golden.${name}
    COMMAND ${CMAKE_COMMAND}
      -DAHS_RUN=$<TARGET_FILE:ahs-run>
      -DPROJECT=${CMAKE_CURRENT_SOURCE_DIR}/projects/${name}.ahs.json
      -DDESIGN=${CMAKE_CURRENT_BINARY_DIR}/designs/${design}/design.json
      -DTIME=${time}
      -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/${name}.vcd
      -DGOLDEN=${PROJECT_SOURCE_DIR}/tests/golden/${name}.vcd
      -P ${CMAKE_CURRENT_SOURCE_DIR}/golden.cmake)
endfunction()
ahs_golden(blinky blinky 800ns)
ahs_golden(hier hier 800ns)

add_test(NAME e2e.loop_error
  COMMAND ahs-run ${CMAKE_CURRENT_SOURCE_DIR}/projects/loop.ahs.json
    --design ${CMAKE_CURRENT_BINARY_DIR}/designs/loop/design.json --time 1us)
set_tests_properties(e2e.loop_error PROPERTIES PASS_REGULAR_EXPRESSION
  "combinational loop between module instances at 50 ns.*loop_top\\.u_inv\\.y  \\(loop_top\\.u_inv -> loop_top\\)")
