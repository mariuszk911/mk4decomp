/**
 * Arena loader - see include/portable/arena.h.
 *
 * Portable / WASM only (compiled under -DNON_MATCHING). Not part of the
 * matching build (the matching binary keeps the original flat VA layout
 * via the linker, so it never touches the arena) - under matching this
 * whole TU is empty.
 */
#ifdef NON_MATCHING

#include "portable/arena.h"
#include "portable/mem_model.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef TARGET_AMIGA
/* AmigaOS: the arena is ~12 MB and must come from Fast RAM, not the default
 * malloc pool. The platform layer allocates with AllocMem(MEMF_CLEAR). */
extern void *MK4_AmigaArenaAlloc(unsigned size);
extern void MK4_AmigaArenaFree(void *p, unsigned size);
/* libnix's fread moved the 12 MB image at ~1.2 MB/s (10 s of a grey screen
 * on a PiStorm); dos.library Read() in large blocks runs at disk speed. */
extern int MK4_AmigaReadFile(const char *path, void *dst, unsigned size);
#define MK4_ARENA_ALLOC(sz) MK4_AmigaArenaAlloc((unsigned)(sz))
#define MK4_ARENA_FREE(p, sz) MK4_AmigaArenaFree((p), (unsigned)(sz))
#define MK4_ARENA_READ(dst, n, f, path) MK4_AmigaReadFile((path), (dst), (unsigned)(n))
#else
#define MK4_ARENA_READ(dst, n, f, path) (fread((dst), 1, (size_t)(n), (f)) == (size_t)(n))
#define MK4_ARENA_ALLOC(sz) calloc(1, (sz))
#define MK4_ARENA_FREE(p, sz) free(p)
#endif

unsigned char *g_mk4Arena     = 0;
unsigned int   g_mk4ArenaSize = 0;
/* frame counter, published for diagnostics that must correlate across TUs */
unsigned int   g_mk4FrameNo = 0;

static void arena_release(void)
{
    if (g_mk4Arena != 0) {
        MK4_ARENA_FREE(g_mk4Arena, g_mk4ArenaSize);
        g_mk4Arena = 0;
        g_mk4ArenaSize = 0;
    }
}

int MK4_ArenaInitFromMemory(const void *image, unsigned size)
{
    unsigned char *new_arena;

    if (image == 0 || size == 0)
        return 0;

    /* Allocate/copy first: `image` may alias the current arena, and a failed
     * allocation must leave the previous arena usable. */
    new_arena = (unsigned char *)MK4_ARENA_ALLOC(size);
    if (new_arena == 0)
        return 0;
    memcpy(new_arena, image, size);

    arena_release();
    g_mk4Arena = new_arena;
    g_mk4ArenaSize = size;
    return 1;
}

int MK4_ArenaInitFromFileReserve(const char *path, unsigned extra)
{
    FILE *f;
    long n;
    unsigned long long total;
    unsigned char *new_arena;

    f = fopen(path, "rb");
    if (f == 0)
        return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) {
        fclose(f);
        return 0;
    }

    /* 64-bit so the guard also works where long is 32-bit (m68k). */
    total = (unsigned long long)(unsigned long)n +
            (unsigned long long)extra;
    if (total > 0xffffffffull) {
        fclose(f);
        return 0;
    }

    new_arena = (unsigned char *)MK4_ARENA_ALLOC((unsigned)total);
    if (new_arena == 0) {
        fclose(f);
        return 0;
    }

    if (!MK4_ARENA_READ(new_arena, n, f, path)) {
        MK4_ARENA_FREE(new_arena, (unsigned)total);
        fclose(f);
        return 0;
    }
    fclose(f);

    arena_release();
    g_mk4Arena = new_arena;
    g_mk4ArenaSize = (unsigned)total;
    return 1;
}

int MK4_ArenaInitFromFile(const char *path)
{
    return MK4_ArenaInitFromFileReserve(path, 0);
}

/* Little-endian field reads from the PE file (any host byte order). */
static unsigned pe_u16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned pe_u32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

/* The image tools/decomp/extract_arena.py writes as arena.bin: headers at
 * RVA 0, each section's raw data at its RVA, the rest zero, page-rounded.
 * Data past the end of the file or the image is clamped (the Python slice
 * would grow the blob); for the real MK4.EXE both give identical bytes. */
static int arena_from_pe(const unsigned char *exe, unsigned n, unsigned extra)
{
    unsigned pe, nsec, sect, headers, image_end, size, i;
    unsigned long long total;
    unsigned char *new_arena;

    if (n < 0x40u || exe[0] != 'M' || exe[1] != 'Z')
        return 0;
    pe = pe_u32(exe + 0x3c);
    if (pe > n || n - pe < 24u + 64u ||
        memcmp(exe + pe, "PE\0\0", 4) != 0)
        return 0;
    nsec = pe_u16(exe + pe + 6);
    sect = pe + 24u + pe_u16(exe + pe + 20);
    if (pe_u32(exe + pe + 24 + 28) != MK4_ORIG_IMAGE_BASE ||
        nsec == 0 || sect > n || (n - sect) / 40u < nsec)
        return 0;
    headers = pe_u32(exe + pe + 24 + 60);

    image_end = 0;
    for (i = 0; i < nsec; i++) {
        const unsigned char *s = exe + sect + i * 40u;
        unsigned vsize = pe_u32(s + 8), vaddr = pe_u32(s + 12);

        if (vaddr > 0x10000000u || vsize > 0x10000000u)
            return 0;
        if (vaddr + vsize > image_end)
            image_end = vaddr + vsize;
    }
    size = (image_end + 0xfffu) & ~0xfffu;
    if (headers > size || headers > n)
        return 0;
    total = (unsigned long long)size + (unsigned long long)extra;
    if (total > 0xffffffffull)
        return 0;

    /* MK4_ARENA_ALLOC returns zeroed memory (calloc / MEMF_CLEAR). */
    new_arena = (unsigned char *)MK4_ARENA_ALLOC((unsigned)total);
    if (new_arena == 0)
        return 0;
    memcpy(new_arena, exe, headers);
    for (i = 0; i < nsec; i++) {
        const unsigned char *s = exe + sect + i * 40u;
        unsigned vaddr = pe_u32(s + 12);
        unsigned rsize = pe_u32(s + 16), raddr = pe_u32(s + 20);

        if (rsize == 0 || raddr >= n)
            continue;
        if (rsize > n - raddr)
            rsize = n - raddr;
        if (vaddr >= size)
            continue;
        if (rsize > size - vaddr)
            rsize = size - vaddr;
        memcpy(new_arena + vaddr, exe + raddr, rsize);
    }

    arena_release();
    g_mk4Arena = new_arena;
    g_mk4ArenaSize = (unsigned)total;
    return 1;
}

int MK4_ArenaInitFromExeReserve(const char *path, unsigned extra)
{
    FILE *f;
    long n;
    unsigned char *exe;
    int ok;

    f = fopen(path, "rb");
    if (f == 0)
        return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 0x4000000L) {
        fclose(f);
        return 0;
    }
    exe = (unsigned char *)malloc((size_t)n);
    if (exe == 0) {
        fclose(f);
        return 0;
    }
    ok = MK4_ARENA_READ(exe, n, f, path);
    fclose(f);
    if (ok)
        ok = arena_from_pe(exe, (unsigned)n, extra);
    free(exe);
    return ok;
}

#endif /* NON_MATCHING */
