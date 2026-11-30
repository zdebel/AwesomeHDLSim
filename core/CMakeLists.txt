add_library(ahs_core STATIC
  src/design.cpp
  src/library.cpp
  src/project.cpp
  src/runner.cpp
  src/simulator.cpp
  src/sources.cpp
  src/time.cpp
  src/vcd.cpp)
add_library(ahs::core ALIAS ahs_core)
target_include_directories(ahs_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ahs_core
  PUBLIC ahs::sdk Threads::Threads
  PRIVATE nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
target_compile_options(ahs_core PRIVATE ${AHS_WARNINGS})
