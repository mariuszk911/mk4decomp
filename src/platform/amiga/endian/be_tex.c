/**
 * Texture (TGA) endian conversion (WP2.4).
 *
 * The engine's texture format is 16-bit RGB555, and the one TGA it loads
 * (menu.tga) is a type-2, 16-bpp, uncompressed image. Its rows are read one
 * at a time into the staging buffer at 0x00f4d050, so the FSYS read hook sees
 * a 512-byte row at file_pos >= 18. A whole-file read (file_pos == 0) is also
 * handled: the 18-byte header is parsed with byte reads and left untouched;
 * only the pixel payload is swapped.
 *
 * The header fields are deliberately NOT byte-swapped: the loader that reads
 * menu.tga seeks past them, and any byte-oriented parser would be broken by a
 * swap. Unsupported TGA variants (colour map, 24/32 bpp, RLE) are left as-is
 * and reported as not converted.
 */
#include "endian_loader.h"

#define TGA_HEADER 18u

int MK4_BE_Texture(void *buf, unsigned bytes, unsigned file_pos)
{
    u8 *p = (u8 *)buf;
    unsigned start;
    unsigned end;

    if (p == 0 || bytes < 2u)
        return 0;

    if (file_pos == 0u) {
        unsigned idlen;
        unsigned type;
        unsigned bpp;
        unsigned w;
        unsigned h;
        unsigned pixbytes;

        if (bytes < TGA_HEADER)
            return 0;
        idlen = p[0];
        if (p[1] != 0u)             /* colour-mapped: not supported */
            return 0;
        type = p[2];
        bpp = p[16];
        if (type != 2u || bpp != 16u)
            return 0;
        if (TGA_HEADER + idlen > bytes)
            return 0;

        w = (unsigned)p[12] | ((unsigned)p[13] << 8);
        h = (unsigned)p[14] | ((unsigned)p[15] << 8);
        if (w == 0u || h == 0u)
            return 0;
        /* Check before multiplying: 65535*65535*2 overflows 32 bits. */
        start = TGA_HEADER + idlen;
        if (w > (bytes - start) / 2u / h)
            return 0;
        pixbytes = w * h * 2u;
        end = start + pixbytes;
    } else if (file_pos >= TGA_HEADER) {
        /* Row read: the loader already consumed the header. */
        start = 0;
        end = bytes;
    } else {
        /* A read that spans the header boundary cannot be split safely. */
        return 0;
    }

    if (((end - start) & 1u) != 0u)
        return 0;

    {
        unsigned i;

        for (i = start; i < end; i += 2u)
            MK4_WriteBE16(p + i, MK4_ReadLE16(p + i));
    }
    return 1;
}
