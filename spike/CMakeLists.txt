# Phase 1 proof of concept: HDL -> Yosys -> CXXRTL -> module .so -> host.
if(WIN32)
  message(FATAL_ERROR "The spike is Linux only; configure with -DAHS_BUILD_SPIKE=OFF")
endif()

set(YOSYS ${AHS_OSS_CAD_ROOT}/bin/yosys)
set(CXXRTL_INCLUDE ${AHS_OSS_CAD_ROOT}/share/yosys/include/backends/cxxrtl/runtime)
if(NOT EXISTS ${YOSYS} OR NOT EXISTS ${CXXRTL_INCLUDE}/cxxrtl/cxxrtl.h)
  message(FATAL_ERROR "OSS CAD Suite not found in '${AHS_OSS_CAD_ROOT}'. "
          "Set -DAHS_OSS_CAD_ROOT=<dir> or -DAHS_BUILD_SPIKE=OFF.")
endif()

set(HDL ${PROJECT_SOURCE_DIR}/tests/hdl)
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/gen)
set(MODULE_DIR ${CMAKE_CURRENT_BINARY_DIR}/modules)
file(MAKE_DIRECTORY ${GEN})

# Targets are prefixed with "spike_"; the libraries are named <name>.so.
# spike_module(<name> WRAPPER <file> SOURCES <hdl>... SCRIPT <yosys command>...
#            [DEFINES <def>...])
function(spike_module name)
  cmake_parse_arguments(A "" "WRAPPER" "SOURCES;SCRIPT;DEFINES" ${ARGN})
  set(ys ${GEN}/${name}.ys)
  # write_cxxrtl rejects the $buf cells that read_slang can leave behind;
  # opt_clean turns them into plain connections.
  if(NOT "opt_clean" IN_LIST A_SCRIPT)
    list(APPEND A_SCRIPT "proc" "opt_clean")
  endif()
  list(APPEND A_SCRIPT "write_cxxrtl -header ${GEN}/${name}.cc")
  list(JOIN A_SCRIPT "\n" AHS_YS)
  file(CONFIGURE OUTPUT ${ys} CONTENT "@AHS_YS@\n" @ONLY)
  list(TRANSFORM A_SOURCES PREPEND ${HDL}/)
  add_custom_command(
    OUTPUT ${GEN}/${name}.cc ${GEN}/${name}.h
    COMMAND ${YOSYS} -q -s ${ys}
    DEPENDS ${ys} ${A_SOURCES}
    COMMENT "Yosys: ${name}"
    VERBATIM)
  set(target spike_${name})
  add_library(${target} MODULE wrappers/${A_WRAPPER} ${GEN}/${name}.cc)
  target_include_directories(${target} PRIVATE ${GEN} common)
  target_include_directories(${target} SYSTEM PRIVATE ${CXXRTL_INCLUDE})
  target_link_libraries(${target} PRIVATE ahs::sdk)
  target_compile_definitions(${target} PRIVATE AHS_DESIGN_HEADER="${name}.h" ${A_DEFINES})
  target_compile_options(${target} PRIVATE -O2)
  set_target_properties(${target} PROPERTIES
    OUTPUT_NAME ${name} PREFIX "" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY ${MODULE_DIR})
  set_property(GLOBAL APPEND PROPERTY AHS_SPIKE_MODULES ${target})
endfunction()

set(SLANG "plugin -i slang")
set(GHDL "plugin -i ghdl")

# Turns the per-instance modules "<module>$<top>.<inst>" that read_slang
# --keep-hierarchy produces into black boxes named "<module>_<inst>".
function(ahs_blackbox_script out module top)
  set(cmds)
  foreach(inst IN LISTS ARGN)
    set(old "${module}$${top}.${inst}")
    list(APPEND cmds
      "rename ${old} ${module}_${inst}"
      "chtype -map ${old} ${module}_${inst}"
      "setattr -mod -set cxxrtl_blackbox 1 ${module}_${inst}"
      "blackbox ${module}_${inst}")
  endforeach()
  set(${out} "${cmds}" PARENT_SCOPE)
endfunction()

# "select =*" is required: without it write_cxxrtl omits black box declarations.
set(BOX_TAIL "opt_clean" "select =*")

spike_module(blinky WRAPPER blinky.cpp SOURCES blinky.sv SCRIPT
  "${SLANG}" "read_slang ${HDL}/blinky.sv --top blinky")

foreach(w 4 8)
  spike_module(counter_w${w} WRAPPER counter.cpp SOURCES counter.sv
    DEFINES AHS_WIDTH=${w}
    SCRIPT "${SLANG}" "read_slang ${HDL}/counter.sv --top counter -G WIDTH=${w}")
endforeach()

set(hier_read "read_slang ${HDL}/counter.sv ${HDL}/hier_top.sv --top hier_top")
spike_module(hier_flat WRAPPER hier_top.cpp SOURCES counter.sv hier_top.sv SCRIPT
  "${SLANG}" "${hier_read}")
ahs_blackbox_script(boxes counter hier_top u_a u_b)
spike_module(hier_bb WRAPPER hier_top.cpp SOURCES counter.sv hier_top.sv
  DEFINES AHS_BLACKBOX SCRIPT
  "${SLANG}" "${hier_read} --keep-hierarchy" "hierarchy -top hier_top" "proc"
  ${boxes} ${BOX_TAIL})

spike_module(adder WRAPPER adder.cpp SOURCES adder.sv SCRIPT
  "${SLANG}" "read_slang ${HDL}/adder.sv --top adder")
