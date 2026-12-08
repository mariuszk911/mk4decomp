/**
 * Amiga arena allocator (WP1.3).
 *
 * The original image is ~12 MB and the arena grows with a framebuffer/texture
 * reserve. Allocate it from Fast RAM with MEMF_CLEAR so the reserve is zeroed
 * and the CPU can address it directly; fall back to any memory on machines
 * without Fast RAM. FreeMem receives the same size the allocation used.
 */
#include <exec/exec.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "types.h"
#include "portable/arena.h"

void *MK4_AmigaArenaAlloc(unsigned size)
{
    void *p;

    if (size == 0)
        return 0;

    p = AllocMem((ULONG)size, MEMF_FAST | MEMF_CLEAR);
    if (p == 0)
        p = AllocMem((ULONG)size, MEMF_ANY | MEMF_CLEAR);
    return p;
}

/* Read the first `size` bytes of a file with dos.library, 1 MB per call.
 * Returns 1 when all of them were read. */
int MK4_AmigaReadFile(const char *path, void *dst, unsigned size)
{
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    unsigned char *p = (unsigned char *)dst;
    unsigned left = size;

    if (fh == 0)
        return 0;
    while (left > 0) {
        LONG want = left > 0x100000u ? 0x100000 : (LONG)left;
        LONG got = Read(fh, p, want);

        if (got <= 0)
            break;
        p += got;
        left -= (unsigned)got;
    }
    Close(fh);
    return left == 0;
}

void MK4_AmigaArenaFree(void *p, unsigned size)
{
    if (p != 0)
        FreeMem(p, (ULONG)size);
}

/* Process exit (pal_amiga.c pal_atexit): exec does not reclaim AllocMem
 * memory when a process ends, so without this every run lost the whole
 * arena until reboot. Only call it once no engine code can run again. */
void MK4_AmigaArenaRelease(void)
{
    if (g_mk4Arena != 0) {
        MK4_AmigaArenaFree(g_mk4Arena, g_mk4ArenaSize);
        g_mk4Arena = 0;
        g_mk4ArenaSize = 0;
    }
}
