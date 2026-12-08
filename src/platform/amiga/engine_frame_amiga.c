/**
 * Amiga engine entry (WP1.4).
 *
 * Mirrors the SDL reference's MK4_EngineStateInit sequence: the hardware half
 * of AppInit (timer/joystick/gfx/audio/renderer) is the platform layer's job,
 * so only the state-building tail runs here. MainLoopStep then drives the
 * ordinary BeginFrame/GameLogicStep/DrawScene/PresentFrame loop.
 *
 * Video is deliberately minimal at this stage: a 640x480 RGB555 framebuffer
 * at VA 0x01000000 is cleared and handed to the SW rasterisers through the
 * normal Renderer5_BeginFrame hook; PresentFrame remains the frontier stub
 * until WP3. The framebuffer lives in the arena reserve returned by
 * MK4_NativeVideoArenaReserve.
 */
#include <string.h>
#include <stdio.h>
#include <math.h>

#include "types.h"
#include "platform/hotkey.h"
#include "platform/pal.h"
#include "platform/raster_backend.h"
#include "portable/log.h"
#include "video_common.h"
#include "portable/mem_model.h"

extern void MainLoopStep(void);
extern void AppInit_PreInstall(void);
extern int  DSound_Init(void *hwnd);    /* src/platform/common/engine_audio.c */
extern void MK4_AudioFrame(void);
extern void AppInit_Misc1(void);
extern void AppInit_Misc2(void);
extern void AppInit_Misc3(void);
extern void AppInit_Misc4(void);
extern void AppInit_Misc7(void);
extern void AppInit_Misc8(void);
extern void StoreTwoCall(int, int);
extern void LoadGeoAsset_Textures(s32 index);
extern void Tex_DecodeRLE16(s32 slot, s32 w, s32 h, const u8 *src);
extern void MK4_NativeVideoClaimTexSlots(void);
extern void MK4_NativeVideoInit(void);
extern void MK4_NativeInstallFaultHandler(void);
extern void MK4_NativeJoystickPublish(void);
extern void ResetConfigToDefaults(void);
extern void MStackPackedInit(void);
extern void Set2FiveCallPauseJmp(void);
extern void Wrapper_OrListLoop_004d8e80(void);
extern void ZeroLargeBlock(void);
extern void GuardedSeq_BitmapBlitRunLength_then_FiveTableInitChainBracketed(void);
extern void SentinelInitTripleCall(void);
extern void GlobalsResetInit(void);
extern void Helper_TickFrameTail(void);
extern void OnceCall(void);
extern void Crt_srand(unsigned seed);
extern int  GameStateMachine(int cmd);
extern void Helper_FClose(void *fp);
extern void MK4_NativeInputPublish(void);
extern void MK4_VideoSwPresent(void);
extern void Sleep(unsigned long ms);

/* Fixed-VA state written before the FSM starts. */
#define g_titlePauseGate (*(unsigned int *)MK4_VA(unsigned int, 0x004ffd7cu))
#define g_appInitFlag1   (*(unsigned int *)MK4_VA(unsigned int, 0x007af920u))
#define g_texXorKey      (*(unsigned int *)MK4_VA(unsigned int, 0x007af91cu))
#define g_currentRendererMode (*(unsigned int *)MK4_VA(unsigned int, 0x004f4b3cu))
#define g_clampedRendererMode (*(unsigned int *)MK4_VA(unsigned int, 0x004f4b38u))

int MK4_AmigaSmoke;

static void smoke_frame(void)
{
    u16 *fb = (u16 *)MK4_VA(u16, MK4_VIDEO_FB_VA);
    static unsigned tick;
    unsigned x, y;

    for (y = 0; y < MK4_VIDEO_FB_H; y++) {
        u16 *row = fb + y * MK4_VIDEO_FB_W;

        for (x = 0; x < MK4_VIDEO_FB_W; x++) {
            unsigned bar = (x * 8u) / MK4_VIDEO_FB_W;
            u16 c;

            switch (bar) {
            case 0: c = 0x7c00u; break;  /* red */
            case 1: c = 0x03e0u; break;  /* green */
            case 2: c = 0x001fu; break;  /* blue */
            case 3: c = 0x7fffu; break;  /* white */
            case 4: c = 0x7c1fu; break;  /* magenta */
            case 5: c = 0x03ffu; break;  /* cyan */
            case 6: c = 0x7fe0u; break;  /* yellow */
            default: c = 0x2108u; break; /* grey */
            }
            row[x] = c;
        }
    }

    {
        unsigned bx = (tick * 8u) % (MK4_VIDEO_FB_W - 64u);
        unsigned by = 200u;

        for (y = by; y < by + 64u; y++) {
            u16 *row = fb + y * MK4_VIDEO_FB_W;

            for (x = bx; x < bx + 64u; x++)
                row[x] = 0x0000u;
        }
    }
    tick++;
    {
        static int once;

        if (!once) {
            once = 1;
            MK4_LOG("smoke: first frame");
        }
    }
    MK4_VideoSwPresent();
    Sleep(16);
}

