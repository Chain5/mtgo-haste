add_library(haste_pipe STATIC pipe_client.cpp)
target_link_libraries(haste_pipe PUBLIC haste_core PRIVATE haste_warnings)
