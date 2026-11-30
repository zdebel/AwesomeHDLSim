add_executable(ahs-run src/main.cpp)
target_link_libraries(ahs-run PRIVATE ahs::core ahs::compiler)
