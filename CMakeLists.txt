cmake_minimum_required(VERSION 3.24)
project(AwesomeHDLSim VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(AHS_OSS_CAD_ROOT "$ENV{HOME}/tools/oss-cad-suite" CACHE PATH
    "Root of the pinned OSS CAD Suite installation")
option(AHS_BUILD_SPIKE "Build the phase 1 proof of concept (needs OSS CAD Suite)" ON)
option(AHS_BUILD_TESTS "Build the unit and end-to-end tests" ON)
option(AHS_HDL_TESTS "Build the tests that compile HDL (needs OSS CAD Suite)" ON)
option(AHS_BUILD_GUI "Build the Qt application (needs Qt 6 and KSyntaxHighlighting)" ON)

if(NOT MSVC)
  set(AHS_WARNINGS -Wall -Wextra)
endif()

find_package(Threads REQUIRED)
include(cmake/Dependencies.cmake)

enable_testing()

add_subdirectory(sdk)
add_subdirectory(components)
add_subdirectory(core)
add_subdirectory(compiler)
add_subdirectory(schematic)
add_subdirectory(cli)
if(AHS_BUILD_GUI)
  add_subdirectory(gui)
endif()

if(AHS_BUILD_TESTS)
  add_subdirectory(tests)
endif()

if(AHS_BUILD_SPIKE)
  add_subdirectory(spike)
endif()
