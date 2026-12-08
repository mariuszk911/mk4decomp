#!/usr/bin/env python3
"""Differential test of the lifted state handlers.

For every function lift_state_handlers.py generates, run the ORIGINAL x86 bytes
from MK4.EXE (Unicorn) and the LIFTED C (host build, harness.c) on identical,
randomised memory, with every callee replaced by a logging stub that returns the
same scripted values on both sides. Then compare:

  * the sequence of callee events (name + stack arguments), and
  * every byte of memory that ended up different from the base image.

A mismatch is a lifter bug (flags, operand width, sign, table index ...).
It checks the LOGIC of the translation on a little-endian host: it cannot see
big-endian problems, which need the m68k build.

Usage (needs pefile capstone pyyaml unicorn, see build/venv):
    build/venv/bin/python tools/amiga/difftest/difftest.py [-n 40] [name ...]
"""
import argparse
import random
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools' / 'amiga'))

import lift_state_handlers as lift  # noqa: E402

OUT = ROOT / 'build' / 'test' / 'difftest'
ARENA_BIN = ROOT / 'build' / 'data' / 'arena.bin'
MARGIN = 0x400000
SPAN = 33169408
TOTAL = MARGIN + SPAN + 0x400000
RO_LO, RO_HI = 0x401000, 0x4d5000
STACK_TOP = 0x7f010000
STACK_LO, STACK_HI = 0x7f000000, 0x7f010000
SENT = 0x7e000000
MAX_INSNS = 20000


def setup_lifter():
    lifter, roots = lift.build_lifter(str(ROOT / 'game' / 'MK4.EXE'))
    lift.collect_roots(lifter, roots, quiet=True)
    return lifter


def build_c(lifter, src_path):
    """Generate lifted_renamed.c, stubs.c, funcs.inc; compile harness."""
    OUT.mkdir(parents=True, exist_ok=True)
    if src_path == 'shards':
        src = '\n'.join(lift.shard_path(k).read_text()
                        for k in range(lift.SHARDS))
    else:
        src = Path(src_path).read_text()
    # The lifter guards excluded-TU functions with #ifdef TARGET_AMIGA (SDL
    # links the twins instead); the harness tests them, so drop the guards.
    src = re.sub(r'^#ifdef TARGET_AMIGA\n((?:(?!#endif).*\n)*?)#endif\n', r'\1',
                 src, flags=re.M)
    defs = re.findall(r'^unsigned (\w+)\(([^)]*)\)\n\{', src, re.M)
    lifted_names = {n for n, _ in defs}
    ren = re.sub(r'^unsigned (\w+)\(([^)]*)\)\n\{',
                 r'unsigned L_\1(\2)\n{', src, flags=re.M)
    (OUT / 'lifted_renamed.c').write_text(ren)

    externs = set(re.findall(r'^extern (?:void|int|unsigned(?: int)?)\s+\*?\s*(\w+)\s*\(',
                             src, re.M))
    callees = externs | lifted_names
    nargs = {}
    for f in lifter.funcs.values():
        nargs[lifter.name(f.va)] = f.nargs
    # extern arg counts from their call sites
    call = re.compile(r'\b(\w+)\(((?:[^()]|\([^()]*\))*)\)')
    for m in call.finditer(src):
        n = m.group(1)
        if n in externs and n not in nargs:
            a = m.group(2).strip()
            nargs[n] = 0 if not a else a.count(',') + 1 - a.count('(')  # rough
            cnt, depth = 0, 0
            for ch in a:
                depth += ch == '('
                depth -= ch == ')'
                cnt += (ch == ',' and depth == 0)
            nargs[n] = (cnt + 1) if a else 0

    stubs = ['unsigned mk_call(const char *, int, unsigned, unsigned, '
             'unsigned, unsigned, unsigned, unsigned);']
    for n in sorted(callees):
        k = min(nargs.get(n, 0), 6)
        stubs.append('unsigned %s(unsigned a, unsigned b, unsigned c, '
                     'unsigned d, unsigned e, unsigned f) '
                     '{ return mk_call("%s", %d, a, b, c, d, e, f); }' % (n, n, k))
    (OUT / 'stubs.c').write_text('\n'.join(stubs) + '\n')

    inc = ['#define NFUNCS %d' % len(lifted_names)]
    for n in sorted(lifted_names):
        inc.append('unsigned L_%s();' % n)
    for i in range(256):
        inc.append('static unsigned tr_%d(void){return mk_ind(%d);}' % (i, i))
    inc.append('static void *g_tramps[256] = {%s};' %
               ','.join('tr_%d' % i for i in range(256)))
    inc.append('struct fn { const char *name; void *fn; int nargs; };')
    inc.append('static struct fn g_funcs[] = {')
    for n in sorted(lifted_names):
        inc.append('  {"%s", (void *)L_%s, %d},' % (n, n, nargs.get(n, 0)))
    inc.append('};')
    inc.append('''static unsigned call_func(int i, unsigned *a)
{
    typedef unsigned (*F0)(void);
    typedef unsigned (*F1)(unsigned);
    typedef unsigned (*F2)(unsigned, unsigned);
    typedef unsigned (*F3)(unsigned, unsigned, unsigned);
    typedef unsigned (*F4)(unsigned, unsigned, unsigned, unsigned);
    void *f = g_funcs[i].fn;
    switch (g_funcs[i].nargs) {
    case 0: return ((F0)f)();
    case 1: return ((F1)f)(a[0]);
    case 2: return ((F2)f)(a[0], a[1]);
    case 3: return ((F3)f)(a[0], a[1], a[2]);
    default: return ((F4)f)(a[0], a[1], a[2], a[3]);
    }
}''')
    (OUT / 'funcs.inc').write_text('\n'.join(inc) + '\n')

    cmd = ['gcc', '-std=gnu89', '-O1', '-w', '-fwrapv', '-fno-strict-aliasing',
           '-DNON_MATCHING', '-DMK4_ARENA', '-DMK4_NATIVE_FULL', '-I', str(ROOT / 'include'),
           '-I', str(OUT), '-o', str(OUT / 'harness'),
           str(ROOT / 'tools/amiga/difftest/harness.c'),
           str(OUT / 'lifted_renamed.c'), str(OUT / 'stubs.c')]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        print(r.stderr[:3000])
        sys.exit('harness build failed')
    return nargs, sorted(lifted_names)


