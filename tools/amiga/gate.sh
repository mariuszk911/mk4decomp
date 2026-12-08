#!/bin/sh
# WP0.3 gate for the Amiga fork.
#
# Runs, in order:
#   1. local-only no-push guard (direct invocation, never a real push)
#   2. matching-source audit (src/engine, src/game, src/boot): the code the
#      matching build compiles must not change (tools/amiga/matching_view.py)
#   3. no-converted-assets / no-SDK-binaries check
#   4. host unit tests
#   5. m68k compile + link gate (make amiga)
#   6. Linux SDL native-full build (skipped without game/MK4.EXE or its container)
#
# Steps 5 needs the m68k toolchain (on PATH or through the Docker image).
# Set AMIGA_GATE_ALLOW_SKIP=1 to downgrade an unavailable toolchain to a skip.
#
# On-target checks (amiga_ping/amiga_launch/amiga_screenshot) are performed
# through the amiga_dev MCP bridge when a runtime change lands; a shell gate
# cannot drive them.
set -u

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
mkdir -p build
JOBS=${JOBS:-$( (nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4) )}
PY=${PYTHON:-python3}
[ -x build/venv/bin/python ] && PY=build/venv/bin/python
FAIL=0
SKIP_TOOLCHAIN=${AMIGA_GATE_ALLOW_SKIP:-0}

say()  { printf '%s\n' "$*"; }
ok()   { printf 'PASS  %s\n' "$*"; }
bad()  { printf 'FAIL  %s\n' "$*" >&2; FAIL=1; }
skip() { printf 'SKIP  %s\n' "$*"; }

# --- 1. no-push guard -----------------------------------------------------
say '== 1. local-only guard =='
HOOK=$(git rev-parse --git-path hooks/pre-push 2>/dev/null || true)
if [ -n "$HOOK" ] && [ -x "$HOOK" ]; then
    if "$HOOK" origin dummy.invalid:mk4.git </dev/null >/dev/null 2>&1; then
        bad "pre-push hook did not refuse a push"
    else
        ok "pre-push hook refuses pushes"
    fi
else
    bad "pre-push guard missing at ${HOOK:-<git hooks path>}"
fi

# --- 2. matching-source audit --------------------------------------------
say '== 2. matching-source audit =='
AUDIT_BASE=${AMIGA_AUDIT_BASE:-aos}
BASE=""
if git rev-parse --verify --quiet "$AUDIT_BASE^{commit}" >/dev/null 2>&1; then
    BASE=$(git merge-base HEAD "$AUDIT_BASE" 2>/dev/null || true)
fi

deleted_or_renamed() {
    if git diff --name-status HEAD -- "$1" 2>/dev/null | grep -Eq '^[DR]'; then
        return 0
    fi
    if [ -n "$BASE" ] && git diff --name-status "$BASE"..HEAD -- "$1" 2>/dev/null | grep -Eq '^[DR]'; then
        return 0
    fi
    return 1
}

CHANGED=$(git status --porcelain --untracked-files=all -- \
            src/engine src/game src/boot 2>/dev/null | \
          sed 's/^...//' | sed 's/.* -> //' || true)
if [ -n "$BASE" ]; then
    CHANGED="$CHANGED
$(git diff --name-only "$BASE"..HEAD -- src/engine src/game src/boot 2>/dev/null || true)"
fi
CHANGED=$(printf '%s\n' "$CHANGED" | sed '/^$/d' | sort -u)

if [ -z "$CHANGED" ]; then
    ok "src/engine, src/game, src/boot are untouched"
else
    # Engine edits are allowed when the matching (MSVC) build cannot see them
    # (AGENTS.md section 8): TARGET_AMIGA hooks and NON_MATCHING/MK4_ARENA
    # portable fixes. tools/amiga/matching_view.py compares the lines the
    # matching build compiles; deleting or renaming a file always fails.
    changedview=""
    for path in $CHANGED; do
        if deleted_or_renamed "$path"; then
            changedview="$changedview
  $path (deleted/renamed)"
            continue
        fi
        # worktree and the staged copy (what a commit takes) against HEAD
        if ! msg=$("$PY" tools/amiga/matching_view.py "$path" HEAD) || \
           ! msg=$("$PY" tools/amiga/matching_view.py "$path" HEAD INDEX); then
            changedview="$changedview
  $msg"
            continue
        fi
        if [ -n "$BASE" ] && ! msg=$("$PY" tools/amiga/matching_view.py "$path" "$BASE" HEAD); then
            changedview="$changedview
  $msg"
        fi
    done
    if [ -n "$changedview" ]; then
        bad "engine/game/boot changes reach the matching build:$changedview"
    else
        ok "engine/game/boot changes are invisible to the matching build"
    fi
fi

# --- 3. no converted assets / SDK binaries -------------------------------
say '== 3. no converted assets =='
STAGED=$(git diff --cached --name-only 2>/dev/null || true)
STAGED_BAD=$(printf '%s\n' "$STAGED" | \
             grep -Ei '^(sdks/)|[.](geo|tga|esf|ap0|ap1|dat|lha|library|device|obj|a|o)$' \
             || true)
UNTRACKED=$(git status --porcelain --untracked-files=all 2>/dev/null \
            | sed 's/^...//' | sed 's/.* -> //')
