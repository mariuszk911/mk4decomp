#!/usr/bin/env python3
"""Generate src/platform/amiga/state_handlers_lifted_NN.c from MK4.EXE.

StateInstallOrForward walks the descriptor tables at 0x4e8b50 and calls the
code VAs there through MK4_ResolveCode. About fifty targets are small handlers
packed inside blob entries, with no symbol or twin, and a miss silently no-ops:
the screen flow stops with the next state never installed. Their callees are
no better for the port. The twins that exist were never aliased onto the arena,
so linking them would read host variables instead of game memory, and making
them work would mean editing engine files.

So this tool translates that closure straight from the original bytes. Every
memory access goes through the arena seam, each function gets a modelled stack,
and anything it does not fully understand stops generation. It never guesses.

A function already defined in native_full_srcs.txt is called, not translated.
Translated functions keep their symbol name, which replaces any weak stub, and
the file lives under the platform directory because `make matching` compiles
everything else in src/.

Usage:
    python3 tools/amiga/lift_state_handlers.py [--exe game/MK4.EXE]
    python3 tools/amiga/lift_state_handlers.py --check
"""
import argparse
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'src' / 'platform' / 'amiga' / 'state_handlers_lifted.c'
EXTRAS = ROOT / 'config' / 'codeptr_extras.yaml'
SRCS = ROOT / 'tools' / 'decomp' / 'native_full_srcs.txt'
SYMBOLS = ROOT / 'config' / 'symbols.yaml'
DESCRIPTORS = (0x004e8b50, 0x004e90a0)
TEXT_VA = 0x00401000
TEXT_END = 0x004d2000
# Unconditional forward jumps that are NOT tail calls but the entry into a
# loop whose head sits just before the target (the decoder otherwise ends the
# function at the jump). 0x4785b7: EnduranceStateInitWalk's table-copy loop.
LOOP_ENTRY_JMPS = {0x004785b7}
# Packed inside a blob entry and reached through node callbacks, not the
# descriptor tables: the post-tower stage state machine and two fight states.
VM_OPCODE_TABLE, VM_OPCODES = 0x004e8970, 256   # fight script VM dispatch
# 32-bit cells the lifted code reaches with narrower accesses:
#   - 0xab4e44/48/4c: colour channels (dwords written by Init6Struct and
#     ThreeChanPackClamp in C, low halves read by ScaledThreeChanPack).
#   - 0x53a7b0 (g_dualBitGate): 32-bit bitmask in native C, low byte tested
#     by SpecialAnimBuilder (0x4938..).
#   - 0x5433f8 (g_audioPendingByte): written as dword by
#     PendingMatch_Push16Call_004a3400, low byte read back on restart.
KNOWN_CELLS = {0x00ab4e44, 0x00ab4e48, 0x00ab4e4c, 0x0053a7b0, 0x005433f8}
EXTRA_ROOTS = (0x0045c290, 0x0045d0c0, 0x0045d180,
               # QuadMul10TailFpuChain: no C twin; CameraAimSplineDriver calls it.
               0x00431120,
               # No C twin yet, called by name from C twins of WP 7.57:
               # DoublePushScaledInitJmp, PushImmCallSetCallAdjustCall
               # (BossPunchCluster), QuadPackedInstallSelfChain
               # (InstallSelfChainStateInit).
               0x00444db0, 0x00446bf0, 0x0048aa20,
               # ScaledClearJmp_InstallSelfBitGated: the C fight script VM's
               # wait op 0x45b7b0 calls it by name.
               0x00428e90,
               # ScaledLoadJmpIfNonzero: its C twin derefs raw x86 VAs; the
               # CjChainResetThreshold twin calls it by name.
               0x00490e00,
               # MatchStartCluster: the two-player (join-in) match start. It
               # was an empty weak stub, so joining a second player ran the
               # pump into garbage (an unresolved-VA storm and a black screen).
               0x004a23c0,
               # Stance branches of SlotPhaseDispatcherBigSwitch: walk, jump,
               # crouch and the diagonals. All were empty weak stubs, so a
               # direction press returned without rescheduling the fighter.
               0x0045fcf0, 0x004605d0, 0x00460770,
               0x00460c60, 0x00460ca0, 0x00460cd0,
               # Fighter stance handler table at 0x4ec008. Entry 5 (0x46b000)
               # is what a pressed direction dispatches; the others are
               # interior entries of larger blobs and had no code pointer.
               0x0046b000, 0x0046b210, 0x0046b640, 0x0046b770,
               0x0046f840, 0x0046fe50, 0x0046fee0,
               # Callees of the walk handler (0x4605b0) that were empty weak
               # stubs: the walk speed is computed and stored by these.
               0x004910b0, 0x004917e0, 0x004335f0, 0x00433640,
               # Camera follow: the x87 chain the aim spline driver calls.
               0x00431120,
               # Reached from the follow-camera and walk animation paths.
               0x00436d80, 0x00438a70, 0x0045ebe0, 0x0041f8f0, 0x0041fa50,
               0x004387e0, 0x004370c0, 0x004376f0,
               # DualEntryStateGated and its second entry (+0x70): a fighter
               # node schedules 0x460fa0 in the fight; its twin uses host
               # externs and is not linked natively.
               0x00460fa0, 0x00461010,
               # Fighter jump physics: vy += [+0x4c] each frame, land on
               # [+0x48] and call the landing handler. Both were silent
               # empty weak stubs, so a jump never got gravity or landed.
               0x00490c80, 0x00490cc0,
               # Fight-path weak stub hit after landing; empty, it left the
               # controller's fields to be dispatched as code. The other
               # two are stance continuations scheduled on the same path.
               0x0046f6b0, 0x0046bac0, 0x0046a6e0,
               # Combo script callback right after 0x46e640's tail jmp, so
               # the decoder never reached it. Unresolved, Sonya's landing
               # dispatched her controller fields (0, the anim record) as
               # code and she froze in mid-air.
               0x0046e660,
               # Also right after a tail jmp (0x45eb0b): stamps 0x542070 and
               # sets or clears bit 0 of 0x54208c from 0x53a498. Reached
               # before the round in Arcade; unresolved, it was a no-op.
               0x0045eb10,
               # Starts right after a jump table (0x44c920), so the decoder
               # never reached it. Scheduled by the post-fight node timer
               # walk; unresolved, the dispatch stack popped garbage and the
               # game crashed late in an Arcade fight.
               0x0044c930,
               # Found by scanning .text for push/mov immediates that point
               # at code but had no table entry. Self-rescheduling processes
               # handed to StoreLoadJmp / StoreTwoCall or stored at node +8,
               # and a walk callback (0x473480). Unresolved, each dispatch
               # was a silent no-op.
               0x0041c8e0, 0x00443f30, 0x00447ff0, 0x00453c30, 0x00454460,
               0x004545e0, 0x00454760, 0x00454850, 0x00454990, 0x004657f0,
               0x00469b40, 0x00473480,
               # Entries of a per-character move table in .data (0x4eb5ac,
               # 0x4eb734): the two animation-play handlers between the
               # lifted 0x46e550/0x46e5a0 and 0x46ef20/0x46ef90. No code
               # refers to them by immediate, so the scan above and the
               # decoder both missed them. The fighter node's callback
               # dispatched them as unresolved VAs (0x46e570, 0x46ef40):
               # a silent no-op, so the character's animation never played.
               0x0046e570, 0x0046ef40,
               # PendingMatch_CallPauseScaledStoreCopyJmp: the tail of CallJmp
               # (0x467d30), which every fatality and cinematic state entry
               # goes through. It has a symbol but no code pointer refers to
               # it, so it stayed an empty weak stub: the next state (and the
               # fighter's next animation) was never installed and the
               # controller waited on stale context forever.
               0x0043bdd0,
               # The arcade ending after Shinnok: StateCmpAndStoreByte (the
               # Goro/Shinnok unlock bytes), MarkSlot (the ending-seen flag)
               # and ChainInit3CallTailJmp (the second half of the credits
               # roll, which ends at the title). No code pointer refers to
               # them, so they were empty weak stubs: the credits stopped
               # after the design team and the sequencer fell through into
               # a new match.
               0x004a98f0, 0x004ab270, 0x00423b80)
