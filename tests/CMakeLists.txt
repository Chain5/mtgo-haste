FetchContent_Declare(doctest
  GIT_REPOSITORY https://github.com/doctest/doctest.git
  GIT_TAG v2.5.3
  GIT_SHALLOW ON
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(doctest)

add_executable(haste_core_tests core/core_tests.cpp)
target_link_libraries(haste_core_tests PRIVATE haste_core haste_warnings doctest::doctest)
add_test(NAME core COMMAND haste_core_tests)

# C# writes the frames with the agent's own code, C++ reads them back.
set(fixture ${CMAKE_CURRENT_BINARY_DIR}/from-csharp.frames)
add_test(NAME write_csharp_fixture
  COMMAND dotnet run --project ${CMAKE_CURRENT_SOURCE_DIR}/protocol-fixture -- ${fixture})
add_test(NAME read_csharp_fixture COMMAND haste_core_tests ${fixture})
set_tests_properties(write_csharp_fixture PROPERTIES FIXTURES_SETUP csharp_frames)
set_tests_properties(read_csharp_fixture PROPERTIES FIXTURES_REQUIRED csharp_frames)

if(EXISTS ${PROJECT_SOURCE_DIR}/external/mtgo)
  # The other way round: C++ writes a command, the agent's code reads it.
  set(command_fixture ${CMAKE_CURRENT_BINARY_DIR}/from-cpp.frame)
  add_test(NAME write_cpp_command COMMAND haste_core_tests --write-command ${command_fixture})
  add_test(NAME agent COMMAND dotnet run --project ${CMAKE_CURRENT_SOURCE_DIR}/agent -- ${command_fixture})
  set_tests_properties(write_cpp_command PROPERTIES FIXTURES_SETUP cpp_command)
  set_tests_properties(agent PROPERTIES FIXTURES_REQUIRED cpp_command)
  # The agent's log goes here instead of the developer's home.
  set_tests_properties(agent PROPERTIES ENVIRONMENT XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR})
else()
  message(WARNING "external/mtgo (the .dll files of an MTGO installation) is missing: the agent is not tested")
endif()
