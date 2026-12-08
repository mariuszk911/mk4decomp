# PORTING — Amiga/m68k fork notes

This is the fork's working map: the build closure, the engine hooks, the
local-only rule, and what each placeholder in `src/platform/amiga/` is
waiting for. Read it with `AGENTS.md` §7 and `docs/AMIGA_BUILD.md`.

## Build axes

The Amiga build is always:

```sh
-DNON_MATCHING -DMK4_ARENA -DTARGET_AMIGA -DMK4_NATIVE_FULL
```

- `TARGET=amiga` selects `src/platform/amiga/` and drops `win32/sdl/web`.
- The source closure is `tools/decomp/native_full_srcs.txt` (the same list
  `native-full` links), not the compile-only `portable` object list.
- The generated VA tables stay in `src/platform/sdl/` and are included
  explicitly:
  - `native_globals.c` — weak global definitions + arena seeding
    (`MK4_NativeGlobalsInit`).
  - `native_codeptr_table.c` — `MK4_ResolveCode` + `MK4_CodePtrSelfTest`.
  They are backend-neutral. The codeptr table logs through
  `include/portable/log.h` (`MK4_LOG` → `SDL_Log` under `TARGET_SDL`,
  `MK4_PlatformLog` otherwise); do not hand-edit the generated file — change
  `tools/decomp/gen_codeptr_table.py` and regenerate.
- The weak frontier is `engine_autostubs.c` + `engine_frontier_stubs.c` +
  `engine_render_stubs.c`; `stubs_amiga.c` supplies `MK4_StubHit`, the log
  sink, and weak platform defaults until each WP replaces them.

Commands (inside the image from `tools/docker/amiga`, via its `run.sh`):

```sh
make amiga TARGET=amiga          # compile + link build/amiga/MK4
make portable-check TARGET=amiga SRC=src/engine/fsys.c
tools/amiga/gate.sh              # WP0.3 gate (host + m68k + audits)
```

`make amiga` uses `/opt/amiga/bin/m68k-amigaos-gcc` explicitly; the image
adds `make`, which `amigadev/m68k-amigaos-gcc:latest` lacks. `-D__stdcall=` neutralises the MSVC spelling in a few
engine TUs (`MK4ComMethod` is already cdecl off-Windows).

## Engine hooks (the fork's only engine diff)

Every hook is `#ifdef TARGET_AMIGA` (or a NULL default function pointer) and
is invisible to matching and every other backend.

| Location | Hook | WP |
|---|---|---|
| `src/engine/fsys.c` `AppInit_PreInstall` | `MK4_BE_ArchiveDir(dir, 0x3000)` after the directory read, before validation/sort | WP2.8a |
| `src/engine/fsys.c` `FSYS_fread` twin | `MK4_BE_AfterRead(fh, buf, bytes, entry_offset, pos)` after the read | WP2.8b |
| `src/engine/fsys.c` `FSYS_fopen` twin | optional `MK4_BE_NoteOpen(fh, path)` for per-handle asset type | WP2.8b |
| `src/portable/arena.c` or the Amiga arena wrapper | `MK4_BE_Arena(image, size)` | WP2.8a |
| `src/engine/flush_draw_queue.c` twin | `if (g_mk4Raster && g_mk4Raster->submit_entry(rec)) return;` before SW dispatch | WP3.1 |
| `src/platform/amiga/engine_input.c` | `Input_GetAsyncKey` + `MK4_NativeInputPublish` (port from SDL) | WP1.5/1.6 |
| `src/platform/amiga/pal_amiga.c` | `QueryMicroTimer`, `timeGetTime`, `Sleep` | WP1.2 |
| `src/audio/dsound_init.c` | fork replacement for `DSound_Init` (no NON_MATCHING twin) | WP5.4 |
| `src/engine/mem_alloc.c` | `MK4_PalFatal` on the null-return allocation failure | WP2.9 |
| `src/engine/fsys.c`, `src/engine/geo.c`, `src/game/app_init_misc1.c`, `src/boot/anim_load_pack_file.c` | image-independent path/error literals in the `TARGET_AMIGA` twins | WP2.9 |

## Runtime notes (WP1.7 / WP3.2b / WP3.3)

