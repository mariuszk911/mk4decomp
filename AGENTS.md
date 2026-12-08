# AGENTS.md — MK4 Amiga/m68k fork

This file describes the **Amiga fork** of the MK4 matching decompilation and the
rules agents must follow when working in it. Read it before changing code.

Companion document: [`docs/AMIGA_BUILD.md`](docs/AMIGA_BUILD.md) — Docker
cross-build, flatpak-spawn, m68k flags, and real-hardware testing.

---

## 1. Mission

The upstream repository is a **matching decompilation** of *Mortal Kombat 4*
(PC, 1998): MSVC 5.0 / x86, byte-identical `MK4.EXE`. It also carries a
**portable** build (`-DNON_MATCHING`) that replaces x86 `__asm` with C twins and
relocates the absolute-VA memory model into an arena.

This fork turns the **portable** build into an **AmigaOS/m68k port** for
PiStorm32/Emu68 with:

| Original facility | Fork adapter |
|---|---|
| DirectSound SFX/voice/ECM | **AHI** + software mixer + DirectSound COM shim |
| Glide / Direct3D / DirectDraw software | **MiniGL / PiStorm3D**, fallback **OGLES2/3**, reference **software P96** |
| Win32 keyboard / joystick | **Amiga keyboard** (IDCMP rawkey → engine VK) |
| Win32 timers (`QueryPerformanceCounter`, `timeGetTime`, `Sleep`) | **`timer.device`** |
| Little-endian PC assets | **endian loader** (LE→BE at ingest, original assets) |

**Core rule: adapters, not an engine rewrite.** The reconstructed game logic,
scenegraph, projection, draw queue, FSM and asset formats stay as upstream. The
fork provides host implementations and a small endian loader.

