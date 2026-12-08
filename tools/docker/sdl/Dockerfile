# Build image for the native SDL2 port (TARGET_SDL) on Linux.
#
# Ubuntu 22.04 matches the host (Pop!_OS 22.04, glibc 2.35), so binaries built
# here run on the host against its libSDL2. Both x86-64 and 32-bit (-m32)
# builds are supported; the 32-bit one keeps arena VAs pointer-sized.
#
# Build:  tools/docker/sdl/run.sh --build-image
# Use:    tools/docker/sdl/run.sh make native-full ...
FROM ubuntu:22.04

ARG DEBIAN_FRONTEND=noninteractive

RUN dpkg --add-architecture i386 \
 && apt-get update \
 && apt-get install -y --no-install-recommends \
      build-essential gcc-multilib make pkg-config \
      libsdl2-dev libsdl2-dev:i386 \
      libgles2-mesa-dev:i386 libegl1:i386 \
      gdb valgrind xxd file git ca-certificates \
      python3 python3-pip python3-venv \
 && rm -rf /var/lib/apt/lists/*

# Python tools used by the repo (lifter, difftest, arena/endian generators).
# Versions match the host venv (build/venv).
RUN pip3 install --no-cache-dir \
      pefile==2024.8.26 capstone==5.0.9 unicorn==2.1.4 PyYAML==6.0.3

# The runner script passes the host uid/gid; HOME must be writable for them.
ENV HOME=/tmp
WORKDIR /src
