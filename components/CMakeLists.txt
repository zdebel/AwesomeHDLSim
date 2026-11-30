# The built-in components, each a plugin loaded at run time.
set(AHS_COMPONENT_OUTPUT_DIR ${CMAKE_BINARY_DIR}/components)

add_custom_target(ahs_components)

# ahs_component(<type> <sources>...)
function(ahs_component name)
  add_library(ahs_comp_${name} MODULE ${ARGN})
  target_include_directories(ahs_comp_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/common)
  target_link_libraries(ahs_comp_${name} PRIVATE ahs::sdk)
  target_compile_options(ahs_comp_${name} PRIVATE ${AHS_WARNINGS})
  set_target_properties(ahs_comp_${name} PROPERTIES
    PREFIX "" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY ${AHS_COMPONENT_OUTPUT_DIR})
  add_dependencies(ahs_components ahs_comp_${name})
endfunction()

# The visual side of the components, for the GUI.
if(AHS_BUILD_GUI)
  find_package(Qt6 6.4 QUIET COMPONENTS Widgets)
endif()
add_custom_target(ahs_component_views)
function(ahs_component_view type directory)
  if(NOT AHS_BUILD_GUI OR NOT Qt6Widgets_FOUND)
    return()
  endif()
  add_library(ahs_view_${type} MODULE ${directory}/view.cpp)
  target_link_libraries(ahs_view_${type} PRIVATE ahs::sdk Qt6::Widgets)
  target_compile_options(ahs_view_${type} PRIVATE ${AHS_WARNINGS})
  set_target_properties(ahs_view_${type} PROPERTIES
    PREFIX "" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY ${AHS_COMPONENT_OUTPUT_DIR})
  add_dependencies(ahs_component_views ahs_view_${type})
endfunction()

ahs_component_view(button button)
ahs_component_view(clock clock)
ahs_component_view(led_bar led)
ahs_component_view(reset reset)
ahs_component_view(seven_segment sevenseg)
ahs_component_view(switch switch)
ahs_component_view(rom rom)
ahs_component_view(uart uart)
ahs_component_view(vga vga)
ahs_component_view(dip dip)
ahs_component_view(slider slider)
ahs_component_view(led_matrix matrix)

ahs_component(button button/button.cpp)
ahs_component(clock clock/clock.cpp)
ahs_component(led_bar led/led.cpp)
ahs_component(reset reset/reset.cpp)
ahs_component(seven_segment sevenseg/sevenseg.cpp)
ahs_component(switch switch/switch.cpp)
ahs_component(uart uart/uart.cpp)
ahs_component(vga vga/vga.cpp)
ahs_component(dip dip/dip.cpp)
ahs_component(slider slider/slider.cpp)
ahs_component(led_matrix matrix/matrix.cpp)
# The ROM reads files with the same code as the engine.
ahs_component(rom rom/rom.cpp ${PROJECT_SOURCE_DIR}/core/src/memory_file.cpp)
target_include_directories(ahs_comp_rom PRIVATE ${PROJECT_SOURCE_DIR}/core/include)
