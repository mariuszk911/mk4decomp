/**
 * Function-key shortcuts of the original window procedure, for the ports.
 *
 * The PC game opens HELP (F1), OPTIONS (F2) and PAUSE (F4) from WndProc's
 * WM_KEYDOWN branch (0x004c4b32), not from game code. The ports have no
 * WndProc, so each backend calls MK4_HotkeyKeyDown from its own key-down
 * event, in the main task, between frames. Never call it from an interrupt.
 *
 * Shared by the SDL and Amiga backends; the matching build never sees it.
 */
#ifndef MK4_PLATFORM_HOTKEY_H
#define MK4_PLATFORM_HOTKEY_H

/* What MK4_HotkeyKeyDown did with a key. */
enum {
    MK4_HOTKEY_NONE = 0,        /* not a shortcut key */
    MK4_HOTKEY_GATED,           /* shortcut key, but its gate was closed */
    MK4_HOTKEY_HELP,            /* F1: GameStateMachine(1) */
    MK4_HOTKEY_OPTIONS,         /* F2: GameStateMachine(2) */
    MK4_HOTKEY_PAUSE,           /* F4: pause request flag raised */
    MK4_HOTKEY_WINDOWED,        /* ESC at the title: renderer mode 4 */
    MK4_HOTKEY_RENDERER_SET,    /* F5/F6 GPU, F7-F9 software (GLES ports) */
    MK4_HOTKEY_RENDERER_IGNORED,/* F5-F9 on builds without a GPU backend */
    MK4_HOTKEY_FIGHTER_DUMP,    /* F12: dump the rolling fighter ring */
    MK4_HOTKEY_SCREENSHOT       /* F10: save ./screenshots/mk4_<n>_<gl|sw>.png */
};

/* Set by F12; the SDL frame loop writes the rolling fighter log and clears it. */
extern volatile unsigned g_mk4FighterDumpReq;

/* Handle one key-down of Win32 virtual key `vk` the way WndProc does.
 * Returns one of the MK4_HOTKEY_* values. */
int MK4_HotkeyKeyDown(int vk);

/* Nonzero: log every shortcut key with its gate and the resulting state.
 * SDL sets it from MK4_HOTKEY_TRACE, the Amiga from hotkey.flag. */
extern int g_mk4HotkeyTrace;

#endif /* MK4_PLATFORM_HOTKEY_H */
