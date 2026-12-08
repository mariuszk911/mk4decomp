# Linux SDL build container

`mk4-sdl-build:22.04`: Ubuntu 22.04 with GCC 11 (+multilib), SDL2 (amd64 and
i386), gdb, valgrind and the Python tools the repo uses (pefile, capstone,
unicorn, PyYAML). It matches the host (Pop!_OS 22.04, glibc 2.35), so the
binaries it builds also run directly on the host.

Builds are 32-bit (`-m32`) for now: arena VAs and stored addresses fit in a
pointer, which sidesteps 64-bit truncation until the shared C is fixed.

```sh
tools/docker/sdl/run.sh --build-image            # build or refresh the image
tools/docker/sdl/run.sh make native-full         # -> build/linux/MK4.native.full (i386)
tools/docker/sdl/run.sh                          # shell in the repo
```

`native-full` links like the Amiga: the twin files in
`config/amiga_native_exclude.txt` are left out and the lifted x86
(`src/platform/amiga/state_handlers_lifted_*.c`) defines them.

The game reads `arena.bin` and the disc files from its own folder
(`build/linux/`, filled by `make native-full`), so it can be started from
anywhere: `build/linux/MK4.native.full`. Run it on the host; `run.sh` does
not pass `MK4_*` variables into the container.

Headless run, scripted into an Arcade fight (VK 13 = Return, 72 = H):

```sh
MK4_HEADLESS=1 MK4_MAX_FRAMES=700 MK4_MAIN_MENU=40 \
MK4_KEYS="300:13,400:72,460:72,520:72,580:72,640:72" \
MK4_DUMP_PPM=/tmp/f700.ppm build/linux/MK4.native.full
```

Reproducing a move bug (deterministic, CPU opponent parked):

```sh
MK4_FIXED_STEP=1 MK4_HEADLESS=1 MK4_MAX_FRAMES=1200 MK4_MAIN_MENU=40 \
MK4_KEYS="300:13,400:72,460:72,520:72,700:72,800:72,900:72,1000:72,1050:83,1054:83,1058:71" \
MK4_POKE="560:537f48=3;960:537e88=1" \
MK4_TRACE_FIGHTERS=1040:1200 MK4_DUMP_PPM_EVERY=4:/tmp/lk/ \
build/linux/MK4.native.full
```

`MK4_POKE` takes `frame:va=hex,...` groups separated by `;`. Here
0x537f48 = 3 selects Liu Kang for P1 (9 = Tanya) and 0x537e88 = 1 stops
the CPU driving P2. `MK4_TRACE_FIGHTERS=from:to` logs both fighters'
position and state every frame; `MK4_DUMP_PPM_EVERY=n:prefix` writes
`<prefix><frame>.ppm` every n frames (create the directory first: a failed
write is silent). `MK4_KEYS` is a list of `frame:vk` pairs, each a
two-frame press; only one pair per frame takes effect (P1: W Z A S,
buttons U J T G Space B M).

Function keys work as on the PC: F1 HELP, F2 OPTIONS, F4 PAUSE (during a
match). ESC is the menus' "back" key and never quits; close the window to
exit. A key in `MK4_KEYS` is also a key-down, so `MK4_KEYS="300:112"` opens
HELP at frame 300; `MK4_HOTKEY_TRACE=1` logs every shortcut key.

Drop `MK4_HEADLESS` to get a window (run on the host). gdb is in the image:
`tools/docker/sdl/run.sh gdb --args build/linux/MK4.native.full`.

Lifter: `tools/docker/sdl/run.sh python3 tools/amiga/lift_state_handlers.py`.

The repo is mounted at its host path and commands run as the calling user,
so build output is owned by you, not root. For a 64-bit build override
`NATIVE_CC=cc SDL_LIBS="-lSDL2 -lm -ldl"`.
