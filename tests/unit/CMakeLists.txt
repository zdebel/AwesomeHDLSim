add_executable(ahs-unit-tests
  test_basics.cpp
  test_board.cpp
  test_compiler.cpp
  test_design.cpp
  test_library.cpp
  test_memory.cpp
  test_runner.cpp
  test_schematic.cpp
  test_simulator.cpp)
target_link_libraries(ahs-unit-tests
  PRIVATE ahs::core ahs::compiler ahs::schematic Catch2::Catch2WithMain)
target_include_directories(ahs-unit-tests PRIVATE ${PROJECT_SOURCE_DIR}/compiler/src)
target_compile_options(ahs-unit-tests PRIVATE ${AHS_WARNINGS})

# Small module libraries for the loader and elaboration tests, one per variant.
function(ahs_fake_library name variant)
  add_library(${name} MODULE fake_library.cpp)
  target_link_libraries(${name} PRIVATE ahs::sdk)
  target_compile_definitions(${name} PRIVATE FAKE_${variant})
  set_target_properties(${name} PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
  target_compile_definitions(ahs-unit-tests PRIVATE ${variant}_LIBRARY="$<TARGET_FILE:${name}>")
  add_dependencies(ahs-unit-tests ${name})
endfunction()

ahs_fake_library(fake_good GOOD)
ahs_fake_library(fake_old_abi OLD_ABI)
ahs_fake_library(fake_no_symbol NO_SYMBOL)

add_test(NAME unit COMMAND ahs-unit-tests)
