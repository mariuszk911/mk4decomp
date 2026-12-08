# Building and testing the Amiga port

Developer guide for the AmigaOS/m68k port. For a quick start, see the
[README](../README.md); for the architecture, see
[`amiga/ARCHITECTURE.md`](amiga/ARCHITECTURE.md); for the rules, see
[`AGENTS.md`](../AGENTS.md).

The Amiga build is always the portable build. It never builds the matching
(MSVC/x86) branches:

```
-DNON_MATCHING -DMK4_ARENA -DTARGET_AMIGA -DMK4_NATIVE_FULL
```

## 1. Toolchain and SDKs

- **Docker image** `mk4-amiga-build`, built from `tools/docker/amiga`:
  `amigadev/m68k-amigaos-gcc:latest` (GCC 6.5.0b at `/opt/amiga/bin`, which
  the Makefile uses by absolute path, Python 3, `lha`, the NDK headers with
  `libamiga`, the AHI SDK) plus `make`, which `:latest` lacks.
- **SDKs** in `sdks/` (git-ignored, never committed):

  | SDK | Source | Path the Makefile uses |
  |---|---|---|
  | AHI developer files | the image's `/root/build/ahi/m68k-amigaos-ahi` (or Aminet `dev/misc/ahidev.lha`) | `sdks/m68k-amigaos-ahi/Developer/Include/C` |
  | ogles2 SDK (optional) | `ogles2-1.3.3-sdk.zip`, <https://github.com/ladislawv/ogles2/releases> | `sdks/ogles2/SDK/{include,lib}` |

  AHI is a device opened at run time, not a link library. MiniGL/PiStorm3D is
  not used. Override the SDK location with `SDK=<dir>`.

Run every command below inside the image; the runner builds it on first
use and mounts the repository at `/work`:

```sh
tools/docker/amiga/run.sh <command>
```

## 2. Build targets

| Command | Result |
|---|---|
| `make -j8 amiga TARGET=amiga` | `build/amiga/MK4`, `MK4.info`, `shaders/` (GPU build) |
| `make amiga TARGET=amiga AMIGA_RASTER=sw` | software-only build (default `ogles` when the ogles2 SDK is present) |
| `make amiga-dist TARGET=amiga` | release archive `build/dist/MK4-Amiga-0.9.0.lha` (`MK4_VERSION=x.y.z` overrides) |
| `make arena-blob` | `build/data/arena.bin` from `game/MK4.EXE` (optional, see §4) |
| `make portable-check TARGET=amiga SRC=<file>` | syntax-check one file for m68k |

Notes:
- The link uses `-mcrt=nix20` and links libnix `swapstack.o` explicitly, so
  the `__stack` value in `main_amiga.c` (16 MB) takes effect. ogles2 compiles
  shaders on the caller's stack.
- The ogles2 SDK's `libogles2.a` has hunk entries the image's `ld` rejects.
  The build links a stripped copy, `build/amiga/lib/libogles2.a`, made by
  `tools/amiga/hunk_strip_locals.py`.
- The precompiled shaders in `src/platform/amiga/shaders/` must match the
  shader text in `src/platform/shared/gles/mk4_gles_render.c`. See the README
  in that folder for how to regenerate them.
- `MK4_VERSION` and the build date go into the `$VER:` string
  (`src/platform/amiga/version_amiga.c`). The default version is 0.9.0.
- The release archive contains the program, its icon, the shaders, the user
  ReadMe (`src/platform/amiga/dist/ReadMe`), `LICENSE` and, in a GPU build,
  the ogles2 SDK's `LICENSE` as `LICENSE.ogles2`. It never contains
  game files or `arena.bin`.

## 3. Tests and gates

```sh
tools/amiga/gate.sh                          # guard, audits, host tests, m68k link, SDL native-full
AMIGA_AUDIT_BASE=40e43c504 tools/amiga/gate.sh   # cumulative fork-first audit of engine files
tools/amiga/tests/run_host_tests.sh          # host unit tests only
tools/amiga/tests/build_amiga_tests.sh       # m68k test binaries (run with runtests.amiga)
```

The gate's m68k step needs the toolchain on the host. Inside Docker, build
with `make amiga` instead. `tools/amiga/difftest/twin_audit.py` compares a C
twin with the original x86 (Unicorn). Its Python dependencies go in
`build/venv` (pefile, capstone, pyyaml, unicorn).

The Linux SDL build (`tools/docker/sdl/run.sh make native-full`) is the
runtime reference for engine behavior.

**CI:** `.github/workflows/amiga.yml` does the same build on GitHub. It
pulls the toolchain image from `ghcr.io/<owner>/mk4-amiga-build:<hash of
the Dockerfile>` (building and pushing it when the Dockerfile changed),
fetches the pinned ogles2 SDK (sha256-checked), copies AHI out of the image,
runs `make amiga-dist` and uploads the `.lha`. A `vX.Y.Z` tag publishes a
release, but only if the tag matches `MK4_VERSION` in the Makefile.

## 4. Runtime files and switches

The game reads everything from its own drawer:

