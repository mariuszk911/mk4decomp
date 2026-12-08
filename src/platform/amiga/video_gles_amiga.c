/**
 * Amiga ogles2 context bootstrap for the shared GLES2 raster backend.
 *
 * The renderer is src/platform/shared/gles/mk4_gles_render.c, the same source
 * the Linux SDL build uses; ogles2.library supplies OpenGL ES 2.0 on a PiStorm
 * with a Raspberry Pi 4 (sdks/ogles2). This file only creates the context,
 * places the frame and swaps, and switches between the GPU and the software
 * present the way pal_sdl.c does:
 *
 *  - The context renders into the port's own Intuition window
 *    (OGLES2_CCT_WINDOW), so input, the close path and the screen stay the
 *    ones pal_amiga.c opened. ogles2 needs that screen to be 32-bit: in a
 *    GLES build video_sw_p96.c prefers a 32-bit RTG mode when ogles2.library
 *    opens (MK4_GLES_AmigaWantsTrueColour). The software present works on
 *    that screen too, so either renderer can be selected at any time.
 *  - The engine stays in SW mode 5: the GPU consumes the mode-5 draw queue
 *    through g_mk4Raster, exactly as on Linux.
 *  - The renderer is chosen by the options screen's DISPLAY (1/2 = GPU, 3-5 =
 *    software; saved in mk4.ini), F5/F6 (GPU) and F7-F9 (software), or for a
 *    run by ENV:MK4_RENDERER=gles|sw.
 *  - Without ogles2.library, a usable GPU or a 32-bit screen, the context is
 *    not created and the software renderer carries on.
 *
 * Environment (ENV:, read once): MK4_RENDERER (gles/gl, sw), MK4_GLES_VSYNC
 * (1: aglSwapBuffers waits for the vertical blank), and the renderer's own
 * MK4_GLES_* knobs. ogles2 itself reads OGLES2/LogFile and OGLES2/MSAA.
 */
#ifdef MK4_HAVE_GLES

#include <exec/types.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <proto/graphics.h>
#include <proto/ogles2.h>

#include <stdlib.h>
#include <string.h>

#include "platform/pal.h"
#include "platform/raster_backend.h"
#include "portable/log.h"
#include "portable/mem_model.h"
#include "../shared/gles/mk4_gles.h"

#define MK4_DISPLAY_VA   0x00543aa4u    /* options-screen DISPLAY, 1..5 */
#define MK4_MODE_CUR_VA  0x004f4b3cu    /* g_currentRendererMode        */
#define MK4_MODE_CLMP_VA 0x004f4b38u    /* g_clampedRendererMode        */

extern struct Window *MK4_AmigaWindow(void);    /* pal_amiga.c */
extern int MK4_AmigaSetWindowed(int on);        /* pal_amiga.c */
extern int MK4_AmigaWindowed(void);             /* pal_amiga.c */

static void *s_ctx;
static int   s_lib;             /* OGLES2Open succeeded */
static int   s_lib_tried;
static int   s_ready;           /* context current and backend installed */
static int   s_failed;          /* context creation failed: stop retrying */
static ULONG s_surf_w, s_surf_h;
static int   s_gamma = 0x32;    /* the game's neutral GAMMA */
static int   s_last_display = -1;

/* MK4_GLES_STATS=1: every 120 GPU frames, log where the frame time goes.
 * "game" is the engine tick plus building the GL batches (CPU), "post" the
 * bloom and resolve passes (GL calls), "swap" the time aglSwapBuffers waits
 * for the GPU: a large swap share means the GPU is the limit. */
#define STATS_FRAMES 120u
static int      s_stats = -1;
static unsigned s_st_n, s_st_prev, s_st_frame, s_st_game, s_st_post, s_st_swap;
static unsigned s_st_begin;

extern unsigned MK4_PalTicksMs(void);

static void stats_report(void)
{
    unsigned rec, draws, up, n = s_st_n;

    MK4_GLES_TakeCounters(&rec, &draws, &up);
    MK4_LOG("gles stats: %u.%u fps | frame %u.%u ms = game %u.%u + post "
            "%u.%u + swap %u.%u | per frame %u records, %u draws, %u.%u uploads",
            n ? 10000u * n / (s_st_frame ? s_st_frame : 1u) / 10u : 0u,
            n ? 10000u * n / (s_st_frame ? s_st_frame : 1u) % 10u : 0u,
            s_st_frame / n, s_st_frame * 10u / n % 10u,
            s_st_game / n, s_st_game * 10u / n % 10u,
            s_st_post / n, s_st_post * 10u / n % 10u,
            s_st_swap / n, s_st_swap * 10u / n % 10u,
            rec / n, draws / n, up / n, up * 10u / n % 10u);
    s_st_n = s_st_frame = s_st_game = s_st_post = s_st_swap = 0;
}

