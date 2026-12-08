#!/usr/bin/env python3
"""Generate src/platform/amiga/endian/be_fixups.h.

Sources of truth, in priority order:
  1. explicit typed entries in config/amiga_be_fixups.yaml (e.g. the
     ResetConfigToDefaults table);
  2. config/amiga_be_widths.txt, the measured widths from gen_be_widths.py;
  3. narrow globals in config/global_widths.yaml (their real 1/2-byte width);
  4. the typed seed lines in src/platform/sdl/native_globals.c, which are the
     exact globals MK4_NativeGlobalsInit reads from the arena.

Animation/keyframe event tracks found in MK4.EXE's .data rank between 1 and
2 (see load_tracks): u32 words of the form count<<24 | data VA, where bit 31
marks "the next word is a callback code VA". ChainNodeAdvanceCallback reads
them as dwords; left little-endian, an unconverted entry has bit 31 set and
its neighbour is called as code (the 0xdd5004 dispatches).

Fight-script words found by a static walk from every VM entry rank at the
same level (see load_scripts). The scripts are u32 streams: the opcode is the
top byte, the low 24 bits are an immediate, and handlers fetch further dword
operands. Only the words the walk proves the VM reads are emitted; an
unconverted word makes the VM read a byte-swapped opcode (on a turn-around a
script word 0x22000000 reads as opcode 0 and kills the controller).

Byte data in the measured file (strings, byte tables) vetoes sources 3 and 4:
the seed lines type every global as u32, including ones that are really text.

Overlapping typed entries are ambiguous (two different widths over the same
bytes). The higher-priority entry wins and the lower one is skipped; the
generated header records the skipped count so the full-image work can resolve
them with the original binary. This keeps the fixer from ever double-swapping
or corrupting a string; it is deliberately conservative.

The header is committed so the m68k build does not need Python; run this
generator after editing the YAML or regenerating native_globals.c.
`--check` verifies the committed header is current (the gate uses it).

Usage:
    python3 tools/amiga/endian/gen_be_fixups.py
    python3 tools/amiga/endian/gen_be_fixups.py --check
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CFG = ROOT / 'config' / 'amiga_be_fixups.yaml'
MEASURED = ROOT / 'config' / 'amiga_be_widths.txt'
WIDTHS = ROOT / 'config' / 'global_widths.yaml'
EXTRAS = ROOT / 'config' / 'extras_map.yaml'
SEEDS = ROOT / 'src' / 'platform' / 'sdl' / 'native_globals.c'
OUT = ROOT / 'src' / 'platform' / 'amiga' / 'endian' / 'be_fixups.h'

WIDTH = {
    'char': 1, 'signed char': 1, 'unsigned char': 1, 'byte': 1,
    'short': 2, 'signed short': 2, 'unsigned short': 2,
    'int': 4, 'signed int': 4, 'unsigned int': 4,
    'long': 4, 'signed long': 4, 'unsigned long': 4,
    'u8': 1, 's8': 1, 'u16': 2, 's16': 2, 'u32': 4, 's32': 4,
    'double': 8, 'u64': 8, 's64': 8,
}

SEED_RE = re.compile(
    r'\(0x([0-9a-f]+)u - B \+ sizeof\(([^)]+)\) <= g_mk4ArenaSize\) '
    r'(\w+) = \*\(([^)]+)\)MK4_VA\(')


def type_width(t):
    t = ' '.join(str(t).split())
    if t not in WIDTH:
        raise SystemExit('unsupported fixup type %r' % t)
    return WIDTH[t]


def overlaps(a, b):
    a_end = a['va'] + a['width'] * a['count']
    b_end = b['va'] + b['width'] * b['count']
    return a['va'] < b_end and b['va'] < a_end


EXE = ROOT / 'game' / 'MK4.EXE'
DATA_LO, DATA_HI = 0x004f0000, 0x00600000     # keyframe data the entries name
CODE_LO, CODE_HI = 0x00401000, 0x004d2000


def load_tracks():
    """u32 runs in .data shaped like event tracks: >=3 entries
    (count<<24 | 4-aligned data VA, count <= 0x40, bit 31 = callback follows),
    at least one bit-31 entry, each followed by a code VA or 0."""
    import pefile
    import struct

    pe = pefile.PE(str(EXE), fast_load=True)
    sec = [x for x in pe.sections if x.Name.rstrip(b'\0') == b'.data'][0]
    base = pe.OPTIONAL_HEADER.ImageBase + sec.VirtualAddress
    raw = sec.get_data()
    words = struct.unpack_from('<%dI' % (len(raw) // 4), raw)

    def entry(v):
        lo = v & 0xffffff
        return ((v >> 24) & 0x7f) <= 0x40 and DATA_LO <= lo < DATA_HI and lo % 4 == 0

    out, i = [], 0
    while i < len(words):
        if not entry(words[i]):
            i += 1
            continue
        j, n, flagged = i, 0, False
        while j < len(words) and entry(words[j]):
            n += 1
            if words[j] & 0x80000000:
                nxt = words[j + 1] if j + 1 < len(words) else 0
                if CODE_LO <= nxt < CODE_HI:
                    flagged = True
                    j += 2
                    continue
                if nxt == 0:
                    flagged = True
            j += 1
        if n >= 3 and flagged:
            out.append({'name': '', 'va': base + 4 * i, 'width': 4,
                        'count': j - i, 'source': 'track'})
        i = max(j, i + 1)
    return out


# The fight-script VM (0x459510) fetches a dword from the group's PC (a word
# index at node +0x48) and dispatches through the 120-entry table at
# 0x4e8970. These are the dwords each handler fetches after the command word,
# from the original handlers (0x459510..0x45c22c; see vmhandlers.txt in the
# debug notes). An opcode that fetches zero words uses only the command
# word's low 24 bits. Opcodes 0x31 and 0x77 have no handler (0 in the table).
VM_FETCH = {
    0x00: 0, 0x01: 1, 0x02: 1, 0x03: 0, 0x04: 0, 0x05: 0, 0x06: 0,
    0x07: 0, 0x08: 1, 0x09: 1, 0x0a: 0, 0x0b: 0, 0x0c: 1, 0x0d: 0,
    0x0e: 1, 0x0f: 1, 0x10: 0, 0x11: 1, 0x12: 0, 0x13: 0, 0x14: 0,
    0x15: 0, 0x16: 0, 0x17: 1, 0x18: 0, 0x19: 0, 0x1a: 1, 0x1b: 1,
    0x1c: 0, 0x1d: 0, 0x1e: 0, 0x1f: 1, 0x20: 0, 0x21: 0, 0x22: 0,
    0x23: 0, 0x24: 0, 0x25: 0, 0x26: 0, 0x27: 0, 0x28: 0, 0x29: 0,
    0x2a: 0, 0x2b: 0, 0x2c: 0, 0x2d: 0, 0x2e: 0, 0x2f: 1, 0x30: 0,
    0x31: None, 0x32: 1, 0x33: 1, 0x34: 0, 0x35: 1, 0x36: 2, 0x37: 0,
    0x38: 1, 0x39: 0, 0x3a: 0, 0x3b: 0, 0x3c: 0, 0x3d: 1, 0x3e: 0,
    0x3f: 0, 0x40: 2, 0x41: 0, 0x42: 1, 0x43: 2, 0x44: 1, 0x45: 1,
    0x46: 0, 0x47: 0, 0x48: 0, 0x49: 0, 0x4a: 0, 0x4b: 0, 0x4c: 0,
    0x4d: 0, 0x4e: 0, 0x4f: 0, 0x50: 1, 0x51: 0, 0x52: 0, 0x53: 0,
    0x54: 0, 0x55: 2, 0x56: 0, 0x57: 0, 0x58: 3, 0x59: 0, 0x5a: 1,
    0x5b: 0, 0x5c: 1, 0x5d: 2, 0x5e: 0, 0x5f: 1, 0x60: 0, 0x61: 0,
    0x62: 0, 0x63: 1, 0x64: 0, 0x65: 3, 0x66: 0, 0x67: 0, 0x68: 0,
    0x69: 0, 0x6a: 0, 0x6b: 0, 0x6c: 1, 0x6d: 1, 0x6e: 0, 0x6f: 1,
    0x70: 1, 0x71: 1, 0x72: 0, 0x73: 0, 0x74: 0, 0x75: 0, 0x76: 0,
    0x77: None,
}
# Ops that read the next word through 0x45bfe0: it fetches one more dword
# only when bits 8..15 of the command word are 2.
VM_PREFIX = {0x46, 0x47, 0x48, 0x49, 0x68}
# Conditional branches: the operand at that position is the target word
# index, assigned straight to node +0x48. 0x43/0x36/0x55 fetch a code VA
# first and then the target. 0x33/0x2f/0x42/0x44/0x45/0x50/0x3d are the
# same conditional jump without a preceding call.
VM_BRANCH = {
    0x2f: (0,), 0x33: (0,), 0x36: (1,), 0x3d: (0,), 0x42: (0,),
    0x43: (1,), 0x44: (0,), 0x45: (0,), 0x50: (0,), 0x55: (1,),
    0x6f: (0,),
}
# 0x30 ends the script (StackPopDispatchTagged). 0x32 fetches a code VA and
# calls it; the called code usually selects the next script itself, so the
# linear walk stops here and the pointer-bank scan below finds the next
# stream. 0x33 jumps unconditionally (no fall-through).
VM_STOP = {0x30, 0x32, 0x33}
# 0x3c selects one of eight inline jump targets by the controller state; the
# entries are word indices.
VM_JUMP_TABLE = 0x3c
# 0x59 skips four words (adds 4 to the word index).
VM_SKIP = 0x59
VM_ENTRY = 0x004594f0


def load_scripts():
    """u32 runs the fight-script VM reads, found by walking from every entry.

    Entries are the immediates pushed before a direct `call 0x4594f0` in
    .text (the VM's entry: it turns the VA into a word index and runs), plus
    the script VAs stored in the pointer bank at the start of .data (the
    state/move tables; those are not pushed through 0x4594f0). The walk
    follows the per-opcode operand counts and the conditional-branch targets
    above; anything it cannot decode stops that path. Only the aligned data
    words it visits are emitted, and a bank candidate that would swap a
    measured byte-table word (not a 0x00xxxxxx code VA) is rejected, so a
    data table next to a script is not swapped by accident.
    """
    import pefile
    import struct as _struct

    pe = pefile.PE(str(EXE), fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    sections = {s.Name.rstrip(b'\0').decode(): s for s in pe.sections}
    data = sections['.data']
    data_va = base + data.VirtualAddress
    data_raw = data.get_data()
    text_sec = sections['.text']
    text_va = base + text_sec.VirtualAddress
    text = text_sec.get_data()

    def dword(va):
        if va < data_va or va + 4 > data_va + len(data_raw):
            return None
        return _struct.unpack_from('<I', data_raw, va - data_va)[0]

    entries = set()
    for i in range(len(text) - 5):
        if text[i] != 0xe8:
            continue
        rel = _struct.unpack_from('<i', text, i + 1)[0]
        if text_va + i + 5 + rel != VM_ENTRY:
            continue
        if i >= 5 and text[i - 5] == 0x68:
            entries.add(_struct.unpack_from('<I', text, i - 4)[0])

    def walk(start):
        pc = start >> 2
        seen = set()
        words = {}
        bad = False
        work = [pc]
        while work:
            pc = work.pop()
            while True:
                if pc in seen:
                    break
                va = pc * 4
                word = dword(va)
                if word is None:
                    bad = True
                    break
                op = word >> 24
                if op >= 0x78 or VM_FETCH.get(op) is None:
                    bad = True
                    break
                seen.add(pc)
                words[va] = word
                count = VM_FETCH[op]
                if op in VM_PREFIX:
                    count = 1 if (word >> 8) & 0xff == 2 else 0
                if op == VM_JUMP_TABLE:
                    for k in range(1, 9):
                        target = dword((pc + k) * 4)
                        if target is None:
                            break
                        words[(pc + k) * 4] = target
                        if 0x00400000 <= target * 4 < 0x00600000:
                            work.append(target)
                    break
                if op == VM_SKIP:
                    # 0x59 hands the first two skipped words to
                    # Mul10SumStoreNegCommit (0x490970) as dwords.
                    for k in (1, 2):
                        operand = dword((pc + k) * 4)
                        if operand is None:
                            bad = True
                            break
                        words[(pc + k) * 4] = operand
                    pc += 5
                    continue
                for k in range(1, count + 1):
                    operand = dword((pc + k) * 4)
                    if operand is None:
                        bad = True
                        break
                    words[(pc + k) * 4] = operand
                for pos in VM_BRANCH.get(op, ()):
                    target = dword((pc + 1 + pos) * 4)
                    if target is not None and \
                            0x00400000 <= target * 4 < 0x00600000:
                        work.append(target)
                pc += 1 + count
                if op in VM_STOP:
                    break
        return words, bad

    seen = set()
    for entry in sorted(entries):
        seen.update(walk(entry)[0])

    # The state/move tables near the start of .data hold script VAs that are
    # never pushed through 0x4594f0. Walk each aligned target there. A
    # candidate is kept only if it decodes cleanly and does not convert a
    # measured byte-table word; code VAs (top byte 0) are script operands and
    # are fine.
    byte_words = set()
    for line in MEASURED.read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        parts = line.split()
        if len(parts) < 2 or parts[1] != '1':
            continue
        start = int(parts[0], 16)
        count = int(parts[3]) if len(parts) > 3 else 1
        byte_words.update(range(start, start + count))
    for va in range(0x004d7000, 0x004da000, 4):
        target = dword(va)
        if target is None or target % 4 or not (0x004d5000 <= target < 0x00522000):
            continue
        first = dword(target)
        if first is None:
            continue
        op = first >> 24
        if op >= 0x78 or VM_FETCH.get(op) is None:
            continue
        words, bad = walk(target)
        if bad or len(words) < 3:
            continue
        if any(w in byte_words and (words[w] >> 24) != 0 for w in words):
            continue
        seen.update(words)

    out = []
    for va in sorted(seen):
        last = out[-1] if out else None
        if last and last['va'] + 4 * last['count'] == va:
            last['count'] += 1
        else:
            out.append({'name': '', 'va': va, 'width': 4, 'count': 1,
                        'source': 'script'})
    return out


def load_components():
    import yaml

    explicit = []
    data = yaml.safe_load(CFG.read_text()) or {}
    exclude = {int(str(v), 0) for v in (data.get('exclude') or [])}
    for item in data.get('fixups', []):
        width = type_width(item.get('width', ''))
        if width == 1:
            continue
        count = int(item.get('count', 1))
        if count < 1:
            raise SystemExit('fixup %s: count must be >= 1' % item.get('name', '?'))
        explicit.append({'name': item.get('name', ''), 'va': int(str(item['va']), 0),
                         'width': width, 'count': count, 'source': 'explicit'})

    widths = {n: type_width(t) for n, t in
              (yaml.safe_load(WIDTHS.read_text()) or {}).items()}
    extras = {n: int(v) for n, v in
              (yaml.safe_load(EXTRAS.read_text()) or {}).items()
              if n.startswith('g_') and isinstance(v, int)}

    narrow = []
    for name, width in sorted(widths.items()):
        if width == 1 or name not in extras or extras[name] < 0x00400000:
            continue
        narrow.append({'name': name, 'va': extras[name], 'width': width,
                       'count': 1, 'source': 'narrow'})

    seeds = []
    for line in SEEDS.read_text(errors='ignore').splitlines():
        m = SEED_RE.search(line)
        if not m:
            continue
        name = m.group(3)
        width = widths.get(name, type_width(m.group(2) or m.group(4)))
        if width == 1:
            continue
        # The seed line is the actual read performed by
        # MK4_NativeGlobalsInit, so its VA wins if extras_map disagrees
        # (g_handleCount_004ffae0 is one such historical mismatch). VAs below
        # the image base are BASE-0 packed tables; the seed's unsigned guard
        # skips them, so they are not arena reads.
        va = int(m.group(1), 16)
        if va < 0x00400000:
            continue
        seeds.append({'name': name, 'va': va, 'width': width,
                      'count': 1, 'source': 'seed'})

    # `exclude` suppresses lower-priority entries at byte-data VAs that the
    # symbol scan misidentified as scalars. Explicit entries are never
    # filtered; overlapping them is a configuration error.
    narrow = [e for e in narrow if e['va'] not in exclude]
    seeds = [e for e in seeds if e['va'] not in exclude]

    measured, byte_data = load_measured()
    # An excluded VA is text the width trace misread (the address of a
    # string literal pushed as a "pointer"): drop it from the measured set too.
    measured = [e for e in measured if e['va'] not in exclude]
    narrow = [e for e in narrow if not on_bytes(e, byte_data)]
    seeds = [e for e in seeds if not on_bytes(e, byte_data)]

    return explicit, measured, narrow, seeds


def load_measured():
    """Return (typed entries, set of byte-data addresses)."""
    measured = []
    byte_data = set()
    if not MEASURED.exists():
        return measured, byte_data
    for line in MEASURED.read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        va, width, source, count = line.split()
        va = int(va, 16)
        width = int(width)
        count = int(count)
        if width == 1:
            byte_data.update(range(va, va + count))
        else:
            measured.append({'name': '', 'va': va, 'width': width,
                             'count': count, 'source': 'measured'})
    return measured, byte_data


def on_bytes(entry, byte_data):
    span = entry['width'] * entry['count']
    return any(a in byte_data for a in range(entry['va'], entry['va'] + span))


def coalesce(fixups):
    """Merge adjacent unnamed runs of one width to keep the table small."""
    out = []
    for f in fixups:
        last = out[-1] if out else None
        if (last and not f['name'] and not last['name'] and
                last['width'] == f['width'] and
                last['va'] + last['width'] * last['count'] == f['va'] and
                last['count'] + f['count'] <= 0xffff):
            last['count'] += f['count']
        else:
            out.append(dict(f))
    return out


def load_fixups():
    explicit, measured, narrow, seeds = load_components()
    kept = []
    skipped = []
    owner = {}

    def bytes_of(entry):
        return range(entry['va'], entry['va'] + entry['width'] * entry['count'])

    # Explicit entries must not overlap each other.
    for entry in explicit:
        for a in bytes_of(entry):
            if a in owner:
                raise SystemExit('explicit fixups %s and %s overlap'
                                 % (owner[a]['name'], entry['name']))
            owner[a] = entry
        kept.append(entry)

    ordered = sorted(seeds, key=lambda e: (e['va'], e['name']))
    for entry in load_tracks() + load_scripts() + measured + narrow + ordered:
        others = [owner[a] for a in bytes_of(entry) if a in owner]
        if others:
            # Exact duplicates (same VA and width) are the same fact, as is
            # any entry inside a run of its own width and alignment.
            if not all(o['width'] == entry['width'] and
                       (entry['va'] - o['va']) % o['width'] == 0
                       for o in others):
                skipped.append(entry)
            continue
        for a in bytes_of(entry):
            owner[a] = entry
        kept.append(entry)

    kept.sort(key=lambda e: (e['va'], e['width'], e['name']))
    return coalesce(kept), skipped


def render(fixups, skipped):
    counts = {'explicit': 0, 'track': 0, 'script': 0, 'measured': 0,
              'narrow': 0, 'seed': 0}
    for f in fixups:
        counts[f['source']] += 1

    lines = [
        '/* GENERATED by tools/amiga/endian/gen_be_fixups.py - do not edit. */',
        '/* %d fixups (%d explicit, %d track runs, %d script runs, %d measured'
        ' runs, %d narrow, %d seeded); %d ambiguous overlapping entries'
        ' skipped. */' %
        (len(fixups), counts['explicit'], counts['track'], counts['script'],
         counts['measured'], counts['narrow'], counts['seed'], len(skipped)),
        '#ifndef MK4_AMIGA_BE_FIXUPS_H',
        '#define MK4_AMIGA_BE_FIXUPS_H',
        '',
        'typedef struct MK4BeFixup {',
        '    unsigned int   va;',
        '    unsigned short width;   /* bytes: 2, 4 or 8 */',
        '    unsigned short count;',
        '} MK4BeFixup;',
        '',
        'static const MK4BeFixup g_mk4BeFixups[] = {',
    ]
    for f in fixups:
        lines.append('    { 0x%08xu, %uu, %uu },%s' %
                     (f['va'], f['width'], f['count'],
                      (' /* %s */' % f['name']) if f['name'] else ''))
    lines += [
        '};',
        '',
        '#define MK4_BE_FIXUP_COUNT \\',
        '    (sizeof g_mk4BeFixups / sizeof g_mk4BeFixups[0])',
        '',
    ]
    if skipped:
        lines.append('/* Skipped (ambiguous overlaps; resolve with the original binary):')
        for f in skipped[:24]:
            lines.append(' *   0x%08x %s (%u byte%s)' %
                         (f['va'], f['name'], f['width'],
                          '' if f['width'] == 1 else 's'))
        if len(skipped) > 24:
            lines.append(' *   ... and %d more' % (len(skipped) - 24))
        lines.append(' */')
        lines.append('')
    lines.append('#endif /* MK4_AMIGA_BE_FIXUPS_H */')
    lines.append('')
    return '\n'.join(lines)


def main():
    check = '--check' in sys.argv[1:]
    fixups, skipped = load_fixups()
    text = render(fixups, skipped)
    if check:
        current = OUT.read_text() if OUT.exists() else ''
        if current != text:
            print('be_fixups.h is stale; run tools/amiga/endian/gen_be_fixups.py',
                  file=sys.stderr)
            return 1
        print('be_fixups.h up to date (%d fixups, %d skipped)'
              % (len(fixups), len(skipped)))
        return 0
    OUT.write_text(text)
    print('wrote %s (%d fixups, %d skipped)'
          % (OUT, len(fixups), len(skipped)))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
