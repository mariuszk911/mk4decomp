/* WP1.5 host test: rawkey -> VK, held table, publish bytes, edge directions. */
#include <assert.h>
#include <stdlib.h>

#include "portable/mem_model.h"

unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

void MK4_AmigaInputRawKey(unsigned code, int pressed);
int Input_GetAsyncKey(int vk);
int MK4_MapVirtualKeyChar(int vk);
void MK4_NativeInputPublish(void);
void MK4_AmigaInputReleaseAll(void);
unsigned MK4_AmigaRawKeyVk(unsigned code);

static int key(int vk)
{
    return Input_GetAsyncKey(vk);
}

int main(void)
{
    unsigned i;

    g_mk4Arena = (unsigned char *)calloc(1, 0x400000u);
    assert(g_mk4Arena != 0);
    g_mk4ArenaSize = 0x400000u;

    /* Rawkey mapping: arrows, W A S Z, esc/return/space, F1, digits. */
    MK4_AmigaInputRawKey(0x4cu, 1); assert(key(0x26));
    MK4_AmigaInputRawKey(0x4cu, 0); assert(!key(0x26));
    MK4_AmigaInputRawKey(0x4du, 1); assert(key(0x28));
    MK4_AmigaInputRawKey(0x4du, 0);
    MK4_AmigaInputRawKey(0x4eu, 1); assert(key(0x27));
    MK4_AmigaInputRawKey(0x4eu, 0);
    MK4_AmigaInputRawKey(0x4fu, 1); assert(key(0x25));
    MK4_AmigaInputRawKey(0x4fu, 0);

    MK4_AmigaInputRawKey(0x11u, 1); assert(key(0x57));  /* W */
    MK4_AmigaInputRawKey(0x11u, 0);
    MK4_AmigaInputRawKey(0x20u, 1); assert(key(0x41));  /* A */
    MK4_AmigaInputRawKey(0x20u, 0);
    MK4_AmigaInputRawKey(0x21u, 1); assert(key(0x53));  /* S */
    MK4_AmigaInputRawKey(0x21u, 0);
    MK4_AmigaInputRawKey(0x31u, 1); assert(key(0x5a));  /* Z */
    MK4_AmigaInputRawKey(0x31u, 0);

    MK4_AmigaInputRawKey(0x45u, 1); assert(key(0x1b));
    MK4_AmigaInputRawKey(0x45u, 0);
    MK4_AmigaInputRawKey(0x44u, 1); assert(key(0x0d));
    MK4_AmigaInputRawKey(0x44u, 0);
    MK4_AmigaInputRawKey(0x40u, 1); assert(key(0x20));
    MK4_AmigaInputRawKey(0x40u, 0);
    MK4_AmigaInputRawKey(0x50u, 1); assert(key(0x70));
    MK4_AmigaInputRawKey(0x50u, 0);
    /* the pump's key-down lookup: F1/F2/F4, Esc; Help (0x5f) and
     * out-of-range codes are unbound */
    assert(MK4_AmigaRawKeyVk(0x50u) == 0x70u);
    assert(MK4_AmigaRawKeyVk(0x51u) == 0x71u);
    assert(MK4_AmigaRawKeyVk(0x53u) == 0x73u);
    assert(MK4_AmigaRawKeyVk(0x45u) == 0x1bu);
    assert(MK4_AmigaRawKeyVk(0x5fu) == 0u);
    assert(MK4_AmigaRawKeyVk(0xd0u) == 0u);
    MK4_AmigaInputRawKey(0x01u, 1); assert(key(0x31));
    MK4_AmigaInputRawKey(0x01u, 0);
    MK4_AmigaInputRawKey(0x0au, 1); assert(key(0x30));
    MK4_AmigaInputRawKey(0x0au, 0);

    /* Numeric keypad (default P2 action bindings). */
    MK4_AmigaInputRawKey(0x0fu, 1); assert(key(0x60));
    MK4_AmigaInputRawKey(0x0fu, 0);
    MK4_AmigaInputRawKey(0x1du, 1); assert(key(0x61));
    MK4_AmigaInputRawKey(0x1du, 0);
    MK4_AmigaInputRawKey(0x2eu, 1); assert(key(0x65));
    MK4_AmigaInputRawKey(0x2eu, 0);
    MK4_AmigaInputRawKey(0x3fu, 1); assert(key(0x69));
    MK4_AmigaInputRawKey(0x3fu, 0);
    MK4_AmigaInputRawKey(0x3cu, 1); assert(key(0x6e));
    MK4_AmigaInputRawKey(0x3cu, 0);
    MK4_AmigaInputRawKey(0x43u, 1); assert(key(0x0d));
    MK4_AmigaInputRawKey(0x43u, 0);

    /* Two rawkeys sharing one VK: releasing one must not clear it. */
    MK4_AmigaInputRawKey(0x60u, 1); assert(key(0x10));
    MK4_AmigaInputRawKey(0x61u, 1); assert(key(0x10));
    MK4_AmigaInputRawKey(0x60u, 0); assert(key(0x10));
    MK4_AmigaInputRawKey(0x61u, 0); assert(!key(0x10));
    MK4_AmigaInputRawKey(0x64u, 1); assert(key(0x12));
    MK4_AmigaInputRawKey(0x65u, 1); assert(key(0x12));
    MK4_AmigaInputRawKey(0x64u, 0); assert(key(0x12));
    MK4_AmigaInputRawKey(0x65u, 0); assert(!key(0x12));

    /* Minimal bindings: P1/P2 up, P1 action A, P2 action B. */
    for (i = 0; i < 13u * 2u * 4u; i++)
        *MK4_VA(int, 0x543ab8u + i) = 0;
    *MK4_VA(int, 0x543ab8u + 0u * 8u) = 0x26;
    *MK4_VA(int, 0x543ab8u + 0u * 8u + 4u) = 0x57;
    *MK4_VA(int, 0x543ab8u + 4u * 8u) = 0x41;
    *MK4_VA(int, 0x543ab8u + 4u * 8u + 4u) = 0x42;

    MK4_NativeInputPublish();
    assert(*MK4_VA(unsigned char, 0x4d50bbu) == 0u);
    assert(*MK4_VA(unsigned int, 0x543370u) == 0xffffffffu);
    assert(*MK4_VA(unsigned int, 0x4d50b4u) == 0u);
    assert(*MK4_VA(unsigned int, 0x54336cu) == 0xffffffffu);

    /* Direction: edge on the first frame, then clear while held. */
    MK4_AmigaInputRawKey(0x4cu, 1);
    MK4_NativeInputPublish();
    assert((*MK4_VA(unsigned int, 0x4d50b4u) & 0x0001u) != 0u);
    assert((*MK4_VA(unsigned int, 0x54336cu) & 0x0001u) == 0u);
    /* Directions must not set the "a button is down" bytes. */
    assert(*MK4_VA(unsigned char, 0x4d50bbu) == 0u);
    assert(*MK4_VA(unsigned int, 0x543370u) == 0xffffffffu);
    MK4_NativeInputPublish();
    assert((*MK4_VA(unsigned int, 0x4d50b4u) & 0x0001u) == 0u);
    MK4_AmigaInputRawKey(0x4cu, 0);
    MK4_NativeInputPublish();

    /* P2 directions use their own bindings (bits 8..11). */
    MK4_AmigaInputRawKey(0x11u, 1);   /* W -> P2 up */
    MK4_NativeInputPublish();
    assert((*MK4_VA(unsigned int, 0x4d50b4u) & 0x0100u) != 0u);
    assert((*MK4_VA(unsigned int, 0x4d50b4u) & 0x0001u) == 0u);
    assert(*MK4_VA(unsigned char, 0x4d50bbu) == 0u);
    MK4_AmigaInputRawKey(0x11u, 0);
    MK4_NativeInputPublish();

    /* P1 action A -> pad bit 0 / active-low source bit 0. */
    MK4_AmigaInputRawKey(0x20u, 1);
    MK4_NativeInputPublish();
    assert(*MK4_VA(unsigned char, 0x4d50bbu) == 0x01u);
    assert(*MK4_VA(unsigned int, 0x543370u) == 0xfffffffeu);
    MK4_AmigaInputRawKey(0x20u, 0);
    MK4_NativeInputPublish();
    assert(*MK4_VA(unsigned char, 0x4d50bbu) == 0u);
    assert(*MK4_VA(unsigned int, 0x543370u) == 0xffffffffu);

    /* P2 action B -> pad bit 4 / source bit 4. */
    MK4_AmigaInputRawKey(0x35u, 1);   /* B */
    MK4_NativeInputPublish();
    assert(*MK4_VA(unsigned char, 0x4d50bbu) == 0x10u);
    assert(*MK4_VA(unsigned int, 0x543370u) == 0xffffffefu);
    MK4_AmigaInputRawKey(0x35u, 0);
    MK4_NativeInputPublish();

    /* Focus loss clears every held key. */
    MK4_AmigaInputRawKey(0x20u, 1);
    assert(key(0x41));
    MK4_AmigaInputReleaseAll();
    assert(!key(0x41));
    assert(!key(0x10));
    MK4_NativeInputPublish();

    assert(MK4_MapVirtualKeyChar(0x41) == 'A');
    assert(MK4_MapVirtualKeyChar(0x31) == '1');
    assert(MK4_MapVirtualKeyChar(0x20) == ' ');
    assert(MK4_MapVirtualKeyChar(0x70) == 0);
    return 0;
}