static const char *renderer_env(void)
{
    static const char *v;
    static int read;

    if (!read) {
        read = 1;
        v = getenv("MK4_RENDERER");
    }
    return v;
}

static int env_is(const char *v, const char *a, const char *b)
{
    return v && (strcmp(v, a) == 0 || strcmp(v, b) == 0);
}

static int open_library(void)
{
    if (!s_lib_tried) {
        s_lib_tried = 1;
        s_lib = OGLES2Open() ? 1 : 0;
        MK4_LOG("gles: ogles2.library %s", s_lib ? "open" : "not available");
    }
    return s_lib;
}

/* video_sw_p96.c asks this before it picks the RTG mode: ogles2 renders only
 * into a 32-bit screen. MK4_RENDERER=sw keeps the cheaper 16-bit screen. */
int MK4_GLES_AmigaWantsTrueColour(void)
{
    if (env_is(renderer_env(), "sw", "SW"))
        return 0;
    return open_library();
}

/* Report the raw ogles2 surface size; mk4_gles_render.c computes the viewport
 * and Hor+ widescreen padding via MK4_VideoComputeViewport. */
static void amiga_drawable(int *w, int *h)
{
    *w = (int)s_surf_w;
    *h = (int)s_surf_h;
}

static void destroy_context(void)
{
    if (s_ctx) {
        aglDestroyContext(s_ctx);
        s_ctx = NULL;
        MK4_LOG("gles: context destroyed");
    }
    mk4_gles_drawable_hook = NULL;
    s_surf_w = s_surf_h = 0;
}

static int create_context(void)
{
    struct Window *win = MK4_AmigaWindow();
    const char *vs = getenv("MK4_GLES_VSYNC");
    ULONG err = OGLES2_CCE_OK;

    if (!win) {
        MK4_LOG("gles: no game window to render into");
        return 0;
    }
    if (!open_library())
        return 0;
    s_ctx = aglCreateContextTags2(&err,
                OGLES2_CCT_WINDOW, (ULONG)win,
                OGLES2_CCT_VSYNC, (ULONG)(vs && atoi(vs) != 0),
                OGLES2_CCT_GET_WIDTH, (ULONG)&s_surf_w,
                OGLES2_CCT_GET_HEIGHT, (ULONG)&s_surf_h,
                TAG_DONE);
    if (!s_ctx) {
        /* 2 no V3D GPU, 4 the screen is not 32-bit (see T:ogles2.log) */
        MK4_LOG("gles: aglCreateContext failed (error %lu)", (unsigned long)err);
        return 0;
    }
    aglMakeCurrent(s_ctx);
    MK4_LOG("gles: context on the game window, %lux%lu, %s",
            (unsigned long)s_surf_w, (unsigned long)s_surf_h,
            (const char *)glGetString(GL_RENDERER));
    mk4_gles_drawable_hook = amiga_drawable;
    return 1;
}

/* Called from MK4_PalSetRenderMode. Returns 1 if the GPU backend is active. */
int MK4_GLES_Install(int w, int h, int fullscreen)
{
    if (s_ready)
        return 1;
    if (s_failed)
        return 0;
    if (!create_context()) {
        s_failed = 1;
        return 0;
    }
    g_mk4Raster = MK4_GLES_CreateBackend();
    if (!g_mk4Raster || !g_mk4Raster->init(w, h, fullscreen)) {
        MK4_LOG("gles: renderer init failed, staying on software rendering");
        g_mk4Raster = NULL;
        destroy_context();
        s_failed = 1;
        return 0;
    }
    if (g_mk4Raster->gamma)
        g_mk4Raster->gamma(s_gamma);
    s_ready = 1;
    return 1;
}

