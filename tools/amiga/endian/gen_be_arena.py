#!/usr/bin/env python3
"""Build a big-endian arena image from the original MK4.EXE.

Primary WP2.7 path: read the original LE PE image, extract the flat arena the
same way tools/decomp/extract_arena.py does, apply the typed fixups in
config/amiga_be_fixups.yaml, and write build/amiga/arena_be.bin (not
committed). The runtime equivalent is MK4_BE_Arena in be_arena.c; both read
the same fixup list.

The output is for offline/emulator use and for host golden work. The normal
Amiga boot still loads a raw arena.bin and applies MK4_BE_Arena at startup;
pass `--be-arena` to main_amiga.c to skip the runtime fixer.

Usage:
    python3 tools/amiga/endian/gen_be_arena.py --exe game/MK4.EXE
    python3 tools/amiga/endian/gen_be_arena.py --arena build/data/arena.bin
    python3 tools/amiga/endian/gen_be_arena.py --self-test
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ROOT / 'tools' / 'decomp'))

import gen_be_fixups  # noqa: E402


IMAGE_BASE = 0x00400000


def load_arena_from_exe(exe):
    import extract_arena

    image_base, arena, _ = extract_arena.build_arena(exe)
    if image_base != IMAGE_BASE:
        raise SystemExit('unexpected image base 0x%x (expected 0x%x)'
                         % (image_base, IMAGE_BASE))
    return arena


def apply_fixups(arena, fixups):
    for f in fixups:
        off = f['va'] - IMAGE_BASE
        width = f['width']
        count = f['count']
        span = width * count
        if off < 0 or off + span > len(arena):
            raise SystemExit('fixup %s at 0x%x is outside the arena (size 0x%x)'
                             % (f['name'], f['va'], len(arena)))
        for j in range(count):
            p = off + j * width
            v = int.from_bytes(arena[p:p + width], 'little')
            arena[p:p + width] = v.to_bytes(width, 'big')


def self_test():
    arena = bytearray(0x01000000)
    fixups, _ = gen_be_fixups.load_fixups()
    assert fixups, 'no fixups configured'

    expected = []
    for f in fixups:
        off = f['va'] - IMAGE_BASE
        vals = [0x11223344 + i + (f['va'] & 0xff) for i in range(f['count'])]
        for j, v in enumerate(vals):
            p = off + j * f['width']
            arena[p:p + f['width']] = (v & ((1 << (8 * f['width'])) - 1)) \
                .to_bytes(f['width'], 'little')
        expected.append((off, f['width'], vals))

    sentinel = b'BYTES-MUST-NOT-SWAP'
    sentinel_off = min(off + w * len(v) for off, w, v in expected) + 0x40
    arena[sentinel_off:sentinel_off + len(sentinel)] = sentinel

    apply_fixups(arena, fixups)

    for off, width, vals in expected:
        for j, v in enumerate(vals):
            p = off + j * width
            got = int.from_bytes(arena[p:p + width], 'big')
            assert got == (v & ((1 << (8 * width)) - 1)), \
                'fixup mismatch at 0x%x' % (IMAGE_BASE + p)
    assert bytes(arena[sentinel_off:sentinel_off + len(sentinel)]) == sentinel, \
        'byte string was modified'
    print('gen_be_arena self-test OK (%d fixups)' % len(fixups))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe', default=str(ROOT / 'game' / 'MK4.EXE'))
    ap.add_argument('--arena', help='use an already extracted arena.bin')
    ap.add_argument('--out', default=str(ROOT / 'build' / 'amiga' / 'arena_be.bin'))
    ap.add_argument('--self-test', action='store_true')
    args = ap.parse_args()

    if args.self_test:
        self_test()
        return 0

    if args.arena:
        arena = bytearray(Path(args.arena).read_bytes())
    else:
        exe = Path(args.exe)
        if not exe.is_file():
            raise SystemExit('missing %s; pass --exe or --arena' % exe)
        arena = load_arena_from_exe(exe)

    fixups, _ = gen_be_fixups.load_fixups()
    apply_fixups(arena, fixups)

    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(arena)
    Path(str(out) + '.be').write_text('MK4BE\n')
    print('wrote %s (0x%x bytes) + .be marker' % (out, len(arena)))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
