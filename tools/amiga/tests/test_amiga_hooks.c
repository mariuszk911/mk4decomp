/**
 * Host test for the fork-first Amiga hooks.
 *
 * Exercises the remaining hook (the GEO texture-slot byte fix used by
 * BillboardSheetDualEmit) and the byte-order-neutral MK4_Lo16 /
 * MK4_SetLo16 helpers that replaced the other hooks.
 */
#include <stdio.h>
#include <string.h>

#include "platform/amiga_hooks.h"
#include "portable/mem_model.h"

unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

#define ARENA_BYTES 0x00C00000u + 0x400000u
static unsigned char arena[ARENA_BYTES] __attribute__((aligned(8)));

static int failures;

static void check(int cond, const char *what)
{
    if (!cond) {
        printf("FAIL %s\n", what);
        failures++;
    }
}

static void init_arena(void)
{
    memset(arena, 0, sizeof(arena));
    g_mk4Arena = arena;
    g_mk4ArenaSize = ARENA_BYTES;
}

static unsigned char *va(unsigned v)
{
    return (unsigned char *)MK4_PTR(v);
}




static void test_after_geo_load(void)
{
    unsigned blk = 0x401000u;
    unsigned char *b = va(blk);
    unsigned tex_off = 0x20u;
    unsigned chunk, rec;
    int i;

    /* Header + a two-entry texture chunk (only the slot table matters).
     * The loaded block is native-endian, so use ordinary stores here. */
    memcpy(b, "0.1v", 4);
    *(unsigned int *)(b + 4) = tex_off;
    *(unsigned int *)(b + 8) = 0x40;
    chunk = 4u + tex_off;
    *(unsigned short *)(b + chunk) = 2;
    rec = chunk + 4u;

    /* LoadGeoAsset_Textures writes the slot as a host u16 at rec+0/+2.
     * Simulate the m68k byte layout [hi,lo,hi,lo]. */
    for (i = 0; i < 2; i++) {
        unsigned char *e = b + rec + i * 4u;
        e[0] = 0; e[1] = (unsigned char)(3 + i);
        e[2] = 0; e[3] = (unsigned char)(3 + i);
    }

    g_mk4PlatformHooks->after_geo_load(blk);
    for (i = 0; i < 2; i++) {
        unsigned char *e = b + rec + i * 4u;
        check(e[2] == e[3], "after_geo_load copies low slot byte");
        check(e[2] == (unsigned char)(3 + i), "after_geo_load slot value");
    }
}




static void test_lo16(void)
{
    unsigned int *cell = (unsigned int *)va(0xab4e44u);

    *cell = 0x12345678u;
    check(MK4_Lo16(0xab4e44u) == 0x5678u, "Lo16 reads the low half");
    MK4_SetLo16(0xab4e44u, 0xbeefu);
    check(*cell == 0x1234beefu, "SetLo16 keeps the high half");
}

int main(void)
{
    init_arena();
    MK4_AmigaInstallHooks();
    check(g_mk4PlatformHooks != 0, "hooks installed");
    test_after_geo_load();
    test_lo16();

    if (failures) {
        printf("test_amiga_hooks: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_amiga_hooks OK\n");
    return 0;
}
