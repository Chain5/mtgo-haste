#!/usr/bin/env bash
# Regenerates the C++ and C# protocol code from protocol/haste.fbs, with the pinned flatc.
set -euo pipefail
cd "$(dirname "$0")/.."

[ -f build/linux-debug/build.ninja ] || cmake --preset linux-debug
cmake --build build/linux-debug --target flatc

flatc=build/linux-debug/_deps/flatbuffers-build/flatc
rm -rf protocol/generated
"$flatc" --cpp --scoped-enums --gen-object-api --gen-compare --filename-suffix _generated -o protocol/generated/cpp protocol/haste.fbs
"$flatc" --csharp --gen-onefile --gen-object-api -o protocol/generated/csharp protocol/haste.fbs
