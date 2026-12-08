#!/bin/sh
# Cross-compile tools/amiga/tests/test_*.c for m68k AmigaOS (libnix20).
# The resulting binaries are run on the target/Amiberry; the host runner
# (run_host_tests.sh) is still the fast local gate.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
cd "$ROOT"
CC=${CC_M68K:-m68k-amigaos-gcc}
OUT=${OUT:-build/test/m68k}
mkdir -p "$OUT"
ENDIAN_SRCS=$(ls src/platform/amiga/endian/*.c 2>/dev/null || true)
PLATFORM_SRCS="src/platform/amiga/timer_math.c src/platform/amiga/video_pixfmt.c"

for src in tools/amiga/tests/test_*.c; do
    [ -f "$src" ] || continue
    name=$(basename "$src" .c)
    extra_srcs=
    case "$name" in
        test_be_arena)   extra_srcs=src/audio/reset_config.c ;;
        test_file_amiga) extra_srcs=src/platform/amiga/file_amiga.c ;;
        test_arena_io)   extra_srcs=src/portable/arena.c ;;
        test_input)      extra_srcs=src/platform/amiga/input_amiga.c ;;
        test_joystick)   extra_srcs=src/platform/amiga/joystick_amiga.c ;;
        test_q12_matrix) extra_srcs="src/engine/mat3x3_vec_mul6_bit.c \
src/engine/matrix_transform3x3_q12.c" ;;
        test_amiga_hooks) extra_srcs=src/platform/amiga/hooks_amiga.c ;;
    esac
    extra=
    # m68k is a real big-endian host; the endian test's alternative branch
    # asserts the BE byte layout, which is the production behaviour here.
    [ "$name" = test_endian ] && extra=-DMK4_TEST_FORCE_BE_HOST
    "$CC" -mcrt=nix20 -m68040 -O2 -g \
        -DNON_MATCHING -DTARGET_PORTABLE -DMK4_ARENA $extra \
        -Iinclude -Isrc/platform/amiga/endian -Isrc/platform/amiga \
        "$src" $extra_srcs $ENDIAN_SRCS $PLATFORM_SRCS \
        -o "$OUT/$name"
    printf 'built %s\n' "$OUT/$name"
done
