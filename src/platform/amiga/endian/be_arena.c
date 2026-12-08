/**
 * Amiga arena/static-data BE fixer (WP2.7).
 *
 * The arena blob is the original LE PE image. On m68k every typed scalar and
 * pointer read from it must be in BE, but strings and byte arrays must stay
 * byte-identical. This fixer applies the explicit typed list in
 * config/amiga_be_fixups.yaml (via the generated be_fixups.h).
 *
 * The same list is applied offline by tools/amiga/endian/gen_be_arena.py, so
 * a pre-converted image and the runtime path agree. The runtime path is the
 * default; `--be-arena` tells main_amiga.c to skip this fixer for an image
 * produced by the generator.
 */
#include "be_fixups.h"
#include "endian_loader.h"
#include "portable/mem_model.h"

#ifndef MK4_ORIG_IMAGE_BASE
#define MK4_ORIG_IMAGE_BASE 0x00400000u
#endif

int MK4_BE_Arena(void *image, unsigned size)
{
    unsigned char *base = (unsigned char *)image;
    unsigned i;

    if (base == 0)
        return 0;

    for (i = 0; i < MK4_BE_FIXUP_COUNT; i++) {
        const MK4BeFixup *f = &g_mk4BeFixups[i];
        unsigned off = (unsigned)(f->va - MK4_ORIG_IMAGE_BASE);
        unsigned span = (unsigned)f->width * (unsigned)f->count;
        unsigned j;

        /* A truncated blob cannot be converted correctly; fail rather than
         * boot with silently LE data. */
        if (off >= size || span > size - off)
            return 0;

        for (j = 0; j < f->count; j++) {
            unsigned char *p = base + off + j * f->width;

            if (f->width == 2u)
                MK4_WriteBE16(p, MK4_ReadLE16(p));
            else if (f->width == 4u)
                MK4_WriteBE32(p, MK4_ReadLE32(p));
            else if (f->width == 8u) {
                unsigned k;
                for (k = 0; k < 4u; k++) {
                    unsigned char t = p[k];
                    p[k] = p[7u - k];
                    p[7u - k] = t;
                }
            }
        }
    }
    return 1;
}
