add_library(ahs_compiler STATIC src/compiler.cpp)
add_library(ahs::compiler ALIAS ahs_compiler)
target_include_directories(ahs_compiler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ahs_compiler PUBLIC ahs::sdk)
