/* WP2.7 host tests: typed arena fixer + ResetConfigToDefaults output.
 *
 * The fixer is tested at the byte level (the arena must be BE on m68k). The
 * config test uses a HOST-ORDER synthetic arena, which is exactly the state
 * the m68k engine sees after the fixer, and checks the 13-slot key map. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "endian_loader.h"
#include "portable/mem_model.h"

extern void ResetConfigToDefaults(void);

/* Provided from the portable arena seam for the engine twin. */
unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

#define IMAGE_BASE   0x00400000u
#define ARENA_SIZE   0x01000000u
#define ENGINE_ARENA_SIZE 0x00400000u
#define DEFAULTS_VA  0x004f46a0u
#define DEFAULTS_OFF (DEFAULTS_VA - IMAGE_BASE)
#define LIVE_VA      0x00543ab8u
#define LIVE_OFF     (LIVE_VA - IMAGE_BASE)

static void test_fixer_bytes(void)
{
    unsigned char *arena = (unsigned char *)malloc(ARENA_SIZE);
    u32 vals[26];
    unsigned i;

    assert(arena != 0);
    memset(arena, 0xaa, ARENA_SIZE);

    for (i = 0; i < 26; i++) {
        vals[i] = 0x11223344u + i * 0x01010101u;
        MK4_WriteLE32(arena + DEFAULTS_OFF + i * 4u, vals[i]);
    }
    memcpy(arena + DEFAULTS_OFF + 26u * 4u, "NOT-SWAPPED", 12);
    /* First stage effect record {s16 sound 0x262, s16 level 100}: swapped
     * as two halfwords, not as one u32 (which would trade the two fields). */
    MK4_WriteLE16(arena + (0x004f7dc0u - IMAGE_BASE), 0x0262u);
    MK4_WriteLE16(arena + (0x004f7dc2u - IMAGE_BASE), 0x0064u);
    /* Scene sound tags are u16 all the way through their tables. These
     * neighbours sat inside stretches the width trace had typed as u32. */
    MK4_WriteLE16(arena + (0x004ec7ccu - IMAGE_BASE), 630u);   /* g_walkTagTable[22] */
    MK4_WriteLE16(arena + (0x004ec7ceu - IMAGE_BASE), 230u);
    MK4_WriteLE16(arena + (0x004ef99cu - IMAGE_BASE), 5035u);  /* g_eventTbl_50[2] */
    MK4_WriteLE16(arena + (0x004ef99eu - IMAGE_BASE), 180u);
    MK4_WriteLE16(arena + (0x004efa34u - IMAGE_BASE), 300u);   /* g_eventTbl_112[26] */
    MK4_WriteLE16(arena + (0x004efa36u - IMAGE_BASE), 145u);
    /* A count-prefixed tag list after g_eventTbl_19 (never swapped before). */
    MK4_WriteLE16(arena + (0x004efb88u - IMAGE_BASE), 0x1234u);
    /* Scene-tag cells and the count-prefixed tag lists before 0x4ef998: u32
     * on x86, read both as words and as dwords, so swapped as u16 halves.
     * The trace had typed 0x4e27c0/0x4e2840 as u32 (tag 0 on BE) and left
     * most list cells unswapped. Values from MK4.EXE. */
    MK4_WriteLE32(arena + (0x004e27c0u - IMAGE_BASE), 0x0bb8u);
    MK4_WriteLE32(arena + (0x004e2840u - IMAGE_BASE), 0x0d20u);
    MK4_WriteLE32(arena + (0x004e2900u - IMAGE_BASE), 0x02a8u);
    MK4_WriteLE32(arena + (0x004ef810u - IMAGE_BASE), 5u);      /* first list */
    MK4_WriteLE32(arena + (0x004ef814u - IMAGE_BASE), 0x02f8u);
    MK4_WriteLE32(arena + (0x004ef838u - IMAGE_BASE), 6u);      /* count */
    MK4_WriteLE32(arena + (0x004ef83cu - IMAGE_BASE), 0x01e5u);
    MK4_WriteLE32(arena + (0x004ef948u - IMAGE_BASE), 13u);     /* count */
    MK4_WriteLE32(arena + (0x004ef994u - IMAGE_BASE), 0x0281u); /* last cell */
    /* ...the pointer right after g_walkTagTable stays a u32, and the byte
     * data right after the tag lists is not touched. */
    MK4_WriteLE32(arena + (0x004ec890u - IMAGE_BASE), 0x004755d0u);
    arena[0x004efd00u - IMAGE_BASE] = 0x00u;
    arena[0x004efd01u - IMAGE_BASE] = 0x02u;

    assert(MK4_BE_Arena(arena, ARENA_SIZE) == 1);
    assert(MK4_ReadBE16(arena + (0x004f7dc0u - IMAGE_BASE)) == 0x0262u);
    assert(MK4_ReadBE16(arena + (0x004f7dc2u - IMAGE_BASE)) == 0x0064u);
    assert(MK4_ReadBE16(arena + (0x004ec7ccu - IMAGE_BASE)) == 630u);
    assert(MK4_ReadBE16(arena + (0x004ec7ceu - IMAGE_BASE)) == 230u);
    assert(MK4_ReadBE16(arena + (0x004ef99cu - IMAGE_BASE)) == 5035u);
    assert(MK4_ReadBE16(arena + (0x004ef99eu - IMAGE_BASE)) == 180u);
    assert(MK4_ReadBE16(arena + (0x004efa34u - IMAGE_BASE)) == 300u);
    assert(MK4_ReadBE16(arena + (0x004efa36u - IMAGE_BASE)) == 145u);
    assert(MK4_ReadBE32(arena + (0x004ec890u - IMAGE_BASE)) == 0x004755d0u);
    assert(MK4_ReadBE16(arena + (0x004efb88u - IMAGE_BASE)) == 0x1234u);
    /* u16 halves: low half first, so cell[0] | cell[1] << 16 is the dword. */
    assert(MK4_ReadBE16(arena + (0x004e27c0u - IMAGE_BASE)) == 0x0bb8u);
    assert(MK4_ReadBE16(arena + (0x004e27c2u - IMAGE_BASE)) == 0u);
    assert(MK4_ReadBE16(arena + (0x004e2840u - IMAGE_BASE)) == 0x0d20u);
    assert(MK4_ReadBE16(arena + (0x004e2900u - IMAGE_BASE)) == 0x02a8u);
    assert(MK4_ReadBE16(arena + (0x004ef810u - IMAGE_BASE)) == 5u);
    assert(MK4_ReadBE16(arena + (0x004ef812u - IMAGE_BASE)) == 0u);
    assert(MK4_ReadBE16(arena + (0x004ef814u - IMAGE_BASE)) == 0x02f8u);
    assert(MK4_ReadBE16(arena + (0x004ef838u - IMAGE_BASE)) == 6u);
    assert(MK4_ReadBE16(arena + (0x004ef83au - IMAGE_BASE)) == 0u);
    assert(MK4_ReadBE16(arena + (0x004ef83cu - IMAGE_BASE)) == 0x01e5u);
    assert(MK4_ReadBE16(arena + (0x004ef948u - IMAGE_BASE)) == 13u);
    assert(MK4_ReadBE16(arena + (0x004ef994u - IMAGE_BASE)) == 0x0281u);
    assert(arena[0x004efd00u - IMAGE_BASE] == 0x00u);
    assert(arena[0x004efd01u - IMAGE_BASE] == 0x02u);

    for (i = 0; i < 26; i++) {
        u8 *p = arena + DEFAULTS_OFF + i * 4u;

        assert(MK4_ReadBE32(p) == vals[i]);
        assert(p[0] == (u8)(vals[i] >> 24));
        assert(p[1] == (u8)(vals[i] >> 16));
        assert(p[2] == (u8)(vals[i] >> 8));
        assert(p[3] == (u8)vals[i]);
    }
    /* Byte data must not be touched. */
    assert(memcmp(arena + DEFAULTS_OFF + 26u * 4u, "NOT-SWAPPED", 12) == 0);

    /* A truncated arena skips the fixup instead of overrunning it. */
    {
        u8 before[4];

        memcpy(before, arena + DEFAULTS_OFF, 4);
        assert(MK4_BE_Arena(arena, DEFAULTS_OFF + 4u) == 0);
        assert(memcmp(before, arena + DEFAULTS_OFF, 4) == 0);
    }

    assert(MK4_BE_Arena(0, ARENA_SIZE) == 0);    /* invalid input */
    free(arena);
}