# jmp dword ptr [0xADDR]: the continuation staged in a global cell.
GLOBAL_CELL = re.compile(r'dword ptr \[0x[0-9a-f]+\]')
JUMP_TABLE = re.compile(r'dword ptr \[(e[a-d]x)\*4 \+ (0x[0-9a-f]+)\]')
# Native functions taking host pointers; a raw VA argument would be a bad
# pointer, so a caller has to be written by hand.
HOST_POINTER_CALLEES = {'Helper_Sprintf'}
STRING_OPS = {'scasb', 'movsb', 'movsd', 'stosb', 'stosd'}
# Native functions whose return value the original code tests.
VALUE_CALLEES = {'DualGatedStateYield', 'Mul10Tail', 'Cmp2CallDirtyCall',
                 'Anim_AcquireFrameData', 'TableSearch',
                 # returns the gate result (0x4a4f3d tests eax).
                 'TripleCallByteCheck',
                 # Team-mode screens test these (0x4a7997, 0x4a903c,
                 # 0x4a9096); the linked definitions return int.
                 'RetZero_004a1c40', 'InputPollFlagBits',
                 'InputPollFlagBitsHalf',
                 # IsNonzeroBoolFlagged tests these (0x4a1d05, 0x4a1d14,
                 # TOURNAMENT "Choose Fighters"); the linked definitions
                 # in src/game/arcade_join_screen.c return int.
                 'MovsxAnd4Shr', 'MovsxAnd20Shr5',
                 # Weak stub (KEEP_STUBS); 0 = the movie was not aborted.
                 'SceneFrameStepWithInputs'}
EXTRAS_MARK = '  # lift_state_handlers.py: handlers with no symbol.\n'
SAVED = ('ebx', 'esi', 'edi', 'ebp')
VOLATILE = ('eax', 'ecx', 'edx')
WIDTHS = ROOT / 'config' / 'amiga_be_widths.txt'
CONTINUATIONS = ROOT / 'config' / 'amiga_lift_continuations.txt'
SHARDS = 16
# Native twins replaced by the lifted original: emitted as Lifted_<va> and
# registered for the VA in codeptr_extras.yaml, which takes the table slot
# from the twin. The twin stays linked for direct callers.
OVERRIDES = set()
# (Emptied in WP 7.57: the camera chain, HitReactionDispatcher, the countdown
# installer and QuadInterpolatorV2 twins now match the x86 under
# tools/amiga/difftest/twin_audit.py, so the C runs everywhere.)
# Twin TUs left out of the Amiga and SDL native-full links (the Makefile
# reads the same list):
# every function they define is lifted under its own name, so native
# callers reach the lifted code too. Filled by build_lifter: va -> name.
EXCLUDE_LIST = ROOT / 'config' / 'amiga_native_exclude.txt'
EXCLUDED = {}
FIXUPS = ROOT / 'config' / 'amiga_be_fixups.yaml'


def excluded_vas():
    """VAs listed under `exclude:` in the endian fixups (never swapped)."""
    vas, inside = set(), False
    if FIXUPS.exists():
        for line in FIXUPS.read_text().splitlines():
            if re.match(r'\S', line):
                inside = line.startswith('exclude:')
            elif inside:
                m = re.match(r'\s*-\s*(0x[0-9a-fA-F]+)', line)
                if m:
                    vas.add(int(m[1], 16))
    return vas


# Functions the lifter must never follow into: they stay the platform's
# stubs/implementations (audio is WP4, joystick and blits use host state).
KEEP_STUBS = {'Snd3DSourceCleanup', 'Helper_AudioStop', 'Loop16Init',
              'Input_PollPlayerJoystick', 'BitmapBlitRunLength',
              # The FMV player (0x4be250): a blocking loop over Win32
              # PumpMessages and the DirectDraw/Glide renderer switch. No
              # movie playback on the Amiga: the weak stub returns 0, "played
              # to the end" (PRACTICE -> KOMBAT THEATER 0x4aa9f0).
              'SceneFrameStepWithInputs'}
KEEP_PREFIXES = ('Audio_', 'Snd')


def excluded_files():
    return [l.strip() for l in EXCLUDE_LIST.read_text().splitlines()
            if l.strip() and not l.startswith('#')]


def shard_path(k):
    return OUT.with_name('state_handlers_lifted_%02d.c' % k)

FULL = VOLATILE + SAVED
LOW8 = {'al': 'eax', 'bl': 'ebx', 'cl': 'ecx', 'dl': 'edx'}
HIGH8 = {'ah': 'eax', 'bh': 'ebx', 'ch': 'ecx', 'dh': 'edx'}
LOW16 = {'ax': 'eax', 'bx': 'ebx', 'cx': 'ecx', 'dx': 'edx', 'si': 'esi',
         'di': 'edi', 'bp': 'ebp'}
JCC = {
    'je': 'fa == fb', 'jne': 'fa != fb',
    'js': '(int)(fa - fb) < 0', 'jns': '(int)(fa - fb) >= 0',
    'jl': '(int)fa < (int)fb', 'jge': '(int)fa >= (int)fb',
    'jg': '(int)fa > (int)fb', 'jle': '(int)fa <= (int)fb',
    'jb': 'fa < fb', 'jae': 'fa >= fb', 'ja': 'fa > fb', 'jbe': 'fa <= fb',
}


class Unsupported(Exception):
    pass


class Alts(frozenset):
    """A pushed value that differs between the paths into a join."""


def closure_definitions():
    """Function names defined by the TUs native_full builds."""
    pat = re.compile(r'^(?:__declspec\(naked\)\s*)?(?:static\s+)?'
                     r'[A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\s*\([^;{]*\)\s*'
                     r'(?:/\*[^*]*(?:\*+[^/*][^*]*)*\*+/\s*)?\{', re.M)
    defined = set()
    for line in SRCS.read_text().split():
        if 'state_handlers_lifted' in line or line in excluded_files():
            continue
        text = amiga_live_text((ROOT / line).read_text(errors='ignore'))
        defined.update(pat.findall(text))
    return defined


AMIGA_DEFINES = {'NON_MATCHING', 'MK4_ARENA', 'TARGET_AMIGA', 'MK4_NATIVE_FULL'}
NOT_DEFINED = {'TARGET_SDL'}


def amiga_live_text(src):
    """src with the lines the Amiga build does not compile blanked out.

    A matching-only body (`#ifndef NON_MATCHING` __asm) is not a native
    definition: counting it hid the weak empty stub that links instead.
    Only the build-axis macros are decided; any other #if keeps its
    parent's state."""
    known = AMIGA_DEFINES | NOT_DEFINED
    stack, live, out = [], True, []
    for line in src.splitlines():
        m = re.match(r'\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)', line)
        if not m:
            out.append(line if live else '')
            continue
        d, arg = m.group(1), re.sub(r'/\*.*?\*/|//.*', '', m.group(2)).strip()
        if d in ('ifdef', 'ifndef', 'if'):
            val = None
            if d == 'if':
                mm = re.fullmatch(r'(!)?\s*defined\s*\(?\s*(\w+)\s*\)?', arg)
                if mm and mm.group(2) in known:
                    val = (mm.group(2) in AMIGA_DEFINES) != bool(mm.group(1))
                elif arg == '0':
                    val = False
            elif arg in known:
                val = (arg in AMIGA_DEFINES) == (d == 'ifdef')
            stack.append((live, val))
            live = live and val is not False
        elif d == 'elif' and stack:
            stack[-1] = (stack[-1][0], None)
            live = stack[-1][0]
        elif d == 'else' and stack:
            live = stack[-1][0] and stack[-1][1] is not True
        elif d == 'endif' and stack:
            live = stack.pop()[0]
        out.append('')
    return '\n'.join(out)


def override_file_vas(symbols):
    """va -> name of every function the excluded files define for Amiga."""
    import yaml

    by_name = {n: va for va, n in symbols.items()}
    extras = yaml.safe_load(EXTRAS.read_text()) or {}
    for va, n in (extras.get('entries') or {}).items():
        by_name.setdefault(n, va if isinstance(va, int) else int(str(va), 16))
    pat = re.compile(r'^(?:static\s+)?[A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\s*'
                     r'\([^;{]*\)\s*(?:/\*[^*]*(?:\*+[^/*][^*]*)*\*+/\s*)?\{', re.M)
    out = {}
    for path in excluded_files():
        text = amiga_live_text((ROOT / path).read_text(errors='ignore'))
        out.update((by_name[n], n) for n in pat.findall(text) if n in by_name)
    return out


