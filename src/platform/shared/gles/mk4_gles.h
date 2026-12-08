/**
 * Shared GLES2 raster backend interface.
 *
 * The renderer itself (mk4_gles_render.c) is platform-neutral and talks
 * straight to <GLES2/gl2.h>. A platform bootstrap creates a context, calls
 * MK4_GLES_CreateBackend(), then installs it as g_mk4Raster and runs init().
 *
 * Linux:  src/platform/sdl/video_gles_sdl.c   (SDL_GL, ES 2.0 profile)
 * Amiga:  src/platform/amiga/video_gles_amiga.c (ogles2.library / agl*)
 */
#ifndef MK4_GLES_H
#define MK4_GLES_H

#ifdef TARGET_AMIGA
/* ogles2.library: the GL calls are inline wrappers over its dispatch table
 * (the import library exports no gl* symbols). */
#include <proto/ogles2.h>
#else
#include <GLES2/gl2.h>
#endif
#include "platform/raster_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

mk4_raster_backend *MK4_GLES_CreateBackend(void);

/* Platform bootstrap: create the context, install g_mk4Raster and run init.
 * Returns 1 when the GPU backend is active. Implemented by
 * src/platform/sdl/video_gles_sdl.c (Linux) and
 * src/platform/amiga/video_gles_amiga.c (ogles2). */
int MK4_GLES_Install(int w, int h, int fullscreen);

/* Optional: platform sets this to place the game frame inside the drawable. */
extern void (*mk4_gles_viewport_hook)(int *x, int *y, int *w, int *h);
/* Preferred: platform sets this to report raw drawable dimensions so the
 * shared renderer can compute both 4:3 letterbox and Hor+ widescreen. */
extern void (*mk4_gles_drawable_hook)(int *w, int *h);
/* With the hook set, call once per frame before the buffer swap: stretches the
 * offscreen frame to the window with linear filtering. No-op otherwise. */
void MK4_GLES_Resolve(void);
/* Submit the pending draw batch. Resolve and the backend's present hook do
 * this; a platform that swaps without either must call it first. */
void MK4_GLES_Flush(void);
/* Diagnostic readback of the last game frame (RGBA, top row first). */
int MK4_GLES_ReadFrame(unsigned char *rgba);
/* Screenshot of the last finished frame at its render size, unfiltered. */
int MK4_GLES_GrabFrame(unsigned char *rgba, int cap, int *w, int *h);
/* Diagnostic counters since the last call (records, draw calls, uploads). */
void MK4_GLES_TakeCounters(unsigned *records, unsigned *draws, unsigned *uploads);

#ifdef __cplusplus
}
#endif

#endif /* MK4_GLES_H */
