cmake_minimum_required(VERSION 3.25)
project(mtgo-haste LANGUAGES C CXX)

option(HASTE_BUILD_GODOT "Build the Godot extension (the first build compiles godot-cpp)" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

# Keep this version equal to Google.FlatBuffers in agent/Haste.Agent.csproj: generated code checks it.
# flatc is built only natively; the generated code is committed (scripts/generate-protocol.sh).
set(FLATBUFFERS_BUILD_TESTS OFF)
set(FLATBUFFERS_INSTALL OFF)
set(FLATBUFFERS_BUILD_FLATLIB OFF)
set(FLATBUFFERS_BUILD_FLATHASH OFF)
if(CMAKE_CROSSCOMPILING)
  set(FLATBUFFERS_BUILD_FLATC OFF)
endif()
FetchContent_Declare(flatbuffers
  GIT_REPOSITORY https://github.com/google/flatbuffers.git
  GIT_TAG v25.2.10
  GIT_SHALLOW ON
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(flatbuffers)
FetchContent_GetProperties(flatbuffers)

add_library(haste_warnings INTERFACE)
target_compile_options(haste_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow)

add_subdirectory(client/core)
if(WIN32)
  add_subdirectory(client/pipe)
endif()
if(HASTE_BUILD_GODOT)
  add_subdirectory(client/godot)
endif()

if(WIN32)
  add_subdirectory(bootstrap)
  add_subdirectory(client/injector)
  add_subdirectory(tests/bootstrap)
  add_subdirectory(tests/pipe)
else()
  enable_testing()
  add_subdirectory(tests)
endif()
