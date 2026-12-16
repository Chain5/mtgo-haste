add_executable(haste-inject main.cpp injector.cpp)
target_link_options(haste-inject PRIVATE -municode)
target_compile_definitions(haste-inject PRIVATE UNICODE _UNICODE)
target_link_libraries(haste-inject PRIVATE haste_warnings)