static void test_reset_config(void)
{
    unsigned char *arena = (unsigned char *)calloc(1, ENGINE_ARENA_SIZE);
    u32 vals[26];
    unsigned i;

    assert(arena != 0);
    g_mk4Arena = arena;
    g_mk4ArenaSize = ENGINE_ARENA_SIZE;

    /* Post-fixer state on m68k: host-order dwords. */
    for (i = 0; i < 26; i++) {
        vals[i] = 0x1000u + i;
        MK4_WriteHost32(arena + DEFAULTS_OFF + i * 4u, vals[i]);
    }

    ResetConfigToDefaults();

    for (i = 0; i < 13; i++) {
        assert(MK4_ReadHost32(arena + LIVE_OFF + i * 8u) == vals[i * 2u]);
        assert(MK4_ReadHost32(arena + LIVE_OFF + i * 8u + 4u) == vals[i * 2u + 1u]);
    }
    /* A couple of the stamped constants and the empty joystick slots. */
    assert(MK4_ReadHost32(arena + (0x00543a88u - IMAGE_BASE)) == 0x64u);
    assert(MK4_ReadHost32(arena + (0x00543a90u - IMAGE_BASE)) == 0x64u);
    assert((s32)MK4_ReadHost32(arena + (0x00543b68u - IMAGE_BASE)) == -1);
    assert((s32)MK4_ReadHost32(arena + (0x00543b6cu - IMAGE_BASE)) == -1);

    free(arena);
    g_mk4Arena = 0;
    g_mk4ArenaSize = 0;
}

int main(void)
{
    test_fixer_bytes();
    test_reset_config();
    return 0;
}
