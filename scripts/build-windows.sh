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

dotnet build agent/Haste.Agent.csproj -c Release

rm -rf build/dist
mkdir -p build/dist
cp build/windows-release/bootstrap/Haste.Bootstrap.dll build/windows-release/client/injector/haste-inject.exe build/dist/
cp agent/bin/Release/net472/*.dll build/dist/
ls -l build/dist
