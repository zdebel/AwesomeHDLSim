# Header that module wrappers are compiled against, next to the CXXRTL runtime.
set(AHS_RUNTIME_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/runtime/include)

add_library(ahs_compiler STATIC
  src/build.cpp
  src/codegen.cpp
  src/diagnostics.cpp
  src/dual_edge.cpp
  src/files.cpp
  src/source_fixes.cpp
  src/process_posix.cpp
  src/project_document.cpp
  src/settings.cpp
  src/sources.cpp
  src/toolchain.cpp
  src/tristate.cpp
  src/vhdl_interface.cpp
  src/yosys.cpp)
add_library(ahs::compiler ALIAS ahs_compiler)
target_include_directories(ahs_compiler
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${PROJECT_SOURCE_DIR}/core/src)  # json_file.h
target_link_libraries(ahs_compiler
  PUBLIC ahs::core
  PRIVATE nlohmann_json::nlohmann_json)
# Where generated modules find their headers, until there is an install step.
target_compile_definitions(ahs_compiler PRIVATE
  AHS_SDK_INCLUDE_DIR="${PROJECT_SOURCE_DIR}/sdk/include"
  AHS_RUNTIME_INCLUDE_DIR="${AHS_RUNTIME_INCLUDE_DIR}")
target_compile_options(ahs_compiler PRIVATE ${AHS_WARNINGS})
