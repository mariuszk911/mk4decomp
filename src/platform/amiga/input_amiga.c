/**
 * Amiga keyboard adapter (WP1.5).
 *
 * Intuition delivers IDCMP_RAWKEY with the 7-bit Amiga rawkey in the low
 * bits and IECODE_UP_PREFIX (0x80) marking a release. The engine polls
 * Windows virtual keys through Input_GetAsyncKey, so we keep a held table
 * indexed by VK and translate rawkeys on the way in.
 *
 * MK4_NativeInputPublish is the port of the SDL backend's publish logic: the
 * game's own key map at 0x543ab8 (13 slots x 2 players, filled by
 * ResetConfigToDefaults) is the single source of truth, so a rebind moves
 * both the menu navigation and the published bytes.
 */
/* The publish/key-map logic intentionally mirrors
 * src/platform/sdl/engine_input.c (the frozen reference backend); keep the
 * two in sync when the publish bytes or action-slot rules change. */
#include <string.h>

#include "types.h"
#include "portable/mem_model.h"

#define KEYBIND_BASE 0x00543ab8u

static unsigned char s_held[256];
static unsigned char s_raw_held[128];
static unsigned char s_vk_count[256];
static unsigned char s_raw_vk[256];
static int s_map_ready;

/* Amiga rawkey codes (devices/keymap.h is not present in this NDK). */
#define RK_UP       0x4cu
#define RK_DOWN     0x4du
#define RK_RIGHT    0x4eu
#define RK_LEFT     0x4fu
#define RK_ESC      0x45u
#define RK_RETURN   0x44u
#define RK_SPACE    0x40u
#define RK_BACK     0x41u
#define RK_TAB      0x42u
#define RK_LSHIFT   0x60u
#define RK_RSHIFT   0x61u
#define RK_CTRL     0x63u
#define RK_LALT     0x64u
#define RK_RALT     0x65u
#define RK_DELETE   0x46u
#define RK_INSERT   0x47u

