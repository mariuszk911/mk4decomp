/**
 * Linux SDL2 GLES2 context bootstrap for the shared raster backend.
 *
 * The renderer (src/platform/shared/gles/mk4_gles_render.c) is platform
 * neutral; this file only creates an OpenGL ES 2.0 context on the SDL window
 * that pal_sdl.c already opened with SDL_WINDOW_OPENGL and installs the
 * backend. On Amiga the same renderer is bootstrapped by ogles2/agl*.
 */
#ifdef MK4_HAVE_GLES

#include <SDL2/SDL.h>
#include <stdio.h>

#include "platform/raster_backend.h"
#include "platform/pal.h"
#include "../shared/gles/mk4_gles.h"

/* The SDL platform's definition of the shared seam. */
mk4_raster_backend *g_mk4Raster;

static SDL_GLContext s_ctx;
static int s_ready;

extern SDL_Window *MK4_PalWindow(void);
extern int MK4_PalGamma(void);          /* pal_sdl.c: the game's GAMMA */

/* Report the raw GL drawable size; mk4_gles_render.c computes the viewport
 * and Hor+ widescreen padding via MK4_VideoComputeViewport. */
static void sdl_drawable(int *w, int *h)
{
    int dw = 0, dh = 0;

    SDL_GL_GetDrawableSize(MK4_PalWindow(), &dw, &dh);
    *w = dw;
    *h = dh;
}

static int sdl_gl_init(void)
{
    SDL_Window *win = MK4_PalWindow();

    if (!win) {
        SDL_Log("gles: no SDL window to attach to");
        return 0;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);

    s_ctx = SDL_GL_CreateContext(win);
    if (!s_ctx) {
        SDL_Log("gles: SDL_GL_CreateContext failed: %s", SDL_GetError());
        return 0;
    }
    SDL_GL_SetSwapInterval(1);
    SDL_Log("gles: SDL GLES2 context created (%s)",
            (const char *)glGetString(GL_VERSION));
    mk4_gles_drawable_hook = sdl_drawable;
    s_ready = 1;
    return 1;
}

void MK4_GLES_SdlSwap(void)
{
    if (s_ready) {
        MK4_GLES_Resolve();
        SDL_GL_SwapWindow(MK4_PalWindow());
    }
}

void MK4_GLES_SdlShutdown(void)
{
    if (s_ctx) {
        SDL_GL_DeleteContext(s_ctx);
        s_ctx = NULL;
    }
    mk4_gles_drawable_hook = NULL;
    s_ready = 0;
}

/* Called from MK4_NativeVideoInit once the engine's texture page and the
 * palette/shading LUT are seeded. Returns 1 if the GPU backend is active. */
int MK4_GLES_Install(int w, int h, int fullscreen)
{
    if (s_ready)
        return 1;
    if (!sdl_gl_init())
        return 0;
    g_mk4Raster = MK4_GLES_CreateBackend();
    if (!g_mk4Raster || !g_mk4Raster->init(w, h, fullscreen)) {
        MK4_GLES_SdlShutdown();
        g_mk4Raster = NULL;
        SDL_Log("gles: backend init failed, staying on software rendering");
        return 0;
    }
    if (g_mk4Raster->gamma)
        g_mk4Raster->gamma(MK4_PalGamma());
    return 1;
}

#endif /* MK4_HAVE_GLES */
