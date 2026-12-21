# Built against the 4.5 API: it loads in Godot 4.5 and every later 4.x.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(GODOTCPP_TARGET template_debug CACHE STRING "" FORCE)
else()
  set(GODOTCPP_TARGET template_release CACHE STRING "" FORCE)
endif()
set(GODOTCPP_DISABLE_EXCEPTIONS OFF CACHE BOOL "" FORCE) # the core reports a corrupt stream with one
FetchContent_Declare(godot-cpp
  GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
  GIT_TAG godot-4.5-stable
  GIT_SHALLOW ON
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(godot-cpp)

add_library(haste_godot SHARED
  src/register_types.cpp
  src/table/haste_table.cpp
  src/table/step_bar.cpp
  src/table/player_panel.cpp
  src/table/stack_window.cpp
  src/table/table_settings.cpp
  src/panels/chat_panel.cpp
  src/panels/choice_panel.cpp
  src/panels/results_panel.cpp
  src/panels/shortcut_bar.cpp
  src/panels/sideboard_panel.cpp
  src/cards/card_view.cpp
  src/cards/card_images.cpp
  src/common/draw_utils.cpp
  src/common/icons.cpp)
target_include_directories(haste_godot PRIVATE src)
target_link_libraries(haste_godot PRIVATE haste_core haste_warnings godot::cpp)
if(WIN32)
  target_link_libraries(haste_godot PRIVATE haste_pipe)
endif()

# Normally written by the editor. Without it Godot does not know HasteTable until somebody opens the project there.
file(WRITE ${CMAKE_CURRENT_SOURCE_DIR}/project/.godot/extension_list.cfg "res://haste.gdextension\n")

set_target_properties(haste_godot PROPERTIES
  PREFIX ""
  OUTPUT_NAME haste
  LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/project/bin
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/project/bin)