static void uninstall(void)
{
    struct Window *win = MK4_AmigaWindow();

    if (!s_ready)
        return;
    if (g_mk4Raster && g_mk4Raster->shutdown)
        g_mk4Raster->shutdown();
    g_mk4Raster = NULL;
    destroy_context();
    s_ready = 0;
    /* The software present only covers the centred 640x480: clear what the
     * scaled GPU frame left around it on a larger mode. Inner area only: a
     * Workbench window keeps its border and title bar. */
    if (win && win->RPort &&
        win->Width - win->BorderRight > win->BorderLeft &&
        win->Height - win->BorderBottom > win->BorderTop) {
        SetAPen(win->RPort, 0);
        RectFill(win->RPort, win->BorderLeft, win->BorderTop,
                 win->Width - win->BorderRight - 1,
                 win->Height - win->BorderBottom - 1);
    }
}

/* The game window is about to close (full screen <-> windowed). Take the
 * GPU backend down and report whether it was active. Whether ogles2 can
 * render depends on the window's screen, so an earlier failure no longer
 * counts. */
int MK4_GLES_AmigaDetach(void)
{
    int was = s_ready;

    uninstall();
    s_failed = 0;
    return was;
}

/* The new game window is open: bring the GPU backend back on it. */
void MK4_GLES_AmigaReattach(void)
{
    if (!MK4_GLES_Install(640, 480, 0))
        MK4_LOG("gles: no GPU on this window's screen (ogles2 needs a "
                "32-bit RTG screen); software rendering");
}

void MK4_GLES_AmigaShutdown(void)
{
    uninstall();
    if (s_lib) {
        OGLES2Close();
        s_lib = 0;
    }
    s_lib_tried = 0;
}

/* Port renderer switch, shared with the F5-F9 hotkeys and the DISPLAY poll.
 * Mirrors pal_sdl.c: mode 1/2 request the GPU and keep the window as it is;
 * 3 and 5 (FULLSCREEN / HIRES S/W, F7/F9) are software on the game's own
 * screen; 6 (F8) is software in a Workbench window; 4 ("WINDOW S/W" on the
 * options screen) goes windowed and keeps the active renderer. The Amiga
 * keyboard has no F11, so the DISPLAY row and F7-F9 are the window
 * switches. */
int MK4_PalSetRenderMode(int mode)
{
    int want_gpu;
    int disp;

    if (mode == 1)
        mode = 2;
    if (mode == 4) {
        *MK4_VA(unsigned int, MK4_MODE_CLMP_VA) =
            *MK4_VA(unsigned int, MK4_MODE_CUR_VA);
        /* the options screen shows what was reached: a Workbench that is
         * not true colour keeps the game full screen */
        if (!MK4_AmigaSetWindowed(1) || !g_mk4Raster) {
            disp = g_mk4Raster ? 2 : MK4_AmigaWindowed() ? 4 : 5;
            *MK4_VA(int, MK4_DISPLAY_VA) = disp;
            s_last_display = disp;
        }
        return g_mk4Raster != NULL;
    }
    want_gpu = (mode == 2);
    if (want_gpu) {
        want_gpu = MK4_GLES_Install(640, 480, 0);
    } else {
        uninstall();
        if (mode == 6) {
            if (!MK4_AmigaSetWindowed(1))
                mode = 5;               /* stayed full screen */
        } else if (mode == 3 || mode == 5)
            MK4_AmigaSetWindowed(0);
    }

    /* Show the choice on the options screen: Direct3D for the GPU path, the
     * requested software mode otherwise. */
    disp = want_gpu ? 2 : (mode == 3 ? 3 : mode == 6 ? 4 : 5);
    *MK4_VA(int, MK4_DISPLAY_VA) = disp;
    s_last_display = disp;
    *MK4_VA(unsigned int, MK4_MODE_CUR_VA) = 5u;    /* engine stays in SW 5 */
    *MK4_VA(unsigned int, MK4_MODE_CLMP_VA) = 5u;
    MK4_LOG("renderer: %s (engine mode 5, requested %d)",
            want_gpu ? "GLES2 / SW queue" : "software", mode);
    return want_gpu;
}

/* F11 on the PC ports. The Amiga keyboard has none; the DISPLAY row and
 * F7-F9 switch the window instead. */
void MK4_PalToggleFullscreen(void)
{
}

/* Start of a game frame: apply a DISPLAY change from the options screen (or
 * the saved one, or MK4_RENDERER, on the first frame), then let the GPU
 * backend clear its target and sync textures. */
