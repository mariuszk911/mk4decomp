/**
 * AmigaOS lifecycle (WP1.1): library bases, Intuition window, IDCMP close
 * path, Ctrl-C break. No video output yet; WP3 replaces the window with the
 * game screen/renderer.
 *
 * The engine's file glue runs relative to the program directory, so this
 * sets the process current directory to GetProgramDir() at init.
 */
#include <exec/exec.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <graphics/gfxbase.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include <stdlib.h>
#include <string.h>

#include "platform/amiga_hooks.h"

#include "platform/hotkey.h"
#include "platform/pal.h"
#include "platform/video_mode.h"
#include "portable/log.h"
#include "portable/mem_model.h"
#include "video_common.h"

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;

extern void MK4_TimerShutdown(void);
extern unsigned timeGetTime(void);
extern void MK4_AmigaInputRawKey(unsigned code, int pressed);
extern unsigned MK4_AmigaRawKeyVk(unsigned code);
extern void MK4_AmigaInputReleaseAll(void);
extern int MK4_VideoSwInit(void);
extern void MK4_VideoSwShutdown(void);
extern struct Screen *MK4_VideoSwScreen(void);
extern void MK4_VideoSwSetWindow(struct Window *w);
extern void MK4_VideoSwCloseScreen(void);
extern int MK4_VideoSwCanWindow(struct Screen *pub);
extern void MK4_AmigaArenaRelease(void);
extern void MK4_AmigaLogClose(void);
extern void MK4_VideoSwPresent(void);
#ifdef MK4_HAVE_GLES
extern int  MK4_GLES_AmigaDetach(void);
extern void MK4_GLES_AmigaReattach(void);
extern void MK4_GLES_AmigaShutdown(void);
extern void MK4_GLES_AmigaFrameBegin(void);
extern int  MK4_GLES_AmigaPresent(int fps);
#endif

static struct Window *s_window;
static int s_quit;
static int s_inited;
static int s_shutdown;
static int s_atexit;
static BPTR s_oldDir;   /* caller's current dir, restored at exit */
static int s_dirSet;

static int s_windowed;  /* s_window is on the Workbench, not our screen */

#define GAME_IDCMP (IDCMP_CLOSEWINDOW | IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS | \
                    IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW)
#define GAME_TITLE "Mortal Kombat 4"

/* The full-screen window: borderless over the game's own screen. No title:
 * a titled borderless window still gets a title bar (BorderTop), which
 * ogles2 leaves out of its surface and then shows above the GPU frame. */
static struct Window *open_screen_window(struct Screen *scr)
{
    return OpenWindowTags(0,
        WA_CustomScreen, (ULONG)scr,
        WA_Left, 0, WA_Top, 0,
        WA_Width, (ULONG)scr->Width, WA_Height, (ULONG)scr->Height,
        WA_Borderless, TRUE, WA_Activate, TRUE, WA_SimpleRefresh, TRUE,
        WA_NoCareRefresh, TRUE, WA_RMBTrap, TRUE,
        WA_IDCMP, GAME_IDCMP,
        TAG_DONE);
}

/* Windowed mode: inner area on the default public screen (the Workbench),
 * centred, with a close gadget. Uses the requested resolution (or 1280x720
 * when widescreen is enabled, else 640x480); WA_AutoAdjust shrinks it onto
 * a smaller screen. */
static struct Window *open_public_window(void)
{
    struct Screen *pub = LockPubScreen(0);
    struct Window *w;
    LONG left = 0, top = 0;
    int win_w = MK4_VIDEO_SW_W, win_h = MK4_VIDEO_SW_H;
    int req_w = 0, req_h = 0;

    if (pub == 0)
        return 0;
    MK4_VideoGetRequestedSize(&req_w, &req_h);
    if (req_w > 0 && req_h > 0) {
        win_w = req_w;
        win_h = req_h;
    } else if (MK4_VideoWidescreenEnabled()) {
        win_w = 1280;
        win_h = 720;
    }
    if (pub->Width > win_w + 16)
        left = (pub->Width - win_w - 16) / 2;
    if (pub->Height > win_h + pub->BarHeight + 16)
        top = (pub->Height - win_h - pub->BarHeight - 16) / 2;
    w = OpenWindowTags(0,
        WA_PubScreen, (ULONG)pub,
        WA_Left, (ULONG)left, WA_Top, (ULONG)top,
        WA_InnerWidth, (ULONG)win_w, WA_InnerHeight, (ULONG)win_h,
        WA_AutoAdjust, TRUE,
        WA_Title, (ULONG)GAME_TITLE,
        WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
        WA_Activate, TRUE, WA_SimpleRefresh, TRUE, WA_NoCareRefresh, TRUE,
        WA_RMBTrap, TRUE,
        WA_IDCMP, GAME_IDCMP,
        TAG_DONE);
    UnlockPubScreen(0, pub);
    return w;
}

