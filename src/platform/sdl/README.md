# SDL native backend (TARGET=sdl)

Native desktop port: SDL2 window + renderer (RGB-555 streaming texture; an
OpenGL/Glide path replaces it as the rasterizer call sites convert) +
SDL_audio for the DirectSound replacement + SDL keyboard/mouse/timer.
Implements the PAL contract in `include/platform/pal.h` (and ../README.md).

## Build / run

```
make native            # host clang + SDL2 -> build/linux/MK4.native
make native-run        # build then run
make native SDL_PREFIX=/usr/local   # if SDL2 lives elsewhere
```

## Status: runnable skeleton

`build/linux/MK4.native` builds and runs **today**: it opens a window and drives
the PAL main loop. Because the engine is not yet link-complete (asm->C
conversion in progress), the engine entry points (`MK4_GameInit` /
`MK4_GameFrame` / `MK4_GameShutdown`) are **weak** stubs here, so standalone
the loop shows an animated RGB-555 test fill - this validates the platform
layer end to end (window, present, events, time) before the engine joins.

Files:
- `pal_sdl.c`  - the SDL2 implementation of `include/platform/pal.h`.
- `main_sdl.c` - `main()` + the PAL-driven frame loop + weak engine stubs.

## How the engine joins

As engine call sites convert to portable C (and route their Win32/Glide/
DSound calls through the PAL), they provide the strong `MK4_Game*` entry
points, which override the weak stubs at link time. Engine objects are added
to the `native` link once they are portable AND seam-clean (`MK4_ARENA`).
The win32 backend stays the matching build's frozen layer; this directory is
never compiled by `make matching`.

## GPU raster backend (GLES2, shared with Amiga)

The engine still projects to screen space and counting-sorts the draw queue;
the GPU backend draws that stream. The same renderer is used by the Amiga
port (`src/platform/shared/gles/mk4_gles_render.c`, backed by
[ogles2.library](https://github.com/ladislawv/ogles2) there):

```
DrawEntry (sorted) -> g_mk4Raster->submit_entry -> GLES2 triangles/quads
```

Build the Linux side (GLES is the default on Linux; `NATIVE_GLES=0` makes a
software-only binary for a host without GLES):

```
make native-full \
  SDL_CFLAGS="-I/usr/include/SDL2 -D_REENTRANT" \
  SDL_LIBS="-lSDL2 -lm -ldl" GLES_LIBS="-lGLESv2"
MK4_RENDERER=gles ./build/linux/MK4.native.full
```

- `MK4_RENDERER=sw` (default) keeps the byte-exact software path used by
  `native-frame-check` / `native-char-check`.
- `MK4_RENDERER=gles|gl` binds the shared backend to the engine's **mode-5
  software queue**: the game stays in SW mode so its draw records use
  SW-semantics flags, and `FlushDrawQueue` hands each sorted entry to the
  GLES backend. The mode words stay 5; GPU vs software is the backend state.
  The frame is presented by the SDL GL swap.
- The backend is installed after the texture page and palette LUT are seeded;
  if context or shader creation fails it logs and falls back to software.

### Switching it at runtime

The window is always created GL-capable, so the renderer can be switched from
software to GLES without restarting:

| Input | Result |
|---|---|
| **F5 / F6** | GPU renderer (consumes the mode-5 SW queue) |
| **F7 / F9** | software renderer, fullscreen (letterboxed) |
| **F8** | software renderer, windowed |
| **F10** | screenshot: lossless PNG in `./screenshots/`, at the size the frame was rendered (640x480 in software, the supersampled size in the GPU hw look) |
| **F11** | fullscreen on/off, keeps the current renderer (so GLES can run fullscreen) |
| Options → DISPLAY → **DIRECT3D CARD** or **GLIDE 3D CARD**, then GO BACK | GPU renderer |
| Options → DISPLAY → **HIRES S/W** (or FULLSCREEN S/W), then GO BACK | software renderer, fullscreen |
| Options → DISPLAY → **WINDOW S/W** | leaves fullscreen, keeps the current renderer (it is the PC default, and ESC also selects it) |

Switches from hotkeys write their choice back into DISPLAY, so the options screen
shows the renderer that is really running (DIRECT3D CARD for GLES).

The options path is the graphics screen's DISPLAY value (`g_display`):
`MK4_PalFrameBegin` notices a change and calls `MK4_PalSetRenderMode()`. The
call keeps the engine itself in mode 5 either way; GPU vs software is the
backend state, so the game's draw flags keep their SW meaning. Note that the
decompiler named the 0x004b40a0 renderer-mode setter `Helper_GSM_PlayMusic`;
it is **not** audio, and the F5-F9 hotkey path calls
`MK4_PalSetRenderMode()` directly.
- Texture slots are synced from the engine's per-slot dirty bytes
  (`0xf6e058`); no whole-frame RGB555 readback is needed.

### GPU looks

The GLES backend has two looks, both fed by the same mode-5 records:

- **hw** (default) is the look of the original's hardware renderers. MK4's
  Direct3D path also drew screen-space, painter-sorted, affine triangles with
  no depth; what set it apart was its render state, which this look
  reproduces: per-channel Gouraud colour, bilinear filtering (colour-key aware,
  so cut-outs get smooth edges instead of black fringes, and held inside each
  HUD rect's own atlas region so 2D art keeps the software layout), real additive and
  50% alpha blending instead of the software checkerboards, and supersampled
  rendering at the window's resolution. Filtering and Gouraud follow the
  game's own OPTIONS → GRAPHICS settings, and GAMMA is applied by the GPU too.
- **sw** (`MK4_GLES_LOOK=sw`) is pixel-faithful to the software rasterisers:
  nearest texels, the 16-page shading scale, texel 0 as the colour key, the
  checkerboard interlaced rect, and the `BlitBlend16bpp` next-texel gate with
  the opaque 2x2 average (it never reads the screen), at native 640x480. Ordered-dither triangles
  are still drawn unpatterned.

| Variable | Effect |
|---|---|
| `MK4_GLES_LOOK=sw` | the software-faithful look |
| `MK4_GLES_SSAA=1..4` | hw look supersampling per window pixel (default 2; capped at a 4096 px target) |
| `MK4_GLES_FILTER=0/1` | override the game's texture-filtering option |
| `MK4_GLES_GOURAUD=0/1` | override the game's Gouraud-shading option |
| `MK4_GLES_DLIGHT=0` / `=N` | dynamic lights off / gain in percent (default on, 100) |
| `MK4_GLES_BLOOM=0` / `=N` | bloom off / strength in percent (default on, 60) |

Two era effects are layered on top of the hw look:

- **Dynamic lights.** The additive effects of a frame (fireballs, fire,
  sparks, flames: the 0x80 records) are clustered into up to 8 coloured point
  lights that light the next frame's solid geometry per pixel - a sphere by
  screen distance and depth-sort bucket for the fighters and props nearby, and
  a flattened pool on the ground below the effect. The records carry no real
  depth, only the sort bucket, and the floor comes as a few huge triangles, so
  the ground pool is a screen-space ellipse. HUD and 2D art stay unlit.
- **Bloom.** The brightest parts of the light sources are cut out into a
  quarter-size buffer, blurred, and added back, so fire and sparks glow. Only
  the additive effects feed it (a mask in the target's alpha), so text and
  white surfaces do not glow. It is
  composited into the frame before F10 grabs it.

`MK4_DUMP_PPM` / `MK4_DUMP_PPM_EVERY` keep the target at 640x480 so the dumps
stay comparable. F10 saves the frame at the size it was rendered.