static void MK4_EngineStateInit(void)
{
    /* FILESYS first: every asset load goes through the archive directory. */
    MK4_LOG("init: preinstall");
    AppInit_PreInstall();
    MK4_LOG("init: filesys %u entries",
            *(unsigned int *)MK4_VA(unsigned int, 0x007af4e4u));
    /* Sound: the shim and mixer over AHI (audio_ahi.c). Without AHI this
     * returns 0 and the game runs silent, like a failed DirectSoundCreate. */
    if (!DSound_Init(0))
        MK4_LOG("audio: no sound device, running silent");

    AppInit_Misc1();        /* menu.tga -> texture slot 15 + cursor bars */
    MK4_LOG("init: misc1");
    AppInit_Misc2();
    MK4_LOG("init: misc2");
    AppInit_Misc3();
    AppInit_Misc4();
    MK4_LOG("init: misc4");
    /* Misc4 clears the texture-slot table; claim after it, before any .geo. */
    MK4_NativeVideoClaimTexSlots();
    ResetConfigToDefaults();
    MK4_NativeJoystickPublish();
    { extern void MK4_ConfigLoad(void); MK4_ConfigLoad(); }
    MStackPackedInit();
    Set2FiveCallPauseJmp();
    /* WP2.3 converted GEO whole-file reads, so the first .geo (mk4font_.geo,
     * node 0x51134c) can be loaded and decoded into the texture page now.
     * The loader is a no-op if the node already has a block. */
    {
        FILE *nf = fopen("nofont.flag", "rb");
        if (nf != 0) {
            fclose(nf);
            MK4_LOG("init: misc7 skipped (nofont.flag)");
        } else {
            MK4_LOG("init: misc7 begin");
            AppInit_Misc7();
            MK4_LOG("init: misc7 done");
        }
    }
    AppInit_Misc8();
    /* The original seeds from timeGetTime; a fixed seed keeps runs
     * reproducible while the port is being brought up. */
    Crt_srand(1);

    MK4_LOG("init: gate=%u", g_titlePauseGate);
    if (g_titlePauseGate == 0) {
        MK4_LOG("init: GameStateMachine(7)");
        GameStateMachine(7);
    }
    g_appInitFlag1 = 0;
    g_texXorKey = 0;
}

/* WP1.4-safe subset of the SDL video init: point the texture and shading-LUT
 * bases inside the arena so AppInit_Misc1's Helper_TexUpload cannot write
 * before the allocation, and select the 5-5-5 format. The shading pages and
 * sin/div3/zsort tables stay zero until WP3; that makes shaded output black,
 * not out of bounds. */
void MK4_NativeVideoInit(void)
{
    unsigned int k;

    /* The engine's Renderer5_BeginFrame is the original naked asm and uses
     * these native globals (data.c), not the SDL override. Leaving them 0
     * makes BeginFrame return without publishing a framebuffer base, so the
     * SW rasterisers write nowhere and every game frame presents black. */
    {
        extern int g_renderer4_active;
        extern int g_renderer4_surface;
        extern unsigned int g_dispatchSave1624;
        g_renderer4_active = 1;
        g_renderer4_surface = 0;
        g_dispatchSave1624 = 0x01000000u;   /* MK4_VIDEO_FB_VA */
    }
    g_currentRendererMode = 5;
    g_clampedRendererMode = 5;
    *(unsigned int *)MK4_VA(unsigned int, 0x00f85b34u) = 0x01100000u; /* texture */
    *(unsigned int *)MK4_VA(unsigned int, 0x00f4d028u) = 0x01300000u; /* LUT */
    *(unsigned int *)MK4_VA(unsigned int, 0x004ffd4cu) = 0;           /* 5-5-5 */

    /* Runtime tables. The static image leaves all of these zero; the boot
     * builder is not converted, and an empty div3/shading table makes every
     * shaded vertex page 0 - a perfectly black frame. Same values as the
     * SDL MK4_NativeVideoInit (cos * 2^28, k/3, the original hyperbolic
     * depth LUT and the 16-page 1555 shading ramp). */
    for (k = 0; k < 4096u; k++) {
        double a = (double)k * 6.283185307179586 / 4096.0;
        *(int *)MK4_VA(int, 0x007b01a0u + k * 4) =
            (int)(cos(a) * 268435456.0 - (-0.5));
    }
    for (k = 0; k < 0x300u; k++)
        *(unsigned char *)MK4_VA(unsigned char, 0x00f70ff8u + k) =
            (unsigned char)(k / 3);
    for (k = 0; k < 0x10000u; k++) {
        double v = (double)k / ((double)k * 31.0 / 65536.0 + 1.0);
        *(unsigned short *)MK4_VA(unsigned short, 0x00b0d008u + k * 2) =
            (unsigned short)(int)v;
    }
    for (k = 0; k < 16u; k++) {
        unsigned short *page = (unsigned short *)MK4_VA(unsigned short,
                                  0x01300000u + k * 0x20000u);
        unsigned char scale[32];
        unsigned int L, t;

        for (L = 0; L < 32u; L++)
            scale[L] = (unsigned char)((L * (k + 1)) >> 4);
        for (t = 0; t < 0x8000u; t++)
            page[t] = (unsigned short)(
                        ((unsigned)scale[(t >> 10) & 0x1f] << 10)
                      | ((unsigned)scale[(t >> 5) & 0x1f] << 5)
                      | (unsigned)scale[t & 0x1f]);
        for (t = 0x8000u; t < 0x10000u; t++)
            page[t] = 0;
    }
}