def load_symbols():
    import yaml

    data = yaml.safe_load(SYMBOLS.read_text())
    return {f['addr']: f['name'] for f in data['functions']
            if isinstance(f.get('addr'), int)}


def extra_names():
    """VA -> name for hand-registered trampoline entries (not ours)."""
    names = {}
    text = EXTRAS.read_text().split(EXTRAS_MARK)[0]
    for va, name in re.findall(r'^\s*(0x[0-9a-f]+):\s*(\w+)', text, re.M):
        names[int(va, 16)] = name
    return names


class Function:
    def __init__(self, va, insns):
        self.va = va
        self.insns = insns
        self.nargs = 0
        self.calls = []


class Lifter:
    def __init__(self, text, symbols, defined, extras):
        from capstone import Cs, CS_ARCH_X86, CS_MODE_32

        self.text = text
        self.symbols = symbols
        self.defined = defined
        self.extras = extras
        self.md = Cs(CS_ARCH_X86, CS_MODE_32)
        self.md.detail = True
        self.funcs = {}
        self.tables = {}

    def cells(self):
        """Addresses of 32-bit cells: read or written as dwords somewhere
        in the lifted code, or measured as width 4 in the endian map."""
        if getattr(self, '_cells', None) is None:
            found = set()
            pat = re.compile(r'dword ptr \[(0x[0-9a-f]+)\]')
            for f in self.funcs.values():
                for ins in f.insns:
                    for m in pat.finditer(ins.op_str):
                        found.add(int(m[1], 16))
            if WIDTHS.exists():
                for line in WIDTHS.read_text().splitlines():
                    parts = line.split()
                    if len(parts) >= 3 and not line.startswith('#') and \
                            parts[1] == '4':
                        found.add(int(parts[0], 16))
            # Cells whose dword writers are native C (so the scan above
            # never sees them) and that no trace measured.
            found |= KNOWN_CELLS
            # An `exclude` entry in the fixups is byte data the trace
            # mistyped; it is not swapped, so its bytes are at their own VAs.
            found -= excluded_vas()
            self._cells = found
        return self._cells

    def narrow(self, kind, text):
        """(cell, shift, mask) for a byte/word access at a constant address
        inside a 32-bit cell, else None. On m68k the low bytes of a u32 are at
        the HIGH addresses, so these cannot be plain G8/G16 accesses."""
        if kind == 'dword' or not re.fullmatch(r'0x[0-9a-f]+', text):
            return None
        a = int(text, 16)
        size = 1 if kind == 'byte' else 2
        for k in range(4 - size + 1):
            if a - k in self.cells() and k + size <= 4:
                return a - k, 8 * k, (1 << (8 * size)) - 1
        return None

    def native(self, va):
        """Name of an existing native function at va, if there is one."""
        if va in OVERRIDES or va in EXCLUDED:
            return None
        sym = self.symbols.get(va)
        if sym and (sym in KEEP_STUBS or sym.startswith(KEEP_PREFIXES)):
            return sym
        if va in self.extras:
            return self.extras[va]
        name = self.symbols.get(va)
        return name if name in self.defined else None

    def name(self, va):
        if va in OVERRIDES:
            return 'Lifted_%08x' % va
        if va in EXCLUDED:
            return EXCLUDED[va]
        return self.native(va) or self.symbols.get(va) or 'Lifted_%08x' % va

    def jump_table(self, table, va):
        """Targets of an MSVC switch table, placed right after the function."""
        targets = []
        off = table - TEXT_VA
        while True:
            t = struct.unpack_from('<I', self.text, off + 4 * len(targets))[0]
            if not va < t < table:
                break
            targets.append(t)
        if not targets or len(targets) > 64:
            raise Unsupported('%08x: unreadable jump table' % table)
        return targets

    def decode(self, va):
        insns = []
        furthest = va
        depth = 0
        for ins in self.md.disasm(self.text[va - TEXT_VA:va - TEXT_VA + 0x3000],
                                  va):
            insns.append(ins)
            if ins.mnemonic == 'push':
                depth += 1
            elif ins.mnemonic == 'pop':
                depth -= 1
            elif ins.mnemonic == 'add' and ins.op_str.startswith('esp, '):
                depth -= int(ins.op_str.split(', ')[1], 0) // 4
            if ins.mnemonic in JCC:
                furthest = max(furthest, int(ins.op_str, 16))
            if ins.mnemonic == 'jmp' and depth > 0 and \
                    ins.op_str.startswith('0x'):
                furthest = max(furthest, int(ins.op_str, 16))
            if ins.mnemonic == 'jmp' and ins.address in LOOP_ENTRY_JMPS:
                furthest = max(furthest, int(ins.op_str, 16))
            table = JUMP_TABLE.fullmatch(ins.op_str)
            if ins.mnemonic == 'jmp' and table:
                targets = self.jump_table(int(table[2], 16), va)
                self.tables[ins.address] = (table[1], targets)
                furthest = max(furthest, max(targets))
            if ins.mnemonic in ('ret', 'jmp') and ins.address >= furthest:
                return insns
            if len(insns) > 3000:
                break
        raise Unsupported('%08x has no clear end' % va)

    def collect(self, roots):
        work = list(roots)
        while work:
            va = work.pop()
            if va in self.funcs or self.native(va):
                continue
            insns = self.decode(va)
            self.funcs[va] = Function(va, insns)
            inside = {i.address for i in insns}
            for ins in insns:
                if ins.mnemonic == 'jmp' and ins.address in self.tables:
                    continue
                if ins.mnemonic == 'jmp' and ins.op_str in FULL:
                    continue            # tail call through a code VA
                if ins.mnemonic == 'jmp' and GLOBAL_CELL.fullmatch(ins.op_str):
                    continue            # tail call through a global code VA
                if ins.mnemonic == 'jmp' and not ins.op_str.startswith('0x'):
                    raise Unsupported('%08x: indirect jmp' % ins.address)
                if ins.mnemonic in ('call', 'jmp') and \
                        ins.op_str.startswith('0x'):
                    t = int(ins.op_str, 16)
                    if t not in inside:
                        work.append(t)

    def arg_counts(self):
        """Stack arguments read by each function, through tail calls.

        The per-function scan and the tail-call targets depend only on the
        function's own bytes, so they are computed once and cached; repeat
        calls (one per best-effort continuation) only re-propagate."""
        for f in self.funcs.values():
            if not hasattr(f, 'local_nargs'):
                f.local_nargs, f.tails = self._scan_args(f)
            f.nargs = f.local_nargs
        changed = True
        while changed:
            changed = False
            for f in self.funcs.values():
                for va in f.tails:
                    t = self.funcs.get(va)
                    if t and t.nargs > f.nargs:
                        f.nargs = t.nargs
                        changed = True

    @staticmethod
    def _scan_args(f):
        depth = 0
        n = 0
        inside = {i.address for i in f.insns}
        tails = []
        at_target = {}               # stack depth at each branch target
        after_exit = False
        for ins in f.insns:
            # Code after a ret/jmp is reached only by a branch: resume at
            # the depth that branch had, not the fall-through depth.
            if after_exit and ins.address in at_target:
                depth = at_target[ins.address]
            after_exit = ins.mnemonic in ('ret', 'jmp')
            if (ins.mnemonic in JCC or ins.mnemonic == 'jmp') and \
                    ins.op_str.startswith('0x'):
                at_target.setdefault(int(ins.op_str, 16), depth)
            for m in re.finditer(r'\[esp(?: \+ (0x[0-9a-f]+|\d+))?\]',
                                 ins.op_str):
                off = int(m[1] or '0', 0) // 4
                if off > depth:
                    n = max(n, off - depth)
            if ins.mnemonic == 'push':
                depth += 1
            elif ins.mnemonic == 'pop':
                depth -= 1
            elif ins.mnemonic == 'add' and ins.op_str.startswith('esp, '):
                depth -= int(ins.op_str.split(', ')[1], 0) // 4
            elif ins.mnemonic == 'sub' and ins.op_str.startswith('esp, '):
                depth += int(ins.op_str.split(', ')[1], 0) // 4
            if ins.mnemonic == 'jmp' and ins.op_str.startswith('0x') and \
                    int(ins.op_str, 16) not in inside:
                tails.append(int(ins.op_str, 16))
        return n, tails

    def emit(self, f):
        return Emitter(self, f).run()


