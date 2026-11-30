add_library(ahs_sdk INTERFACE)
add_library(ahs::sdk ALIAS ahs_sdk)
target_include_directories(ahs_sdk INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