/* The CD-audio disc walk has no Amiga equivalent yet; report the disc present
 * so the FSM does not select the insert-CD dialog. Mirrors the SDL stub. */
void AppInit_Misc8(void)
{
    g_titlePauseGate = 1;
}

unsigned MK4_NativeVideoArenaReserve(void)
{
    /* Same reserve as the SDL backend: framebuffer, texture page, shading
     * LUTs and the arena scratch stack above the original image. */
    return 0x01800000u - 0x00400000u;
}

/* Arm the engine's viewport scratch for the 640x480 RGB555 framebuffer.
 * BeginFrame's renderer hook only returns base/pitch; without this the
 * viewport geometry stays zero and FlushDrawQueue rasterises every record
 * into nothing (queue fills, screen stays black). Same seam the SDL backend
 * uses. */
void MK4_NativeVideoRearmFB(void)
{
    *(int *)MK4_VA(int, 0x00f85b50u) = (int)MK4_VIDEO_FB_VA; /* g_viewportX */
    *(int *)MK4_VA(int, 0x00f85b54u) = MK4_VIDEO_FB_PITCH;   /* g_viewportY */
    *(int *)MK4_VA(int, 0x004ffd44u) = MK4_VIDEO_FB_W;       /* g_viewportW */
    *(int *)MK4_VA(int, 0x004ffd48u) = MK4_VIDEO_FB_H;       /* g_viewportH */
}

/* SW mode 5 BeginFrame: hand the rasterisers a framebuffer inside the arena.
 * Present is still a frontier stub (WP3). */
void Renderer5_BeginFrame_SW_FS_Hi(int flag, int *base, int *pitch, int *unused)
{
    (void)flag;
    /* A GPU backend owns the clear and the texture sync; it still reports
     * the arena framebuffer so the viewport geometry stays the same. */
    if (g_mk4Raster != 0 && g_mk4Raster->begin_frame != 0) {
        g_mk4Raster->begin_frame(base, pitch, unused);
        return;
    }
    memset(MK4_VA(void, MK4_VIDEO_FB_VA), 0,
           (unsigned)(MK4_VIDEO_FB_W * MK4_VIDEO_FB_H * 2));

    if (base != 0)
        *base = (int)MK4_VIDEO_FB_VA;
    if (pitch != 0)
        *pitch = MK4_VIDEO_FB_PITCH;
    if (unused != 0)
        *unused = 0;
}

int MK4_GameInit(int argc, char **argv)
{

    MK4_LOG("game: init");
    /* hotkey.flag next to MK4: log every F-key/ESC shortcut to mk4.log. */
    {
        FILE *hf = fopen("hotkey.flag", "rb");

        g_mk4HotkeyTrace = hf != 0;
        if (hf)
            fclose(hf);
    }
    MK4_LOG("addr: frame=%p geo=%p tex=%p", (void *)MK4_GameFrame,
            (void *)LoadGeoAsset_Textures, (void *)Tex_DecodeRLE16);
    MK4_NativeInstallFaultHandler();
    MK4_LOG("game: fault hook");
    /* WP1.4-safe video init: bases inside the arena + mode 5. WP3 adds the
     * sin/div3/zsort/shading tables and the present path. */
    MK4_NativeVideoInit();
    MK4_LOG("game: video init");

    MK4_EngineStateInit();
    MK4_LOG("game: state done");
    return 0;
}