set(comb_read "read_slang ${HDL}/adder.sv ${HDL}/comb_top.sv --top comb_top")
spike_module(comb_flat WRAPPER comb_top.cpp SOURCES adder.sv comb_top.sv SCRIPT
  "${SLANG}" "${comb_read}")
ahs_blackbox_script(boxes adder comb_top u_first u_second)
spike_module(comb_bb WRAPPER comb_top.cpp SOURCES adder.sv comb_top.sv
  DEFINES AHS_BLACKBOX SCRIPT
  "${SLANG}" "${comb_read} --keep-hierarchy" "hierarchy -top comb_top" "proc"
  ${boxes} ${BOX_TAIL})
spike_module(comb_cut WRAPPER comb_top.cpp SOURCES adder.sv comb_top.sv
  DEFINES AHS_CUT SCRIPT
  "${SLANG}" "${comb_read} --keep-hierarchy" "hierarchy -top comb_top" "proc"
  "expose -evert comb_top/t:adder*" "hierarchy -top comb_top" "opt_clean")

foreach(s 4 9)
  spike_module(debounce_s${s} WRAPPER debounce.cpp SOURCES debounce.vhd
    DEFINES AHS_PARAMS="STABLE=${s}" SCRIPT
    "${GHDL}" "ghdl --std=08 -gSTABLE=${s} ${HDL}/debounce.vhd -e debounce")
endforeach()
set(mixed_read
  "ghdl --std=08 ${HDL}/debounce.vhd -e debounce"
  "read_slang ${HDL}/mixed_top.sv --top mixed_top")
spike_module(mixed_flat WRAPPER mixed_top.cpp SOURCES debounce.vhd mixed_top.sv SCRIPT
  "${SLANG}" "${GHDL}" ${mixed_read})
spike_module(mixed_bb WRAPPER mixed_top.cpp SOURCES debounce.vhd mixed_top.sv
  DEFINES AHS_BLACKBOX SCRIPT
  "${SLANG}" "${GHDL}" ${mixed_read} "hierarchy -top mixed_top" "proc"
  "setattr -mod -set cxxrtl_blackbox 1 debounce" "blackbox debounce" ${BOX_TAIL})

spike_module(clkbuf WRAPPER clkbuf.cpp SOURCES clkbuf.sv SCRIPT
  "${SLANG}" "read_slang ${HDL}/clkbuf.sv --top clkbuf")
set(race_read "read_slang ${HDL}/clkbuf.sv ${HDL}/race_top.sv --top race_top")
spike_module(race_flat WRAPPER race_top.cpp SOURCES clkbuf.sv race_top.sv SCRIPT
  "${SLANG}" "${race_read}")
ahs_blackbox_script(boxes clkbuf race_top u_buf)
spike_module(race_bb WRAPPER race_top.cpp SOURCES clkbuf.sv race_top.sv
  DEFINES AHS_BLACKBOX SCRIPT
  "${SLANG}" "${race_read} --keep-hierarchy" "hierarchy -top race_top" "proc"
  ${boxes} ${BOX_TAIL})
spike_module(race_cut WRAPPER race_top.cpp SOURCES clkbuf.sv race_top.sv
  DEFINES AHS_CUT SCRIPT
  "${SLANG}" "${race_read} --keep-hierarchy" "hierarchy -top race_top" "proc"
  "expose -evert race_top/t:clkbuf*" "hierarchy -top race_top" "opt_clean")

spike_module(ram WRAPPER ram.cpp SOURCES ram.sv SCRIPT
  "${SLANG}" "read_slang ${HDL}/ram.sv --top ram")

ahs_blackbox_script(boxes stage pipe_top u0 u1 u2 u3 u4 u5 u6 u7)
foreach(r 1 16)
  spike_module(stage_r${r} WRAPPER stage.cpp SOURCES stage.sv
    DEFINES AHS_PARAMS="ROUNDS=${r}" SCRIPT
    "${SLANG}" "read_slang ${HDL}/stage.sv --top stage -G ROUNDS=${r}")
  set(pipe_read
    "read_slang ${HDL}/stage.sv ${HDL}/pipe_top.sv --top pipe_top -G ROUNDS=${r}")
  spike_module(pipe_flat_r${r} WRAPPER pipe_top.cpp SOURCES stage.sv pipe_top.sv
    DEFINES AHS_PARAMS="ROUNDS=${r}" SCRIPT "${SLANG}" "${pipe_read}")
  spike_module(pipe_bb_r${r} WRAPPER pipe_top.cpp SOURCES stage.sv pipe_top.sv
    DEFINES AHS_BLACKBOX AHS_PARAMS="ROUNDS=${r}" SCRIPT
    "${SLANG}" "${pipe_read} --keep-hierarchy" "hierarchy -top pipe_top" "proc"
    ${boxes} ${BOX_TAIL})
endforeach()

get_property(modules GLOBAL PROPERTY AHS_SPIKE_MODULES)

add_library(spike_host STATIC host/host.cpp)
target_include_directories(spike_host PUBLIC host)
target_link_libraries(spike_host PUBLIC ahs::sdk ${CMAKE_DL_LIBS})
target_compile_definitions(spike_host PRIVATE AHS_SPIKE_MODULE_DIR="${MODULE_DIR}")

foreach(exe loader tests bench)
  add_executable(spike-${exe} ${exe}.cpp)
  target_link_libraries(spike-${exe} PRIVATE spike_host)
  target_compile_options(spike-${exe} PRIVATE -Wall -Wextra)
  add_dependencies(spike-${exe} ${modules})
endforeach()

add_test(NAME spike.blinky COMMAND spike-loader)
add_test(NAME spike.tests COMMAND spike-tests)
