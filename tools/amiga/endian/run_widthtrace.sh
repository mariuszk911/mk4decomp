#!/bin/bash
# Build the SDL reference with every load/store hooked (widthtrace.c) from a
# clean export of HEAD, run scripted scenarios headless, and regenerate
# config/amiga_be_widths.txt. Needs SDL2, game/ and build/data/arena.bin, plus
# capstone and pefile for gen_be_widths.py (PYTHON selects the interpreter).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
OUT=$ROOT/build/test/widthtrace
PY=${PYTHON:-python3}
rm -rf "$OUT"; mkdir -p "$OUT/ref" "$OUT/obj" "$OUT/runs"
cd "$ROOT"
git archive HEAD src include tools/decomp/native_full_srcs.txt | tar -x -C "$OUT/ref"

COMMON="-DNON_MATCHING -DMK4_ARENA -DTARGET_SDL -DMK4_NATIVE_FULL -Iinclude $(sdl2-config --cflags)
 -O1 -g1 -w -fno-pie -D__stdcall= -D__cdecl= -D_stdcall= -D__fastcall= -D_GNU_SOURCE -fcommon"
HOOKS="-fsanitize=thread -fno-builtin-memcpy -fno-builtin-memset -fno-builtin-memmove"
# The seed loader reads every global as u32 and is not engine behaviour.
PLAIN='native_globals.c|native_codeptr_table.c'
cd "$OUT/ref"
for src in src/platform/sdl/*.c src/portable/arena.c $(cat tools/decomp/native_full_srcs.txt); do
    echo "$src"
done | sort -u | xargs -P "$(nproc)" -I{} bash -c '
    src={}; obj=../obj/$(echo "$src" | tr / _).o; flags="'"$COMMON"'"
    [[ $src =~ ('"$PLAIN"')$ ]] || flags="$flags '"$HOOKS"'"
    gcc $flags -c "$src" -o "$obj"'
gcc -O2 -g -fno-pie -c "$ROOT/tools/amiga/endian/widthtrace.c" -o ../wt.o
gcc -no-pie -o ../MK4.wt ../obj/*.o ../wt.o \
    -Wl,--wrap=memcpy,--wrap=memmove,--wrap=memset,--wrap=fread \
    $(sdl2-config --libs) -lm -ldl

cd "$ROOT"
run() {
    name=$1; shift
    mkdir -p "$OUT/runs/$name"
    env MK4_HEADLESS=1 MK4_GAME_DIR=game MK4_ARENA_BIN=build/data/arena.bin \
        WT_OUT="$OUT/runs/$name" "$@" timeout "${WT_SECONDS:-270}" "$OUT/MK4.wt" \
        > "$OUT/runs/$name/log.txt" 2>&1 || true
}
FIGHT_KEYS=1500:39,1520:37,1540:38,1560:40,1600:65,1640:83,1680:90,1720:88,1800:39,1900:65,1950:83,2000:90,2050:88,2300:37
run attract MK4_MAX_FRAMES=16000 MK4_START=10 &
run menu MK4_MAX_FRAMES=16000 MK4_MAIN_MENU=40 \
    MK4_KEYS=300:40,340:40,380:40,420:38,460:38,500:38,560:13,700:13,900:13,1100:13,1300:39,1400:13,1600:13,1800:13,2200:13,2600:13,3000:13 &
ARCADE=200:13,600:85,1000:85,1400:85,1800:85
run arcade0 MK4_MAX_FRAMES=9000 MK4_MAIN_MENU=40 MK4_KEYS=$ARCADE,2400:39,2500:37,2600:85 &
run arcade1 MK4_MAX_FRAMES=9000 MK4_MAIN_MENU=40 \
    MK4_KEYS=200:13,600:39,640:39,680:40,720:85,1000:85,1400:85,1800:85 &
run team MK4_MAX_FRAMES=9000 MK4_MAIN_MENU=40 MK4_KEYS=300:40,340:13,800:85,1200:85,1600:85,2000:85 &
i=0
for p in "0 1 0" "2 3 1" "4 5 2" "6 7 3" "8 9 4" "10 11 5"; do
    set -- $p
    run "f$i" MK4_MAX_FRAMES=16000 MK4_BOOT_MATCH=1 MK4_P1=$1 MK4_P2=$2 \
        MK4_ARENA_IDX=$3 MK4_KEYS=$FIGHT_KEYS &
    i=$((i + 1))
done
wait
"$PY" tools/amiga/endian/gen_be_widths.py --trace "$OUT"/runs/*/static.tsv
"$PY" tools/amiga/endian/gen_be_fixups.py
