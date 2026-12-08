#!/usr/bin/env python3
"""Diff an Amiga arena dump against the SDL (little-endian) reference.

Both sides run the same boot, so at a matching frame every word of the image
should agree once byte order is accounted for. A word that matches under no
byte order is a real divergence; runs of them name the table that is wrong.

The width of the data is taken from config/amiga_be_widths.txt. Anything else
may match as a 4-byte, 2-byte or byte-identical word, since BSS is untyped.

Usage:
    python3 tools/amiga/endian/compare_arena.py sdl.bin amiga.bin [--limit N]
"""
import argparse
import struct
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
WIDTHS = ROOT / 'config' / 'amiga_be_widths.txt'
IMAGE_BASE = 0x00400000
FIRST_VA = 0x004d2000    # .text is not data, and code is native on m68k


def load_widths():
    widths = {}
    if WIDTHS.exists():
        for line in WIDTHS.read_text().splitlines():
            if not line.startswith('#'):
                va, width, _, count = line.split()
                for i in range(int(count)):
                    widths[int(va, 16) + i * int(width)] = int(width)
    return widths


def same(le, be):
    if le == be:
        return True
    if le == be[::-1]:
        return True
    return le[1::-1] + le[3:1:-1] == be


def compare(sdl, amiga):
    widths = load_widths()
    size = min(len(sdl), len(amiga)) & ~3
    diffs = []
    skip = 0
    for off in range(FIRST_VA - IMAGE_BASE, size, 4):
        if off < skip:
            continue
        le = sdl[off:off + 4]
        be = amiga[off:off + 4]
        va = off + IMAGE_BASE
        if widths.get(va) == 8:
            skip = off + 8
            if sdl[off:off + 8] != amiga[off:off + 8][::-1]:
                diffs.append(va)
            continue
        if le == be:
            continue
        if widths.get(va) == 4:
            if le != be[::-1]:
                diffs.append(va)
        elif not same(le, be):
            diffs.append(va)
    return diffs


def runs(diffs, gap=0x20):
    out = []
    for va in diffs:
        if out and va - out[-1][1] <= gap:
            out[-1][1] = va
            out[-1][2] += 1
        else:
            out.append([va, va, 1])
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('sdl')
    ap.add_argument('amiga')
    ap.add_argument('--limit', type=int, default=60)
    args = ap.parse_args()

    sdl = Path(args.sdl).read_bytes()
    amiga = Path(args.amiga).read_bytes()
    diffs = compare(sdl, amiga)
    print('%d differing words in %d runs' % (len(diffs), len(runs(diffs))))
    page = Counter(va >> 16 for va in diffs)
    print('by 64K page:', ' '.join('%04x:%d' % kv
                                   for kv in sorted(page.items())[:40]))
    for lo, hi, n in sorted(runs(diffs), key=lambda r: r[0])[:args.limit]:
        off = lo - IMAGE_BASE
        le = struct.unpack_from('<I', sdl, off)[0]
        be = struct.unpack_from('>I', amiga, off)[0]
        print('  %08x..%08x n=%-5d sdl=%08x amiga=%08x' % (lo, hi, n, le, be))
    return 0


if __name__ == '__main__':
    sys.exit(main())
