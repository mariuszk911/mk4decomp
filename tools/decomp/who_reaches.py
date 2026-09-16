#!/usr/bin/env python3
"""Who REACHES a VA, given the real state - original bytes, live arena.

probe_writes answers "who writes this global". This answers the other half:
"does execution ever get to this function, and from where", which is the
question left when a static call graph says a function has callers but none
of them is reachable natively.

    build/venv/bin/python tools/decomp/who_reaches.py <entry-fn> <target-va> <arena>

<arena> is a LIVE dump from MK4_DUMP_ARENA=<frame>:<path>, so the run starts
from the exact state the native build had at that frame - not from synthetic
seeds, which is what makes the answer mean anything (see
feedback_synthetic_seeds_are_suspects). A UC_HOOK_CODE watches for EIP
landing on the target and reads the return address off the stack to name the
caller. It also reports the instruction count and a sample of the functions
executed, because "0 hits" is only interesting once you can see the run did
real work.

Worked example - the pose blocker, 2026-09-15. PoseTreeBlendWalker
(0x49d680) turns bone rotations into bone positions and never runs natively.
Running the ORIGINAL bytes of the node pump against a live mid-fight arena:

    BootScheduledNodeTimerWalk -> 0049d680: 0 hits, 9282 instructions
        (dispatching MStackPushTripleFields, InstallSelf5CallVecChain,
         Screen_Loading - so the run was real)

The original does not schedule the pose either, from that state. That rules
out a converted-vs-original discrepancy in the dispatch and puts the gap
upstream, in construction.
"""
import sys, pathlib, bisect, yaml
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_coexec as vc
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_ESP

ROOT = pathlib.Path(__file__).resolve().parents[2]
sy = yaml.safe_load((ROOT / 'config' / 'symbols.yaml').read_text())['functions']
_b = sorted([x for x in sy if isinstance(x.get('addr'), int)], key=lambda x: x['addr'])
_a = [x['addr'] for x in _b]


def sym(va):
    i = bisect.bisect_right(_a, va) - 1
    if i >= 0 and _b[i]['addr'] <= va < _b[i]['addr'] + _b[i].get('size', 0):
        x = _b[i]
        return "%s+0x%x" % (x['name'], va - x['addr']) if va != x['addr'] else x['name']
    return None


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    entry_name, target, arena_path = sys.argv[1], int(sys.argv[2], 16), sys.argv[3]
    byname = {x['name']: x for x in _b}
    if entry_name not in byname:
        print("no such symbol: %s" % entry_name)
        return 2
    entry = byname[entry_name]['addr']
    arena = bytearray(open(arena_path, 'rb').read())
    uc, full = vc.uc_new(arena)

    hits, ninstr, funcs = [], [0], {}
    inrange = [0]
    CODE_LO, CODE_HI = 0x401000, 0x4d0000

    def on_code(uc, addr, size, ud):
        ninstr[0] += 1
        if CODE_LO <= addr < CODE_HI:
            inrange[0] += 1
        if (ninstr[0] & 0x3ff) == 0:
            n = sym(addr)
            if n:
                n = n.split('+')[0]
                funcs[n] = funcs.get(n, 0) + 1
        if addr == target:
            esp = uc.reg_read(UC_X86_REG_ESP)
            try:
                hits.append(int.from_bytes(uc.mem_read(esp, 4), 'little'))
            except Exception:
                hits.append(0)
            if len(hits) > 40:
                uc.emu_stop()

    uc.hook_add(UC_HOOK_CODE, on_code)
    try:
        vc.run_at(uc, entry, full)
    except Exception as e:
        print("  (emulation stopped: %s)" % str(e)[:70])
    pct = (100.0 * inrange[0] / ninstr[0]) if ninstr[0] else 0.0
    verdict = "ok" if pct > 80.0 else "RAN OFF - result meaningless"
    print("entry %s @%08x -> target %08x (%s): %d hits, %d instructions,"
          " %.1f%% inside .text (%s)"
          % (entry_name, entry, target, sym(target) or '?', len(hits),
             ninstr[0], pct, verdict))
    print("  functions executed (sampled 1/1024):")
    for n, c in sorted(funcs.items(), key=lambda kv: -kv[1])[:10]:
        print("     %-46s %d" % (n, c))
    seen = {}
    for ra in hits:
        seen[ra] = seen.get(ra, 0) + 1
    for ra, n in sorted(seen.items(), key=lambda kv: -kv[1])[:8]:
        print("    called from %08x  %-44s x%d" % (ra, sym(ra - 5) or sym(ra) or '?', n))
    return 0


if __name__ == '__main__':
    sys.exit(main())
