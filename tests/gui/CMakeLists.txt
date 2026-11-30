find_package(Qt6 6.4 QUIET COMPONENTS Test)
if(NOT Qt6Test_FOUND)
  message(WARNING "Qt Test not found: skipping the GUI tests")
  return()
endif()

add_executable(ahs-gui-tests test_gui.cpp)
set_target_properties(ahs-gui-tests PROPERTIES AUTOMOC ON)
target_link_libraries(ahs-gui-tests PRIVATE ahs::gui Qt6::Test)
target_compile_options(ahs-gui-tests PRIVATE ${AHS_WARNINGS})

set(hdl OFF)
if(AHS_HDL_TESTS AND EXISTS ${AHS_OSS_CAD_ROOT}/bin/yosys)
  set(hdl ON)
endif()
target_compile_definitions(ahs-gui-tests PRIVATE
  HDL_DIR="${PROJECT_SOURCE_DIR}/tests/hdl"
  EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples"
  WORK_DIR="${CMAKE_CURRENT_BINARY_DIR}/work"
  AHS_GUI_HDL_TESTS=$<BOOL:${hdl}>)

add_test(NAME gui COMMAND ahs-gui-tests)
set(environment
  "QT_QPA_PLATFORM=offscreen"
  "AHS_OSS_CAD_ROOT=${AHS_OSS_CAD_ROOT}"
  "CXX=${CMAKE_CXX_COMPILER}")
if(CMAKE_GENERATOR MATCHES "Ninja")
  list(APPEND environment "AHS_NINJA=${CMAKE_MAKE_PROGRAM}")
endif()
set_tests_properties(gui PROPERTIES ENVIRONMENT "${environment}")
