# Pure C++: no Godot and no Win32, so it builds and is tested on Linux.
add_library(haste_core STATIC attack_all.cpp choice_list.cpp frame_reader.cpp frame_writer.cpp game_state.cpp interaction.cpp playable.cpp prompt_text.cpp replay.cpp sideboard.cpp table_layout.cpp)
target_include_directories(haste_core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/.. ${PROJECT_SOURCE_DIR}/protocol/generated/cpp)
target_include_directories(haste_core SYSTEM PUBLIC ${flatbuffers_SOURCE_DIR}/include)
target_link_libraries(haste_core PRIVATE haste_warnings)
