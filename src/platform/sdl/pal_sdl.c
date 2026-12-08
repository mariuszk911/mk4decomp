/**
 * SDL2 backend for the MK4 platform abstraction layer (TARGET=sdl).
 *
 * Implements include/platform/pal.h on a desktop SDL2 window: an SDL_Renderer
 * with a streaming RGB-555 texture for the engine's native framebuffer, the
 * SDL audio device for the DirectSound replacement, and SDL keyboard/mouse +
 * timer for input/time. The engine's rasterizer (Glide/DDraw/D3D) maps onto
 * MK4_PalBlit555 for now; a GL path replaces it as the draw call sites convert.
 *
 * Compiled only for TARGET=sdl; the matching build never sees this file.
 */
#include "platform/pal.h"
#include "platform/hotkey.h"
#include "platform/raster_backend.h"
#include "platform/video_mode.h"
#include "portable/mem_model.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SDL_Window   *s_win;
static SDL_Renderer *s_ren;
static SDL_Texture  *s_fb;          /* RGB-555 streaming framebuffer */
static int           s_fb_w, s_fb_h;
static SDL_AudioDeviceID s_audio;
static int           s_quit;
static int           s_gles;        /* MK4_RENDERER=gles requested at boot */
static int           s_win_gl;      /* window created with SDL_WINDOW_OPENGL */
static int           s_video_w, s_video_h;

#ifdef MK4_HAVE_GLES
extern void MK4_GLES_SdlSwap(void);
extern void MK4_GLES_SdlShutdown(void);
#else
/* Software-only SDL build: the neutral seam is present because the software
 * blit/present path checks it; no GPU backend is linked. */
mk4_raster_backend *g_mk4Raster;
#endif

extern int MK4_NativeScancodeToVk(int scancode);   /* engine_input.c */

SDL_Window *MK4_PalWindow(void) { return s_win; }
int MK4_PalGLActive(void) { return s_gles; }

/* The SDL renderer and our GLES context cannot own the window's GL context
 * at the same time: destroy the SDL renderer before installing GLES, and
 * recreate it when switching back. s_fb goes with the renderer. */
static void pal_destroy_renderer(void)
{
    if (s_fb)  { SDL_DestroyTexture(s_fb);   s_fb  = NULL; }
    if (s_ren) { SDL_DestroyRenderer(s_ren); s_ren = NULL; }
}

static int pal_create_renderer(int software)
{
    if (s_ren)
        return 1;
    /* Smooth upscale of the 640x480 frame in a larger window or fullscreen;
     * must be set before the streaming texture is created. */
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    if (software) {
        s_ren = SDL_CreateRenderer(s_win, -1, SDL_RENDERER_SOFTWARE);
    } else {
        s_ren = SDL_CreateRenderer(s_win, -1,
                                   SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!s_ren)
            s_ren = SDL_CreateRenderer(s_win, -1, 0);   /* software fallback */
    }
    if (!s_ren)
        return 0;
    SDL_RenderSetLogicalSize(s_ren, s_video_w, s_video_h);
    return 1;
}