| File | Notes |
|---|---|
| `arena.bin` or `MK4.EXE` | The arena image. Without `arena.bin`, it is built in RAM from `MK4.EXE`. With neither, a requester explains what is missing. |
| `FILESYS.DAT`, `*.ECM` | Game data and cinematics, read through the endian loader. Never converted on disk. |
| `Music/TrackNN.ogg` | Optional CD-audio tracks, decoded on a separate Process. |
| `shaders/` | Precompiled ogles2 programs. Without them, ogles2 needs `LIBS:v3dglslc`. |
| `mk4.ini`, `mk4.log` | Settings and key bindings, and the log (rewritten each run). |

DOS variables (`SetEnv`; `env_amiga.c` reads `ENV:`, which libnix's `getenv`
cannot see):

| Variable | Effect |
|---|---|
| `MK4_RENDERER=sw` / `gles` | force the renderer (also F5/F6 GPU, F7/F9 software, F8 windowed software, or the options DISPLAY row) |
| `MK4_FPS=1` | frame counter in the corner |
| `MK4_NOMUSIC=1`, `MK4_NOSOUND=1` | no CD music / no sound |
| `MK4_AHI_MODE=0x...`, `MK4_AHI_FREQ`, `MK4_AHI_BLOCK_MS` | AHI mode, rate, block length (10-40 ms) |
| `MK4_WIDTH`, `MK4_HEIGHT`, `MK4_WIDESCREEN` | render size and widescreen (also in `mk4.ini`) |
| `MK4_GLES_LOOK=sw`, `MK4_GLES_SSAA`, `_FILTER`, `_GOURAUD`, `_DLIGHT`, `_BLOOM`, `_AMBILIGHT`, `_VSYNC` | GPU renderer look and quality |
| `MK4_GLES_STATS=1`, `MK4_LOG_TIME=1` | GPU frame timing and timestamps in `mk4.log` |

Diagnostic flag files next to `MK4` (empty, unless noted):

| File | Effect |
|---|---|
| `menu.flag` | skip the attract movies and start at the main menu |
| `stubs.flag` | log each empty weak stub once, and the address of `g_mk4CodeTrace` |
| `record.flag`, `recnow.flag` | fight recorder to `rec.bin` (`tools/amiga/rec/analyze_rec.py`) |
| `dumpframe.flag`, `dumpnow.flag` | arena dump to `arena_dump.bin` (`tools/amiga/endian/compare_arena.py`) |
| `hotkey.flag` | log every F-key/ESC shortcut |
| `rtgdepth.flag` | holds the RTG depth (8/15/16/24/32) to try first |
| `headless.flag` | run in a Workbench window when no 8-bit RTG mode opens |
| `smoke.flag` | one-shot startup smoke test (removed after reading) |

## 5. Testing on Amiberry and the PiStorm

- **Amiberry** is the debugging target. Use config `B1260_MK4` (RTG), run in
  a plain window, never nested in Xephyr. `DH19:` is `build/amiga/run/`.
  Scripted runs use the Amiberry IPC socket (`/run/user/1000/amiberry.sock`).
  The helper scripts in `tools/amiga/dbg/` are untracked. Use a configuration
  with `sound_output=interrupts` for audio tests: with `none`, AHI never
  drains. Amiberry's own ogles2.library needs `native_code=true`, and it can
  sit in a `libs/` drawer beside the game.
- **Real PiStorm**: deploy with the `amiga-dev` bridge to `WORK:mk4` and let
  the user start it, because a bad build can hang the machine. On RTG,
  present with `p96WritePixelArray`: direct writes under `LockBitMapTags`
  hung the machine. `amiga_screenshot` cannot capture 16-bit RTG, and
  `amiga_checksum` on large files stalls the bridge.

## 6. m68k rules

- **Big-endian:** every typed read of original data goes through the endian
  loader (`src/platform/amiga/endian/`, `config/amiga_be_fixups.yaml`).
  Strings and byte data are never swapped. Watch for truncating casts of
  packed u32s (`(short)g_x`).
- **Alignment:** never cast an odd byte pointer to `u16*`/`u32*`; use
  `memcpy` or assemble the bytes.
- **Types:** `char` is signed, so use `u8`. `int`, `long` and pointers are
  32-bit. `long long` calls libgcc, so keep it out of hot paths.
- **CPU and FPU:** `-m68040` with the FPU. A 68LC040 without an FPU is not
  supported. Keep `double` out of per-frame loops.
- **Flags:** `-O2 -fomit-frame-pointer -fno-strict-aliasing -fwrapv
  -fno-common`. No `-fbaserel` (the globals are too large). Weak symbols
  work with this linker.
- **Context:** the AHI mixer Process must not call DOS, Intuition or libnix.
  Hand work over with signals, as `music_amiga.c` does. Flush caches around
  DMA buffers.
- **Memory:** allocate large buffers from Fast RAM. The arena is about 33 MB
  with the video reserve. Movie read-ahead takes up to 48 MB, and falls back
  to per-group reads when that memory is not available.
