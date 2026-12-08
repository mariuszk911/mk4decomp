#!/bin/sh
# Compile and run every tools/amiga/tests/test_*.c with the host compiler.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
cd "$ROOT"
CC=${CC_HOST:-cc}
OUT=build/test/host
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
        test_records_defaults) extra_srcs=src/engine/records_load_defaults.c ;;
        test_copy_byte_until_null) extra_srcs=src/engine/copy_byte_until_null.c ;;
        test_hotkey) extra_srcs=src/platform/sdl/hotkey.c ;;
    esac
    variants="host"
    [ "$name" = test_endian ] && variants="host be"
    for variant in $variants; do
        extra=
        [ "$variant" = be ] && extra=-DMK4_TEST_FORCE_BE_HOST
        "$CC" -DNON_MATCHING -DTARGET_PORTABLE -DMK4_ARENA -Iinclude \
            -Isrc/platform/amiga/endian -Isrc/platform/amiga -O2 -Wall -Wextra $extra \
            "$src" $extra_srcs $ENDIAN_SRCS $PLATFORM_SRCS -o "$OUT/${name}_${variant}"
        "$OUT/${name}_${variant}"
        printf 'PASS  %s (%s)\n' "$name" "$variant"
    done
done