int MK4_PalInit(const mk4_pal_config *cfg)
{
    int w = cfg && cfg->width  ? cfg->width  : 640;
    int h = cfg && cfg->height ? cfg->height : 480;
    int win_w = w, win_h = h;
    int req_w = 0, req_h = 0;
    Uint32 flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE |
                   (cfg && cfg->fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    const char *renderer = getenv("MK4_RENDERER");

    s_video_w = w;
    s_video_h = h;
    MK4_VideoGetRequestedSize(&req_w, &req_h);
    if (req_w > 0 && req_h > 0) {
        win_w = req_w;
        win_h = req_h;
    } else if (MK4_VideoWidescreenEnabled()) {
        win_w = 1280;
        win_h = 720;
    }
    s_gles = renderer && (!strcmp(renderer, "gles") || !strcmp(renderer, "gl"));
#ifdef MK4_HAVE_GLES
    /* Always request a GL-capable window: that is what lets F6 / the options
     * screen switch to the GPU renderer at runtime. If the driver cannot
     * provide one (SDL's dummy video under MK4_HEADLESS, for example), retry
     * without the flag and stay on software. */
    flags |= SDL_WINDOW_OPENGL;
    s_win_gl = 1;
#else
    s_win_gl = 0;
    if (s_gles) {
        SDL_Log("MK4_RENDERER=%s but this build has no GLES backend "
                "(build with NATIVE_GLES=1)", renderer);
        s_gles = 0;
    }
#endif

    /* MK4_HEADLESS=1: run with SDL's dummy video and audio drivers - no
     * window opens and no audio device is claimed. The game still renders
     * into its OWN framebuffer at VA 0x1000000, which is where MK4_DUMP_PPM
     * reads from, so a headless run produces a BYTE-IDENTICAL dump; verified
     * against a windowed run of the same seed. Meant for batch runs, which
     * otherwise steal focus from whoever is at the keyboard. */
    { extern char *getenv(const char *);
      if (getenv("MK4_HEADLESS")) {
          SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
          SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
      } }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0)
        return -1;
    s_win = SDL_CreateWindow(cfg && cfg->title ? cfg->title : "Mortal Kombat 4",
                             SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             win_w, win_h, flags);
#ifdef MK4_HAVE_GLES
    if (!s_win && s_win_gl) {
        SDL_Log("gles: cannot create an OpenGL window (%s); using software",
                SDL_GetError());
        s_win_gl = 0;
        s_gles = 0;
        s_win = SDL_CreateWindow(cfg && cfg->title ? cfg->title : "Mortal Kombat 4",
                                 SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                 win_w, win_h, flags & ~SDL_WINDOW_OPENGL);
    }
#endif
    if (!s_win)
        return -1;
    /* A boot-time GPU request keeps only a software renderer alive as the
     * fallback (it coexists with the GL context). A software boot uses the
     * accelerated renderer; it is torn down if F6 switches to GLES. */
    if (!pal_create_renderer(s_gles)) {
        SDL_Log("pal: could not create an SDL renderer: %s", SDL_GetError());
        return -1;
    }
    s_quit = 0;
    g_mk4HotkeyTrace = getenv("MK4_HOTKEY_TRACE") != NULL;
    return 0;
}

void MK4_PalShutdown(void)
{
#ifdef MK4_HAVE_GLES
    if (g_mk4Raster) {
        if (g_mk4Raster->shutdown)
            g_mk4Raster->shutdown();
        MK4_GLES_SdlShutdown();
        g_mk4Raster = NULL;
    }
#endif
    pal_destroy_renderer();
    MK4_PalAudioStop();
    if (s_win)   { SDL_DestroyWindow(s_win);   s_win = NULL; }
    SDL_Quit();
}

#ifdef MK4_HAVE_GLES
#define MK4_DISPLAY_VA 0x00543aa4u   /* options-screen DISPLAY, 1..5 */

static int s_last_display = -1;
static int s_fullscreen;
#endif

/* --- Video -------------------------------------------------------------- */
void MK4_PalFrameBegin(void)
{
#ifdef MK4_HAVE_GLES
    /* Apply the options screen's DISPLAY choice. The engine itself stays in
     * mode 5 (SW queue) so the game emits SW-semantics records; GPU vs SW is
     * g_mk4Raster. 1/2 (Glide/Direct3D) select the GPU, 3/5 select software
     * fullscreen, and 4 (WINDOW S/W, the default) goes windowed and keeps
     * whatever renderer is active. MK4_PalSetRenderMode mirrors its own
     * choice back into DISPLAY and s_last_display, so hotkeys and the menu
     * agree and this poll only fires on a real menu change. */
    {
        int disp = *(int *)MK4_VA(int, MK4_DISPLAY_VA);
        int boot = s_last_display < 0;

        /* The first frame applies a saved choice (4 is the default), unless
         * MK4_RENDERER picked the renderer for this run. */
        if (boot)
            s_last_display = getenv("MK4_RENDERER") ? disp : 4;
        if (disp != s_last_display) {
            s_last_display = disp;
            if (disp == 1 || disp == 2)
                MK4_PalSetRenderMode(2);
            else if (disp >= 3 && disp <= 5)
                MK4_PalSetRenderMode(disp);
            /* a machine without GL today must not rewrite the saved choice */
            if (boot && (disp == 1 || disp == 2) && !g_mk4Raster) {
                *(int *)MK4_VA(int, MK4_DISPLAY_VA) = disp;
                s_last_display = disp;
            }
        }
    }
    if (g_mk4Raster && g_mk4Raster->begin_frame) {
        int fb, pitch, unused;
        g_mk4Raster->begin_frame(&fb, &pitch, &unused);
        return;
    }
#endif
    SDL_SetRenderDrawColor(s_ren, 0, 0, 0, 255);
    SDL_RenderClear(s_ren);
}