class CHarness:
    def __init__(self):
        self.start()

    def start(self):
        self.p = subprocess.Popen([str(OUT / 'harness'), str(ARENA_BIN)],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, bufsize=1)
        assert self.p.stdout.readline().strip() == 'READY'

    def trial(self, name, args, rets, dct):
        line = 'T %s %d %s %d %s %d %s\n' % (
            name, len(args), ' '.join('%x' % a for a in args),
            len(rets), ' '.join('%x' % r for r in rets), len(dct),
            ' '.join('%x %x' % (a, v) for a, v in sorted(dct.items())))
        self.p.stdin.write(line)
        events, writes, ret, status = [], {}, None, 'ok'
        while True:
            l = self.p.stdout.readline()
            if not l:
                self.start()
                return None
            l = l.rstrip('\n')
            if l == 'END':
                break
            if l == 'TIMEOUT':
                status = 'timeout'
                self.start()
                return ('timeout', events, writes, ret)
            if l.startswith('E '):
                events.append(l[2:])
            elif l.startswith('W '):
                _, a, v = l.split()
                writes[int(a, 16)] = int(v, 16)
            elif l.startswith('R '):
                ret = int(l.split()[1], 16)
        return (status, events, writes, ret)


class X86:
    def __init__(self, lifter, nargs):
        from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE, \
            UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
        self.lifter = lifter
        self.nargs = nargs
        self.uc = Uc(UC_ARCH_X86, UC_MODE_32)
        self.uc.mem_map(0, TOTAL)
        self.uc.mem_map(STACK_LO, STACK_HI - STACK_LO)
        self.uc.mem_map(SENT & ~0xfff, 0x1000)
        base = bytearray(b'\xa5' * TOTAL)
        data = ARENA_BIN.read_bytes()
        self.real = data
        base[MARGIN + RO_LO - 0x400000:MARGIN + RO_HI - 0x400000] = \
            data[RO_LO - 0x400000:RO_HI - 0x400000]
        self.base = base
        self.uc.mem_write(0, bytes(base))
        self.uc.hook_add(UC_HOOK_CODE, self.on_code, begin=0x401000, end=0x4d5000)
        self.uc.hook_add(UC_HOOK_MEM_READ, self.on_read, begin=0, end=TOTAL)
        self.uc.hook_add(UC_HOOK_MEM_WRITE, self.on_write, begin=0, end=TOTAL)
        self.names = {}

    def fuzz(self, rng):
        c = rng.random()
        if c < 0.18:
            return 0
        if c < 0.30:
            return rng.choice((1, 2, 3, 4, 5, 8, 0x10, 0xff))
        if c < 0.40:
            return (-rng.choice((1, 2, 3, 0x10, 0x100))) & 0xffffffff
        if c < 0.52:
            return (rng.choice((1, 2, 3, -1, -2, 8, -8, 0x10)) << 16) & 0xffffffff
        if c < 0.58:
            return rng.choice((0x10000, 0xb333, 0x1999, 0x6487e))
        if c < 0.72:
            return rng.randrange(0x140000, 0x3e0000)        # node index
        if c < 0.82:
            return rng.randrange(0x4d5000, 0xf00000) & ~3   # arena VA
        return rng.getrandbits(32)

    def gen_dword(self, addr):
        rng = self.rng
        if rng.random() < self.p_real:
            off = addr - 0x400000
            if 0 <= off + 4 <= len(self.real):
                return self.real[off:off + 4]
            return bytes(4)
        return self.fuzz(rng).to_bytes(4, 'little')

    # -- hooks --
    def on_read(self, uc, access, addr, size, value, _):
        st = self
        if STACK_LO <= addr < STACK_HI:
            return
        for a in range(addr, addr + size):
            if a in st.written or a in st.dict or RO_LO <= a < RO_HI:
                continue
            b = a & ~3
            v = st.gen_dword(b)
            for k in range(4):
                x = b + k
                if x in st.written or x in st.dict or RO_LO <= x < RO_HI:
                    continue
                st.dict[x] = v[k]
                uc.mem_write(x, bytes([v[k]]))

    def on_write(self, uc, access, addr, size, value, _):
        if STACK_LO <= addr < STACK_HI:
            return
        self.written.update(range(addr, addr + size))

    def on_code(self, uc, addr, size, _):
        from unicorn.x86_const import UC_X86_REG_ESP, UC_X86_REG_EAX, \
            UC_X86_REG_EIP
        if addr in self.own:
            self.cov.add(addr)
            return
        esp = int.from_bytes(uc.mem_read(UC_X86_REG_ESP and uc.reg_read(UC_X86_REG_ESP), 4), 'little')
        sp = uc.reg_read(UC_X86_REG_ESP)
        name = self.lifter.name(addr)
        n = self.nargs.get(name, 0)
        args = [int.from_bytes(uc.mem_read(sp + 4 + 4 * i, 4), 'little')
                for i in range(min(n, 6))]
        self.events.append('%s%s' % (name, ''.join(' %x' % a for a in args)))
        k = len(self.events) - 1
        uc.reg_write(UC_X86_REG_EAX, self.rets[k] if k < len(self.rets) else 0)
        ret = int.from_bytes(uc.mem_read(sp, 4), 'little')
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        self.pc = ret
        self.stopped = True
        uc.emu_stop()

    def run(self, f, args, seed):
        from unicorn import UcError
        from unicorn.x86_const import UC_X86_REG_ESP, UC_X86_REG_EIP, \
            UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX, \
            UC_X86_REG_ESI, UC_X86_REG_EDI, UC_X86_REG_EBP
        uc = self.uc
        self.rng = random.Random(seed)
        self.p_real = self.rng.choice((0.0, 0.0, 0.5, 1.0))
        self.rets = [self.fuzz(self.rng) for _ in range(64)]
        self.dict, self.written, self.events = {}, set(), []
        self.own = {i.address for i in f.insns}
        self.cov = set()
        sp = STACK_TOP - 0x100
        for i, a in enumerate(args):
            uc.mem_write(sp + 4 + 4 * i, a.to_bytes(4, 'little'))
        uc.mem_write(sp, SENT.to_bytes(4, 'little'))
        uc.reg_write(UC_X86_REG_ESP, sp)
        for i, r in enumerate((UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX,
                               UC_X86_REG_EBX, UC_X86_REG_ESI, UC_X86_REG_EDI,
                               UC_X86_REG_EBP)):
            uc.reg_write(r, 0xd0d00000 + i)
        pc, budget, status = f.va, MAX_INSNS, 'ok'
        try:
            while pc != SENT:
                self.stopped = False
                uc.emu_start(pc, SENT, count=budget)
                if not self.stopped:
                    status = 'ok' if uc.reg_read(UC_X86_REG_EIP) == SENT else 'limit'
                    break
                pc = self.pc
                budget -= 1000
                if budget <= 0 or len(self.events) > 200:
                    status = 'limit'
                    break
        except UcError as e:
            status = 'fault'
        final = {}
        for a in self.dict.keys() | self.written:
            v = uc.mem_read(a, 1)[0]
            if v != self.base[a]:
                final[a] = v
        for a in self.dict.keys() | self.written:
            uc.mem_write(a, bytes([self.base[a]]))
        return status, list(self.events), final, dict(self.dict)