void MK4_GLES_AmigaFrameBegin(void)
{
    int disp = *MK4_VA(int, MK4_DISPLAY_VA);
    int boot = s_last_display < 0;

    if (s_stats < 0) {
        const char *v = getenv("MK4_GLES_STATS");
        s_stats = v && atoi(v) != 0;
    }
    if (s_stats && s_ready) {
        unsigned now = MK4_PalTicksMs();

        if (s_st_prev)
            s_st_frame += now - s_st_prev;
        s_st_prev = now;
        s_st_begin = now;
    }

    if (boot) {
        const char *env = renderer_env();

        if (env_is(env, "gles", "gl") || env_is(env, "GLES", "GL")) {
            /* GPU for this run; a failure keeps the saved DISPLAY */
            MK4_PalSetRenderMode(2);
            if (!g_mk4Raster) {
                *MK4_VA(int, MK4_DISPLAY_VA) = disp;
                s_last_display = disp;
            }
        } else {
            /* A saved GPU choice (1/2) is applied below. MK4_RENDERER=sw
             * keeps software for this run without rewriting it. */
            s_last_display = env ? disp : 4;
        }
        disp = *MK4_VA(int, MK4_DISPLAY_VA);
    }
    if (disp != s_last_display) {
        s_last_display = disp;
        if (disp == 1 || disp == 2)
            MK4_PalSetRenderMode(2);
        else if (disp >= 3 && disp <= 5)
            MK4_PalSetRenderMode(disp);
        /* a machine without the GPU today must not rewrite the saved choice */
        if (boot && (disp == 1 || disp == 2) && !g_mk4Raster) {
            *MK4_VA(int, MK4_DISPLAY_VA) = disp;
            s_last_display = disp;
        }
    }
    if (g_mk4Raster && g_mk4Raster->begin_frame) {
        int fb, pitch, unused;

        g_mk4Raster->begin_frame(&fb, &pitch, &unused);
    }
}

/* End of a game frame. Returns 1 when the GPU showed it, 0 when the caller
 * must run the software present. */
typedef void (*fps_fill_fn)(int x, int y, int w, int h, unsigned rgb);
extern void MK4_FpsDraw(int w, int h, fps_fill_fn fill);   /* fps_amiga.c */

/* MK4_FPS overlay on the window surface: scissored clears, top-left
 * coordinates turned into GL's bottom-left ones. */
static void fps_fill_gl(int x, int y, int w, int h, unsigned rgb)
{
    glScissor(x, (GLint)s_surf_h - y - h, w, h);
    glClearColor((float)((rgb >> 16) & 0xffu) / 255.0f,
                 (float)((rgb >> 8) & 0xffu) / 255.0f,
                 (float)(rgb & 0xffu) / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

/* End of a game frame. Returns 1 when the GPU showed it, 0 when the caller
 * must run the software present. `fps` draws the MK4_FPS counter. */
int MK4_GLES_AmigaPresent(int fps)
{
    unsigned t0 = 0, t1 = 0, t2;

    if (!s_ready)
        return 0;
    if (s_stats > 0)
        t0 = MK4_PalTicksMs();
    if (g_mk4Raster && g_mk4Raster->present)
        g_mk4Raster->present();
    MK4_GLES_Resolve();
    if (fps) {
        glEnable(GL_SCISSOR_TEST);
        MK4_FpsDraw((int)s_surf_w, (int)s_surf_h, fps_fill_gl);
        glDisable(GL_SCISSOR_TEST);
    }
    if (s_stats > 0)
        t1 = MK4_PalTicksMs();
    aglSwapBuffers();
    if (s_stats > 0 && s_st_begin) {
        t2 = MK4_PalTicksMs();
        s_st_game += t0 - s_st_begin;
        s_st_post += t1 - t0;
        s_st_swap += t2 - t1;
        if (++s_st_n == STATS_FRAMES)
            stats_report();
    }
    return 1;
}

/* Helper_RendererPostInit(gamma): the GRAPHICS screen's GAMMA row and the
 * mk4.ini load call this. The original sets a Win32 gamma ramp; the GPU path
 * applies it in its resolve pass (the software present has no gamma yet). */
void Helper_RendererPostInit(int gamma)
{
    if (gamma < 2)
        gamma = 2;
    if (gamma > 0x62)
        gamma = 0x62;
    s_gamma = gamma;
    if (g_mk4Raster && g_mk4Raster->gamma)
        g_mk4Raster->gamma(s_gamma);
}

#endif /* MK4_HAVE_GLES */