/* --- Screenshot (F10) ------------------------------------------------------
 * Saves the game frame at its native 640x480 as a lossless PNG: no window
 * scaling, no filtering, no letterbox. GPU path reads the offscreen target;
 * the software path converts the engine framebuffer. Files go to
 * ./screenshots/mk4_<n>_<gl|sw>.png (relative to the game folder). */
static int s_shot_pending;
static int s_shot_count;

extern int MK4_NativeVideoGrab(unsigned char *rgb24, int cap, int *w, int *h)
    __attribute__((weak));

void MK4_PalScreenshot(void)
{
    s_shot_pending = 1;
}

static unsigned png_crc(unsigned crc, const unsigned char *p, size_t n)
{
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc;
}

static void png_u32(unsigned char *d, unsigned v)
{
    d[0] = (unsigned char)(v >> 24); d[1] = (unsigned char)(v >> 16);
    d[2] = (unsigned char)(v >> 8);  d[3] = (unsigned char)v;
}

static void png_chunk(FILE *f, const char *type, const unsigned char *data,
                      size_t n)
{
    unsigned char hdr[8], tail[4];
    unsigned crc;

    png_u32(hdr, (unsigned)n);
    memcpy(hdr + 4, type, 4);
    crc = png_crc(0xffffffffu, hdr + 4, 4);
    crc = png_crc(crc, data, n) ^ 0xffffffffu;
    png_u32(tail, crc);
    fwrite(hdr, 1, 8, f);
    if (n)
        fwrite(data, 1, n, f);
    fwrite(tail, 1, 4, f);
}

/* 8-bit RGB PNG with stored (uncompressed) deflate blocks: big but exact,
 * and needs no zlib. */
