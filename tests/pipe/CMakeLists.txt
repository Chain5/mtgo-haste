# The real PipeClient against a small server in the same process. Runs under Wine: see scripts/build-windows.sh.
add_executable(pipe_test pipe_test.cpp)
target_link_libraries(pipe_test PRIVATE haste_pipe haste_warnings)
