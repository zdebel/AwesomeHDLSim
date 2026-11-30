add_library(ahs_core STATIC src/core.cpp)
add_library(ahs::core ALIAS ahs_core)
target_include_directories(ahs_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ahs_core PUBLIC ahs::sdk)