static int write_png(const char *path, const unsigned char *rgb, int w, int h)
{
    size_t row = (size_t)w * 3 + 1, raw = row * (size_t)h, pos = 0, i;
    size_t zlen = 2 + raw + ((raw + 65534) / 65535) * 5 + 4;
    unsigned char *z = (unsigned char *)malloc(zlen), *r = (unsigned char *)malloc(raw);
    unsigned char ihdr[13];
    unsigned a = 1, b = 0;
    FILE *f;
    int y;

    if (!z || !r) { free(z); free(r); return 0; }
    for (y = 0; y < h; y++) {
        r[(size_t)y * row] = 0;               /* filter: none */
        memcpy(r + (size_t)y * row + 1, rgb + (size_t)y * w * 3, (size_t)w * 3);
    }
    z[pos++] = 0x78; z[pos++] = 0x01;
    for (i = 0; i < raw; ) {
        size_t n = raw - i > 65535 ? 65535 : raw - i;
        z[pos++] = (i + n == raw);
        z[pos++] = (unsigned char)n; z[pos++] = (unsigned char)(n >> 8);
        z[pos++] = (unsigned char)~n; z[pos++] = (unsigned char)(~n >> 8);
        memcpy(z + pos, r + i, n);
        pos += n; i += n;
    }
    for (i = 0; i < raw; i++) { a = (a + r[i]) % 65521u; b = (b + a) % 65521u; }
    png_u32(z + pos, (b << 16) | a);
    pos += 4;

    f = fopen(path, "wb");
    if (!f) { free(z); free(r); return 0; }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    png_u32(ihdr, (unsigned)w); png_u32(ihdr + 4, (unsigned)h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    png_chunk(f, "IHDR", ihdr, 13);
    png_chunk(f, "IDAT", z, pos);
    png_chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(z);
    free(r);
    return 1;
}

static void pal_take_screenshot(void)
{
    enum { CAP = 4096 * 3072 * 4 };     /* the GPU's largest 4:3 target */
    unsigned char *buf = (unsigned char *)malloc(CAP), *rgb = (unsigned char *)malloc(CAP);
    int w = 0, h = 0, ok = 0, i;
    const char *kind = "sw";
    char path[256];

    if (!buf || !rgb) { free(buf); free(rgb); return; }
#ifdef MK4_HAVE_GLES
    if (g_mk4Raster) {
        kind = "gl";
        if (MK4_GLES_GrabFrame(buf, CAP, &w, &h)) {
            for (i = 0; i < w * h; i++) {
                rgb[i * 3 + 0] = buf[i * 4 + 0];
                rgb[i * 3 + 1] = buf[i * 4 + 1];
                rgb[i * 3 + 2] = buf[i * 4 + 2];
            }
            ok = 1;
        }
    } else
#endif
    if (MK4_NativeVideoGrab && MK4_NativeVideoGrab(rgb, CAP, &w, &h))
        ok = 1;
    (void)i;
    if (ok) {
        snprintf(path, sizeof path, "screenshots");
        {
            mkdir(path, 0755);
        }
        /* next free number, so a new run never overwrites an older shot */
        do {
            FILE *t;

            snprintf(path, sizeof path, "screenshots/mk4_%04d_%s.png",
                     ++s_shot_count, kind);
            t = fopen(path, "rb");
            if (!t)
                break;
            fclose(t);
        } while (s_shot_count < 100000);
        if (write_png(path, rgb, w, h))
            SDL_Log("screenshot: wrote %s (%dx%d, %s)", path, w, h, kind);
        else
            SDL_Log("screenshot: could not write %s", path);
    } else {
        SDL_Log("screenshot: no frame available");
    }
    free(buf);
    free(rgb);
}

void MK4_PalFramePresent(void)
{
    if (s_shot_pending) {
        s_shot_pending = 0;
        pal_take_screenshot();
    }
#ifdef MK4_HAVE_GLES
    if (g_mk4Raster) {
        MK4_GLES_SdlSwap();
        return;
    }
#endif
    SDL_RenderPresent(s_ren);
}

#ifdef MK4_HAVE_GLES
static void pal_set_fullscreen(int on)
{
    if (!s_win || on == s_fullscreen)
        return;
    if (SDL_SetWindowFullscreen(s_win, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) == 0)
        s_fullscreen = on;
    else
        SDL_Log("renderer: fullscreen %s failed: %s", on ? "on" : "off",
                SDL_GetError());
}

/* F11: fullscreen on/off, whichever renderer is active. */
void MK4_PalToggleFullscreen(void)
{
    pal_set_fullscreen(!s_fullscreen);
}

/* Port renderer switch. This is the only place that moves between the SDL
 * software renderer and the shared GLES2 backend; it never touches audio. */
int MK4_PalSetRenderMode(int mode)
{
    int want_gpu;

    if (mode == 1)              /* Glide slot: the port has no Glide, use GPU */
        mode = 2;
    if (mode == 4) {
        /* "Windowed S/W" is the PC default and what ESC selects. The port is
         * always windowed, so keep whichever renderer is active; otherwise
         * closing the options screen (or pressing ESC) would drop the GPU. */
        unsigned int cur = *(unsigned int *)MK4_VA(unsigned int, 0x004f4b3cu);
        *(unsigned int *)MK4_VA(unsigned int, 0x004f4b38u) = cur;
        pal_set_fullscreen(0);
        if (!g_mk4Raster) {         /* software, windowed */
            *(int *)MK4_VA(int, MK4_DISPLAY_VA) = 4;
            s_last_display = 4;
        }
        return g_mk4Raster != NULL;
    }
    want_gpu = (mode == 2);
    if (mode == 3 || mode == 5)
        pal_set_fullscreen(1);      /* FULLSCREEN S/W, HIRES S/W */
    else if (mode == 6)
        pal_set_fullscreen(0);      /* software, windowed (F8) */

    if (want_gpu && !s_win_gl) {
        SDL_Log("renderer: GPU requested but this window has no OpenGL support");
        want_gpu = 0;
    }
    if (want_gpu) {
        if (!g_mk4Raster) {
            pal_destroy_renderer();
            if (!MK4_GLES_Install(s_video_w, s_video_h, 0)) {
                if (!pal_create_renderer(0))
                    SDL_Log("renderer: no software fallback: %s", SDL_GetError());
                want_gpu = 0;
            }
        }
    } else {
        if (g_mk4Raster) {
            if (g_mk4Raster->shutdown)
                g_mk4Raster->shutdown();
            MK4_GLES_SdlShutdown();
            g_mk4Raster = NULL;
        }
        if (!pal_create_renderer(0))
            SDL_Log("renderer: could not restore software renderer: %s",
                    SDL_GetError());
    }
    {
        /* Show the choice on the options screen: Direct3D for the GPU path,
         * the requested software mode otherwise. */
        int disp = want_gpu ? 2 : (mode == 3 ? 3 : mode == 6 ? 4 : 5);
        *(int *)MK4_VA(int, MK4_DISPLAY_VA) = disp;
        s_last_display = disp;
    }
    {
        unsigned int target = 5u;   /* the engine stays in SW mode 5 */
        *(unsigned int *)MK4_VA(unsigned int, 0x004f4b3cu) = target;
        *(unsigned int *)MK4_VA(unsigned int, 0x004f4b38u) = target;
        SDL_Log("renderer: %s (engine mode 5, requested %d)",
                want_gpu ? "GLES2 / SW queue" : "software", mode);
    }
    return want_gpu;
}
#endif /* MK4_HAVE_GLES */

/* GAMMA. The game HAS this setting - the GRAPHICS options screen steps
 * 0x543a94 between 2 and 0x62 and calls Helper_RendererPostInit with it -
 * and the original applies it through a Win32 gamma ramp, which is why the
 * port left that a stub: SDL has no equivalent per-window ramp. Applying it
 * in the final blit is this backend's version of the same knob.
 *
 * The scale is the game's own: 0x32 is neutral, 2 is darkest, 0x62 the
 * brightest. MK4_GAMMA overrides it for a run.
 *
 * This BRIGHTENS a finished frame; it does not put light in a scene. The
 * main menu is dim because its scene has no camera (see
 * src/game/main_menu_screen.c), and gamma is how a player would compensate,
 * not a fix for that. */
static int s_gamma = 0x32;               /* the game's neutral value */
static unsigned short s_gammaLut[0x8000];
static int s_gammaLutFor = -1;

/* The GPU backend applies the same value in its resolve pass. */
static void gamma_to_gpu(void)
{
#ifdef MK4_HAVE_GLES
    if (g_mk4Raster && g_mk4Raster->gamma)
        g_mk4Raster->gamma(s_gamma);
#endif
}

int MK4_PalGamma(void)
{
    return s_gamma;
}

void MK4_PalSetGamma(int g)
{
    if (g < 2) g = 2;
    if (g > 0x62) g = 0x62;             /* the game's own range */
    s_gamma = g;
    gamma_to_gpu();
}

/* The env override is a DIAGNOSTIC and is deliberately not clamped to the
 * game's range: the main menu currently renders at 1/16 brightness because
 * its scene has no camera, and no in-range gamma rescues a 1/31 signal.
 * MK4_GAMMA above 0x62 is a way to LOOK at such a frame, not a setting the
 * game would ever produce. */
void MK4_PalSetGammaRaw(int g)
{
    if (g < 2) g = 2;
    if (g > 2000) g = 2000;
    s_gamma = g;
    gamma_to_gpu();
}

static void gamma_build(void)
{
    double e;
    int v, ramp[32];
    unsigned int t;

    if (s_gammaLutFor == s_gamma)
        return;
    s_gammaLutFor = s_gamma;
    /* 0x32 -> exponent 1.0 (identity); higher values lift the midtones */
    e = 50.0 / (double)s_gamma;
    for (v = 0; v < 32; v++) {
        double n = pow((double)v / 31.0, e) * 31.0 + 0.5;
        ramp[v] = (int)n;
        if (ramp[v] > 31) ramp[v] = 31;
        if (ramp[v] < 0) ramp[v] = 0;
    }
    for (t = 0; t < 0x8000u; t++)
        s_gammaLut[t] = (unsigned short)(
              (ramp[(t >> 10) & 0x1f] << 10)
            | (ramp[(t >> 5) & 0x1f] << 5)
            |  ramp[t & 0x1f]);
}

/* the presented look of one pixel, for the diagnostic PPM dump */
unsigned short MK4_PalGammaMap(unsigned short px)
{
    if (s_gamma == 0x32)
        return px;
    gamma_build();
    return s_gammaLut[px & 0x7fff];
}

void MK4_PalBlit555(const unsigned short *pixels, int w, int h)
{
    static unsigned short *conv;
    static int conv_n;

    if (g_mk4Raster)            /* the GPU backend owns the window */
        return;
    if (!pixels || w <= 0 || h <= 0)
        return;
    if (s_gamma != 0x32) {
        int n = w * h, i;

        gamma_build();
        if (conv_n < n) {
            free(conv);
            conv = (unsigned short *)malloc((size_t)n * 2);
            conv_n = conv ? n : 0;
        }
        if (conv) {
            for (i = 0; i < n; i++)
                conv[i] = s_gammaLut[pixels[i] & 0x7fff];
            pixels = conv;
        }
    }
    if (!s_fb || w != s_fb_w || h != s_fb_h) {
        if (s_fb)
            SDL_DestroyTexture(s_fb);
        s_fb = SDL_CreateTexture(s_ren, SDL_PIXELFORMAT_RGB555,
                                 SDL_TEXTUREACCESS_STREAMING, w, h);
        s_fb_w = w;
        s_fb_h = h;
    }
    if (s_fb) {
        SDL_UpdateTexture(s_fb, NULL, pixels, w * 2);
        SDL_RenderCopy(s_ren, s_fb, NULL, NULL);
    }
}

/* --- Input -------------------------------------------------------------- */
int MK4_PalPumpEvents(void)
{
    SDL_Event e;
    /* Quit comes from the window (close button, Alt+F4), the game's own
     * EXIT GAME, or MK4_MAX_FRAMES. ESC is an ordinary key, as on the PC:
     * the menus read it as "back" through Input_GetAsyncKey, and its
     * key-down goes to the WndProc shortcuts like every other key. Held
     * state needs no key-up handling here: SDL_GetKeyboardState tracks it. */
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) {
            s_quit = 1;
        } else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            int vk = MK4_NativeScancodeToVk(e.key.keysym.scancode);
            if (vk)
                MK4_HotkeyKeyDown(vk);
        }
    }
    return s_quit ? 0 : 1;
}