> **PUBLIC BRANCH: `release/amiga`. Publishing is the user's call.**
> `release/amiga` is the published branch on `origin` (the user's GitHub fork).
> Push it, push a tag, open a PR, or create a release only when the user asks
> for that action. Updates are new commits on top; force-push or history
> rewrites only when the user explicitly asks. Never push other branches (the
> old private development branch `aos`, feature branches). Do not add or change
> remotes, or merge/rebase the original upstream decomp, without explicit user
> approval.
>
> **`docs/internal/` is local only.** It is git-ignored and holds the
> maintainer's handoffs, plans and session notes; it is not in the public
> repo, and nothing from it may be committed. References below to
> `docs/internal/` files apply only in a checkout that has them.

**Work discipline:** one feature per commit; an independent review of the
staged diff before the commit; host unit tests where possible; m68k compile
gate for every affected TU; on-target verification through `amiga_dev` for
runtime changes. See the implementation plan for roles, work packages, and the
review checklist.

---

## 2. Read order for agents

1. This file.
2. `docs/internal/HANDOFF_NEXT.md` (local only) — open bugs and next work.
3. [`docs/amiga/ARCHITECTURE.md`](docs/amiga/ARCHITECTURE.md) — engine, adapters, formats, `amiga_dev`.
4. [`docs/AMIGA_BUILD.md`](docs/AMIGA_BUILD.md) — build and test workflow.
5. `docs/internal/AMIGA_IMPLEMENTATION_PLAN.md` (local only) —
   agent roles, work packages, commit/review protocol, test matrix.
6. [`CONVENTIONS.md`](CONVENTIONS.md) — upstream naming/matching rules.
7. [`analysis/notes/architecture.md`](analysis/notes/architecture.md) — engine map.
8. [`analysis/notes/render.md`](analysis/notes/render.md) — draw queue, rasterizers.
9. [`analysis/notes/audio.md`](analysis/notes/audio.md) — DirectSound/MCI/ESF.
10. [`analysis/notes/input.md`](analysis/notes/input.md) — polled input.
11. [`src/platform/README.md`](src/platform/README.md) — PAL contract.
12. [`src/platform/sdl/README.md`](src/platform/sdl/README.md) and the SDL
    backend — the working reference implementation this fork mirrors.

---

## 3. Build axes (orthogonal; do not conflate)

| Flag | Axis | Meaning |
|---|---|---|
| none | build mode | **matching**: MSVC 5.0, byte-identical; never builds for m68k |
| `-DNON_MATCHING` | build mode | portable C twins; shared by every port |
| `-DMK4_ARENA` | memory model | fixed-VA data in a reserved arena (`include/portable/mem_model.h`) |
| `-DTARGET_AMIGA` | platform | links `src/platform/amiga/` |

The Amiga build is always:

```sh
-DNON_MATCHING -DMK4_ARENA -DTARGET_AMIGA
```

Never try to compile the matching `#else` branches for m68k. They are MSVC x86
`__asm` and are frozen for the byte-match oracle.

---

## 4. Repository map (fork-relevant)

| Path | Contents |
|---|---|
| `src/engine/` | render pipeline, scenegraph, FSYS, GEO/ESF/ECM loaders, draw queue |
| `src/game/` | game FSM, menus, fight flow, tick |
| `src/boot/` | boot, `AppInit`, `MainLoopStep` |
| `src/audio/` | DirectSound init, channel sweep, ESF/ADPCM, MCI timer |
| `src/platform/win32/` | the original Win32 layer — frozen for matching |
| `src/platform/sdl/` | SDL2 reference backend; the template for the Amiga backend |
| `src/platform/amiga/` | **this fork**: PAL, video, audio, input, endian loader |
| `include/platform/pal.h` | platform contract (video/audio/input/time/process) |
| `include/portable/mem_model.h` | `MK4_VA`, `MK4_NODE`, `MK4_PTR`, `MK4_UNPTR`, scratch |
| `include/portable/com.h` | `MK4ComMethod` — the COM vtable seam used by audio/D3D/DDraw |
| `tools/decomp/` | co-exec verifiers, arena extractor, native build helpers |
| `analysis/notes/` | subsystem deep dives (truth source for behavior) |
| `config/` | symbol map, IAT map, global widths, reloc sites |
| `docs/AMIGA_BUILD.md` | Docker/flatpak-spawn build + m68k gotchas |

Do not put Amiga-specific code in `src/engine/`, `src/game/`, or `src/boot/`
except for documented hooks (§6.2, `tools/amiga/hook_allowlist.txt`).

---

## 5. Fork architecture

### 5.1 Required order of work

1. **Inputs**
   1.1 **AmigaOS integration** — Intuition window/screen, IDCMP, close path,
   timer, file/heap, engine entry. No video output yet.
   1.2 **Keyboard adapter** — rawkey → VK, input publish bytes, defaults.
2. **Software renderer** — P96/RTG chunky framebuffer + existing C rasterizers.
3. **MiniGL / PiStorm3D renderer** — replace the per-entry dispatch.
4. **AHI mixer** — DSound COM shim + 44-channel mixer (music bus + SFX bus).
5. **OGLES2/OGLES3** — optional shader backend if MiniGL is insufficient.

### 5.2 Directory layout

```
src/platform/amiga/
    main_amiga.c            # main(), MK4_PalInit + MK4_GameInit/Frame
    pal_amiga.c             # lifecycle, timer, exit, file/heap glue
    engine_frame_amiga.c    # MK4_GameInit/Frame wiring (port of engine_frame.c)
    input_amiga.c           # IDCMP rawkey -> VK, input publish bytes
    video_sw_p96.c          # SW backend + P96 present
    video_minigl.c          # MiniGL/PiStorm3D backend
    video_ogles3.c          # OGLES2/3 backend (optional)
    audio_ahi.c             # AHI device + software mixer
    dsound_shim_amiga.c     # IDirectSound/IDirectSoundBuffer objects
    stubs_amiga.c           # weak frontier stubs (mirror engine_autostubs.c)
    endian/
        endian_loader.c
        be_fsys.c
        be_geo.c
        be_tex.c
        be_esf.c
        be_anim.c
        be_arena.c
```

## 6. Endian loader and fork-first policy

### 6.1 Policy

- **Original PC assets are the only inputs.** The loader converts LE→BE in RAM;
  never ship or write converted game assets.
- All endian knowledge lives in `src/platform/amiga/endian/`, not in engine
  logic.
- The fork keeps a **minimal engine diff**. Hook points are guarded by
  `#ifdef TARGET_AMIGA`; the matching build and other targets never see them.
- Prefer a function-pointer hook (default NULL) over an `#ifdef` call if the
  call site must remain pristine; the platform installs it at startup.
- Rebase the fork on upstream regularly (with the user's approval). Document the hook diff in
  `src/platform/amiga/PORTING.md`.

### 6.2 Hook points

| Location | Hook |
|---|---|
| `src/engine/fsys.c`, `AppInit_PreInstall` | `MK4_BE_ArchiveDir(dir, 0x3000)` after the directory read, before validation |
| `src/engine/fsys.c`, `FSYS_fread` twin | `MK4_BE_AfterRead(fh, buf, bytes, entry_offset, pos)` after the read |
| `src/engine/fsys.c`, `FSYS_fopen` twin (optional) | `MK4_BE_NoteOpen(fh, path)` to record the asset name |
| `src/portable/arena.c` or the Amiga arena wrapper | `MK4_BE_Arena(image, size)` |
| `src/engine/flush_draw_queue.c` twin | call `g_mk4Raster->submit_entry(rec)` before the SW dispatch |
| `src/platform/sdl/engine_input.c` logic | port `Input_GetAsyncKey` + `MK4_NativeInputPublish` |
| `src/platform/sdl/engine_stubs.c` / `host_win32.c` | port `QueryMicroTimer`, `timeGetTime`, `Sleep` |
| `src/audio/dsound_init.c` | fork replacement for `DSound_Init` |

## 7. Build and test

- **Build**: [`docs/AMIGA_BUILD.md`](docs/AMIGA_BUILD.md). Docker image
  `mk4-amiga-build` from `tools/docker/amiga` (`amigadev/m68k-amigaos-gcc:latest`
  plus `make`), run with `tools/docker/amiga/run.sh` (`flatpak-spawn --host`
  only when the editor is a Flatpak app). The toolchain is at `/opt/amiga/bin`
  (GCC 6.5.0b).
- **Portable gate**: `make portable` / `make portable-check SRC=...` with
  `-DTARGET_AMIGA`; every remaining x86 `__asm` without a C twin blocks the
  m68k build.
- **Targets:** only the Linux SDL build and the Amiga build matter (user
  decision 2026-12-08). The Windows/x86 build is not a goal: `make matching`
  and the mingw co-exec verifiers (`verify_flush.py`, `verify_tri.py`, ...) are
  not gates. Still never edit the matching `__asm` branches, so upstream
  rebases stay clean.
- **Gate:** `tools/amiga/gate.sh` = host tests, BE tooling, `make amiga`
  (Docker) and `make native-full` (SDL container). `make native-char-check`
  (SDL frame as the reference image for the Amiga SW renderer) remains a
  reference tool, not a gate.
- **Real hardware**: the `amiga_dev` tooling (MCP server `amiga-dev`) is the
  supported way to deploy and test on the Amiga/PiStorm. See `docs/amiga/ARCHITECTURE.md`.

---

## 8. Agent rules and gotchas

- **Never edit the matching `#else` (`__asm`) bodies.** They are the oracle.
- **Do not put Amiga-specific logic in `src/engine/`, `src/game/`, `src/boot/`**;
  add only documented hooks (§6.2).
- **Exception (user decision 2026-11-22):** the `NON_MATCHING` portable C in
  those directories may be changed to make it endian-neutral (width-correct
  accesses, typed data, no byte-order assumptions). Such changes must be
  platform-independent, leave the matching `__asm` branch untouched, and stay
  small and upstream-shaped. See `docs/internal/ENDIAN_NEUTRAL_C_PLAN.md` (local only).
- **Do not add converted assets** to the repo. Only the original PC files are
  inputs; the loader converts at runtime.
- **Big-endian is not optional**: every typed read of original data must go
  through the loader. Watch for `u16`/`u32` casts over byte buffers.
- **Alignment**: 68000/68010 fault on odd word/long addresses; 68020+ tolerate
  it with a penalty; 68040/68060 add restrictions. Never cast an unaligned byte
  pointer to `u16*`/`u32*`; use `memcpy`/byte assembly. Keep loader buffers
  naturally aligned.
- **`char` is signed** on m68k GCC (matters for the FSYS hash and any code that
  assumes unsigned). Use `u8`.
- **`int`/`long`/pointers are 32-bit**; `long long` is a libgcc call. Avoid in
  hot paths.
- **FPU**: 68040 may be an LC (no FPU); Emu68/68881 support varies. Keep all TUs
  on the same `-m68881`/`-msoft-float` setting. The engine is fixed-point; keep
  `double` out of inner loops.
- **Cache/DMA**: flush/invalidate around AHI/Warp3D buffers (`CacheClearE`,
  `CachePreDMA`/`CachePostDMA`). Do not assume DMA sees CPU writes.
- **Interrupt context**: the AHI callback must not call DOS/Intuition. Use
  signals/messages for anything else.
- **Huge globals**: do not use `-fbaserel`; use absolute 32-bit addressing and
  `-fno-common`.
- **Aliasing**: build with `-fno-strict-aliasing`; the arena/twins overlay
  types heavily. Use `-fwrapv` for the hash/signed arithmetic.
- **Weak symbols**: the upstream stub model uses `__attribute__((weak))`.
  Confirm the m68k linker supports it; otherwise generate strong stub lists.
- **Stack**: set at least 256 KB; recursive scene walks and 1 KB stack buffers.
- **Keep the diff small** and rebase; this is a fork, not a rewrite.

---

## 9. Commit and review discipline

- **One feature per commit.** A work package (WP) from
  `docs/internal/AMIGA_IMPLEMENTATION_PLAN.md` (local only) is the unit. Tests and docs for that
  feature may accompany it; unrelated cleanup is a separate commit.
- **Feature branches:** `amiga/wp<ID>-<slug>` from `release/amiga`; merge
  back locally only after review. Feature branches stay local.
- **Review before commit:** stage the intended files, run the tests, and have
  an independent reviewer inspect `git diff --cached`. Record approval as
  `Reviewed-by:` in the commit message. No self-approval.
- **Commit message:** Why / What / Tests / Hooks / Risk / WP / Reviewed-by.
  WP numbers are fine; `Reviewed-by:` names the reviewer role, not an agent
  ID.
- **Test evidence:** paste the commands and results into the commit body. A WP
  touching runtime code needs on-target evidence through `amiga_dev`.
- **No amendments after review.** Fix forward with a new reviewed commit, or
  revert.
- **No debug residue:** no commented-out code, temporary env switches, or
  debug prints in production paths. Diagnostics must be gated and documented.
- **No generated artifacts or third-party SDKs** in commits unless the user
  explicitly asks.
- **Public commit messages:** describe the change itself; do not cite
  `docs/internal/` files, handoffs, plans, sessions, or agent IDs.
- **Pushes are the user's call.** If a push fails, report it; do not work
  around it.

---

## 10. Testing targets and hard-won rules

- **Amiberry, config `B1260_MK4`,** is the debugging target. The `amiga_dev` bridge is the
  user's **real PiStorm**: run the game there only when the user says so, because a bad
  build hangs the machine. Deploy to `WORK:mk4`.
- On real RTG, present with `p96WritePixelArray`. Direct writes under `LockBitMapTags`
  hung the machine on the first frame.
- `amiga_screenshot` cannot capture 16-bit RTG, and `amiga_checksum` on large files stalls
  the bridge.
- The portable Linux/SDL native-full build (WP 7.49/7.50) plays real fights and is the
  runtime reference for engine behavior. The matching x86 build is the byte-identity
  oracle, not the runtime reference. Use the original `MK4.EXE` bytes and
  `g_mk4CodeTrace` for dispatch coverage.
- Before calling a screen live, check that frames change. A hung game looks like an idle pose.
- Watch for truncation of packed u32s (`(short)g_x`, `short_var = u32_var`) and host
  addresses of arena globals (`(unsigned)&g_x`): the tracer sees neither.

Open work: `docs/internal/HANDOFF_NEXT.md` (local only; open items only, empty when nothing
is open).

When in doubt, prefer the working SDL backend as the behavioral reference and
keep the Amiga implementation behind `TARGET_AMIGA`.