class Emitter:
    def __init__(self, lifter, f):
        self.l = lifter
        self.f = f
        self.out = []
        self.depth = 0
        self.pending = []    # values pushed since the last call
        self.known = set(SAVED)
        self.used = set()
        self.max_depth = 0
        # Set by `lea reg, [esp+N]`: the function hands out the address of
        # one of its locals (as a packed pointer), so its frame must live in
        # the arena scratch stack instead of a C array.
        self.arena_frame = False

    def err(self, ins, why=''):
        raise Unsupported('%08x: %s %s %s' % (ins.address, ins.mnemonic,
                                              ins.op_str, why))

    def regread(self, r, ins):
        if r not in self.known:
            self.err(ins, 'reads %s before writing it' % r)
        self.used.add(r)
        return r

    def addr(self, text, ins):
        """C expression for the VA inside an x86 [..] operand."""
        terms = []
        expr = text.replace(' ', '')
        for tok in re.findall(r'[a-z]{3}|0x[0-9a-f]+|\d+|[+*-]', expr):
            if tok in FULL:
                terms.append(self.regread(tok, ins))
            elif tok in ('+', '*', '-'):
                terms.append(tok)
            elif tok == 'esp':
                self.err(ins)
            else:
                terms.append(tok + 'u')
        return ' '.join(terms)

    def stack_slot(self, m, ins):
        off = int(m[1] or '0', 0) // 4
        if off < self.depth:
            return 's[sp + %d]' % off
        if off == self.depth:
            self.err(ins, 'touches the return address')
        return 'a%d' % (off - self.depth - 1)

    def read(self, op, ins):
        if op in FULL:
            return self.regread(op, ins)
        if op in LOW8:
            return '(%s & 0xffu)' % self.regread(LOW8[op], ins)
        if op in HIGH8:
            return '((%s >> 8) & 0xffu)' % self.regread(HIGH8[op], ins)
        if op in LOW16:
            return '(%s & 0xffffu)' % self.regread(LOW16[op], ins)
        if re.fullmatch(r'-?(0x)?[0-9a-f]+', op):
            return ('(unsigned)' + op) if op.startswith('-') else op + 'u'
        m = re.fullmatch(r'dword ptr \[esp(?: \+ (0x[0-9a-f]+|\d+))?\]', op)
        if m:
            return self.stack_slot(m, ins)
        # A narrow read of a stack slot: the part of the dword the x86 byte
        # offset names (little-endian within the slot, whatever the host).
        m = re.fullmatch(r'(word|byte) ptr \[esp(?: \+ (0x[0-9a-f]+|\d+))?\]', op)
        if m:
            off = int(m[2] or '0', 0)
            if m[1] == 'word' and off % 4 == 3:
                self.err(ins, 'word straddles two stack slots')
            slot = self.stack_slot([None, str(off)], ins)
            if off % 4:
                slot = '(%s >> %d)' % (slot, 8 * (off % 4))
            return '(%s & %s)' % (slot, '0xffffu' if m[1] == 'word' else '0xffu')
        # A local u16 table indexed by a register, e.g. 0x469b40
        # `mov ax, word ptr [esp + eax*2 + 8]`. Slot and shift are computed
        # from the byte offset, so the table reads the same on either host.
        m = re.fullmatch(r'word ptr \[esp \+ (e[a-d]x|e[sd]i|ebp)\*2 \+ '
                         r'(0x[0-9a-f]+|\d+)\]', op)
        if m:
            if int(m[2], 0) >= 4 * self.depth or int(m[2], 0) % 2:
                self.err(ins, 'indexes past the locals')
            k = '(%su + %s * 2u)' % (m[2], self.regread(m[1], ins))
            return '((s[sp + (%s >> 2)] >> (8 * (%s & 2u))) & 0xffffu)' % (k, k)
        # A local table indexed by a register (byte offset), e.g.
        # CharSelect_HelpPrompts 0x4a5610 `mov eax, [esp + esi + 0xc]`.
        # The displacement must lie inside this function's locals; the
        # index is the program's job, as on x86.
        m = re.fullmatch(r'dword ptr \[esp \+ (e[a-d]x|e[sd]i|ebp) \+ '
                         r'(0x[0-9a-f]+|\d+)\]', op)
        if m:
            if int(m[2], 0) >= 4 * self.depth:
                self.err(ins, 'indexes past the locals')
            return '(*(unsigned *)((unsigned char *)&s[sp] + %su + %s))' % (
                m[2], self.regread(m[1], ins))
        part = self.field_part(op, ins)
        if part:
            cell, shift, mask = part
            return '((G(%s) >> %d) & 0x%xu)' % (cell, shift, mask)
        m = re.fullmatch(r'(dword|word|byte) ptr \[(.+)\]', op)
        if m:
            part = self.l.narrow(m[1], m[2])
            if part:
                cell, shift, mask = part
                return '((G(0x%xu) >> %d) & 0x%xu)' % (cell, shift, mask)
            macro = {'dword': 'G', 'word': 'G16', 'byte': 'G8'}[m[1]]
            return '%s(%s)' % (macro, self.addr(m[2], ins))
        self.err(ins, 'operand ' + op)

    def field_part(self, op, ins):
        """(cell expression, shift, mask) for a byte/word access to a field
        of a node or record, `[reg*4 + disp]` with a small disp, else None.
        The pools and records are dword cells (stored host-endian in the
        Amiga arena), so the x86 byte offset names a part of the dword's
        value, not a host byte address: read and write the dword and shift.
        Same result on a little-endian host. E.g. MStackChainInstallDispatch
        0x48d6f6 `mov cl, byte ptr [edx*4 + 0x11]`, the reaction index of a
        move record (0x4f0af8 +0x10 = 11 0a 06 00)."""
        m = re.fullmatch(r'(word|byte) ptr \[(e[a-d]x|e[sd]i|ebp)\*4 \+ '
                         r'(0x[0-9a-f]+|\d+)\]', op)
        if not m or int(m[3], 0) >= 0x1000:
            return None
        disp = int(m[3], 0)
        if m[1] == 'word' and disp % 4 == 3:
            self.err(ins, 'word straddles two dword fields')
        cell = '%s * 4u + 0x%xu' % (self.regread(m[2], ins), disp & ~3)
        return cell, 8 * (disp % 4), 0xffff if m[1] == 'word' else 0xff

    def write(self, op, value, ins):
        if op in FULL:
            self.known.add(op)
            self.used.add(op)
            self.out.append('%s = %s;' % (op, value))
            return
        if op in LOW8:
            r = LOW8[op]
            if r not in self.known:
                self.known.add(r)
                self.used.add(r)
                self.out.append('%s = (%s) & 0xffu;' % (r, value))
                return
            self.regread(r, ins)
            self.out.append('%s = (%s & 0xffffff00u) | ((%s) & 0xffu);' %
                            (r, r, value))
            return
        if op in HIGH8:
            # ah/bh/ch/dh: bits 8..15 of the full register.
            r = HIGH8[op]
            if r not in self.known:
                self.known.add(r)
                self.used.add(r)
                self.out.append('%s = ((%s) & 0xffu) << 8;' % (r, value))
                return
            self.regread(r, ins)
            self.out.append('%s = (%s & 0xffff00ffu) | (((%s) & 0xffu) << 8);' %
                            (r, r, value))
            return
        if op in LOW16:
            r = LOW16[op]
            if r not in self.known:
                self.known.add(r)
                self.used.add(r)
                self.out.append('%s = (%s) & 0xffffu;' % (r, value))
                return
            self.regread(r, ins)
            self.out.append('%s = (%s & 0xffff0000u) | ((%s) & 0xffffu);' %
                            (r, r, value))
            return
        m = re.fullmatch(r'dword ptr \[esp(?: \+ (0x[0-9a-f]+|\d+))?\]', op)
        if m:
            self.out.append('%s = %s;' % (self.stack_slot(m, ins), value))
            return
        # A narrow store into a stack slot (see the narrow read above).
        m = re.fullmatch(r'(word|byte) ptr \[esp(?: \+ (0x[0-9a-f]+|\d+))?\]', op)
        if m:
            off = int(m[2] or '0', 0)
            if m[1] == 'word' and off % 4 == 3:
                self.err(ins, 'word straddles two stack slots')
            slot = self.stack_slot([None, str(off)], ins)
            mask = 0xffff if m[1] == 'word' else 0xff
            sh = ' << %d' % (8 * (off % 4)) if off % 4 else ''
            self.out.append('%s = (%s & ~(0x%xu%s)) | (((%s) & 0x%xu)%s);'
                            % (slot, slot, mask, sh, value, mask, sh))
            return
        part = self.field_part(op, ins)
        if part:
            cell, shift, mask = part
            self.out.append('G(%s) = (G(%s) & ~(0x%xu << %d)) | '
                            '((((%s)) & 0x%xu) << %d);' %
                            (cell, cell, mask, shift, value, mask, shift))
            return
        m = re.fullmatch(r'(dword|word|byte) ptr \[(.+)\]', op)
        if m:
            part = self.l.narrow(m[1], m[2])
            if part:
                cell, shift, mask = part
                self.out.append(
                    'G(0x%xu) = (G(0x%xu) & ~(0x%xu << %d)) | '
                    '((((%s)) & 0x%xu) << %d);' %
                    (cell, cell, mask, shift, value, mask, shift))
                return
            macro = {'dword': 'G', 'word': 'G16', 'byte': 'G8'}[m[1]]
            self.out.append('%s(%s) = %s;' % (macro, self.addr(m[2], ins), value))
            return
        self.err(ins, 'operand ' + op)

    def call(self, target, args, ins):
        lifted = target in self.l.funcs
        name = self.l.name(target)
        if name in HOST_POINTER_CALLEES:
            return self.host_sprintf(name, args, ins), False
        if lifted:
            # Match the callee's prototype. Its count comes from a stack
            # scan and can exceed what this caller pushed; the x86 callee
            # would then read the caller's frame, so pass a defined 0.
            want = self.l.funcs[target].nargs
            args = (list(args) + ['0u'] * want)[:want]
        return '%s(%s)' % (name, ', '.join(args)), lifted

    def join_pending(self, edges, jumps, flow_dead):
        """The values pushed since the last call, at a join.

        A push before a join may come from another path. Only when every
        jump into the join has been seen (no backward edge still to come)
        and all paths pushed the same number of values are they kept; a
        slot whose value differs between paths becomes an Alts of them."""
        paths = list(edges) + ([] if flow_dead else [self.pending])
        if len(edges) != jumps or not paths or \
                len({len(p) for p in paths}) != 1:
            return []
        merged = []
        for slot in zip(*paths):
            values = set()
            for v in slot:
                values |= v if isinstance(v, Alts) else {v}
            merged.append(next(iter(values)) if len(values) == 1
                          else Alts(values))
        return merged

    def format_convs(self, fmt, nargs, ins):
        """Conversion letters of the constant format at VA fmt (a pushed
        value), checked to take nargs plain arguments."""
        m = re.fullmatch(r'(0x[0-9a-f]+|\d+)u', fmt)
        if not m:
            self.err(ins, 'passes VAs to a host-pointer function')
        text = self.l.cstring(int(m[1], 0))
        spec = r'%[-+ #0]*\d*(?:\.\d+)?([a-zA-Z%])'
        convs = re.findall(spec, text)
        # Every % must be a plain spec (no `*` width/precision, which would
        # take an extra argument the check does not see).
        if text.count('%') != 2 * convs.count('%') + \
                sum(1 for c in convs if c != '%') or \
                any(c not in 'diuxXcs%' for c in convs):
            self.err(ins, 'format %r takes an unsupported argument' % text)
        convs = [c for c in convs if c != '%']
        if len(convs) != nargs:
            self.err(ins, 'format %r does not match %d arguments'
                     % (text, nargs))
        return convs

    def host_sprintf(self, name, args, ins):
        """Helper_Sprintf(buf, fmt, args...) with arena buffer and format.

        With no arguments past the format, both pointers are simply
        translated. Otherwise the format must be a constant (or one of
        several, pushed on the paths into a join) so each argument can be
        classified: %s takes a VA (translated with MK4_PTR), the
        integer conversions take the value as is."""
        cargs = ['(char *)MK4_PTR(%s)' % args[0],
                 '(const char *)MK4_PTR(%s)' % args[1]] if len(args) >= 2 \
            else []
        if len(args) == 2:
            return '%s(%s)' % (name, ', '.join(cargs))
        fmt = self.pending[-2] if len(self.pending) >= 2 and len(args) >= 2 \
            else ''
        # A format pushed on several paths into a join: every candidate must
        # classify its arguments the same way.
        classes = set()
        for f in (sorted(fmt) if isinstance(fmt, Alts) else [fmt]):
            classes.add(tuple(self.format_convs(f, len(args) - 2, ins)))
        if len(classes) != 1:
            self.err(ins, 'formats %s take different arguments' % sorted(fmt))
        convs = classes.pop()
        cargs += ['(const char *)MK4_PTR(%s)' % a if c == 's' else '(int)%s' % a
                  for c, a in zip(convs, args[2:])]
        return '%s(%s)' % (name, ', '.join(cargs))

    def string_op(self, m, ins):
        """MSVC's inline strlen/strcpy/memset: scas, movs, stos with an
        optional rep/repne prefix, direction flag clear (MSVC never sets
        it). Copies go byte by byte so the arena keeps the x86 byte order;
        stosd stores eax as a dword cell, the way a `mov` would."""
        *prefix, op = m.split()
        size = 4 if op.endswith('d') else 1
        if prefix not in ([], ['rep'], ['repne']) or \
                (prefix == ['repne']) != (op == 'scasb'):
            self.err(ins)
        regs = {'scasb': ('edi', 'eax'), 'movsb': ('edi', 'esi'),
                'movsd': ('edi', 'esi'), 'stosb': ('edi', 'eax'),
                'stosd': ('edi', 'eax')}[op]
        if prefix:
            regs += ('ecx',)
        for r in regs:
            self.regread(r, ins)
        if op == 'scasb':
            body = ['fa = G8(edi); fb = eax & 0xffu; edi += 1u;']
        elif op.startswith('movs'):
            body = ['G8(edi + %du) = G8(esi + %du);' % (k, k)
                    for k in range(size)]
            body.append('edi += %du; esi += %du;' % (size, size))
        else:
            body = ['%s(edi) = eax%s; edi += %du;' % (
                'G' if size == 4 else 'G8', '' if size == 4 else ' & 0xffu',
                size)]
        if not prefix:
            self.out.extend(body)
            return
        stop = ' if (fa == fb) break;' if op == 'scasb' else ''
        self.out.append('while (ecx != 0u) { ecx -= 1u; %s%s }'
                        % (' '.join(body), stop))

    def pop_cleanup(self, index):
        """Bytes of cdecl arguments the caller removes after a call."""
        n = 0
        for ins in self.f.insns[index + 1:]:
            if ins.mnemonic == 'add' and ins.op_str.startswith('esp, '):
                return int(ins.op_str.split(', ')[1], 0) // 4
            if ins.mnemonic == 'pop' and ins.op_str == 'ecx':
                n += 1
                continue
            if n or ins.mnemonic in ('call', 'push', 'pop', 'ret', 'jmp') or \
                    ins.mnemonic in JCC:
                break
        return n

    def flow_depths(self, inside):
        """Stack depth at each instruction, by walking every path from the
        entry: push/pop and `add/sub esp` change it, calls do not (the
        caller's `add esp` pops cdecl arguments). Where paths disagree the
        first one wins; the emitter reports the join."""
        insns = self.f.insns
        at = {ins.address: k for k, ins in enumerate(insns)}
        depth = {}
        work = [(0, 0)]
        while work:
            k, d = work.pop()
            while k < len(insns) and insns[k].address not in depth:
                ins = insns[k]
                depth[ins.address] = d
                m, ops = ins.mnemonic, ins.op_str
                if m == 'push':
                    d += 1
                elif m == 'pop':
                    d -= 1
                elif m in ('add', 'sub') and ops.startswith('esp, '):
                    n = int(ops.split(', ')[1], 0) // 4
                    d += n if m == 'sub' else -n
                targets = []
                if ins.address in self.l.tables:
                    targets = self.l.tables[ins.address][1]
                elif (m in JCC or m == 'jmp') and ops.startswith('0x') and \
                        int(ops, 16) in inside:
                    targets = [int(ops, 16)]
                work.extend((at[t], d) for t in targets)
                if m in ('ret', 'jmp'):
                    break
                k += 1
        return depth

    def run(self):
        f = self.f
        inside = {i.address for i in f.insns}
        labels = set()
        incoming = {}       # label -> number of jumps to it
        for ins in f.insns:
            targets = []
            if ins.address in self.l.tables:
                targets = self.l.tables[ins.address][1]
            elif (ins.mnemonic in JCC or (ins.mnemonic == 'jmp' and
                                          ins.op_str.startswith('0x'))) and \
                    int(ins.op_str, 16) in inside:
                targets = [int(ins.op_str, 16)]
            labels.update(targets)
            for t in targets:
                incoming[t] = incoming.get(t, 0) + 1
        depths = {}
        edge_known = {}
        edge_pending = {}   # label -> pending list of each jump seen so far
        flow_dead = False

        static = self.flow_depths(inside)

        def take_edge(target):
            # A jump back to a join already emitted must match its depth.
            if target in depths and depths[target] != self.depth:
                self.err(ins, 'stack depth differs at a join')
            depths.setdefault(target, self.depth)
            if target in edge_known:
                edge_known[target] &= self.known
            else:
                edge_known[target] = set(self.known)
            edge_pending.setdefault(target, []).append(list(self.pending))

        for index, ins in enumerate(f.insns):
            if ins.address in labels:
                if ins.address in depths:
                    if not flow_dead and depths[ins.address] != self.depth:
                        self.err(ins, 'stack depth differs at a join')
                    self.depth = depths[ins.address]
                elif flow_dead:
                    # Only reached by jumps further down (MSVC places some
                    # blocks before the code that branches back to them).
                    if ins.address not in static:
                        self.err(ins, 'unknown stack depth at a join')
                    self.depth = static[ins.address]
                    depths[ins.address] = self.depth
                if ins.address in edge_known:
                    self.known = (set(edge_known[ins.address]) if flow_dead
                                  else self.known & edge_known[ins.address])
                self.out.append('L_%08x:' % ins.address)
                self.pending = self.join_pending(
                    edge_pending.get(ins.address, []),
                    incoming[ins.address], flow_dead)
            flow_dead = False
            m, ops = ins.mnemonic, ins.op_str
            parts = ops.split(', ') if ops else []
            if m == 'nop':
                continue
            if m.split()[-1] in STRING_OPS:
                self.string_op(m, ins)
                continue
            if m == 'mov':
                self.write(parts[0], self.read(parts[1], ins), ins)
            elif m in ('movzx', 'movsx'):
                src = self.read(parts[1], ins)
                if m == 'movsx':
                    # Source width from the operand itself: `word ptr [..]`
                    # or a 16-bit register (ax, si...) sign-extends 16 bits.
                    cast = '(short)' if narrow_width(parts[1:]) == 16 \
                        else '(signed char)'
                    src = '(unsigned)(int)%s%s' % (cast, src)
                self.write(parts[0], src, ins)
            elif m == 'lea':
                inner = re.fullmatch(r'dword ptr \[(.+)\]|\[(.+)\]', parts[1])
                local = re.fullmatch(r'\[esp(?: \+ (0x[0-9a-f]+|\d+))?\]',
                                     parts[1])
                if local:
                    off = int(local[1] or '0', 0)
                    if off >= 4 * self.depth:
                        self.err(ins, 'address of an argument or the return')
                    self.arena_frame = True
                    self.write(parts[0], 'MK4_UNPTR(&s[sp]) + %du' % off, ins)
                    continue
                if not inner or 'esp' in parts[1]:
                    self.err(ins)
                self.write(parts[0], self.addr(inner[1] or inner[2], ins), ins)
            elif m in ('add', 'sub') and parts[0] == 'esp':
                n = int(parts[1], 0) // 4
                self.depth += n if m == 'sub' else -n
                self.max_depth = max(self.max_depth, self.depth)
                self.out.append('sp %s= %d;' % ('-' if m == 'sub' else '+', n))
                self.pending = []
            elif m in ('add', 'sub', 'and', 'or', 'xor', 'shl', 'shr', 'sar'):
                if m == 'xor' and parts[0] == parts[1]:
                    self.write(parts[0], '0u', ins)
                    self.out.append('fa = 0u; fb = 0u;')
                    continue
                if m == 'or' and parts[0] in FULL and \
                        parts[1] == '0xffffffff':
                    # MSVC's `mov reg, -1`: the old value does not matter.
                    self.write(parts[0], '0xffffffffu', ins)
                    self.out.append('fa = 0xffffffffu; fb = 0u;')
                    continue
                a = self.read(parts[0], ins)
                b = self.read(parts[1], ins)
                op = {'add': '+', 'sub': '-', 'and': '&', 'or': '|', 'xor': '^',
                      'shl': '<<', 'shr': '>>'}.get(m)
                expr = '(unsigned)((int)%s >> %s)' % (a, b) if m == 'sar' \
                    else '%s %s %s' % (a, op, b)
                self.write(parts[0], expr, ins)
                self.out.append('fa = %s; fb = 0u;' %
                                narrow_result(parts[0], self.read(parts[0], ins)))
            elif m in ('inc', 'dec'):
                a = self.read(ops, ins)
                self.write(ops, '%s %s 1u' % (a, '+' if m == 'inc' else '-'), ins)
                self.out.append('fa = %s; fb = 0u;' %
                                narrow_result(ops, self.read(ops, ins)))
            elif m in ('not', 'neg'):
                a = self.read(ops, ins)
                if m == 'neg' and any(i.mnemonic == 'sbb' for i in f.insns):
                    # CF = operand != 0: feeds the `neg r; sbb r, r` idiom.
                    self.out.append('cf = (%s) != 0u;' % a)
                self.write(ops, ('~%s' if m == 'not' else '0u - %s') % a, ins)
            elif m == 'sbb' and len(parts) == 2 and parts[0] == parts[1] \
                    and parts[0] in FULL:
                # r - r - CF: all ones when the carry is set, else zero.
                self.write(parts[0], 'cf ? 0xffffffffu : 0u', ins)
                self.out.append('fa = %s; fb = 0u;' % parts[0])
            elif m in ('imul', 'mul') and len(parts) == 1:
                # edx:eax = eax * src, signed (imul) or unsigned (mul).
                src = self.read(parts[0], ins)
                eax = self.read('eax', ins)
                if m == 'imul':
                    expr = '(long long)(int)%s * (long long)(int)%s' % (eax, src)
                else:
                    expr = '(unsigned long long)%s * (unsigned long long)%s' % (
                        eax, src)
                self.out.append('{ unsigned long long t_ = (unsigned long long)'
                                '(%s);' % expr)
                self.write('eax', '(unsigned)t_', ins)
                self.write('edx', '(unsigned)(t_ >> 32)', ins)
                self.out.append('}')
                self.out.append('fa = eax; fb = 0u;')
            elif m == 'imul' and len(parts) in (2, 3):
                a = self.read(parts[1] if len(parts) == 3 else parts[0], ins)
                b = self.read(parts[2] if len(parts) == 3 else parts[1], ins)
                self.write(parts[0], '(unsigned)((int)%s * (int)%s)' % (a, b), ins)
                self.out.append('fa = %s; fb = 0u;' % self.read(parts[0], ins))
            elif m == 'cdq':
                self.write('edx', '(unsigned)((int)%s >> 31)' %
                           self.read('eax', ins), ins)
            elif m in ('idiv', 'div') and len(parts) == 1:
                src = self.read(parts[0], ins)
                num = '(((unsigned long long)%s << 32) | %s)' % (
                    self.read('edx', ins), self.read('eax', ins))
                if m == 'idiv':
                    q = '(unsigned)((long long)%s / (int)%s)' % (num, src)
                    r = '(unsigned)((long long)%s %% (int)%s)' % (num, src)
                else:
                    q = '(unsigned)(%s / %s)' % (num, src)
                    r = '(unsigned)(%s %% %s)' % (num, src)
                self.out.append('{ unsigned q_ = %s, r_ = %s;' % (q, r))
                self.write('eax', 'q_', ins)
                self.write('edx', 'r_', ins)
                self.out.append('}')
            elif m == 'test':
                if parts[0] == parts[1]:
                    self.out.append('fa = %s; fb = 0u;' % self.read(parts[0], ins))
                else:
                    # MSVC tests the low byte of a u32 cell with `test byte`;
                    # testing the whole cell keeps the meaning on big-endian.
                    # A byte variable at a constant address that is not a
                    # u32 cell (fixup `exclude`) is not swapped and is
                    # tested at its own VA.
                    op0 = parts[0]
                    c = re.fullmatch(r'byte ptr \[(0x[0-9a-f]+)\]', op0)
                    if not c or self.l.narrow('byte', c[1]):
                        op0 = op0.replace('byte ptr', 'dword ptr')
                    self.out.append('fa = %s & %s; fb = 0u;' %
                                    (self.read(op0, ins),
                                     self.read(parts[1], ins)))
            elif m == 'cmp':
                a = self.read(parts[0], ins)
                b = self.read(parts[1], ins)
                # A byte/word compare is signed for jl/jge/jg/jle on x86.
                # Sign-extending both sides keeps signed order and, being
                # monotonic, unsigned order too (jb/ja), and equality.
                width = narrow_width(parts)
                if width:
                    cast = '(signed char)' if width == 8 else '(short)'
                    a = '(unsigned)(int)%s(%s)' % (cast, a)
                    b = '(unsigned)(int)%s(%s)' % (cast, b)
                self.out.append('fa = %s; fb = %s;' % (a, b))
                if any(i.mnemonic == 'sbb' for i in f.insns):
                    self.out.append('cf = fa < fb;')
            elif m == 'push':
                # `push ecx` (or eax/edx) as a function's first instruction
                # is MSVC's one-slot local allocation; the value is never read.
                value = '0u' if index == 0 and ops in FULL and \
                    ops not in self.known else self.read(ops, ins)
                self.out.append('s[--sp] = %s;' % value)
                self.pending.append(value)
                self.depth += 1
                self.max_depth = max(self.max_depth, self.depth)
            elif m == 'pop':
                if self.depth <= 0:
                    self.err(ins, 'pops past the frame')
                self.write(ops, 's[sp++]', ins)
                self.depth -= 1
            elif m.startswith('set') and 'j' + m[3:] in JCC:
                # setcc r8/m8: 1 when the jcc of the same condition jumps.
                self.write(ops, '(%s) ? 1u : 0u' % JCC['j' + m[3:]], ins)
            elif m in JCC:
                t = int(ops, 16)
                if t not in inside:
                    self.err(ins, 'leaves the function')
                take_edge(t)
                self.out.append('if (%s) goto L_%08x;' % (JCC[m], t))
            elif m == 'call':
                n = self.pop_cleanup(index)
                args = ['s[sp + %d]' % i for i in range(n)]
                if ops.startswith('0x'):
                    text, lifted = self.call(int(ops, 16), args, ins)
                else:
                    text = 'CODE(%s)(%s)' % (self.read(ops, ins),
                                             ', '.join(args))
                    lifted = False
                self.known -= set(VOLATILE)
                if lifted or text.split('(')[0] in VALUE_CALLEES:
                    self.known.add('eax')
                    self.used.add('eax')
                    self.out.append('eax = %s;' % text)
                else:
                    self.out.append('%s;' % text)
                self.pending = []
            elif m == 'jmp' and ins.address in self.l.tables:
                reg, targets = self.l.tables[ins.address]
                self.out.append('switch (%s) {' % self.regread(reg, ins))
                for i, t in enumerate(targets):
                    take_edge(t)
                    self.out.append('case %d: goto L_%08x;' % (i, t))
                self.out.append('}')
                self.out.append('return 0u;')
                flow_dead = True
            elif m == 'jmp' and (ops in FULL or GLOBAL_CELL.fullmatch(ops)):
                if self.depth:
                    self.err(ins, 'tail call with a live frame')
                self.out.append('CODE(%s)();' % self.read(ops, ins))
                self.out.append('return 0u;')
                flow_dead = True
            elif m == 'jmp':
                t = int(ops, 16)
                if t in inside:
                    take_edge(t)
                    self.out.append('goto L_%08x;' % t)
                    flow_dead = True
                    continue
                if self.depth:
                    self.err(ins, 'tail call with a live frame')
                callee = self.l.funcs.get(t)
                n = callee.nargs if callee else f.nargs
                args = ['a%d' % i for i in range(min(n, f.nargs))]
                text, lifted = self.call(t, args, ins)
                if lifted:
                    self.out.append('return %s;' % text)
                else:
                    self.out.append('%s;' % text)
                    self.out.append('return 0u;')
                flow_dead = True
            elif m == 'ret':
                if ops:
                    self.err(ins, 'callee-pop')
                if self.depth:
                    self.err(ins, 'returns with a live frame')
                self.out.append('return %s;' %
                                ('eax' if 'eax' in self.known else '0u'))
                flow_dead = True
            else:
                self.err(ins)
        params = ', '.join('unsigned a%d' % i for i in range(f.nargs)) or 'void'
        head = ['unsigned %s(%s)' % (self.l.name(f.va), params), '{']
        regs = sorted(self.used)
        if regs:
            head.append('    unsigned %s;' % ', '.join('%s = 0u' % r for r in regs))
        if any('fa' in l for l in self.out):
            head.append('    unsigned fa = 0u, fb = 0u;')
        if any(l.startswith('cf = ') or 'cf ?' in l for l in self.out):
            head.append('    unsigned cf = 0u;')
        size = max(self.max_depth, 1)
        out = self.out
        if self.arena_frame:
            # Every exit is at depth 0, so freeing before each return keeps
            # the scratch stack balanced (a tail call runs first, which only
            # holds the frame a little longer than the x86 does).
            head.append('    unsigned *s = (unsigned *)MK4_ALLOCA(%d);'
                        % (4 * size))
            head.append('    int sp = %d;' % size)
            out = []
            for l in self.out:
                if l.startswith('return '):
                    out.append('{ unsigned r_ = %s; MK4_ALLOCA_FREE(%d); '
                               'return r_; }' % (l[7:-1], 4 * size))
                else:
                    out.append(l)
        elif self.max_depth or any('sp ' in l for l in self.out):
            head.append('    unsigned s[%d];' % size)
            head.append('    int sp = %d;' % size)
        head.append('')
        body = [l if l.startswith('L_') else '    ' + l for l in out]
        return head + body + ['}', '']