int MK4_PalKeyDown(int mk4_vk)
{
    /* The engine's MK4 virtual-key codes map to SDL scancodes here; the
     * mapping table fills in as the input call sites convert. For now treat
     * mk4_vk as an SDL scancode directly. */
    const Uint8 *st = SDL_GetKeyboardState(NULL);
    if (mk4_vk < 0 || mk4_vk >= SDL_NUM_SCANCODES)
        return 0;
    return st[mk4_vk] ? 1 : 0;
}

void MK4_PalMouse(int *x, int *y, unsigned *buttons)
{
    int mx, my;
    Uint32 b = SDL_GetMouseState(&mx, &my);
    if (x) *x = mx;
    if (y) *y = my;
    if (buttons) *buttons = (unsigned)b;
}

/* --- Time --------------------------------------------------------------- */
unsigned MK4_PalTicksMs(void)        { return (unsigned)SDL_GetTicks(); }
void     MK4_PalDelayMs(unsigned ms) { SDL_Delay(ms); }

/* --- Audio -------------------------------------------------------------- */
static MK4AudioFill s_audio_fill;
static void *s_audio_user;

static void SDLCALL audio_cb(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    if (s_audio_fill)
        s_audio_fill(s_audio_user, (short *)stream, len / 4);
    else
        SDL_memset(stream, 0, (size_t)len);
}

