#!/usr/bin/env bash
# Builds everything a Windows machine needs into build/dist, from Linux.
# Uses the local mingw-w64 when there is one, otherwise the Docker image.
set -euo pipefail
cd "$(dirname "$0")/.."

build='cmake --preset windows-release && cmake --build --preset windows-release'
if command -v x86_64-w64-mingw32-g++-posix > /dev/null; then
  bash -c "$build"
else
  docker build -q -t mtgo-haste-mingw docker
  docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:$PWD" -w "$PWD" mtgo-haste-mingw bash -c "$build"
fi

# The bootstrap against a fake CLR, and the pipe. Needs Wine; the prefix is ours, never ~/.wine.
if command -v wine > /dev/null; then
  WINEPREFIX="$PWD/build/wine" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree=n;mshtml=" DISPLAY= \
    wine build/windows-release/tests/bootstrap/bootstrap_test.exe \
    build/windows-release/bootstrap/Haste.Bootstrap.dll
  WINEPREFIX="$PWD/build/wine" WINEDEBUG=-all DISPLAY= wine build/windows-release/tests/pipe/pipe_test.exe
else
  echo "Wine not found: bootstrap and pipe tests SKIPPED" >&2
fi

dotnet build agent/Haste.Agent.csproj -c Release

rm -rf build/dist
mkdir -p build/dist
cp build/windows-release/bootstrap/Haste.Bootstrap.dll build/windows-release/client/injector/haste-inject.exe build/dist/
cp LICENSE LICENSE-EXCEPTION.txt build/dist/
cp agent/bin/Release/net472/*.dll build/dist/
# The client is the Godot project with our DLL in it, opened by the Godot executable of the Windows machine.
cp -r client/godot/project build/dist/client
rm -f build/dist/client/bin/*.so
ls -l build/dist
