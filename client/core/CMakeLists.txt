# Pure C++: no Godot and no Win32, so it builds and is tested on Linux.
add_library(haste_core STATIC
  stream/frame_reader.cpp
  stream/frame_writer.cpp
  stream/replay.cpp
  game/game_state.cpp
  game/attack_all.cpp
  game/playable.cpp
  game/sideboard.cpp
  interaction/interaction.cpp
  interaction/choice_list.cpp
  interaction/prompt_text.cpp
  layout/table_layout.cpp)
target_include_directories(haste_core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/.. ${PROJECT_SOURCE_DIR}/protocol/generated/cpp)
target_include_directories(haste_core SYSTEM PUBLIC ${flatbuffers_SOURCE_DIR}/include)
target_link_libraries(haste_core PRIVATE haste_warnings)
