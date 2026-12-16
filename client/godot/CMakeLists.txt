# Built against the 4.5 API: it loads in Godot 4.5 and every later 4.x.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(GODOTCPP_TARGET template_debug CACHE STRING "" FORCE)
else()
  set(GODOTCPP_TARGET template_release CACHE STRING "" FORCE)
endif()
FetchContent_Declare(godot-cpp
  GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
  GIT_TAG godot-4.5-stable
  GIT_SHALLOW ON
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(godot-cpp)

add_library(haste_godot SHARED src/register_types.cpp src/haste_table.cpp)
target_link_libraries(haste_godot PRIVATE haste_core haste_warnings godot::cpp)
set_target_properties(haste_godot PROPERTIES
  PREFIX ""
  OUTPUT_NAME haste
  LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/project/bin
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/project/bin)