# game/ holds the ORIGINAL PC inputs (allowed, never converted in place);
# build/ and sdks/ are generated/vendor trees and never committed.
UNTRACKED_BAD=$(printf '%s\n' "$UNTRACKED" | \
                grep -Ev '^(sdks|build|game)/' | \
                grep -Ei '[.](geo|tga|esf|ap0|ap1|dat|lha|library|device|obj|a|o)$' \
                || true)
if [ -n "$STAGED_BAD" ]; then
    bad "SDK/converted/build files staged: $(printf '%s' "$STAGED_BAD" | tr '\n' ' ')"
elif [ -n "$UNTRACKED_BAD" ]; then
    bad "converted game data / build artifacts present: $(printf '%s' "$UNTRACKED_BAD" | tr '\n' ' ')"
else
    ok "no converted assets or SDK binaries staged/untracked"
fi

# --- 4. host unit tests ---------------------------------------------------
say '== 4. host unit tests =='
if tools/amiga/tests/run_host_tests.sh; then
    ok "host tests"
else
    bad "host tests"
fi
if ! "$PY" -c 'import yaml' >/dev/null 2>&1; then
    skip "PyYAML unavailable; BE arena tooling checks skipped"
else
    if "$PY" tools/amiga/endian/gen_be_fixups.py --check; then
        ok "BE fixup table is current"
    else
        bad "BE fixup table is stale"
    fi
    if "$PY" tools/amiga/endian/gen_be_arena.py --self-test; then
        ok "BE arena generator self-test"
    else
        bad "BE arena generator self-test"
    fi
    if "$PY" tools/amiga/endian/test_be_tools.py; then
        ok "BE tooling fixture tests"
    else
        bad "BE tooling fixture tests"
    fi
fi

# --- 5. m68k compile + link gate ------------------------------------------
say '== 5. m68k compile + link =='
check_symbols() {
    # $1 = nm command prefix (may contain spaces). The linker resolving every
    # codeptr table entry IS the "code VA resolves" gate; nm proves the
    # trampoline and its self-test survived into the executable.
    out=$($1 build/amiga/MK4 2>/dev/null || true)
    missing=0
    for sym in MK4_CodePtrSelfTest MK4_ResolveCode; do
        if printf '%s\n' "$out" | grep -q "_$sym$"; then
            :
        else
            bad "codeptr symbol missing from build/amiga/MK4: $sym"
            missing=1
        fi
    done
    [ "$missing" -eq 0 ] && ok "codeptr trampoline symbols present"
}
if command -v m68k-amigaos-gcc >/dev/null 2>&1; then
    if make -j"$JOBS" amiga TARGET=amiga; then
        ok "make amiga (native toolchain)"
        check_symbols m68k-amigaos-nm
    else
        bad "make amiga (native toolchain)"
    fi
elif command -v docker >/dev/null 2>&1 && docker version >/dev/null 2>&1; then
    DOCKER_RUN="$ROOT/tools/docker/amiga/run.sh"
    if $DOCKER_RUN make -j"$JOBS" amiga TARGET=amiga; then
        ok "make amiga (Docker toolchain)"
        check_symbols "$DOCKER_RUN /opt/amiga/bin/m68k-amigaos-nm"
    else
        bad "make amiga (Docker toolchain)"
    fi
elif command -v flatpak-spawn >/dev/null 2>&1 && \
     flatpak-spawn --host docker version >/dev/null 2>&1; then
    HOST_PROJECT=$(flatpak-spawn --host --directory="$ROOT" pwd)
    flatpak-spawn --host docker build -q -t mk4-amiga-build "$HOST_PROJECT/tools/docker/amiga" >/dev/null
    DOCKER_RUN="flatpak-spawn --host docker run --rm --user $(id -u):$(id -g) -e HOME=/tmp -v $HOST_PROJECT:/work -w /work mk4-amiga-build"
    if $DOCKER_RUN make -j"$JOBS" amiga TARGET=amiga; then
        ok "make amiga (Docker toolchain)"
        check_symbols "$DOCKER_RUN /opt/amiga/bin/m68k-amigaos-nm"
    else
        bad "make amiga (Docker toolchain)"
    fi
elif [ "$SKIP_TOOLCHAIN" = "1" ]; then
    skip "m68k toolchain unavailable (AMIGA_GATE_ALLOW_SKIP=1)"
else
    bad "m68k toolchain unavailable (set AMIGA_GATE_ALLOW_SKIP=1 to skip)"
fi

# --- 6. Linux SDL build --------------------------------------------------
# The SDL native-full build is the runtime reference for the Amiga port.
# The Windows/x86 checks (verify_flush etc. under mingw) are not part of the
# gate: only the SDL and Amiga builds are targets of this fork.
say '== 6. Linux SDL build =='
SDL_IMAGE=${MK4_SDL_IMAGE:-mk4-sdl-build:22.04}
if [ ! -f game/MK4.EXE ]; then
    skip "native-full needs game/MK4.EXE (for arena.bin)"
elif ! command -v "${DOCKER:-docker}" >/dev/null 2>&1 || \
     ! "${DOCKER:-docker}" image inspect "$SDL_IMAGE" >/dev/null 2>&1; then
    skip "SDL build container missing (tools/docker/sdl/run.sh --build-image)"
elif tools/docker/sdl/run.sh make -j"$JOBS" native-full; then
    ok "make native-full (SDL)"
else
    bad "make native-full (SDL)"
fi

say '== result =='
if [ "$FAIL" -ne 0 ]; then
    say 'GATE FAILED'
    exit 1
fi
say 'GATE PASSED'