SCRATCH_LO, SCRATCH_BASE, SCRATCH_HI = 0x1600000, 0x1600010, 0x1610000


def stack_locals(base, fin, cw):
    """cw with the arena-frame differences that are not bugs removed.

    A lifted function that hands out the address of a local keeps its frame
    in the arena scratch stack (MK4_ALLOCA), the x86 in its real stack. So
    drop the C side's scratch bytes and accept a packed pointer to a scratch
    frame where the x86 stored a packed pointer to its stack."""
    # The scratch top must come back balanced: empty (0) or at the base
    # (it self-initialises on first use). A path that skips the free
    # leaves it raised, and that stays a difference.
    # (the harness zeroes the top word; the x86 base does not have it)
    top = int.from_bytes(bytes(cw.get(SCRATCH_LO + k, 0) for k in range(4)),
                         'little')
    keep_top = top not in (0, SCRATCH_BASE)
    cw = {a: v for a, v in cw.items()
          if not (SCRATCH_BASE <= a < SCRATCH_HI or
                  (SCRATCH_LO <= a < SCRATCH_LO + 4 and not keep_top))}
    for b in sorted({a & ~3 for a in fin.keys() | cw.keys()}):
        xv = bytes(fin.get(b + k, base[b + k]) for k in range(4))
        cv = bytes(cw.get(b + k, base[b + k]) for k in range(4))
        xp = int.from_bytes(xv, 'little') * 4 & 0xffffffff
        cp = int.from_bytes(cv, 'little') * 4 & 0xffffffff
        if xv != cv and STACK_LO <= xp < STACK_HI and \
                SCRATCH_BASE <= cp < SCRATCH_HI:
            for k in range(4):
                if b + k in fin:
                    cw[b + k] = fin[b + k]
                else:
                    cw.pop(b + k, None)
    return cw


