find_package(Qt6 6.4 QUIET COMPONENTS Widgets)
# Only with Qt: the package config fails hard when its Qt dependency is missing.
if(Qt6Widgets_FOUND)
  find_package(KF6SyntaxHighlighting QUIET)
endif()
if(NOT Qt6Widgets_FOUND OR NOT KF6SyntaxHighlighting_FOUND)
  message(WARNING "Qt 6 Widgets or KSyntaxHighlighting not found: not building the GUI "
          "(install them or set -DAHS_BUILD_GUI=OFF)")
  return()
endif()

add_library(ahs_gui STATIC
  app/build_controller.cpp
  board/board_panel.cpp
  app/main_window.cpp
  app/panels.cpp
  app/settings.cpp
  app/simulation_controller.cpp
  app/theme.cpp
  editor/code_editor.cpp
  editor/editor_tabs.cpp
  memview/memory_panel.cpp
  memview/terminal_panel.cpp
  schematic/schematic_panel.cpp
  wave/wave_panel.cpp)
add_library(ahs::gui ALIAS ahs_gui)
set_target_properties(ahs_gui PROPERTIES AUTOMOC ON)
target_include_directories(ahs_gui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ahs_gui
  PUBLIC ahs::core ahs::compiler ahs::schematic Qt6::Widgets KF6::SyntaxHighlighting
  PRIVATE ${CMAKE_DL_LIBS})
# The engine has members called signals(), which Qt's keyword macros would break.
target_compile_definitions(ahs_gui PUBLIC QT_NO_KEYWORDS)
target_compile_options(ahs_gui PRIVATE ${AHS_WARNINGS})

add_executable(ahs-gui app/main.cpp)
target_link_libraries(ahs-gui PRIVATE ahs::gui)
target_compile_options(ahs-gui PRIVATE ${AHS_WARNINGS})
add_dependencies(ahs_gui ahs_components ahs_component_views)
