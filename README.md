# MK4 for AmigaOS (m68k)

A port of **Mortal Kombat 4** (PC, 1998) to AmigaOS 3.x, built from a
reconstructed C source tree. It targets PiStorm32 / Emu68 systems and also runs
in Amiberry.

This project does **not** include the game. You need your own copy of
Mortal Kombat 4 for PC.

> **Status:** menus, cinematics, sound, CD music and arcade and two-player
> fights work on the Amiga and match the Linux SDL reference build.

## Quick start (prebuilt)

1. Unpack `MK4-Amiga-<version>.lha` anywhere, e.g. `WORK:`.
2. Copy `MK4.EXE`, `FILESYS.DAT` and the `*.ECM` files from your PC install
   or CD into the `MK4` drawer. CD music is optional: Ogg files in
   `MK4/Music/` (`Track02.ogg`, ...).
3. Double-click `MK4`.

The `ReadMe` in the archive covers requirements, keys and settings. The
sections below are for building from source.

## Requirements

**On the Amiga**
- 68040 or 68060 with an FPU, AmigaOS 3.x, Picasso96 or CyberGraphX RTG.
- AHI with a working audio mode.
- Plenty of Fast RAM (developed on a PiStorm with about 1.8 GB).
- For the GPU renderer: a PiStorm with a Raspberry Pi 4/CM4 and
  `ogles2.library` 1.3. Without it the game uses the software renderer.

**To build**
- Docker (the image `amigadev/m68k-amigaos-gcc:with-make` has the
  cross-compiler, `make`, Python 3 and `lha`).
- Two SDKs, unpacked into `sdks/` (the folder is git-ignored):

  | SDK | Get it from | Unpack so that this exists |
  |---|---|---|
  | AHI developer files | `/root/build/ahi/m68k-amigaos-ahi` in the Docker image (or Aminet `dev/misc/ahidev.lha`) | `sdks/m68k-amigaos-ahi/Developer/Include/C/devices/ahi.h` |
  | ogles2 SDK (optional) | `ogles2-1.3.3-sdk.zip` from <https://github.com/ladislawv/ogles2/releases>; its `ogles2-sdk-1.3.3` folder becomes `sdks/ogles2/SDK` | `sdks/ogles2/SDK/lib/libogles2.a` |

  To copy AHI out of the image:
  `cid=$(docker create amigadev/m68k-amigaos-gcc:with-make) && docker cp "$cid:/root/build/ahi/m68k-amigaos-ahi" sdks/ && docker rm "$cid"`

  Without the ogles2 SDK the build is software-rendering only.

## Build

From the repository root:

```sh
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
  -v "$PWD":/work -w /work amigadev/m68k-amigaos-gcc:with-make \
  make -j8 amiga TARGET=amiga
```

This produces `build/amiga/MK4`, `build/amiga/MK4.info` and
`build/amiga/shaders/` (GPU build only). To make the release archive instead,
use `make amiga-dist TARGET=amiga`, which writes
`build/dist/MK4-Amiga-0.9.0.lha`.

## Install

Make a drawer on the Amiga, for example `WORK:mk4`, and copy into it:

```
MK4  MK4.info  shaders/             from build/amiga/
MK4.EXE  FILESYS.DAT  *.ECM         from your PC install or CD
Music/TrackNN.ogg                   optional: CD-audio tracks as Ogg Vorbis
```

The game builds its data image in RAM from `MK4.EXE` at each start, and never
writes to your files. Start `MK4` from Workbench or the Shell. It sets its own
stack. Settings and key bindings are saved to `mk4.ini` in the same drawer.

## Playing

- Player 1 moves with W, Z, A and S. All keys can be changed in the Options
  menu.
- F1 help, F2 options. F5/F6 GPU renderer, F7/F9 full-screen software,
  F8 software in a Workbench window.
- Create an empty file `menu.flag` in the drawer to skip the attract movies and
  start at the main menu.
- Shell variables (`SetEnv`): `MK4_RENDERER=sw` forces software rendering,
  `MK4_FPS=1` shows a frame counter, `MK4_NOMUSIC=1` turns off CD music.
- If the game does not start, `mk4.log` in its drawer says why.

## Linux SDL build (reference)

A native 32-bit SDL2 build is the behavioral reference during development. Build
it in the included container (see `tools/docker/sdl/README.md`):

```sh
tools/docker/sdl/run.sh --build-image
tools/docker/sdl/run.sh make native-full    # -> build/linux/MK4.native.full
```

## More documentation

| File | Contents |
|---|---|
| [`docs/AMIGA_BUILD.md`](docs/AMIGA_BUILD.md) | Build details, compiler flags, m68k notes, testing |
| [`docs/amiga/ARCHITECTURE.md`](docs/amiga/ARCHITECTURE.md) | Engine and Amiga adapter architecture |
| [`AGENTS.md`](AGENTS.md) | Rules for contributors |
| [`README.upstream.md`](README.upstream.md) | The upstream decompilation project |

## Credits and license

This port builds on the MK4 matching decompilation; see
[`README.upstream.md`](README.upstream.md). The project's own code is under the
MIT license (see `LICENSE`). The license does not cover *Mortal Kombat 4*, its
assets, or any code or data owned by Warner Bros. Entertainment Inc. or its
affiliates.
