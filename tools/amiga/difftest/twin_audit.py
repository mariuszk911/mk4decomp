"""Twin-vs-x86 audit of hand-written native twin TUs.

    build/venv/bin/python tools/amiga/difftest/twin_audit.py [-n N] [--only NAME] [--map NAME=0xVA] src/engine/a.c [b.c ...]

Runs each void(void) twin in the files against the original x86 (Unicorn) on
identical random memory; compares callee events (as VAs) and written bytes.
The TARGET_AMIGA branch of a twin is made live (like difftest.py does).
Known artefacts: events pass stack junk as arguments (only names/VAs are
compared), and twins that use the big-endian low-half alias (for example
fight_facing_band.c Init6Struct) differ from the x86 on purpose.
"""
import argparse
import contextlib
import io
import random
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/amiga/difftest'))
sys.path.insert(0, str(ROOT / 'tools/amiga'))
import difftest as D  # noqa: E402

D.OUT = ROOT / 'build' / 'test' / 'difftest_audit'   # keep clear of difftest.py runs


def preprocess(path):
    """Keep the NON_MATCHING and TARGET_AMIGA branches, drop #ifndef
    NON_MATCHING / TARGET_SDL / _MSC_VER blocks, keep other #if blocks; turn
    the twins into harness-form `unsigned f(void)` definitions."""
    s = (ROOT / path).read_text(errors='ignore')
    res, mode = [], []
    for ln in s.split('\n'):
        t = ln.strip()
        if t.startswith('#ifdef NON_MATCHING'):
            mode.append('nm')
            continue
        if t.startswith('#ifndef NON_MATCHING'):
            mode.append('nnm')
            continue
        if t.startswith('#ifdef TARGET_AMIGA'):
            mode.append('ta')
            continue
        if t.startswith(('#ifdef TARGET_SDL', '#ifdef _MSC_VER', '#ifdef __MSC')):
            mode.append('off')
            continue
        if t.startswith('#if'):
            mode.append('keep')
            res.append(ln)
            continue
        if t.startswith('#else'):
            if mode and mode[-1] in ('nm', 'ta'):
                mode[-1] = 'off'
                continue
            if mode and mode[-1] in ('off', 'nnm'):
                mode[-1] = 'on2'
                continue
            if mode and mode[-1] == 'keep':
                res.append(ln)
                continue
        if t.startswith('#endif'):
            k = mode.pop() if mode else 'keep'
            if k == 'keep':
                res.append(ln)
            continue
        if any(m in ('off', 'nnm') for m in mode):
            continue
        res.append(ln)
    src = '\n'.join(res)
    names = []

    def conv(m):
        names.append(m.group(2))
        return 'unsigned %s(void)\n{' % m.group(2)

    src = re.sub(r'^(void|int|uint|unsigned int|unsigned) +(\w+)\(void\)\s*\{',
                 conv, src, flags=re.M)
    src = re.sub(r'^extern +(void|int|unsigned int|unsigned) +(\w+)\(void\);',
                 r'extern \1 \2();', src, flags=re.M)
    src = re.sub(r'^extern +[\w ]+ +Mul10Tail\([^)]*\);\n?', '', src, flags=re.M)
    src = ('int Mul10Tail(int a, int b) '
           '{ return (int)(((long long)a * (long long)b) >> 16); }\n' + src)
    return src, names


class X86Real(D.X86):
    # Mul10Tail (0x404af0) is pure arithmetic: run it for real on both sides
    # instead of a scripted stub, so twins that inline it can be compared.
    def on_code(self, uc, addr, size, _):
        if addr == 0x404af0 and addr not in self.own:
            from unicorn.x86_const import UC_X86_REG_ESP, UC_X86_REG_EAX
            sp = uc.reg_read(UC_X86_REG_ESP)
            a = int.from_bytes(uc.mem_read(sp + 4, 4), 'little', signed=True)
            b = int.from_bytes(uc.mem_read(sp + 8, 4), 'little', signed=True)
            uc.reg_write(UC_X86_REG_EAX, ((a * b) >> 16) & 0xffffffff)
            self.pc = int.from_bytes(uc.mem_read(sp, 4), 'little')
            uc.reg_write(UC_X86_REG_ESP, sp + 4)
            self.stopped = True
            uc.emu_stop()
            return
        return super().on_code(uc, addr, size, _)


class F:
    pass