static void input_map_init(void)
{
    static const unsigned char qwerty[10] =
        { 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P' };
    static const unsigned char asdf[9] =
        { 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L' };
    static const unsigned char zxcv[7] =
        { 'Z', 'X', 'C', 'V', 'B', 'N', 'M' };
    static const struct { unsigned char raw, vk; } special[] = {
        { RK_ESC, 0x1b }, { RK_RETURN, 0x0d }, { RK_SPACE, 0x20 },
        { RK_BACK, 0x08 }, { RK_TAB, 0x09 },
        { RK_UP, 0x26 }, { RK_DOWN, 0x28 },
        { RK_RIGHT, 0x27 }, { RK_LEFT, 0x25 },
        { RK_LSHIFT, 0x10 }, { RK_RSHIFT, 0x10 },
        { RK_CTRL, 0x11 }, { RK_LALT, 0x12 }, { RK_RALT, 0x12 },
        { RK_DELETE, 0x2e }, { RK_INSERT, 0x2d },
        /* Numeric keypad: the game's default P2 action slots use
         * VK_NUMPAD0..9, so these are required for the default 2P map. */
        { 0x0f, 0x60 }, { 0x1d, 0x61 }, { 0x1e, 0x62 }, { 0x1f, 0x63 },
        { 0x2d, 0x64 }, { 0x2e, 0x65 }, { 0x2f, 0x66 },
        { 0x3d, 0x67 }, { 0x3e, 0x68 }, { 0x3f, 0x69 },
        { 0x3c, 0x6e },                         /* keypad decimal */
        { 0x43, 0x0d },                         /* keypad enter */
    };
    unsigned i;

    if (s_map_ready)
        return;
    s_map_ready = 1;

    for (i = 0; i < 10u; i++)
        s_raw_vk[0x01u + i] = (unsigned char)(i == 9u ? '0' : '1' + i);
    for (i = 0; i < 10u; i++)
        s_raw_vk[0x10u + i] = qwerty[i];
    for (i = 0; i < 9u; i++)
        s_raw_vk[0x20u + i] = asdf[i];
    for (i = 0; i < 7u; i++)
        s_raw_vk[0x31u + i] = zxcv[i];
    for (i = 0; i < 10u; i++)
        s_raw_vk[0x50u + i] = (unsigned char)(0x70u + i);

    for (i = 0; i < sizeof special / sizeof special[0]; i++)
        s_raw_vk[special[i].raw] = special[i].vk;
}

void MK4_AmigaInputRawKey(unsigned code, int pressed)
{
    unsigned vk;

    input_map_init();
    if (code > 0x7fu)
        return;
    vk = s_raw_vk[code];
    if (vk == 0u)
        return;

    /* LShift/RShift (and LAlt/RAlt) share one VK; count the rawkeys so
     * releasing one does not report the VK up while the other is held. */
    if (pressed) {
        if (!s_raw_held[code]) {
            s_raw_held[code] = 1u;
            if (s_vk_count[vk] != 255u)
                s_vk_count[vk]++;
        }
    } else {
        if (s_raw_held[code]) {
            s_raw_held[code] = 0u;
            if (s_vk_count[vk] != 0u)
                s_vk_count[vk]--;
        }
    }
    s_held[vk] = s_vk_count[vk] != 0u;
}

/* Win32 virtual key for an Amiga rawkey (0 = unbound), so the pump can hand
 * key-downs to the WndProc shortcuts without this file calling the engine. */
unsigned MK4_AmigaRawKeyVk(unsigned code)
{
    input_map_init();
    if (code > 0x7fu)
        return 0u;
    return s_raw_vk[code];
}

void MK4_AmigaInputReleaseAll(void)
{
    memset(s_held, 0, sizeof s_held);
    memset(s_raw_held, 0, sizeof s_raw_held);
    memset(s_vk_count, 0, sizeof s_vk_count);
}

int Input_GetAsyncKey(int vk)
{
    if (vk < 0 || vk > 255)
        return 0;
    return s_held[vk] != 0u;
}

/* MapVirtualKeyA(vk, MAPVK_VK_TO_CHAR) for AppInit_Misc1's key labels. */
int MK4_MapVirtualKeyChar(int vk)
{
    if (vk >= 0x30 && vk <= 0x39)
        return vk;
    if (vk >= 0x41 && vk <= 0x5a)
        return vk;
    if (vk >= 0x60 && vk <= 0x69)
        return vk - 0x60 + '0';
    switch (vk) {
    case 0x20: return ' ';
    case 0x6a: return '*';
    case 0x6b: return '+';
    case 0x6d: return '-';
    case 0x6e: return '.';
    case 0x6f: return '/';
    case 0xba: return ';';
    case 0xbb: return '=';
    case 0xbc: return ',';
    case 0xbd: return '-';
    case 0xbe: return '.';
    case 0xbf: return '/';
    case 0xc0: return '`';
    case 0xdb: return '[';
    case 0xdc: return '\\';
    case 0xdd: return ']';
    case 0xde: return '\'';
    default:   return 0;
    }
}

void MK4_NativeInputPublish(void)
{
    unsigned int player, b;
    unsigned char pad = 0;
    static unsigned int held_dirs;

    /* ACTION slots only: 4..12 (kicks, punches, block, step in/out, run,
     * start). Slots 0..3 are directions and must not read as "button down"
     * to the menu's InputPollFlagBitsHalf confirm path. */
    for (player = 0; player < 2u; player++) {
        for (b = 4; b < 13u; b++) {
            int vk = *MK4_VA(int, KEYBIND_BASE + b * 8u + player * 4u);

            if (vk == 0 || !Input_GetAsyncKey(vk))
                continue;
            pad |= player ? 0x10u : 0x01u;
            break;
        }
    }

    /* The low byte of the u32 cell, where the engine's byte reads look. */
    *MK4_VA(unsigned char, 0x004d50bbu) = pad;

    /* Active-low source for GameTick's triplet derivation. */
    {
        unsigned int src = 0xffffffffu;

        if (pad & 0x01u)
            src &= ~0x01u;
        if (pad & 0x10u)
            src &= ~0x10u;
        *MK4_VA(unsigned int, 0x00543370u) = src;
    }

    /* Direction word: bit 0 up, 1 down, 2 left, 3 right for P1; bits 8..11
     * for P2. Edge-triggered for one menu move per press. */
    {
        unsigned int now = 0;

        for (player = 0; player < 2u; player++) {
            for (b = 0; b < 4u; b++) {
                int vk = *MK4_VA(int, KEYBIND_BASE + b * 8u + player * 4u);

                if (vk != 0 && Input_GetAsyncKey(vk))
                    now |= 1u << (b + player * 8u);
            }
        }

        *MK4_VA(unsigned int, 0x004d50b4u) =
            (*MK4_VA(unsigned int, 0x004d50b4u) & ~0x0f0fu) | (now & ~held_dirs);
        held_dirs = now;
        *MK4_VA(unsigned int, 0x0054336cu) = ~now;
    }
}