- Link with `-mcrt=nix20` and libnix's `swapstack.o` explicitly, and keep
  `unsigned long __stack = 16M` in `main_amiga.c` (ogles2 builds
  contexts and shaders on the caller's stack). The Shell default stack
  is 4 KB; the 12 MB arena read faults before the first engine log without
  the swap.
- `MK4_PlatformLog` uses a `dos.library` handle with `Flush()` after every
  line. Do not put it back on stdio: a GURU/reset loses buffered stdio data,
  which is exactly the run being diagnosed.
- Do not open a native chipset screen. Use `BestModeID` with
  `DIPF_IS_FOREIGN` and `OpenScreenTagList(SA_DisplayID, ...)`; present the
  640x480 RGB555 framebuffer 1:1 with `WriteChunkyPixels`.
- Pointer tables in the static image must be typed BE fixups. The fight
  state-install tables (`0x4e9250..0x4e934f`) and the first GEO node/name
  table are explicit entries in `config/amiga_be_fixups.yaml`; without them
  the handler VAs are byte-swapped and `AppInit_Misc7` formats a garbage
  path. Never add a blanket arena swap.
- F1 (HELP), F2 (OPTIONS) and F4 (PAUSE) reach the game through
  `MK4_HotkeyKeyDown` from the `IDCMP_RAWKEY` key-down in `pal_amiga.c`
  (auto-repeats skipped). `hotkey.flag` next to `MK4` logs every shortcut
  key to `mk4.log`. Help and Ctrl-C still quit.

- GPU rendering (`video_gles_amiga.c`, GLES builds): the shared GLES2
  backend renders into the game window through ogles2.library
  (`OGLES2_CCT_WINDOW`). `MK4_PalFrameBegin`/`MK4_PalFramePresent` (called by
  `MK4_GameFrame`) apply the DISPLAY choice, start the GPU frame and swap, or
  fall back to `MK4_VideoSwPresent`. The full-screen window has no title: a
  titled borderless window gets a title bar, which ogles2 excludes from its
  surface and leaves visible. A missing library or GPU only logs and keeps
  the software path.
- `env_amiga.c` defines `getenv` over `GetVar`: libnix's own does not see
  `SetEnv` variables, so `MK4_*` switches read through `getenv` were unset.

`tools/amiga/hook_allowlist.txt` names the files allowed to change under
`src/engine`, `src/game`, `src/boot`. `gate.sh` audits both committed changes
against `aos` and the working tree, rejects deletions/renames of engine files,
and requires every added line in an allow-listed file to be a documented hook
(a line naming `MK4_BE_`/`g_mk4Raster`/`MK4_RASTER`, or anything inside an
`#ifdef TARGET_AMIGA` block). Add the bare path when a hook lands and keep the
hook itself minimal.

The Amiga objects are built individually, so the target uses `-MMD -MP` and
depends on `Makefile`: header or flag changes cannot leave a stale object
behind for the gate to link.

## Endian loader policy

- Original PC assets are the only inputs; convert LE→BE in RAM.
- All endian knowledge lives in `src/platform/amiga/endian/`.
- Static/arena data: deterministic BE image generator over `MK4.EXE` +
  `config/global_widths.yaml` (output under `build/`, never committed), with
  the typed runtime fixer in `be_arena.c` as fallback.
- Never blanket-swap the arena: strings and byte arrays stay byte-identical.
- `char` is signed on m68k; the FSYS hash depends on signed-char extension.
- Do not cast unaligned byte buffers to `u16*`/`u32*`; use `memcpy` or the
  aligned accessors.

## Current skeleton (WP0.2)

`src/platform/amiga/` intentionally contains placeholders:

| File | Now | Replaced by |
|---|---|---|
| `main_amiga.c` | `main`, arena load, weak `MK4_Game*`, codeptr self-test | WP1.1 (window/loop), WP1.4 (frame wiring) |
| `pal_amiga.c` | inert PAL contract | WP1.1/1.2/3.2 |
| `stubs_amiga.c` | `MK4_PlatformLog`, `MK4_StubHit`, weak timer/input/video/file/audio symbols, `SDL_Log` sink for the two trace twins | WP1.2, WP1.3, WP1.5, WP3.3, WP5.6 |
| `endian/` | not created | WP2.1+ |

The `SDL_Log` sink and the inert `GRID_HIT`/`MK4_PATH` hooks exist because
`fight_script_vm.c`, `render_scene_node.c` and `char_select_grid.c` spell
diagnostics that way unconditionally (or only define their trace macros under
`TARGET_SDL`). Supplying the symbols in the backend keeps the engine diff at
zero; replace them with the Amiga diagnostics hook when tracing lands.

## Local-only rule

- No `git push`, tags, PRs, remote changes, or implicit fetch/pull/rebase from
  `origin`. A rebase is a user-approved maintenance event, not WP work.
- `.git/hooks/pre-push` is installed and refuses every push. Verify it by
  running it directly with dummy arguments; never with a real remote.
- An accidental push attempt is a stop-the-line event: report it, do not work
  around it.

## Commit discipline

One work package per commit, feature branch `amiga/wp<ID>-<slug>` from `aos`,
independent review of `git diff --cached` recorded as `Reviewed-by:`, tests
and m68k gate evidence in the commit body. No converted assets, no SDK
binaries, no debug residue. The pre-push guard stays installed.

## Byte-order fixes moved into shared C (WP 7.57, 2026-11-23)

The hooks and `TARGET_AMIGA` blocks listed under "Hook additions" below are
gone, except `blit_blend16bpp.c` (a compiler workaround), the asset-loader
hooks (`fsys.c`, `geo.c` `after_geo_load`) and the raster backend in
`flush_draw_queue.c`. The engine now reads and writes those cells
byte-order-neutrally for every build: low bytes/halves via the full u32
(`MK4_Lo16`/`MK4_SetLo16` in `mem_model.h`), Q12 identities via
`MK4_Q12_MAT3_DIAG`, the strip vertices and matrix tails as the s16 values
they are, the shade and flag bytes as bytes/words, the vibration doubles
from their bit patterns.

## Hook additions (2026-11-06)

All are `#ifdef TARGET_AMIGA` with the original line in `#else`, or macro overrides.
`tools/amiga/hook_allowlist.txt` lists every file.

- `strip_valid`, `rast_shades` hooks; the Q12 hook now mirrors `m[0]` only.
- Record flag byte at `+0x1b` (`MK4_REC_FLAG_BYTE`).
- Matrix tail read as s16 at `0xab4888` and `0xab4d68`.
- Bone angles read at the low half of their u32 cells (`scenegraph.c`).
- Low byte/half aliases for input, animation and VM cells.
- `anim_decode_bitstream.c`: the nibble-table lookup peeks into the prefetched next dword when fewer than 8 bits remain (as the x86 does); checked by `tools/amiga/difftest/anim_decode_diff.py`.
- `vibration_frame_update.c`: the mode-2 clamps write the doubles at 0x4f6570/0x4f6578 as little-endian dword halves; on Amiga the halves are swapped afterwards so the big-endian doubles hold the same values.
- `blit_blend16bpp.c`: m68k GCC 6.5.0b (at -O1, -O2 and -Os) drops the `0x7bde`/`0xf7de` mask on the high texel of the 2x2 blend (it emits a bare `lsr.l #17`), so every channel's low bit leaked into the next one: pink/cyan fringes on all text. The Amiga branch masks each half on its own behind an empty asm barrier; same result as the x86.
- Host-address fixes in `event_queue.c` and `literal_push_call_ent_zero.c`.

Generated, platform-side: `state_handlers_lifted.c`. Hand-written: `state_twins_amiga.c`.
Diagnostics: `rtgdepth.flag`, `dumpframe.flag`, `dumpnow.flag`, `g_mk4CodeTrace`.

Present uses `p96WritePixelArray` when Picasso96API is available; the direct lock path is only a fallback, because it hung real PiStorm RTG.

## Cinematics (ECM), 2026-12-06

No engine hook. The player is shared platform code,
`src/platform/common/engine_movie.c` (SDL and Amiga): strong definitions of
`SceneFrameStepWithInputs`, `ECM_Open`/`ECM_Cleanup`, `EcmStreamTickAdvance`,
`EcmFrameDecode` and the hi-res `SmoothShiftBlit`, without the original's
thread. Engine-side changes are NON_MATCHING only: the
`ECM_DecodeFrame_Huffman` twin and a byte-order-neutral `ECM_ParseFrameHeader`
(`src/engine/ecm.c`).

- Frames: `MK4_PalBlit555` copies the 640x480 RGB-555 picture into the SW
  framebuffer (`MK4_VIDEO_FB_VA`); with ogles2 the raster backend's
  `blit555` draws it with the resolve program's shaders (no new shader, so
  the shipped binaries in `shaders/` still cover it).
- Files: the `.ECM` files sit next to `MK4` (`MK4_PalDataDir`), read with
  stdio. A missing file skips that movie.
- Log: one `movie:` line per movie in `mk4.log` (frames shown and late,
  slowest group decode).
