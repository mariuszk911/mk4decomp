#!/usr/bin/env python3
"""Derive config/amiga_be_widths.txt: the access width of initialized data.

The arena's initialized sections are about 330 KB of little-endian data with
no type information. Rather than discovering tables one crash at a time, this
tool classifies them from evidence, strongest first:

  1. traced   - runtime reads recorded by tools/amiga/endian/widthtrace.c in
                the SDL build, which is the behavioural reference. An address
                that is only ever read as a byte is byte data.
  2. static   - memory operands in the original MK4.EXE (.text), which also
                covers code the traced scenarios never reached.
  3. relocation - the {target, value} table OrListLoop walks at 0x4d8e80.
  4. pointer  - aligned dwords whose value is a VA in the image, for records
                reached only through code that no scenario executed.
  5. words    - neighbours of a measured u16, so a u16 table converts whole. A
                trace sees single entries, and half a table left little-endian
                reads as garbage (the sound id table at 0x4ef998).
  6. fill     - dwords between two measured dwords, close enough to belong to
                the same record table. A trace only sees the fields a scenario
                read, which leaves holes in tables of u32 records such as the
                camera scripts at 0x4e3900.
  7. numeric  - whole runs of unclaimed dwords that read as sign-extended u32
                values and hold no byte or word evidence. The traces saw about
                seventy u32 reads for each u16 read, so unread game tables are
                overwhelmingly dwords (stage layouts, camera scripts).

Text is protected: a dword inside a NUL-terminated string is never swapped
without direct width evidence, and byte evidence vetoes (3) to (7).

Usage:
    python3 tools/amiga/endian/gen_be_widths.py --exe game/MK4.EXE \\
        --trace build/test/widthtrace/*/static.tsv
"""
import argparse
import struct
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'config' / 'amiga_be_widths.txt'
IMAGE_BASE = 0x00400000
TEXT_END = 0x004d2000
IMAGE_END = 0x00fa1000
RELOC_TABLE = 0x004d8e80
WORD_REACH = 0x100       # how far a u16 anchor claims its unclaimed neighbours
FILL_GAP = 0x40          # largest hole bridged between two measured dwords
GAME_DATA = (0x004d5000, 0x00522000)  # below the CRT's byte tables and doubles
NUMERIC_RATIO = 0.6      # sign-extended share a run needs to count as u32
NUMERIC_MIN = 4          # shortest run judged; tiny runs prove nothing
IAT_END = 0x004d2254  # import thunks; resolved by the host, never read


def load_pe(exe):
    import pefile

    pe = pefile.PE(str(exe), fast_load=True)
    sections = {s.Name.rstrip(b'\0').decode(): s for s in pe.sections}
    init = []
    for name in ('.rdata', '.data'):
        s = sections[name]
        start = IMAGE_BASE + s.VirtualAddress
        size = min(s.Misc_VirtualSize, s.SizeOfRawData)
        init.append((start, start + size, s.get_data()[:size]))
    text = sections['.text']
    return init, IMAGE_BASE + text.VirtualAddress, \
        text.get_data()[:text.Misc_VirtualSize]


class Image:
    def __init__(self, init):
        self.init = init

    def has(self, va, n=1):
        return any(a <= va and va + n <= b for a, b, _ in self.init)

    def read(self, va, n):
        for a, b, d in self.init:
            if a <= va and va + n <= b:
                return d[va - a:va - a + n]
        return None

    def words(self):
        for a, b, d in self.init:
            for off in range(0, len(d) - 3, 4):
                yield a + off, struct.unpack_from('<I', d, off)[0]


def static_accesses(text_va, text):
    """Return {va: set(widths)} from absolute memory operands in .text."""
    from capstone import Cs, CS_ARCH_X86, CS_MODE_32
    from capstone.x86 import X86_OP_MEM

    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True
    md.skipdata = True
    found = {}
    for insn in md.disasm(text, text_va):
        if insn.id == 0 or insn.mnemonic == 'lea':
            continue
        for op in insn.operands:
            if op.type == X86_OP_MEM and op.mem.segment == 0:
                disp = op.mem.disp & 0xffffffff
                if TEXT_END <= disp < IMAGE_END:
                    found.setdefault(disp, set()).add(op.size)
    return found


def text_bytes(image, min_len=4):
    """Bytes inside NUL-terminated printable strings of at least min_len."""
    marked = set()
    for a, _, d in image.init:
        run = 0
        for i, b in enumerate(d):
            if 32 <= b < 127 or b in (9, 10, 13):
                run += 1
                continue
            if b == 0 and run >= min_len:
                marked.update(range(a + i - run, a + i))
            run = 0
    return marked


def load_trace(paths):
    reads = {}
    for path in paths:
        for line in Path(path).read_text().splitlines():
            va, mask = line.split('\t')
            va = int(va, 16)
            reads[va] = reads.get(va, 0) | int(mask)
    return reads


def double_plausible(raw):
    v = struct.unpack('<d', raw)[0]
    return v == 0 or 1e-30 < abs(v) < 1e30


def looks_like_va(v):
    return TEXT_END - 0xd1000 <= v < IMAGE_END


