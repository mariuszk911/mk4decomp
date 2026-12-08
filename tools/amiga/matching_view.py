#!/usr/bin/env python3
"""Check that the code the MATCHING build compiles is unchanged.

The matching build (MSVC 5.0, byte-identical MK4.EXE) defines _WIN32 /
_MSC_VER / _M_IX86 and none of the port macros. This keeps only the lines it
can see: branches of #if/#ifdef/#ifndef on a known macro are resolved, any
other condition keeps both branches (conservative). Two versions of a file
pass when those views are identical, i.e. a change only touched portable
(NON_MATCHING / TARGET_* / MK4_ARENA ...) code.

    matching_view.py PATH [REV]          compare REV (default HEAD) vs worktree
    matching_view.py PATH REV1 REV2      compare two revisions
REV may be INDEX for the staged copy. Directives inside comments are ignored;
unbalanced #if/#else/#endif is an error (exit 2), never a silent pass.
Exit 0 = unchanged, 1 = the matching view differs (first difference printed),
2 = unparsable.
"""
import re
import subprocess
import sys

DEFINED = {'_WIN32', '_MSC_VER', '_M_IX86'}
UNDEFINED = {'NON_MATCHING', 'MK4_ARENA', 'MK4_ARENA_CHECK', 'TARGET_AMIGA',
             'TARGET_SDL', 'TARGET_WEB', 'MK4_NATIVE_FULL', '__EMSCRIPTEN__',
             '__GNUC__', '__clang__', '__m68k__', '__APPLE__', '__linux__'}

COND = re.compile(r'^\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)$')


def evaluate(kind, expr):
    """True/False for a resolvable condition, None for unknown."""
    expr = re.sub(r'/\*.*?\*/|//.*$', '', expr).strip()
    if kind in ('ifdef', 'ifndef'):
        name = expr.split()[0] if expr else ''
        val = True if name in DEFINED else False if name in UNDEFINED else None
        return val if kind == 'ifdef' or val is None else not val
    m = re.fullmatch(r'(!?)\s*defined\s*\(?\s*(\w+)\s*\)?', expr)
    if m:
        name = m[2]
        val = True if name in DEFINED else False if name in UNDEFINED else None
        return val if val is None or not m[1] else not val
    # a || b / a && b over defined(X) terms only
    terms = re.split(r'\s*(\|\||&&)\s*', expr)
    if len(terms) > 1:
        vals = [evaluate('if', t) for t in terms[0::2]]
        ops = set(terms[1::2])
        if len(ops) == 1 and None not in vals:
            return any(vals) if ops == {'||'} else all(vals)
        if ops == {'||'} and True in vals:
            return True
        if ops == {'&&'} and False in vals:
            return False
    return None


def view(text):
    """The lines the matching build sees. Directives of unresolvable
    conditionals are kept, so a change to them still shows."""
    out = []
    stack = []          # frames: {'known': bool, 'on': bool, 'taken': bool}

    def parents_on():
        return all(f['on'] for f in stack[:-1])

    in_comment = False
    for lineno, line in enumerate(text.split('\n'), 1):
        # Directives inside /* ... */ (also multi-line) are not directives.
        code, i = [], 0
        while i < len(line):
            if in_comment:
                j = line.find('*/', i)
                if j < 0:
                    i = len(line)
                else:
                    in_comment, i = False, j + 2
            elif line.startswith('/*', i):
                in_comment, i = True, i + 2
            elif line.startswith('//', i):
                break
            else:
                code.append(line[i])
                i += 1
        m = COND.match(''.join(code))
        if m:
            kind, rest = m[1], m[2]
            if kind in ('ifdef', 'ifndef', 'if'):
                v = evaluate(kind, rest)
                stack.append({'known': v is not None, 'on': v is not False,
                              'taken': v is True})
                if v is None and parents_on():
                    out.append(line)
                continue
            if not stack:
                raise ValueError('line %d: #%s without #if' % (lineno, kind))
            f = stack[-1]
            if kind == 'elif':
                if not f['known']:
                    if parents_on():
                        out.append(line)
                elif f['taken']:
                    f['on'] = False
                else:
                    v = evaluate('if', rest)
                    if v is None:
                        f.update(known=False, on=True)
                        if parents_on():
                            out.append(line)
                    else:
                        f.update(on=v, taken=v)
                continue
            if kind == 'else':
                if not f['known']:
                    if parents_on():
                        out.append(line)
                else:
                    f['on'] = not f['taken']
                continue
            stack.pop()
            if not f['known'] and all(g['on'] for g in stack):
                out.append(line)
            continue
        if all(f['on'] for f in stack):
            out.append(line)
    if stack:
        raise ValueError('%d unterminated #if block(s) at end of file'
                         % len(stack))
    return out


def show(rev, path):
    if rev is None:
        return open(path, encoding='latin-1').read()
    spec = ':' + path if rev == 'INDEX' else '%s:%s' % (rev, path)
    r = subprocess.run(['git', 'show', spec], capture_output=True)
    return r.stdout.decode('latin-1') if r.returncode == 0 else ''


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        return 2
    path = a[0]
    rev1 = a[1] if len(a) > 1 else 'HEAD'
    rev2 = a[2] if len(a) > 2 else None
    try:
        old, new = view(show(rev1, path)), view(show(rev2, path))
    except ValueError as e:
        print('%s: cannot parse conditionals: %s' % (path, e))
        return 2
    if old == new:
        return 0
    for i, (x, y) in enumerate(zip(old, new)):
        if x != y:
            print('%s: matching view differs near view line %d:\n  - %s\n  + %s'
                  % (path, i + 1, x.strip(), y.strip()))
            return 1
    print('%s: matching view differs in length (%d vs %d lines)'
          % (path, len(old), len(new)))
    return 1


if __name__ == '__main__':
    sys.exit(main())
