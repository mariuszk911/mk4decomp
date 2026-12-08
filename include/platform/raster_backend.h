/**
 * Raster backend vtable - the render seam shared by every GPU port.
 *
 * The software path is the default: g_mk4Raster is NULL and FlushDrawQueue
 * runs the engine's C rasterisers. A GPU backend (GLES2 on Linux and Amiga,
 * MiniGL, ...) installs this table; submit_entry returns 1 for entries it
 * consumed, and the SW dispatch is skipped for that record. The counting-sort
 * order is preserved either way.
 *
 * This header is backend-neutral. The original Amiga-only copy lives in
 * src/platform/amiga/video_backend.h and now includes this file.
 */
#ifndef MK4_PLATFORM_RASTER_BACKEND_H
#define MK4_PLATFORM_RASTER_BACKEND_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mk4_raster_backend {
    const char *name;
    int  (*init)(int w, int h, int fullscreen);
    void (*shutdown)(void);
    /* Fill *fb_va / *pitch / *unused for the SW viewport. A GPU backend may
     * leave the SW framebuffer in place (the SW fallback still needs it). */
    void (*begin_frame)(int *fb_va, int *pitch, int *unused);
    /* Decode one sorted 28-byte DrawEntry. Return 1 if consumed. */
    int  (*submit_entry)(const unsigned char *rec28);
    void (*end_frame)(void);
    void (*present)(void);
    /* Optional: push one 256x256 RGB-555 texture page into the GPU. Backends
     * that watch the engine's dirty flags may ignore this. */
    void (*tex_upload)(int slot, const unsigned short *rgb555, int w, int h);
    void (*gamma)(int value);
    /* Optional: draw one RGB-555 image (w x h, top row first) over the whole
     * frame, between begin_frame and end_frame. The cinematics player shows
     * its frames through this; a backend without it shows none. */
    void (*blit555)(const unsigned short *rgb555, int w, int h);
} mk4_raster_backend;

/* NULL selects the software dispatch in FlushDrawQueue. Defined by each
 * platform backend (src/platform/amiga/video_backend.c,
 * src/platform/sdl/video_backend_sdl.c). */
extern mk4_raster_backend *g_mk4Raster;

#ifdef __cplusplus
}
#endif

#endif /* MK4_PLATFORM_RASTER_BACKEND_H */