/* Close the game window. A renderer hotkey can get here from inside
 * MK4_PalPumpEvents' message loop, so reply whatever is still queued and
 * take the window's IDCMP (and its port) away before closing it. */
static void close_game_window(void)
{
    struct IntuiMessage *msg;

    if (s_window != 0) {
        MK4_VideoSwSetWindow(0);
        Forbid();
        if (s_window->UserPort != 0) {
            while ((msg = (struct IntuiMessage *)GetMsg(s_window->UserPort)) != 0)
                ReplyMsg((struct Message *)msg);
        }
        ModifyIDCMP(s_window, 0);
        Permit();
        MK4_LOG("window: closing the game window");
        CloseWindow(s_window);
        s_window = 0;
        MK4_LOG("window: closed");
    }
}

int MK4_AmigaWindowed(void)
{
    return s_windowed;
}

/* Switch between the game's own full screen and a window on the Workbench.
 * Returns the mode now in effect (1 windowed). A GPU context follows the
 * game window: it is taken down and set up again on the new one, where it
 * may not be possible (ogles2 needs a 32-bit screen; the software renderer
 * then carries on). Called by the renderer switch (video_gles_amiga.c). */
int MK4_AmigaSetWindowed(int on)
{
    struct Window *w = 0;
#ifdef MK4_HAVE_GLES
    int gpu;
#endif

    on = on != 0;
    if (!s_inited || on == s_windowed)
        return s_windowed;
    if (on) {
        struct Screen *pub = LockPubScreen(0);
        int ok = MK4_VideoSwCanWindow(pub);

        if (pub != 0)
            UnlockPubScreen(0, pub);
        if (!ok) {
            MK4_LOG("window: the Workbench is not a true-colour RTG screen; "
                    "staying full screen");
            return 0;
        }
    }
#ifdef MK4_HAVE_GLES
    gpu = MK4_GLES_AmigaDetach();
#endif
    MK4_AmigaInputReleaseAll();
    close_game_window();
    if (on) {
        MK4_VideoSwCloseScreen();
        w = open_public_window();
        if (w == 0)
            MK4_LOG("window: OpenWindow on the Workbench failed");
    }
    if (w == 0) {
        /* full screen, asked for or as the fallback */
        on = 0;
        if (MK4_VideoSwInit())
            w = open_screen_window(MK4_VideoSwScreen());
    }
    if (w == 0) {
        MK4_LOG("window: no game window could be opened; quitting");
        s_quit = 1;
        s_windowed = 0;
        return 0;
    }
    s_window = w;
    s_windowed = on;
    MK4_VideoSwSetWindow(w);
    MK4_LOG("window: %s", on ? "windowed on the Workbench" : "full screen");
#ifdef MK4_HAVE_GLES
    if (gpu)
        MK4_GLES_AmigaReattach();
#endif
    return s_windowed;
}

/* The game's EXIT GAME row ends in ExitGame (0x4c4870, src/platform/exit.c):
 * AppShutdown, then exit(0) straight from the menu handler. That never
 * returns through main(), so without this the process ended with the RTG
 * screen, window, timer.device and libraries still open: the last menu
 * frame stayed on screen and looked like a hang. MK4_PalShutdown is
 * idempotent, so the normal main() return path is unchanged.
 *
 * Registered first, so it runs after every other atexit handler (the fight
 * recorder flushes rec.bin relative to the program directory and reads the
 * arena). Only here is it safe to free the arena, give the caller its
 * current directory back and close the log: no engine code runs after it. */
static void pal_atexit(void)
{
    if (!s_shutdown)
        MK4_LOG("exit: pal shutdown from atexit");
    MK4_PalShutdown();
    MK4_AmigaArenaRelease();
    if (s_dirSet) {
        BPTR mine = CurrentDir(s_oldDir);

        if (mine != 0)
            UnLock(mine);
        s_dirSet = 0;
    }
    MK4_LOG("exit: arena freed, directory restored, log closed");
    MK4_AmigaLogClose();
}

