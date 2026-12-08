/**
 * Animation pack endian conversion (WP2.6).
 *
 * .AP0 is the directory pack:
 *   [0x000..0x1ff] 512-byte header, copied verbatim to 0x524158. The
 *                  animation decoder reads it as 256 u16 nibble-table
 *                  entries.
 *   [0x200..]      directory records { u16 id_flag, u16 size }, terminated
 *                  by id_flag == 0xffff. Anim_LoadPackFile reads both as
 *                  host u16.
 *
 * .AP1 is the blob pack, read over the directory after the descriptor table
 * is built. The decoder pulls 32-bit words from it (`anim_pull`) and treats
 * the bits LSB-first within each dword, so each dword is byte-swapped.
 *
 * ECM is deliberately not handled here (WP2.6 defers it; the ECM loader is
 * not on the portable boot path).
 */
#include <string.h>

#include "endian_loader.h"

#define AP0_HEADER 0x200u

int MK4_BE_AnimAp0(void *buf, unsigned bytes, unsigned file_pos)
{
    u8 *p = (u8 *)buf;
    unsigned off;
    int found = 0;

    if (p == 0 || file_pos != 0u || bytes < AP0_HEADER + 4u)
        return 0;

    /* Validate before writing: a directory without a terminator would make
     * Anim_LoadPackFile walk past the buffer, and a partially converted
     * header would be worse than an unconverted one. */
    for (off = AP0_HEADER; off + 4u <= bytes; off += 4u) {
        if (MK4_ReadLE16(p + off) == 0xffffu) {
            found = 1;
            break;
        }
    }
    if (!found) {
        /* Anim_LoadPackFile ignores our return value and walks base+0x200
         * unconditionally. Leave it a BE 0xffff terminator and a zeroed
         * nibble table so it stops on its first entry instead of walking
         * LE ids/sizes past the buffer. */
        if (bytes >= AP0_HEADER + 2u) {
            memset(p, 0, AP0_HEADER);
            MK4_WriteBE16(p + AP0_HEADER, 0xffffu);
        }
        return 0;
    }

    for (off = 0; off < AP0_HEADER; off += 2u)
        MK4_WriteBE16(p + off, MK4_ReadLE16(p + off));

    for (off = AP0_HEADER; off + 4u <= bytes; off += 4u) {
        u16 id = MK4_ReadLE16(p + off);

        MK4_WriteBE16(p + off, id);
        MK4_WriteBE16(p + off + 2u, MK4_ReadLE16(p + off + 2u));
        if (id == 0xffffu)
            break;
    }
    return 1;
}

int MK4_BE_AnimAp1(void *buf, unsigned bytes, unsigned file_pos)
{
    u8 *p = (u8 *)buf;
    unsigned i;

    if (p == 0 || (file_pos & 3u) != 0u)
        return 0;

    /* The decoder pulls dwords, so the tail (<4 bytes) has no typed value. */
    for (i = 0; i + 4u <= bytes; i += 4u)
        MK4_WriteBE32(p + i, MK4_ReadLE32(p + i));
    return 1;
}
