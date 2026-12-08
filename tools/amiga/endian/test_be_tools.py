#!/usr/bin/env python3
"""Host tests for the Amiga BE arena tooling (WP2.7).

Builds a minimal PE fixture for the arena extractor, then checks the fixup
list and the fight-script walk against game/MK4.EXE (required).
"""
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools' / 'decomp'))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import extract_arena  # noqa: E402
import gen_be_arena  # noqa: E402
import gen_be_fixups  # noqa: E402


def make_pe() -> bytes:
    data = bytearray(0x400)
    data[0:2] = b'MZ'
    pe = 0x80
    struct.pack_into('<I', data, 0x3c, pe)
    struct.pack_into('<I', data, pe, 0x00004550)          # PE\0\0
    struct.pack_into('<H', data, pe + 6, 1)               # one section
    struct.pack_into('<H', data, pe + 20, 0xE0)           # optional header
    struct.pack_into('<I', data, pe + 24 + 28, 0x00400000)  # image base
    struct.pack_into('<I', data, pe + 24 + 60, 0x200)     # size of headers

    sec = pe + 24 + 0xE0
    data[sec:sec + 8] = b'.data\0\0\0'
    struct.pack_into('<I', data, sec + 8, 0x200)          # virtual size
    struct.pack_into('<I', data, sec + 12, 0x1000)        # virtual address
    struct.pack_into('<I', data, sec + 16, 0x200)         # raw size
    struct.pack_into('<I', data, sec + 20, 0x200)         # raw pointer
    data[0x200:0x400] = bytes((i * 7 + 3) & 0xff for i in range(0x200))
    return bytes(data)


def test_extract():
    with tempfile.TemporaryDirectory() as td:
        exe = Path(td) / 'fixture.exe'
        exe.write_bytes(make_pe())

        image_base, arena, sections = extract_arena.build_arena(exe)
        assert image_base == 0x00400000
        assert len(arena) == 0x2000, hex(len(arena))
        assert arena[0:2] == b'MZ'
        assert arena[0x1000:0x1200] == make_pe()[0x200:0x400]
        assert sections and sections[0]['name'] == '.data'

        arena2 = gen_be_arena.load_arena_from_exe(exe)
        assert arena2 == arena


def test_fixups():
    fixups, skipped = gen_be_fixups.load_fixups()
    assert fixups, 'no fixups'
    assert any(f['name'] == 'g_resetCfgDefaults' for f in fixups)

    ordered = sorted(fixups, key=lambda f: f['va'])
    for a, b in zip(ordered, ordered[1:]):
        assert a['va'] + a['width'] * a['count'] <= b['va'], \
            'overlap: %s and %s' % (a['name'], b['name'])
    assert skipped is not None


def test_scripts():
    runs = gen_be_fixups.load_scripts()
    assert runs, 'no script runs'
    seen = set()
    for run in runs:
        assert run['width'] == 4 and run['count'] >= 1
        assert run['va'] % 4 == 0
        seen.update(range(run['va'], run['va'] + 4 * run['count']))
    # The turn-around script word that read back as opcode 0 (see the
    # handoff): 0x4ee988 = 0x22000000 is reached from its entry 0x4ee958.
    assert 0x4ee988 in seen, 'turn-around script word not walked'
    # Coalesced, non-overlapping runs, in address order.
    ordered = sorted(runs, key=lambda r: r['va'])
    for a, b in zip(ordered, ordered[1:]):
        assert a['va'] + 4 * a['count'] <= b['va'], 'overlap script runs'
    assert runs == gen_be_fixups.load_scripts(), 'non-deterministic walk'
    # The word must survive coalescing against the other sources, and the
    # ambiguous/skipped count must not grow (the plan's gate). Explicit
    # entries win over the measured map, so a deliberate explicit range skips
    # the measured entries it replaces: the u16 sound-effect and tag tables
    # (343545368: 368 -> 2080) and the scene-tag cells (d5afd974b: 2093),
    # both byte-checked against MK4.EXE. Raise this only for such a change,
    # and say so in its commit.
    fixups, skipped = gen_be_fixups.load_fixups()
    covered = set()
    for f in fixups:
        covered.update(range(f['va'], f['va'] + f['width'] * f['count']))
    assert 0x4ee988 in covered, 'turn-around word lost in load_fixups'
    assert len(skipped) == 2093, 'skipped fixups changed: %d' % len(skipped)


def main():
    test_extract()
    test_fixups()
    test_scripts()
    print('test_be_tools OK (%d fixups, %d script runs)'
          % (len(gen_be_fixups.load_fixups()[0]),
             len(gen_be_fixups.load_scripts())))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