def audit(path, n_trials, only, lifter, x, rev):
    src, names = preprocess(path)
    if not names:
        print('  no void(void) twins')
        return 0
    tmp = D.OUT / 'audit_twin.c'
    tmp.parent.mkdir(parents=True, exist_ok=True)
    extra = []
    for _ in range(8):
        # The twins' own names too: a function that installs itself refers to
        # its own name, which the harness renames to L_<name>.
        # Callees the source already declares keep their own prototype.
        decl = [n for n in extra + sorted(names)
                if not re.search(r'extern[^;{]*\b%s\s*\(' % re.escape(n), src)]
        tmp.write_text(''.join('extern void %s();\n' % n for n in decl) + src)
        buf = io.StringIO()
        try:
            with contextlib.redirect_stdout(buf):
                nargs, lifted = D.build_c(lifter, str(tmp))
            break
        except SystemExit:
            new = [m for m in re.findall(r"undefined reference to .(\w+)'",
                                         buf.getvalue()) if m not in extra]
            if not new:
                err = next((ln for ln in buf.getvalue().splitlines()
                            if 'error' in ln), '')
                print('  harness build failed:', err[:140])
                return 0
            extra += new
    else:
        print('  too many undefined callees')
        return 0
    x.nargs = nargs
    c = D.CHarness()
    byname = {lifter.name(va): f for va, f in lifter.funcs.items()}
    for n in lifted:
        if n not in byname and n in rev:
            f = F()
            f.va = rev[n]
            f.nargs = 0
            try:
                r = lifter.decode(f.va)
                f.insns = r[0] if isinstance(r, tuple) else r
            except Exception:
                continue
            byname[n] = f

    def norm(e):
        nm = e.split(' ')[0]
        return int(nm[7:], 16) if nm.startswith('Lifted_') else rev.get(nm, nm)

    todo = [n for n in (only or lifted) if n in byname]
    print('  %d twin funcs; %d testable' % (len(lifted), len(todo)))
    nbad = 0
    for name in todo:
        f = byname[name]
        ok = mism = skip = 0
        first = None
        for t in range(n_trials):
            seed = 100003 + t * 7919 + f.va
            rng = random.Random(seed ^ 0x5bd1e995)
            av = [x.fuzz(rng) for _ in range(f.nargs)]
            st, ev, fin, dct = x.run(f, av, seed)
            if st != 'ok':
                skip += 1
                continue
            res = c.trial(name, av, x.rets, dct)
            if res is None or res[0] != 'ok':
                skip += 1
                continue
            _, cev, cw, _ = res
            cev = [norm(D.canon(lifter, e)) for e in cev]
            ev = [norm(e) for e in ev]
            if ev == cev and fin == cw:
                ok += 1
                continue
            mism += 1
            if first is None:
                first = (ev, cev, fin, cw)
        flag = 'MISMATCH' if mism else ('skip' if ok == 0 else 'ok')
        print('  %-52s %-8s ok=%d bad=%d skip=%d' % (name, flag, ok, mism, skip))
        if mism:
            nbad += 1
            ev, cev, fin, cw = first
            if ev != cev:
                for k in range(max(len(ev), len(cev))):
                    a = ev[k] if k < len(ev) else '<none>'
                    b = cev[k] if k < len(cev) else '<none>'
                    if a != b:
                        print('      event %d x86=%s twin=%s' % (k, a, b))
                        break
            else:
                d = sorted(fin.keys() | cw.keys())
                for a in [a for a in d if fin.get(a) != cw.get(a)][:4]:
                    print('      mem %#x x86=%s twin=%s' % (a, fin.get(a), cw.get(a)))
    return nbad


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('files', nargs='+')
    ap.add_argument('-n', type=int, default=30)
    ap.add_argument('--map', action='append', default=[],
                    help='NAME=0xVA for twins that have no symbol (repeatable)')
    ap.add_argument('--only', action='append', default=[],
                    help='test only this function (repeatable)')
    a = ap.parse_args()
    lifter = D.setup_lifter()
    x = X86Real(lifter, {})
    rev = {n: va for va, n in lifter.symbols.items()}
    for m in a.map:
        nm, va = m.split('=', 1)
        rev[nm] = int(va, 16)
    total = 0
    for path in a.files:
        print('==', path, flush=True)
        total += audit(path, a.n, a.only, lifter, x, rev)
    print('files:', len(a.files), 'functions with mismatches:', total)
    return 1 if total else 0


if __name__ == '__main__':
    sys.exit(main())
