# Precompiled ogles2 shaders

Compiled binaries of the shared GLES2 renderer's four programs
(`src/platform/shared/gles/mk4_gles_render.c`: software look, hw look,
resolve, bloom) for ogles2.library 1.3 on a PiStorm (V3D 4.2), so the game
runs without the shader compiler (`LIBS:v3dglslc`, 19 MB) and without the
first-start compile delay.

- `<hash>.v3dp`: a linked program; `<hash>.v3ds`: a compiled-shader record.
  `<hash>` is the first 24 hex digits of the BLAKE3 hash of the shader
  source text, so the files belong to the exact text in the renderer.
- `make amiga` copies them to `build/amiga/shaders/` (a file removed here
  stays there until that drawer is deleted). Ship that drawer beside
  `MK4`; ogles2 looks in `PROGDIR:shaders/` before `OGLES2Cache:`.
- Any change to a shader string, a space included, needs new binaries.
  Without them the game still runs where `v3dglslc` is installed (it compiles
  at the first start); elsewhere the link fails and the game stays on the
  software renderer.

Regenerating (on the PiStorm, with v3dglslc installed):

    MakeDir RAM:mk4shaders
    Assign OGLES2Cache: RAM:mk4shaders
    WORK:mk4/MK4            ; reach a fight with the GPU renderer, quit
    Assign OGLES2Cache: OS32:OGLES2Cache

then replace this drawer's files with everything in `RAM:mk4shaders`
(the default look, MK4_GLES_LOOK=sw and bloom link all four programs at
startup, so one run covers them).

Captured 2026-11-25 from ogles2.library 1.3 (11/02/26), PiStorm V3D 4.2.14.
