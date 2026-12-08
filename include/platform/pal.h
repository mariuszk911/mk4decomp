/**
 * Platform Abstraction Layer (PAL) - the boundary between the portable MK4
 * engine and the host (window / video / audio / input / time / files).
 *
 * Exactly one backend implements this interface, selected by TARGET at build
 * time (src/platform/<target>/): `sdl` = SDL2 + OpenGL desktop, `web` =
 * Emscripten (later), `win32` = the original Win32/Glide/DSound layer (the
 * matching build never sees this header). The engine calls ONLY through these
 * functions, so porting is implementing this contract once per backend - see
 * src/platform/README.md for how it maps onto the original 91 Win32 IAT slots
 * + the Glide / DirectSound surface.
 *
 * This is interface only: no engine type leaks in, no backend type leaks out.
 */
#ifndef MK4_PLATFORM_PAL_H
#define MK4_PLATFORM_PAL_H

#ifdef __cplusplus
extern "C" {
#endif

/* --- Lifecycle ---------------------------------------------------------- */
typedef struct mk4_pal_config {
    int          width;        /* backbuffer / window width  (e.g. 640) */
    int          height;       /* backbuffer / window height (e.g. 480) */
    int          fullscreen;   /* 0 = windowed */
    const char  *title;
} mk4_pal_config;

/* Bring up window + GL context + audio device + input. 0 on success. */
int  MK4_PalInit(const mk4_pal_config *cfg);
void MK4_PalShutdown(void);

/* --- Video -------------------------------------------------------------- */
/* The rasterizer (Glide/DirectDraw/Direct3D in the original) lands behind
 * these: begin a frame, upload the engine's framebuffer/draw lists, present.
 * The skeleton clears + swaps; the GL/Glide translation is filled in as the
 * renderer call sites convert. */
void MK4_PalFrameBegin(void);
void MK4_PalFramePresent(void);

/* Runtime renderer selection for the ports. Modes 1 and 2 request the shared
 * GPU/GLES backend; modes 3 and 5 select software; mode 4 ("windowed S/W",
 * the PC default and ESC) keeps the current renderer. The engine itself
 * stays in mode 5 so the game emits SW-semantics draw flags; GPU vs software
 * is the backend state (g_mk4Raster), not the engine mode word.
 * Returns 1 if the GPU backend is active afterwards. */
int MK4_PalSetRenderMode(int mode);   /* 6 = software, windowed (SDL F8) */
/* Toggle fullscreen without changing the renderer (SDL port: F11). */
void MK4_PalToggleFullscreen(void);
/* Queue a lossless native-size screenshot of the next presented frame
 * (SDL port: F10, written to ./screenshots/). */
void MK4_PalScreenshot(void);
/* Blit a 16bpp (RGB-555, the engine's native) software framebuffer; the next
 * MK4_PalFramePresent shows it. Software renderer only: with a GPU backend
 * (g_mk4Raster) pictures go through its blit555. */
void MK4_PalBlit555(const unsigned short *pixels, int w, int h);

/* --- Input -------------------------------------------------------------- */
/* Pump the host event queue. Returns 0 when the user requested quit. */
int  MK4_PalPumpEvents(void);
/* Key state by MK4 virtual-key (the engine's GetAsyncKeyState replacement);
 * 1 if currently down. */
int  MK4_PalKeyDown(int mk4_vk);
void MK4_PalMouse(int *x, int *y, unsigned *buttons);

/* --- Time --------------------------------------------------------------- */
unsigned MK4_PalTicksMs(void);          /* timeGetTime / QueryPerformanceCounter */
void     MK4_PalDelayMs(unsigned ms);

/* --- Audio -------------------------------------------------------------- */
/* The PAL only owns the output device. The mixer and the DirectSound shim are
 * shared (src/platform/common/); the backend pulls samples from them.
 *
 * Output is always interleaved signed 16-bit stereo in the host's byte order.
 * `fill` runs on the backend's audio thread / interrupt (AHI): it must not
 * block and, on the Amiga, must not call DOS or Intuition. */
typedef void (*MK4AudioFill)(void *user, short *out, int frames);

/* Open the device near `rate` Hz and start pulling through `fill`.
 * Returns the rate actually obtained (> 0), or -1 (the game then runs silent). */
int  MK4_PalAudioStart(unsigned rate, MK4AudioFill fill, void *user);
void MK4_PalAudioStop(void);
/* Exclude the audio callback while shared mixer state changes. The mixer never
 * nests them. This must be real mutual exclusion against the callback: SDL's
 * device lock is; on the Amiga it must also hold off the AHI soft interrupt
 * (e.g. Forbid/Disable around the short critical sections, or a lock the
 * interrupt side honours). The callback itself does not take it. */
void MK4_PalAudioLock(void);
void MK4_PalAudioUnlock(void);

/* --- Files -------------------------------------------------------------- */
/* Folder the game's data files live in (the disc files, Music/), with a
 * trailing separator; "" means the current directory / PROGDIR:. */
const char *MK4_PalDataDir(void);

/* --- Process ------------------------------------------------------------ */
void MK4_PalExit(int code);             /* ExitProcess */

/* Last-resort error reporter: log the message, tear the platform down, exit.
 * Backends that can keep running after a warning use ShowErrorMessage for
 * the soft case; this one is for callers that would otherwise use a null
 * result (the engine's heap failure path is the first such caller). */
#if defined(__GNUC__)
void MK4_PalFatal(const char *msg) __attribute__((noreturn));
#else
void MK4_PalFatal(const char *msg);
#endif

/* --- Engine entry points the main loop drives -------------------------- */
/* Provided by the engine (portable C) as its call sites convert. The SDL main
 * loop calls Init once then Frame each vsync. Until the engine provides them,
 * the backend links weak no-op stubs so the window/loop runs standalone. */
int  MK4_GameInit(int argc, char **argv);
void MK4_GameFrame(void);
void MK4_GameShutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* MK4_PLATFORM_PAL_H */
