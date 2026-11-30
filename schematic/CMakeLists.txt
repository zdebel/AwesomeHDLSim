# Schematic model and layout, free of Qt so that they can be tested on their own.
add_library(ahs_schematic STATIC
  src/layout.cpp
  src/netlist.cpp
  src/positions.cpp)
add_library(ahs::schematic ALIAS ahs_schematic)
target_include_directories(ahs_schematic
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${PROJECT_SOURCE_DIR}/core/src)  # json_file.h
target_link_libraries(ahs_schematic
  PUBLIC ahs::core
  PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(ahs_schematic PRIVATE ${AHS_WARNINGS})