def classify(image, trace, static):
    """Return ({va: width}, {va: source}, [conflict lines])."""
    widths = {}
    source = {}
    conflicts = []
    strings = text_bytes(image)
    bytes_read = {va for va, m in trace.items() if m == 1}

    def covered(va, w):
        return any(a in claimed for a in range(va, va + w))

    claimed = {}

    def claim(va, w, src):
        raw = image.read(va, w)
        if raw is None:
            return
        for a in range(va, va + w):
            if a in claimed:
                prior = claimed[a]
                if prior != va or widths.get(va) != w:
                    conflicts.append('%08x w%d (%s) overlaps %08x w%d (%s)' % (
                        va, w, src, prior, widths[prior], source[prior]))
                return
        widths[va] = w
        source[va] = src
        for a in range(va, va + w):
            claimed[a] = va

    # 1. Traced: wide reads first so a double claims its whole span.
    for va, mask in sorted(trace.items(), key=lambda kv: -kv[1]):
        if not image.has(va):
            continue
        if mask & 8:
            raw = image.read(va, 8)
            if raw and (8 in static.get(va, ()) or double_plausible(raw)):
                claim(va, 8, 'trace')
                continue
        if mask & 4:
            claim(va, 4, 'trace')
        elif mask & 2:
            claim(va, 2, 'trace')

    # 2. Static x86 operands.
    for va, ws in sorted(static.items()):
        if va < IAT_END or not image.has(va):
            continue
        for w in (8, 4, 2):
            if w in ws and not covered(va, w):
                raw = image.read(va, w)
                # The x86 CRT copies short strings inline with dword moves;
                # those operands are not typed data.
                on_text = w < 8 and any(a in strings
                                        for a in range(va, va + w))
                if raw and any(raw) and not on_text and \
                        not any(a in bytes_read for a in range(va, va + w)):
                    claim(va, w, 'static')
                break

    # 3. The relocation table itself, terminator included.
    va = RELOC_TABLE
    while True:
        target = image.read(va, 4)
        value = image.read(va + 4, 4)
        if not covered(va, 8):
            claim(va, 4, 'reloc')
            claim(va + 4, 4, 'reloc')
        va += 8
        if target == b'\0\0\0\0' and value == b'\0\0\0\0':
            break

    # 4. Pointer-valued dwords nothing above reached.
    for va, value in image.words():
        if va < IAT_END or covered(va, 4) or not looks_like_va(value):
            continue
        if any(a in bytes_read or a in strings for a in range(va, va + 4)):
            continue
        claim(va, 4, 'pointer')

    # 5. Whole u16 tables around each measured entry.
    for anchor in sorted(va for va, w in widths.items() if w == 2):
        for step in (2, -2):
            va = anchor + step
            while abs(va - anchor) <= WORD_REACH:
                span = range(va, va + 2)
                raw = image.read(va, 2)
                if raw is None or any(a in bytes_read or a in strings
                                      for a in span):
                    break
                if covered(va, 2):
                    if widths.get(va) != 2:
                        break
                elif any(raw):
                    claim(va, 2, 'words')
                va += step

    # 6. Holes inside u32 record tables.
    dwords = sorted(va for va, w in widths.items() if w == 4)
    for lo, hi in zip(dwords, dwords[1:]):
        if not 4 < hi - lo <= FILL_GAP:
            continue
        for va in range(lo + 4, hi, 4):
            span = range(va, va + 4)
            if covered(va, 4) or not any(image.read(va, 4) or b''):
                continue
            if any(a in bytes_read or a in strings for a in span):
                continue
            claim(va, 4, 'fill')

    # 7. Runs of unclaimed dwords that read as numbers.
    run = []
    rejected = []

    def judge():
        values = [v for _, v in run if v]
        if len(values) >= NUMERIC_MIN:
            signed = sum(1 for v in values if (v >> 24) in (0x00, 0xff))
            if signed >= NUMERIC_RATIO * len(values):
                for va, v in run:
                    if v:
                        claim(va, 4, 'numeric')
            else:
                rejected.append((run[0][0], run[-1][0], len(values), signed))
        run.clear()

    for va, value in image.words():
        if not GAME_DATA[0] <= va < GAME_DATA[1]:
            continue
        span = range(va, va + 4)
        if any(a in claimed for a in span) and va in widths and widths[va] == 4:
            judge()
            continue
        if any(a in claimed or a in bytes_read or a in strings for a in span):
            run.clear()
            continue
        run.append((va, value))
    judge()
    conflicts += ['rejected %08x..%08x: %d of %d sign-extended' %
                  (lo, hi, sig, n) for lo, hi, n, sig in rejected]

    return widths, source, conflicts, byte_ranges(strings | bytes_read,
                                                  claimed)


def byte_ranges(marked, claimed):
    """Coalesce byte-data addresses into (va, count), minus claimed words."""
    ranges = []
    for va in sorted(a for a in marked if a not in claimed):
        if ranges and ranges[-1][0] + ranges[-1][1] == va:
            ranges[-1][1] += 1
        else:
            ranges.append([va, 1])
    return ranges


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--exe', default=str(ROOT / 'game' / 'MK4.EXE'))
    ap.add_argument('--trace', nargs='+', required=True)
    ap.add_argument('--out', default=str(OUT))
    ap.add_argument('--conflicts')
    args = ap.parse_args()

    init, text_va, text = load_pe(args.exe)
    image = Image(init)
    widths, source, conflicts, byte_data = classify(
        image, load_trace(args.trace), static_accesses(text_va, text))

    counts = Counter(source.values())
    lines = ['# GENERATED by tools/amiga/endian/gen_be_widths.py - do not edit.',
             '# va width source [count]; width 1 is byte data, never swapped']
    entries = [(va, widths[va], source[va], 1) for va in widths]
    entries += [(va, 1, 'bytes', count) for va, count in byte_data]
    lines += ['%08x %d %s %d' % e for e in sorted(entries)]
    Path(args.out).write_text('\n'.join(lines) + '\n')
    if args.conflicts:
        Path(args.conflicts).write_text('\n'.join(conflicts) + '\n')
    print('widths: %d entries %s; %d conflicts' % (
        len(widths), dict(counts), len(conflicts)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
