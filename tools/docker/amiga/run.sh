#!/bin/sh
# Run a command in the MK4 Amiga build container, with the repo mounted at
# /work and files owned by the calling user.
#
#   tools/docker/amiga/run.sh --build-image                 build the image
#   tools/docker/amiga/run.sh make amiga-dist TARGET=amiga  any command
#   tools/docker/amiga/run.sh                               interactive shell
set -eu

IMAGE=${MK4_AMIGA_IMAGE:-mk4-amiga-build}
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
    --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$ROOT:/work" -w /work \
    "$IMAGE" "$@"
