#!/bin/sh
# Run a command in the MK4 SDL build container, with the repo mounted at the
# same path as on the host and files owned by the calling user.
#
#   tools/docker/sdl/run.sh --build-image          build/refresh the image
#   tools/docker/sdl/run.sh make native-full       any command, run in the repo
#   tools/docker/sdl/run.sh                        interactive shell
#
# SDL_CFLAGS/SDL_LIBS/NATIVE_CC are exported for the Makefile (its defaults
# point at Homebrew). Builds are 32-bit (-m32) by default; override with
# NATIVE_CC="cc" SDL_LIBS="-lSDL2 -lm -ldl" for 64-bit.
set -eu

IMAGE=${MK4_SDL_IMAGE:-mk4-sdl-build:22.04}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
DOCKER=${DOCKER:-docker}

if [ "${1:-}" = "--build-image" ]; then
    exec $DOCKER build -t "$IMAGE" "$HERE"
fi

if ! $DOCKER image inspect "$IMAGE" >/dev/null 2>&1; then
    $DOCKER build -t "$IMAGE" "$HERE"
fi

TTY=
[ -t 0 ] && [ -t 1 ] && TTY=-it
[ $# -eq 0 ] && set -- bash

exec $DOCKER run --rm $TTY \
    --user "$(id -u):$(id -g)" \
    -v "$ROOT:$ROOT" -w "$ROOT" \
    -e SDL_CFLAGS="-I/usr/include/SDL2 -D_REENTRANT" \
    -e NATIVE_CC="${NATIVE_CC:-cc -m32}" \
    -e SDL_LIBS="${SDL_LIBS:--L/usr/lib/i386-linux-gnu -lSDL2 -lm -ldl}" \
    -e SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-dummy}" \
    "$IMAGE" "$@"
