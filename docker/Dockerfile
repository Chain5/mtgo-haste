# Windows cross-compiler, for machines without mingw-w64 installed.
FROM ubuntu:24.04
RUN apt-get update \
  && apt-get install -y --no-install-recommends \
    ca-certificates cmake git g++ g++-mingw-w64-x86-64-posix ninja-build python3 \
  && rm -rf /var/lib/apt/lists/*
