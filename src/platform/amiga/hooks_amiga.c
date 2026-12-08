/**
 * Fork-first Amiga hooks (see include/platform/amiga_hooks.h): asset-loader
 * glue only.
 */
#include "platform/amiga_hooks.h"
#include "portable/mem_model.h"

static void amiga_after_geo_load(unsigned int blk)
{
    unsigned int chunk, rec, i, count;

    if (blk == 0)
        return;
    chunk = blk + 4u + *(unsigned int *)MK4_PTR(blk + 4u);
    count = *(unsigned short *)MK4_PTR(chunk);
    rec = chunk + 4u;

    /* LoadGeoAsset_Textures stores each page slot as a host u16 at both
     * rec+0 and rec+2.  On m68k the bytes are [hi,lo,hi,lo]; the emitter's
     * original byte read at +2 picks the high byte.  Mirror the low byte
     * into +2 so the unchanged engine read selects the right page. */
    for (i = 0; i < count; i++) {
        unsigned char *e = (unsigned char *)MK4_PTR(rec + i * 4u);
        e[2] = e[3];
    }
}

static mk4_platform_hooks s_amiga_hooks = {
    amiga_after_geo_load
};

mk4_platform_hooks *g_mk4PlatformHooks;

void MK4_AmigaInstallHooks(void)
{
    g_mk4PlatformHooks = &s_amiga_hooks;
}
