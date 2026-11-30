add_library(ahs_compiler STATIC src/compiler.cpp)
add_library(ahs::compiler ALIAS ahs_compiler)
target_include_directories(ahs_compiler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ahs_compiler PUBLIC ahs::sdk)
target_compile_options(ahs_compiler PRIVATE ${AHS_WARNINGS})

# Header that module wrappers are compiled against, next to the CXXRTL runtime.
add_library(ahs_module_runtime INTERFACE)
add_library(ahs::module_runtime ALIAS ahs_module_runtime)
target_include_directories(ahs_module_runtime INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/runtime/include)
target_link_libraries(ahs_module_runtime INTERFACE ahs::sdk)