def build_lifter(exe):
    """A Lifter for MK4.EXE plus the roots to collect (shared with difftest)."""
    import pefile

    pe = pefile.PE(exe, fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    sections = {s.Name.rstrip(b'\0').decode(): s for s in pe.sections}
    text = sections['.text'].get_data()
    data = sections['.data']
    data_va = base + data.VirtualAddress
    raw = data.get_data()

    symbols = load_symbols()
    EXCLUDED.update(override_file_vas(symbols))
    lifter = Lifter(text, symbols, closure_definitions(), extra_names())
    image = pe.get_memory_mapped_image()
    lifter.cstring = lambda va: image[va - base:image.index(b'\0', va - base)] \
        .decode('latin-1')
    roots = set()
    for va in range(DESCRIPTORS[0], DESCRIPTORS[1], 4):
        v = struct.unpack_from('<I', raw, va - data_va)[0]
        if TEXT_VA <= v < TEXT_END and not lifter.native(v):
            roots.add(v)
    # The fight script VM's opcode table: the C VM (fight_script_vm.c)
    # tail-calls every handler it has not converted through its VA.
    for va in range(VM_OPCODE_TABLE, VM_OPCODE_TABLE + 4 * VM_OPCODES, 4):
        v = struct.unpack_from('<I', raw, va - data_va)[0]
        if TEXT_VA <= v < TEXT_END and not lifter.native(v):
            roots.add(v)
    roots.update(EXTRA_ROOTS)
    roots.update(OVERRIDES)
    roots.update(EXCLUDED)
    roots.update(continuation_roots(lifter))
    return lifter, roots


def collect_roots(lifter, roots, quiet=False):
    """Collect roots; continuations are best effort. One that cannot be
    lifted is dropped with everything it pulled in, and reported."""
    cont = continuation_roots(lifter)
    lifter.collect(roots - cont)
    tried = set()
    while cont:
        for va in sorted(cont):
            tried.add(va)
            before = set(lifter.funcs)
            try:
                lifter.collect([va])
                lifter.arg_counts()
                for k in set(lifter.funcs) - before:
                    lifter.emit(lifter.funcs[k])
            except Unsupported as exc:
                for k in set(lifter.funcs) - before:
                    del lifter.funcs[k]
                if not quiet:
                    print('skipped continuation %08x: %s' % (va, exc),
                          file=sys.stderr)
        # Lifted code schedules more handlers by storing their VA; follow
        # those to a fixed point so none is left to the pump's no-op.
        cont = stored_continuations(lifter) - tried
    lifter.arg_counts()


REG32_NAMES = {'eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp'}
NARROW8 = {'al', 'bl', 'cl', 'dl', 'ah', 'bh', 'ch', 'dh'}
NARROW16 = {'ax', 'bx', 'cx', 'dx', 'si', 'di', 'bp'}


def narrow_width(parts):
    """8 or 16 when an instruction's operands are byte/word sized, else 0."""
    for p in parts:
        if p.startswith('byte ptr') or p in NARROW8:
            return 8
        if p.startswith('word ptr') or p in NARROW16:
            return 16
    return 0


def narrow_result(dest, value):
    """A byte/word result as the flags see it: sign-extended, so js/jns
    (and jl/jg against the 0 in fb) test bit 7/15 like the x86 SF. Only the
    destination sets the width (`shl eax, cl` is a 32-bit result)."""
    width = narrow_width([dest])
    if not width:
        return value
    return '(unsigned)(int)%s(%s)' % (
        '(signed char)' if width == 8 else '(short)', value)


def is_entry(lifter, va):
    """va starts a function or follows the alignment padding after one."""
    if va in lifter.symbols:
        return True
    off = va - TEXT_VA
    return va % 16 == 0 and 0 < off < len(lifter.text) and \
        lifter.text[off - 1] in (0x90, 0xcc, 0xc3)


def stored_continuations(lifter):
    """Code VAs that lifted functions store or push, not yet available."""
    out = set()
    for f in list(lifter.funcs.values()):
        for ins in f.insns:
            if ins.mnemonic == 'push':
                src = ins.op_str
            elif ins.mnemonic == 'mov' and (
                    ins.op_str.startswith('dword ptr [') or
                    ins.op_str.split(', ', 1)[0] in REG32_NAMES):
                # `mov reg, VA` loads a code pointer that a later
                # `mov [node+0x10], reg` stores (0x419040, 0x40c3c0).
                src = ins.op_str.rsplit(', ', 1)[-1]
            else:
                continue
            if not src.startswith('0x'):
                continue
            v = int(src, 16)
            if TEXT_VA <= v < TEXT_END and v not in lifter.funcs and \
                    not lifter.native(v) and is_entry(lifter, v):
                out.add(v)
    return out


def pending_aliases(lifter):
    """name -> va for `PendingMatch_<va>` names that linked native code calls
    but no linked TU defines: they bind to an empty weak stub (the 407d00
    twin's PendingMatch_00407d50 left every timed wait without keyframes).
    The lifter defines each as a wrapper of the lifted original."""
    if getattr(lifter, '_aliases', None) is None:
        out = {}
        for line in SRCS.read_text().split():
            if 'state_handlers_lifted' in line or line in excluded_files():
                continue
            text = amiga_live_text((ROOT / line).read_text(errors='ignore'))
            for n, va in re.findall(r'\b(PendingMatch_([0-9a-f]{8}))\b', text):
                if n not in lifter.defined:
                    out[n] = int(va, 16)
        lifter._aliases = out
    return lifter._aliases


def continuation_roots(lifter):
    """Scheduled continuation VAs from CONTINUATIONS with no native twin,
    plus the targets of undefined PendingMatch_<va> names."""
    out = {va for va in pending_aliases(lifter).values()
           if not lifter.native(va)}
    for line in CONTINUATIONS.read_text().splitlines():
        line = line.split('#')[0].strip()
        if line and not lifter.native(int(line, 16)):
            out.add(int(line, 16))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--exe', default=str(ROOT / 'game' / 'MK4.EXE'))
    ap.add_argument('--check', action='store_true')
    args = ap.parse_args()

    lifter, roots = build_lifter(args.exe)
    try:
        collect_roots(lifter, roots)
        order = sorted(lifter.funcs)
        bodies = []
        failures = []
        for va in order:
            try:
                bodies.append(lifter.emit(lifter.funcs[va]))
            except Unsupported as exc:
                failures.append(str(exc))
        if failures:
            print('\n'.join(failures), file=sys.stderr)
            print('%d of %d functions cannot be lifted' %
                  (len(failures), len(order)), file=sys.stderr)
            return 1
    except Unsupported as exc:
        print('cannot lift: %s' % exc, file=sys.stderr)
        return 1

    externs = set()
    for f in lifter.funcs.values():
        inside = {i.address for i in f.insns}
        for ins in f.insns:
            if ins.mnemonic in ('call', 'jmp') and ins.op_str.startswith('0x'):
                t = int(ins.op_str, 16)
                if t not in inside and t not in lifter.funcs:
                    externs.add(lifter.name(t))

    lines = [
        '/* GENERATED by tools/amiga/lift_state_handlers.py from MK4.EXE -',
        ' * do not edit. */',
        '#include "portable/mem_model.h"',
        '',
        '#define G(va)   (*(unsigned int *)MK4_PTR(va))',
        '#define G16(va) (*(unsigned short *)MK4_PTR(va))',
        '#define G8(va)  (*(unsigned char *)MK4_PTR(va))',
        '',
        'extern void *MK4_ResolveCode(unsigned int);',
        '#define CODE(va) ((void (*)())MK4_ResolveCode(va))',
        '',
    ]
    decls = {n: 'extern %s %s();' % ('int' if n in VALUE_CALLEES else 'void', n)
             for n in externs}
    for va in order:
        n = lifter.funcs[va].nargs
        params = ', '.join('unsigned' for _ in range(n)) or 'void'
        decls[lifter.name(va)] = 'unsigned %s(%s);' % (lifter.name(va), params)

    # Shard by address so a new root only touches the shard its code is in,
    # and declare per shard only what that shard uses: unchanged shards keep
    # their bytes (and mtime), so make recompiles only what changed.
    shards = [[] for _ in range(SHARDS)]
    for va, body in zip(order, bodies):
        shards[(va >> 12) % SHARDS].append(body)
    for alias, va in sorted(pending_aliases(lifter).items()):
        if va not in lifter.funcs or lifter.name(va) == alias:
            continue
        n = lifter.funcs[va].nargs
        params = ', '.join('unsigned a%d' % i for i in range(n)) or 'void'
        call_args = ', '.join('a%d' % i for i in range(n))
        decls[alias] = 'unsigned %s(%s);' % (alias, params)
        shards[(va >> 12) % SHARDS].append([
            '/* %s: name a native twin calls for 0x%08x. */' % (alias, va),
            'unsigned %s(%s)' % (alias, params), '{',
            '    return %s(%s);' % (lifter.name(va), call_args), '}',
            ''])
    ident = re.compile(r'\b[A-Za-z_]\w*\b')
    outputs = {}
    for k, part in enumerate(shards):
        text = '\n'.join(sum(part, []))
        used = sorted(n for n in set(ident.findall(text)) if n in decls)
        outputs[shard_path(k)] = '\n'.join(
            lines + [decls[n] for n in used] + ['', text, ''])

    if args.check:
        stale = [p.name for p, t in outputs.items()
                 if not p.exists() or p.read_text() != t]
        if stale:
            print('stale: %s' % ', '.join(stale), file=sys.stderr)
            return 1
        print('lifted shards up to date (%d functions)' % len(order))
        return 0

    changed = 0
    for p, t in outputs.items():
        if not p.exists() or p.read_text() != t:
            p.write_text(t)
            changed += 1
    if OUT.exists():
        OUT.unlink()                   # pre-shard single file
    current = EXTRAS.read_text().split(EXTRAS_MARK)[0]
    unnamed = [va for va in order
               if va not in lifter.symbols or va in OVERRIDES
               or (va in EXCLUDED and lifter.symbols.get(va) != EXCLUDED[va])]
    block = EXTRAS_MARK + ''.join('  0x%x: %s\n' % (va, lifter.name(va))
                                  for va in unnamed)
    EXTRAS.write_text(current + block)
    print('wrote %d of %d lifted shards (%d functions, %d with no symbol)' %
          (changed, SHARDS, len(order), len(unnamed)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