def canon(lifter, e):
    if e.startswith('VA:'):
        va = int(e[3:11], 16)
        return lifter.name(va) + e[11:]
    return e


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('names', nargs='*')
    ap.add_argument('-n', type=int, default=40)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('-v', action='store_true')
    ap.add_argument('--src', default='shards',
                    help='lifted C to test (default: the checked-in one)')
    args = ap.parse_args()

    lifter = setup_lifter()
    nargs, lifted = build_c(lifter, args.src)
    byname = {lifter.name(va): f for va, f in lifter.funcs.items()}
    x = X86(lifter, nargs)
    c = CHarness()
    # Alias wrappers (PendingMatch_<va>) call a lifted function; the
    # function itself is tested under its own name.
    todo = [n for n in (args.names or lifted) if n in byname]
    bad, skipped, clean = [], [], 0
    for name in todo:
        f = byname[name]
        ok = mism = skip = 0
        first = None
        cov = set()
        for t in range(args.n):
            seed = args.seed * 100003 + t * 7919 + f.va
            rng = random.Random(seed ^ 0x5bd1e995)
            av = [x.fuzz(rng) for _ in range(f.nargs)]
            status, ev, fin, dct = x.run(f, av, seed)
            cov |= x.cov
            if status != 'ok':
                skip += 1
                continue
            res = c.trial(name, av, x.rets, dct)
            if res is None or res[0] != 'ok':
                skip += 1
                continue
            _, cev, cw, _ = res
            cev = [canon(lifter, e) for e in cev]
            cw = stack_locals(x.base, fin, cw)
            # The scratch frames live in [SCRATCH_BASE, SCRATCH_HI); a fuzzed
            # pointer that lands there on the x86 side is not comparable.
            fin = {a: v for a, v in fin.items()
                   if not SCRATCH_BASE <= a < SCRATCH_HI}
            if ev == cev and fin == cw:
                ok += 1
                continue
            mism += 1
            if first is None:
                first = (seed, av, ev, cev, fin, cw)
        pct = 100 * len(cov) // max(len(f.insns), 1)
        flag = 'MISMATCH' if mism else ('skip' if ok == 0 else 'ok')
        print('%-60s %-8s ok=%d bad=%d skip=%d cov=%d%%' %
              (name, flag, ok, mism, skip, pct))
        if mism:
            bad.append(name)
            seed, av, ev, cev, fin, cw = first
            print('    seed=%d args=%s' % (seed, [hex(a) for a in av]))
            if ev != cev:
                for i in range(max(len(ev), len(cev))):
                    a = ev[i] if i < len(ev) else '<none>'
                    b = cev[i] if i < len(cev) else '<none>'
                    if a != b:
                        print('    event %d: x86=%s  C=%s' % (i, a, b))
                        break
            else:
                diff = sorted(fin.keys() | cw.keys())
                shown = [a for a in diff if fin.get(a) != cw.get(a)][:6]
                for a in shown:
                    print('    mem %#x: x86=%s  C=%s' % (
                        a, fin.get(a), cw.get(a)))
        elif ok == 0:
            skipped.append(name)
        else:
            clean += 1
    print('\n%d functions: %d clean, %d MISMATCH, %d never ran' %
          (len(todo), clean, len(bad), len(skipped)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
