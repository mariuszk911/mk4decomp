/* WP1.3 host test: arena file loading, reserve zeroing, and re-init. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "portable/arena.h"

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void write_file(const char *path, const unsigned char *b, unsigned n)
{
    FILE *f = fopen(path, "wb");

    assert(f != 0);
    assert(fwrite(b, 1, n, f) == n);
    fclose(f);
}

/* A minimal PE: headers 0x200 bytes, .text (RVA 0x1000, 0x10 raw bytes),
 * .bss (RVA 0x2000, vsize 0x1800, no raw data). Expected arena: 0x4000
 * bytes, headers at 0, .text at 0x1000, the rest zero. */
static void test_exe_synthetic(void)
{
    static unsigned char exe[0x210];
    const char *path = "build/test/host/arena_probe.exe";
    const unsigned pe = 0x80, sect = pe + 24 + 0xe0;
    unsigned i;

    memset(exe, 0, sizeof exe);
    exe[0] = 'M';
    exe[1] = 'Z';
    put32(exe + 0x3c, pe);
    memcpy(exe + pe, "PE\0\0", 4);
    exe[pe + 6] = 2;                          /* sections */
    exe[pe + 20] = 0xe0;                      /* optional header size */
    put32(exe + pe + 24 + 28, 0x400000u);     /* image base */
    put32(exe + pe + 24 + 60, 0x200u);        /* size of headers */
    memcpy(exe + sect, ".text", 5);
    put32(exe + sect + 8, 0x10u);
    put32(exe + sect + 12, 0x1000u);
    put32(exe + sect + 16, 0x10u);
    put32(exe + sect + 20, 0x200u);
    memcpy(exe + sect + 40, ".bss", 4);
    put32(exe + sect + 40 + 8, 0x1800u);
    put32(exe + sect + 40 + 12, 0x2000u);
    for (i = 0; i < 0x10u; i++)
        exe[0x200 + i] = (unsigned char)(0xa0u + i);
    write_file(path, exe, sizeof exe);

    assert(MK4_ArenaInitFromExeReserve(path, 0x20u));
    assert(g_mk4ArenaSize == 0x4000u + 0x20u);
    assert(memcmp(g_mk4Arena, exe, 0x200) == 0);
    for (i = 0x200; i < 0x1000u; i++)
        assert(g_mk4Arena[i] == 0u);
    assert(memcmp(g_mk4Arena + 0x1000, exe + 0x200, 0x10) == 0);
    for (i = 0x1010u; i < g_mk4ArenaSize; i++)
        assert(g_mk4Arena[i] == 0u);

    /* Wrong image base and a non-PE file are refused; the arena stays. */
    put32(exe + pe + 24 + 28, 0x10000000u);
    write_file(path, exe, sizeof exe);
    assert(!MK4_ArenaInitFromExeReserve(path, 0));
    assert(g_mk4ArenaSize == 0x4000u + 0x20u);
    exe[0] = 'X';
    write_file(path, exe, sizeof exe);
    assert(!MK4_ArenaInitFromExeReserve(path, 0));
    assert(!MK4_ArenaInitFromExeReserve("build/test/host/no_such.exe", 0));
}

/* With the user's game files present, the in-memory image must equal the
 * arena.bin that tools/decomp/extract_arena.py made from the same EXE. */
static void test_exe_real(void)
{
    static const char *bin = "build/data/arena.bin";
    FILE *f = fopen("game/MK4.EXE", "rb");
    unsigned char *from_exe;
    unsigned size;

    if (f == 0)
        return;
    fclose(f);
    f = fopen(bin, "rb");
    if (f == 0)
        return;
    fclose(f);

    assert(MK4_ArenaInitFromExeReserve("game/MK4.EXE", 0));
    size = g_mk4ArenaSize;
    from_exe = (unsigned char *)malloc(size);
    assert(from_exe != 0);
    memcpy(from_exe, g_mk4Arena, size);
    assert(MK4_ArenaInitFromFileReserve(bin, 0));
    assert(g_mk4ArenaSize == size);
    assert(memcmp(g_mk4Arena, from_exe, size) == 0);
    free(from_exe);
    printf("test_arena_io: MK4.EXE image matches %s (%u bytes)\n", bin, size);
}

int main(void)
{
    unsigned char img[16];
    unsigned char img2[4] = {9u, 8u, 7u, 6u};
    FILE *f;
    unsigned i;

    for (i = 0; i < sizeof img; i++)
        img[i] = (unsigned char)(0x40u + i);

    f = fopen("build/test/host/arena_probe.bin", "wb");
    assert(f != 0);
    assert(fwrite(img, 1, sizeof img, f) == sizeof img);
    fclose(f);

    assert(MK4_ArenaInitFromFileReserve("build/test/host/arena_probe.bin", 8));
    assert(g_mk4Arena != 0);
    assert(g_mk4ArenaSize == sizeof img + 8u);
    assert(memcmp(g_mk4Arena, img, sizeof img) == 0);
    for (i = sizeof img; i < g_mk4ArenaSize; i++)
        assert(g_mk4Arena[i] == 0u);

    /* A failed re-init must leave the previous arena intact. */
    {
        unsigned char *keep = g_mk4Arena;
        unsigned keep_size = g_mk4ArenaSize;

        assert(!MK4_ArenaInitFromFileReserve(
            "build/test/host/arena_probe.bin", 0xfffffff0u));
        assert(g_mk4Arena == keep);
        assert(g_mk4ArenaSize == keep_size);
    }

    /* Re-init from a buffer inside the current arena (allocate/copy first). */
    {
        unsigned char expected[4];

        memcpy(expected, g_mk4Arena + 4, sizeof expected);
        assert(MK4_ArenaInitFromMemory(g_mk4Arena + 4, sizeof expected));
        assert(g_mk4ArenaSize == sizeof expected);
        assert(memcmp(g_mk4Arena, expected, sizeof expected) == 0);
    }

    assert(!MK4_ArenaInitFromFileReserve("build/test/host/no_such_arena.bin", 0));
    assert(!MK4_ArenaInitFromMemory(0, 4));
    assert(!MK4_ArenaInitFromMemory(img2, 0));

    test_exe_synthetic();
    test_exe_real();
    return 0;
}
