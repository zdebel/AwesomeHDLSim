# Tests that compile HDL. The test designs are projects built with `ahs-run
# --build` as a CTest fixture; the other tests simulate the results.
set(projects ${CMAKE_CURRENT_SOURCE_DIR}/projects)
set(designs ${CMAKE_CURRENT_BINARY_DIR}/designs)

set(tool_environment
  "AHS_OSS_CAD_ROOT=${AHS_OSS_CAD_ROOT}"
  "CXX=${CMAKE_CXX_COMPILER}")
if(CMAKE_GENERATOR MATCHES "Ninja")
  list(APPEND tool_environment "AHS_NINJA=${CMAKE_MAKE_PROGRAM}")
endif()

foreach(name blinky ram hier hier_flat comb comb_flat race race_flat pipe pipe_flat
        deep deep_flat mixed mixed_flat glitch glitch_flat ddr ddr_flat dual dual_flat scan_test memory_edges loop)
  add_test(NAME e2e.build.${name}
    COMMAND ahs-run ${projects}/${name}.ahs.json --build --cache ${designs}/${name})
  set_tests_properties(e2e.build.${name} PROPERTIES
    FIXTURES_SETUP designs ENVIRONMENT "${tool_environment}")
endforeach()

# The examples must build; their tests simulate them with their own boards.
foreach(name uart_echo vga_pattern framebuffer rom_leds playground sprites)
  add_test(NAME e2e.build.${name}
    COMMAND ahs-run ${PROJECT_SOURCE_DIR}/examples/${name}/${name}.ahs.json
      --build --cache ${designs}/${name})
  set_tests_properties(e2e.build.${name} PROPERTIES
    FIXTURES_SETUP designs ENVIRONMENT "${tool_environment}")
endforeach()

add_executable(ahs-e2e-tests test_designs.cpp test_compiler.cpp)
target_link_libraries(ahs-e2e-tests PRIVATE ahs::core ahs::compiler Catch2::Catch2WithMain
  nlohmann_json::nlohmann_json)
target_compile_options(ahs-e2e-tests PRIVATE ${AHS_WARNINGS})
target_compile_definitions(ahs-e2e-tests PRIVATE
  DESIGN_DIR="${designs}"
  PROJECT_DIR="${projects}"
  HDL_DIR="${PROJECT_SOURCE_DIR}/tests/hdl"
  EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples"
  WORK_DIR="${CMAKE_CURRENT_BINARY_DIR}/work")

add_test(NAME e2e.designs COMMAND ahs-e2e-tests "[designs]")
add_test(NAME e2e.compiler COMMAND ahs-e2e-tests "[compiler]")
set_tests_properties(e2e.compiler PROPERTIES ENVIRONMENT "${tool_environment}")

# ahs-run against golden waveforms, and its diagnostics.
function(ahs_golden name time)
  add_test(NAME e2e.golden.${name}
    COMMAND ${CMAKE_COMMAND}
      -DAHS_RUN=$<TARGET_FILE:ahs-run>
      -DPROJECT=${projects}/${name}.ahs.json
      -DDESIGN=${designs}/${name}/design.json
      -DTIME=${time}
      -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/${name}.vcd
      -DGOLDEN=${PROJECT_SOURCE_DIR}/tests/golden/${name}.vcd
      -P ${CMAKE_CURRENT_SOURCE_DIR}/golden.cmake)
endfunction()
ahs_golden(blinky 800ns)
ahs_golden(hier 800ns)

add_test(NAME e2e.loop_error
  COMMAND ahs-run ${projects}/loop.ahs.json --design ${designs}/loop/design.json --time 1us)
set_tests_properties(e2e.loop_error PROPERTIES PASS_REGULAR_EXPRESSION
  "combinational loop between module instances at 50 ns.*loop_top\\.u_inv\\.y  \\(loop_top\\.u_inv -> loop_top\\)")

set_tests_properties(e2e.designs e2e.golden.blinky e2e.golden.hier e2e.loop_error
  PROPERTIES FIXTURES_REQUIRED designs)