int MK4_PalInit(const mk4_pal_config *cfg)
{
    (void)cfg;              /* the Amiga window size and title are fixed */
    if (s_inited)
        return 0;

    s_shutdown = 0;
    s_quit = 0;
    if (!s_atexit && atexit(pal_atexit) == 0)
        s_atexit = 1;

    /* Install the fork-first endian/render adapters before any asset load. */
    MK4_AmigaInstallHooks();

    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 40);
    if (IntuitionBase == 0 || GfxBase == 0) {
        MK4_LOG("MK4_PalInit: cannot open intuition/graphics");
        MK4_PalShutdown();
        return 1;
    }

    /* The engine addresses "filesys.dat" and friends by basename; make the
     * process directory the directory the executable was launched from. */
    {
        BPTR progdir = DupLock(GetProgramDir());

        /* The old lock belongs to the caller (the Shell, or the libnix
         * Workbench startup, which restores it itself): keep it and give
         * it back in pal_atexit, never UnLock it here. */
        if (progdir != 0) {
            BPTR old = CurrentDir(progdir);

            if (!s_dirSet) {
                s_oldDir = old;
                s_dirSet = 1;
            } else if (old != 0) {
                UnLock(old);    /* our own DupLock from an earlier init */
            }
        }
    }

    {
        struct Screen *scr = 0;
        int headless = 0;
        BPTR hf = Open((STRPTR)"headless.flag", MODE_OLDFILE);

        if (hf != 0) {
            Close(hf);
            headless = 1;
        }

        if (MK4_VideoSwInit())
            scr = MK4_VideoSwScreen();
        else if (headless)
            MK4_LOG("video: headless diagnostics (no RTG 8-bit mode)");
        else {
            /* Running without a visible screen hides a broken display path;
             * fail instead. Amiberry has no 8-bit RTG mode, so its bring-up
             * runs with headless.flag next to the binary. */
            MK4_LOG("video: no RTG 8-bit mode (headless.flag for diagnostics)");
            MK4_PalShutdown();
            return 1;
        }

        if (scr != 0) {
            s_window = open_screen_window(scr);
            s_windowed = 0;
        } else {
            /* headless diagnostics: a plain Workbench window */
            s_window = open_public_window();
            s_windowed = 1;
        }
    }

    if (s_window == 0) {
        MK4_LOG("MK4_PalInit: OpenWindow failed");
        MK4_PalShutdown();
        return 1;
    }

    MK4_VideoSwSetWindow(s_window);
    SetSignal(0L, SIGBREAKF_CTRL_C);
    s_inited = 1;
    return 0;
}

void MK4_PalShutdown(void)
{
    if (s_shutdown)
        return;
    s_shutdown = 1;

    MK4_PalAudioStop();
    MK4_TimerShutdown();

#ifdef MK4_HAVE_GLES
    /* The GL context renders into s_window: destroy it first. */
    MK4_GLES_AmigaShutdown();
#endif
    close_game_window();
    MK4_VideoSwShutdown();
    if (GfxBase != 0) {
        CloseLibrary((struct Library *)GfxBase);
        GfxBase = 0;
    }
    if (IntuitionBase != 0) {
        CloseLibrary((struct Library *)IntuitionBase);
        IntuitionBase = 0;
    }
    s_inited = 0;
}

/* The game window: the GLES context renders into it (video_gles_amiga.c). */
struct Window *MK4_AmigaWindow(void)
{
    return s_window;
}

/* Frame stages, called by MK4_GameFrame around MainLoopStep. A GLES build
 * applies the DISPLAY choice and starts the GPU frame here; the software
 * present is the fallback whenever the GPU backend is not active. */
void MK4_PalFrameBegin(void)
{
#ifdef MK4_HAVE_GLES
    MK4_GLES_AmigaFrameBegin();
#endif
}

extern int MK4_FpsTick(void);
extern void MK4_FpsDrawSoftware(void);

void MK4_PalFramePresent(void)
{
    int fps = MK4_FpsTick();        /* MK4_FPS: frame counter overlay */

#ifdef MK4_HAVE_GLES
    if (MK4_GLES_AmigaPresent(fps))
        return;
#endif
    if (fps)
        MK4_FpsDrawSoftware();
    MK4_VideoSwPresent();
}

