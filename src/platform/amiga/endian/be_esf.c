/**
 * ESF audio: validation only, no conversion (WP2.5, revised in WP5.2).
 *
 * The 8-byte header is:
 *   [0..3] "ESF\x06"
 *   [4..7] u32 state word (byte count + format bits) - LE on disk
 *
 * The only reader is the portable ESF_Open in src/platform/common/
 * engine_audio.c, which assembles the state word from its four LE bytes, so
 * it works on any host as long as the bytes stay as they are on disk.
 * Swapping the word here would make that reader see it byte-reversed.
 *
 * The PCM payload is either 8-bit unsigned samples or an IMA ADPCM nibble
 * stream. Neither is a typed host value: bytes and nibbles are left exactly
 * as they are. The decoder writes host-order 16-bit samples.
 *
 * ESF_Open reads the header with one 8-byte FSYS_fread at file_pos 0.
 * ESF_ReadData seeks to 8 and reads payload chunks at file_pos >= 8.
 */
#include "endian_loader.h"

#define ESF_HEADER 8u

int MK4_BE_Esf(void *buf, unsigned bytes, unsigned file_pos)
{
    u8 *p = (u8 *)buf;

    if (p == 0 || bytes == 0u)
        return 0;

    if (file_pos == 0u) {
        if (bytes < ESF_HEADER)
            return 0;
        if (p[0] != 'E' || p[1] != 'S' || p[2] != 'F' || p[3] != 0x06u)
            return 0;
        return 1;   /* state word stays LE: see the comment above */
    }

    if (file_pos >= ESF_HEADER) {
        /* Raw 8-bit PCM or ADPCM nibbles: no typed values to swap. */
        return 1;
    }

    /* A read that spans the header boundary cannot be split safely. */
    return 0;
}
