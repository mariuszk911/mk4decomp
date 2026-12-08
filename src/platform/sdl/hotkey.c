/**
 * Function-key shortcuts of WndProc's WM_KEYDOWN branch (0x004c4b32).
 *
 * The original decodes wParam through a byte table (0x4c5004) and a jump
 * table (0x4c4fdc):
 *
 *   ESC  if g_rendererCheckVal == 0 and g_gameStateResult == 0:
 *        SetRendererMode(4)
 *   F1   if g_rendererCheckVal == 0: GameStateMachine(1)   -> state 5, HELP
 *   F2   if g_rendererCheckVal == 0: GameStateMachine(2)   -> state 6, OPTIONS
 *        (GameStateMachine itself also needs g_gsmFlag)
 *   F4   if g_rendererCheckVal == 0: g_logicStepFlag = 1
 *        (the loading/game tick turns that into GameStateMachine(3) ->
 *        state 7, PAUSE, and GameLogicStep clears it every frame)
 *   F5-F9  SetRendererMode(1..5) in the original. On the ports with the
 *        shared GLES backend, F5/F6 select the GPU (which consumes the
 *        engine's mode-5 SW queue), F7/F9 select fullscreen software and
 *        F8 windowed software, by calling MK4_PalSetRenderMode() directly
 *        (F10 saves a screenshot, F11 toggles fullscreen). Without a GPU backend they remain
 *        ignored: the Win32 renderer init must never run on a port.
 *
 * Note on the symbol: the decompiler names the 0x004b40a0 renderer-mode
 * setter Helper_GSM_PlayMusic. It has nothing to do with audio. The hotkey
 * path deliberately does not call it; F6 goes straight to
 * MK4_PalSetRenderMode().
 */
#include "platform/hotkey.h"
#include "platform/pal.h"
#include "portable/log.h"
#include "portable/mem_model.h"

extern int GameStateMachine(int cmd);           /* 0x004b6340 */

#define g_rendererCheckVal (*MK4_VA(unsigned int, 0x00ab5748u))
#define g_gameStateResult  (*MK4_VA(unsigned int, 0x007af918u))
#define g_logicStepFlag    (*MK4_VA(unsigned int, 0x0054381cu))
#define g_gameState        (*MK4_VA(unsigned int, 0x00ab438cu))
#define g_clampedMode      (*MK4_VA(unsigned int, 0x004f4b38u))

#define VK_ESCAPE 0x1b
#define VK_F1     0x70
#define VK_F2     0x71
#define VK_F4     0x73
#define VK_F5     0x74
#define VK_F6     0x75
#define VK_F7     0x76
#define VK_F8     0x77
#define VK_F9     0x78
#define VK_F10    0x79
#define VK_F11    0x7a
#define VK_F12    0x7b

int g_mk4HotkeyTrace;
volatile unsigned g_mk4FighterDumpReq;

int MK4_HotkeyKeyDown(int vk)
{
    unsigned int gate = g_rendererCheckVal;
    int action = MK4_HOTKEY_GATED;

    switch (vk) {
    case VK_ESCAPE:
        if (gate == 0 && g_gameStateResult == 0) {
            /* Store the mode word directly: 0x4b40a0 is the renderer setter
             * despite its decompiled name, and the port treats mode 4
             * ("windowed S/W") as "keep the current renderer". */
            g_clampedMode = 4;
            action = MK4_HOTKEY_WINDOWED;
        }
        break;
    case VK_F1:
        if (gate == 0) {
            GameStateMachine(1);
            action = MK4_HOTKEY_HELP;
        }
        break;
    case VK_F2:
        if (gate == 0) {
            GameStateMachine(2);
            action = MK4_HOTKEY_OPTIONS;
        }
        break;
    case VK_F4:
        if (gate == 0) {
            g_logicStepFlag = 1;
            action = MK4_HOTKEY_PAUSE;
        }
        break;
#ifdef MK4_HAVE_GLES
    case VK_F5:
    case VK_F6:
        /* The port's GPU backend consumes the engine's mode-5 SW queue. */
        MK4_PalSetRenderMode(2);
        action = MK4_HOTKEY_RENDERER_SET;
        break;
    case VK_F7:                 /* FULLSCREEN S/W */
        MK4_PalSetRenderMode(3);
        action = MK4_HOTKEY_RENDERER_SET;
        break;
    case VK_F8:                 /* software, windowed */
        MK4_PalSetRenderMode(6);
        action = MK4_HOTKEY_RENDERER_SET;
        break;
    case VK_F9:                 /* HIRES S/W, fullscreen */
        MK4_PalSetRenderMode(5);
        action = MK4_HOTKEY_RENDERER_SET;
        break;
    case VK_F11:                /* fullscreen on/off, any renderer */
        MK4_PalToggleFullscreen();
        action = MK4_HOTKEY_RENDERER_SET;
        break;
#endif
    case VK_F10:                /* screenshot, native size, lossless */
        MK4_PalScreenshot();
        action = MK4_HOTKEY_SCREENSHOT;
        break;
    case VK_F12:
        /* Dump the rolling fighter ring (last ~30 s) to /tmp/mk4_fight.log.
         * The SDL frame loop writes it and clears the flag; not tied to the
         * gate, so it works mid-fight. */
        g_mk4FighterDumpReq = 1;
        action = MK4_HOTKEY_FIGHTER_DUMP;
        break;
    default:
        if (vk >= VK_F5 && vk <= VK_F9)
            action = MK4_HOTKEY_RENDERER_IGNORED;
        else
            return MK4_HOTKEY_NONE;
        break;
    }

    if (g_mk4HotkeyTrace)
        MK4_LOG("hotkey: vk 0x%02x gate %u result %u -> action %d, state %u",
                (unsigned)vk, gate, g_gameStateResult, action, g_gameState);
    return action;
}
