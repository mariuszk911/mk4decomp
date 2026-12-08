#!/usr/bin/env python3
"""Copy an AmigaOS hunk object/library without its EXT_GNU_LOCAL symbols.

The ogles2 SDK's libogles2.a is a hunk library made by a newer bebbo
binutils, which records every static function as an EXT_GNU_LOCAL (type 33)
entry in HUNK_EXT. The ld in amigadev/m68k-amigaos-gcc (binutils 2.35.1)
predates that type and refuses the whole file ("unexpected type 33").

Those entries only name local symbols: references inside a unit are already
resolved by its HUNK_RELOC32 blocks, and no other unit can refer to a local.
Dropping them leaves the code, data, relocations, exported definitions and
external references byte for byte as the SDK built them.

    hunk_strip_locals.py <in> <out>

The SDK file is read, never changed; the copy goes into the build tree.
"""
import struct
import sys

HUNK_UNIT, HUNK_NAME = 0x3E7, 0x3E8
HUNK_CODE, HUNK_DATA, HUNK_BSS = 0x3E9, 0x3EA, 0x3EB
HUNK_RELOC32, HUNK_RELOC16, HUNK_RELOC8 = 0x3EC, 0x3ED, 0x3EE
HUNK_EXT, HUNK_SYMBOL, HUNK_DEBUG, HUNK_END = 0x3EF, 0x3F0, 0x3F1, 0x3F2
HUNK_DREL32, HUNK_DREL16, HUNK_DREL8 = 0x3F7, 0x3F8, 0x3F9

EXT_GNU_LOCAL = 33
EXT_COMMONS = (130, 137)                  # name + size + reference list
# references: name + count + offsets (REF32/16/8, DEXT32/16/8, RELREF32,
# ABSREF16/8, RELREF26)
EXT_REFS = (129, 131, 132, 133, 134, 135, 136, 138, 139, 229)
# types below 0x80 are definitions: name + one value


def strip(data):
    out = bytearray()
    pos = 0
    dropped = 0

    def long_at(p):
        return struct.unpack_from(">I", data, p)[0]

    def take(n):
        nonlocal pos
        chunk = data[pos:pos + n]
        if len(chunk) != n:
            raise ValueError("truncated hunk file at offset %d" % pos)
        pos += n
        return chunk

    while pos < len(data):
        word = long_at(pos)
        kind = word & 0x3FFFFFFF
        if kind in (HUNK_UNIT, HUNK_NAME, HUNK_DEBUG):
            n = long_at(pos + 4)
            out += take(8 + 4 * n)
        elif kind in (HUNK_CODE, HUNK_DATA, HUNK_BSS):
            size = long_at(pos + 4)
            # both memory bits set: an extra memory-attribute long follows
            head = 12 if (size >> 30) == 3 else 8
            n = size & 0x3FFFFFFF
            out += take(head + (4 * n if kind != HUNK_BSS else 0))
        elif kind in (HUNK_RELOC32, HUNK_RELOC16, HUNK_RELOC8,
                      HUNK_DREL32, HUNK_DREL16, HUNK_DREL8):
            out += take(4)
            while True:
                n = long_at(pos)
                if n == 0:
                    out += take(4)
                    break
                out += take(8 + 4 * n)
        elif kind == HUNK_EXT:
            out += take(4)
            while True:
                w = long_at(pos)
                if w == 0:
                    out += take(4)
                    break
                typ, nlen = w >> 24, w & 0xFFFFFF
                size = 4 + 4 * nlen
                if typ < 0x80:
                    size += 4
                elif typ in EXT_COMMONS:
                    size += 4 + 4 + 4 * long_at(pos + size + 4)
                elif typ in EXT_REFS:
                    size += 4 + 4 * long_at(pos + size)
                else:
                    raise ValueError("unsupported EXT type %d at offset %d"
                                     % (typ, pos))
                entry = take(size)
                if typ == EXT_GNU_LOCAL:
                    dropped += 1
                else:
                    out += entry
        elif kind == HUNK_SYMBOL:
            out += take(4)
            while True:
                n = long_at(pos)
                if n == 0:
                    out += take(4)
                    break
                out += take(4 + 4 * n + 4)
        elif kind == HUNK_END:
            out += take(4)
        else:
            raise ValueError("unsupported hunk 0x%x at offset %d" % (kind, pos))
    return bytes(out), dropped


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: hunk_strip_locals.py <in> <out>\n")
        return 2
    with open(argv[1], "rb") as f:
        data = f.read()
    out, dropped = strip(data)
    with open(argv[2], "wb") as f:
        f.write(out)
    print("hunk_strip_locals: %s -> %s (%d local symbols dropped)"
          % (argv[1], argv[2], dropped))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