int MK4_PalAudioStart(unsigned rate, MK4AudioFill fill, void *user)
{
    SDL_AudioSpec want, have;

    if (s_audio != 0 || SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
        return -1;
    SDL_memset(&want, 0, sizeof(want));
    want.freq = rate ? (int)rate : 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = audio_cb;
    s_audio_fill = fill;
    s_audio_user = user;
    s_audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (s_audio == 0) {
        s_audio_fill = NULL;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return -1;
    }
    SDL_PauseAudioDevice(s_audio, 0);
    return have.freq;
}

void MK4_PalAudioStop(void)
{
    if (s_audio) {
        SDL_CloseAudioDevice(s_audio);
        s_audio = 0;
    }
    s_audio_fill = NULL;
}

void MK4_PalAudioLock(void)   { if (s_audio) SDL_LockAudioDevice(s_audio); }
void MK4_PalAudioUnlock(void) { if (s_audio) SDL_UnlockAudioDevice(s_audio); }

/* --- Files -------------------------------------------------------------- */
extern const char *MK4_SdlDataDir(void);

const char *MK4_PalDataDir(void)
{
    const char *d = getenv("MK4_GAME_DIR");

    return (d && *d) ? d : MK4_SdlDataDir();
}

/* --- Process ------------------------------------------------------------ */
void MK4_PalExit(int code)
{
    MK4_PalShutdown();
    exit(code);
}