/* The attract sequencer never schedules the game's own mode-select menu on
 * a plain boot. Port the SDL backend's MK4_MAIN_MENU staging here as the
 * fixed boot path: establish the world root at frame 8, release the one-shot
 * work flags at frame 9, then chain PendingMatch_004a2a80 at frame 40. That
 * controller loads the menu background .geo pair and builds the text nodes
 * through the normal render chain. */
static void menu_boot_schedule(unsigned frame)
{
    static int enabled = -1;
    if (enabled < 0) {
        FILE *f = fopen("menu.flag", "rb");
        enabled = f != 0;
        if (f)
            fclose(f);
    }
    if (!enabled)
        return;
    if (frame == 8) {
        *MK4_VA(unsigned int, 0x543930u) = 1;
        *MK4_VA(unsigned int, 0x543810u) = 1;   /* world re-init */
        *MK4_VA(unsigned int, 0x543814u) = 1;   /* audio publish */
        *MK4_VA(unsigned int, 0x4d50b4u) |= 4u;
    }
    if (frame == 9) {
        *MK4_VA(unsigned int, 0x543810u) = 0;
        *MK4_VA(unsigned int, 0x543814u) = 0;
    }
    if (frame == 40) {
        *MK4_VA(unsigned int, 0x541e6cu) = 0;
        StoreTwoCall(0x4a2a80, 1);
        *MK4_VA(unsigned int, 0x543800u) = 0xffffffffu;
        MK4_LOG("main-menu: controller scheduled at frame %u", frame);
    }
}

/* Diagnostic: with dumpframe.flag present at startup, the arena is written to
 * arena_dump.bin once the frame in that file is reached, and again whenever
 * dumpnow.flag appears next to the binary. tools/amiga/endian/compare_arena.py
 * diffs a dump against the SDL reference. */
static void arena_dump_write(unsigned frame)
{
    FILE *f = fopen("arena_dump.bin", "wb");

    if (f != 0) {
        fwrite(MK4_PTR(0x00400000u), 1, 0xba1000u, f);
        fclose(f);
        MK4_LOG("diag: arena dumped at frame %u", frame);
    }
}

static void arena_dump_tick(unsigned frame)
{
    static int armed = -1;
    static int target = -1;
    FILE *f;

    if (armed < 0) {
        f = fopen("dumpframe.flag", "rb");
        armed = f != 0;
        if (f != 0) {
            if (fscanf(f, "%d", &target) != 1)
                target = -1;
            fclose(f);
        }
    }
    if (!armed)
        return;
    if (target >= 0 && frame == (unsigned)target) {
        target = -1;
        arena_dump_write(frame);
    }
    if ((frame & 31u) == 0u) {
        f = fopen("dumpnow.flag", "rb");
        if (f != 0) {
            fclose(f);
            remove("dumpnow.flag");
            arena_dump_write(frame);
        }
    }
}

void MK4_GameFrame(void)
{
    static int firstFrame = 1;
    static unsigned menuFrame;

    if (menuFrame == 1u) {
        extern void MK4_AmigaInputReleaseAll(void);
        MK4_AmigaInputReleaseAll();
        MK4_LOG("input: held keys released after launch");
    }
    MK4_NativeInputPublish();
    menu_boot_schedule(menuFrame++);
    if (MK4_AmigaSmoke) {
        smoke_frame();
        MK4_VideoSwPresent();
        return;
    }
    if (firstFrame)
        MK4_LOG("frame: first begin");
    MK4_NativeVideoRearmFB();
    MK4_PalFrameBegin();
    MainLoopStep();
    if (firstFrame) {
        MK4_LOG("frame: first done");
        firstFrame = 0;
    }
    MK4_PalFramePresent();
    MK4_AudioFrame();    /* apply the options-menu volumes, as UpdateWindowTitle does */
    { extern void MK4_ConfigTick(void); MK4_ConfigTick(); }
    arena_dump_tick(menuFrame);
    { extern void MK4_RecFrame(unsigned); MK4_RecFrame(menuFrame); }
}

void MK4_GameShutdown(void)
{
    /* AppShutdown tears down DirectSound/MCI/renderer objects the Amiga
     * adapters do not own yet (WP3/WP5); the SDL reference also leaves this
     * weak. Close the archive here so the OS file handle is released. */
    { extern void MK4_ConfigSave(void); MK4_ConfigSave(); }
    Helper_FClose(0);
}
