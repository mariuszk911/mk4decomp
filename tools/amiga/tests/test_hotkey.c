/* MK4_HotkeyKeyDown host test: the WndProc WM_KEYDOWN shortcuts (0x4c4b32).
 *
 * Checks the key set and the gates read from the EXE: F1 -> command 1,
 * F2 -> command 2, F4 -> pause flag 0x54381c, ESC -> renderer mode word 4 only
 * when 0xab5748 and 0x7af918 are both 0, F5-F9 never touch the game, and
 * every other key (F3, letters) is not a shortcut. */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>

#include "platform/hotkey.h"
#include "portable/mem_model.h"

static int s_shot_calls;
void MK4_PalScreenshot(void) { s_shot_calls++; }

unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

#define ARENA_SIZE      0x00700000u
#define VA_CHECK_VAL    0x00ab5748u
#define VA_STATE_RESULT 0x007af918u
#define VA_LOGIC_STEP   0x0054381cu
#define VA_RENDER_MODE  0x004f4b38u

static int s_gsm_calls, s_gsm_cmd, s_mode_calls, s_log_calls;

int GameStateMachine(int cmd)
{
    s_gsm_calls++;
    s_gsm_cmd = cmd;
    return 0;
}

int Helper_GSM_PlayMusic(int mode)
{
    s_mode_calls++;
    *MK4_VA(unsigned int, VA_RENDER_MODE) = (unsigned int)mode;
    return 4;
}

void MK4_PlatformLog(const char *fmt, ...)
{
    (void)fmt;
    s_log_calls++;
}

static unsigned int *va(unsigned int a) { return MK4_VA(unsigned int, a); }

static void reset(unsigned int gate, unsigned int result)
{
    s_gsm_calls = s_gsm_cmd = s_mode_calls = 0;
    *va(VA_CHECK_VAL) = gate;
    *va(VA_STATE_RESULT) = result;
    *va(VA_LOGIC_STEP) = 0;
    *va(VA_RENDER_MODE) = 0;
}

int main(void)
{
    int vk;

    g_mk4Arena = (unsigned char *)calloc(1, ARENA_SIZE);
    g_mk4ArenaSize = ARENA_SIZE;
    assert(g_mk4Arena != 0);

    /* F1 HELP, F2 OPTIONS: one state-machine command each */
    reset(0, 0);
    assert(MK4_HotkeyKeyDown(0x70) == MK4_HOTKEY_HELP);
    assert(s_gsm_calls == 1 && s_gsm_cmd == 1);
    reset(0, 0);
    assert(MK4_HotkeyKeyDown(0x71) == MK4_HOTKEY_OPTIONS);
    assert(s_gsm_calls == 1 && s_gsm_cmd == 2);

    /* F4 PAUSE: only raises the flag; the game tick sends command 3 */
    reset(0, 0);
    assert(MK4_HotkeyKeyDown(0x73) == MK4_HOTKEY_PAUSE);
    assert(*va(VA_LOGIC_STEP) == 1u && s_gsm_calls == 0);

    /* F1/F2/F4 ignore g_gameStateResult but not the 0xab5748 gate */
    reset(0, 7);
    assert(MK4_HotkeyKeyDown(0x70) == MK4_HOTKEY_HELP);
    for (vk = 0x70; vk <= 0x73; vk++) {
        if (vk == 0x72)
            continue;
        reset(1, 0);
        assert(MK4_HotkeyKeyDown(vk) == MK4_HOTKEY_GATED);
        assert(s_gsm_calls == 0 && *va(VA_LOGIC_STEP) == 0u);
    }

    /* ESC: renderer mode word 4 only when both gates are 0; never a quit.
     * hotkey.c stores the word itself and never calls the renderer setter
     * 0x4b40a0 (decompiled as Helper_GSM_PlayMusic). */
    reset(0, 0);
    assert(MK4_HotkeyKeyDown(0x1b) == MK4_HOTKEY_WINDOWED);
    assert(s_mode_calls == 0 && *va(VA_RENDER_MODE) == 4u);
    reset(1, 0);
    assert(MK4_HotkeyKeyDown(0x1b) == MK4_HOTKEY_GATED && s_mode_calls == 0);
    reset(0, 1);
    assert(MK4_HotkeyKeyDown(0x1b) == MK4_HOTKEY_GATED && s_mode_calls == 0);

    /* F5-F9: recognised, but the Win32 renderer switch never runs */
    for (vk = 0x74; vk <= 0x78; vk++) {
        reset(0, 0);
        assert(MK4_HotkeyKeyDown(vk) == MK4_HOTKEY_RENDERER_IGNORED);
        assert(s_mode_calls == 0 && s_gsm_calls == 0);
    }

    /* F10: screenshot request, never touches the game */
    reset(0, 0);
    s_shot_calls = 0;
    assert(MK4_HotkeyKeyDown(0x79) == MK4_HOTKEY_SCREENSHOT);
    assert(s_shot_calls == 1 && s_gsm_calls == 0 && s_mode_calls == 0);

    /* not shortcuts: F3, F11, Return, letters, arrows (F11 is a shortcut only
     * on GLES builds; F12 is the fighter-ring dump) */
    {
        static const int others[] = { 0x72, 0x7a, 0x0d, 0x41,
                                      0x48, 0x25, 0x28, 0x00, 0xff };
        unsigned i;

        for (i = 0; i < sizeof others / sizeof others[0]; i++) {
            reset(0, 0);
            assert(MK4_HotkeyKeyDown(others[i]) == MK4_HOTKEY_NONE);
            assert(s_gsm_calls == 0 && s_mode_calls == 0);
            assert(*va(VA_LOGIC_STEP) == 0u);
        }
    }

    /* tracing is off unless a backend turns it on */
    assert(s_log_calls == 0);
    g_mk4HotkeyTrace = 1;
    reset(0, 0);
    MK4_HotkeyKeyDown(0x70);
    MK4_HotkeyKeyDown(0x41);
    assert(s_log_calls == 1);

    free(g_mk4Arena);
    return 0;
}
