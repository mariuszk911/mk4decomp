#!/usr/bin/env python3
"""Differential test of the native Anim_DecodeBitstream twin (0x4013a0).

The lifter cannot lift this function (it passes stack locals as packed
pointers), so the hand-written twin in src/engine/anim_decode_bitstream.c is
the only Amiga implementation. This runs the ORIGINAL x86 (Unicorn) and the
twin (host build, same harness as difftest.py) on identical random bit
streams: random bone count, skip counter and frame limit, the real 256-entry
nibble table (anim_nibtab.txt, dumped from a running game), and compares every
byte written. TARGET_AMIGA guards are made live, like difftest.py does.

    build/venv/bin/python tools/amiga/difftest/anim_decode_diff.py [N]
"""
import random
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools' / 'amiga' / 'difftest'))
sys.path.insert(0, str(ROOT / 'tools' / 'amiga'))
import difftest as D  # noqa: E402

VA = 0x4013a0
TAB = [int(v, 16) for v in
       (Path(__file__).parent / 'anim_nibtab.txt').read_text().split()]


def twin_source():
    s = (ROOT / 'src/engine/anim_decode_bitstream.c').read_text()
    s = s.replace('#ifdef NON_MATCHING\n', '', 1)
    s = s.replace('#endif /* NON_MATCHING */', '')
    s = re.sub(r'^#ifdef TARGET_AMIGA\n((?:(?!#endif).*\n)*?)#endif\n', r'\1',
               s, flags=re.M)
    s = s.replace('void Anim_DecodeBitstream(void)\n{',
                  'unsigned Anim_DecodeBitstream(void)\n{', 1)
    i = s.rstrip().rfind('}')
    return s[:i] + '    return 0;\n}\n'


def main():
    trials = int(sys.argv[1]) if len(sys.argv) > 1 else 200
    out = ROOT / 'build' / 'test' / 'difftest'
    out.mkdir(parents=True, exist_ok=True)
    src = out / 'twin_anim.c'
    src.write_text(twin_source())
    lifter = D.setup_lifter()
    nargs, _ = D.build_c(lifter, str(src))

    class F:
        va = VA
        nargs = 0
        insns = [i for i in lifter.decode(VA) if i.address < 0x401b80]

    x = D.X86(lifter, nargs)
    c = D.CHarness()
    orig = x.gen_dword

    def gen(addr):
        if addr in x.pins:
            return x.pins[addr].to_bytes(4, 'little')
        if 0x524158 <= addr < 0x524158 + 512:
            k = (addr - 0x524158) // 2
            return (TAB[k] | (TAB[k + 1] << 16)).to_bytes(4, 'little')
        if 0x800000 <= addr < 0x808000:
            return x.rng.getrandbits(32).to_bytes(4, 'little')
        return orig(addr)

    x.gen_dword = gen
    ok = bad = skip = 0
    for t in range(trials):
        seed = 7000 + t
        rng = random.Random(seed)
        x.pins = {0x523ae0: rng.randrange(0, 0x30), 0x523ae4: 0x800000,
                  0x523b1c: 0x900000, 0x523b20: rng.randrange(1, 19),
                  0x523b24: rng.randrange(1, 60)}
        st, ev, fin, dct = x.run(F, [], seed)
        if st != 'ok':
            skip += 1
            continue
        res = c.trial('Anim_DecodeBitstream', [], x.rets, dct)
        if res is None or res[0] != 'ok':
            skip += 1
            continue
        if ev == res[1] and fin == res[2]:
            ok += 1
            continue
        bad += 1
        if bad <= 3:
            diff = sorted(fin.keys() | res[2].keys())
            for a in [a for a in diff if fin.get(a) != res[2].get(a)][:6]:
                print('  seed %d mem %#x: x86=%s twin=%s' %
                      (seed, a, fin.get(a), res[2].get(a)))
    print('Anim_DecodeBitstream: ok=%d MISMATCH=%d skip=%d' % (ok, bad, skip))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
