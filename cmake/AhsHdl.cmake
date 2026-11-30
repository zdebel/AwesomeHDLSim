# Builds module libraries and design manifests from HDL with hand-written Yosys
# scripts and wrappers. The compiler of phase 3 will generate both.

set(AHS_YOSYS ${AHS_OSS_CAD_ROOT}/bin/yosys)
set(AHS_CXXRTL_INCLUDE ${AHS_OSS_CAD_ROOT}/share/yosys/include/backends/cxxrtl/runtime)

# Runs a Yosys script that writes `outputs`. SOURCES are dependencies.
function(ahs_yosys name)
  cmake_parse_arguments(A "" "" "OUTPUTS;SOURCES;SCRIPT" ${ARGN})
  set(ys ${CMAKE_CURRENT_BINARY_DIR}/gen/${name}.ys)
  list(JOIN A_SCRIPT "\n" AHS_YS)
  file(CONFIGURE OUTPUT ${ys} CONTENT "@AHS_YS@\n" @ONLY)
  add_custom_command(
    OUTPUT ${A_OUTPUTS}
    COMMAND ${AHS_YOSYS} -q -s ${ys}
    DEPENDS ${ys} ${A_SOURCES}
    COMMENT "Yosys: ${name}"
    VERBATIM)
endfunction()

# ahs_module(<target> WRAPPER <file> SOURCES <files>... SCRIPT <yosys command>...)
# SCRIPT elaborates the design so that the wanted module is the top. The wrapper
# includes AHS_DESIGN_HEADER.
function(ahs_module name)
  cmake_parse_arguments(A "" "WRAPPER" "SOURCES;SCRIPT;DEFINES" ${ARGN})
  set(gen ${CMAKE_CURRENT_BINARY_DIR}/gen)
  # write_cxxrtl rejects the $buf cells that read_slang can leave behind.
  ahs_yosys(${name}
    OUTPUTS ${gen}/${name}.cc ${gen}/${name}.h
    SOURCES ${A_SOURCES}
    SCRIPT ${A_SCRIPT} "proc" "opt_clean" "write_cxxrtl -header ${gen}/${name}.cc")
  add_library(${name} MODULE ${A_WRAPPER} ${gen}/${name}.cc)
  target_include_directories(${name} PRIVATE ${gen})
  target_include_directories(${name} SYSTEM PRIVATE ${AHS_CXXRTL_INCLUDE})
  target_link_libraries(${name} PRIVATE ahs::module_runtime)
  target_compile_definitions(${name} PRIVATE AHS_DESIGN_HEADER="${name}.h" ${A_DEFINES})
  target_compile_options(${name} PRIVATE -O2)
  set_target_properties(${name} PROPERTIES
    PREFIX "" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/modules)
endfunction()

# ahs_design(<name> SOURCES <files>... SCRIPT <yosys command>...
#            LIBRARIES <netlist module>=<target>...)
# Writes designs/<name>/netlist.json and design.json; target design_<name>.
function(ahs_design name)
  cmake_parse_arguments(A "" "" "SOURCES;SCRIPT;LIBRARIES" ${ARGN})
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/designs/${name})
  file(MAKE_DIRECTORY ${dir})
  ahs_yosys(design_${name}
    OUTPUTS ${dir}/netlist.json
    SOURCES ${A_SOURCES}
    SCRIPT ${A_SCRIPT} "proc" "opt_clean" "write_json ${dir}/netlist.json")
  set(entries)
  set(targets)
  foreach(pair IN LISTS A_LIBRARIES)
    string(REGEX MATCH "^([^=]+)=(.+)$" matched "${pair}")
    if(NOT matched)
      message(FATAL_ERROR "ahs_design(${name}): expected module=target, got '${pair}'")
    endif()
    list(APPEND entries "\"${CMAKE_MATCH_1}\": \"$<TARGET_FILE:${CMAKE_MATCH_2}>\"")
    list(APPEND targets ${CMAKE_MATCH_2})
  endforeach()
  list(JOIN entries ",\n    " entries)
  file(GENERATE OUTPUT ${dir}/design.json CONTENT
"{
  \"netlist\": \"netlist.json\",
  \"libraries\": {
    ${entries}
  }
}
")
  add_custom_target(design_${name} ALL DEPENDS ${dir}/netlist.json)
  add_dependencies(design_${name} ${targets})
endfunction()