/* F10 screenshot: not available on this port yet. */
void MK4_PalScreenshot(void)
{
}

/* A full RGB-555 picture (the cinematics player's frames) into the software
 * framebuffer; the next MK4_PalFramePresent shows it. The GPU backend draws
 * these through its blit555 instead. */
void MK4_PalBlit555(const unsigned short *pixels, int w, int h)
{
    unsigned short *fb = (unsigned short *)MK4_VA(unsigned short, MK4_VIDEO_FB_VA);
    int y, cols;

    if (pixels == 0 || w <= 0 || h <= 0)
        return;
    cols = w < MK4_VIDEO_FB_W ? w : MK4_VIDEO_FB_W;
    if (h > MK4_VIDEO_FB_H)
        h = MK4_VIDEO_FB_H;
    for (y = 0; y < h; y++)
        memcpy(fb + y * MK4_VIDEO_FB_W, pixels + y * w, (size_t)cols * 2u);
}

int MK4_PalPumpEvents(void)
{
    struct MsgPort *port;
    struct IntuiMessage *msg;

    if (s_quit)
        return 0;

    if (!s_inited || s_window == 0)
        return 1;

    /* The port is fetched again for every message: a renderer hotkey (F7-F9,
     * F8) replaces the game window from inside this loop, and the old
     * window's port is gone after that. */
    port = s_window->UserPort;
    if (port != 0) {
        while (s_window != 0 && (port = s_window->UserPort) != 0 &&
               (msg = (struct IntuiMessage *)GetMsg(port)) != 0) {
            ULONG cls = msg->Class;
            UWORD code = msg->Code;
            UWORD qual = msg->Qualifier;

            ReplyMsg((struct Message *)msg);
            if (cls == IDCMP_CLOSEWINDOW) {
                s_quit = 1;
            } else if (cls == IDCMP_RAWKEY) {
                unsigned down = (code & 0x80u) == 0u;
                unsigned rk = code & 0x7fu;

                MK4_AmigaInputRawKey(rk, down);
                /* A fresh key-down also goes to the WndProc shortcuts
                 * (F1 HELP, F2 OPTIONS, F4 PAUSE); auto-repeats do not. */
                if (down && !(qual & IEQUALIFIER_REPEAT)) {
                    unsigned vk = MK4_AmigaRawKeyVk(rk);

                    if (vk != 0u)
                        MK4_HotkeyKeyDown((int)vk);
                }
                /* The full-screen window has no close gadget (the Workbench
                 * one does: IDCMP_CLOSEWINDOW); Ctrl-C and the Help key
                 * quit in both. */
                if (down && ((rk == 0x33u && (qual & IEQUALIFIER_CONTROL)) ||
                             rk == 0x5fu))
                    s_quit = 1;
            } else if (cls == IDCMP_INACTIVEWINDOW) {
                MK4_AmigaInputReleaseAll();
            }
        }
    }

    if (SetSignal(0L, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
        s_quit = 1;

    return s_quit ? 0 : 1;
}

int MK4_PalKeyDown(int mk4_vk)
{
    (void)mk4_vk;
    return 0;
}

void MK4_PalMouse(int *x, int *y, unsigned *buttons)
{
    if (x)
        *x = 0;
    if (y)
        *y = 0;
    if (buttons)
        *buttons = 0;
}

unsigned MK4_PalTicksMs(void)
{
    return timeGetTime();
}

void MK4_PalDelayMs(unsigned ms)
{
    /* WP1.2 replaces this with timer.device; Delay() is 1/50 s ticks. */
    if (ms != 0)
        Delay((ms + 19u) / 20u);
}

/* Audio device: audio_ahi.c. */

const char *MK4_PalDataDir(void)
{
    return "";
}

void MK4_PalExit(int code)
{
    MK4_PalShutdown();
    exit(code);
}

/* Fatal engine error: report it through the same log file as the rest of the
 * bring-up, close the screen/libraries, and stop. The soft handler
 * (ShowErrorMessage) intentionally does not exit. */
void MK4_PalFatal(const char *msg)
{
    MK4_LOG("fatal: %.200s", msg ? msg : "(unknown)");
    MK4_PalExit(1);
}
