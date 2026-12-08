/**
 * Q12 3x3 matrix helpers.
 *
 * The engine stores a 3x3 transform as NINE adjacent s16 entries (Q12).  The
 * original x86 code initialises the identity with 32-bit stores of 0x1000 and
 * 0, which packs two s16 per store.  On a little-endian machine the resulting
 * bytes are the identity matrix; on a big-endian machine the same store lays
 * each 0x1000 out as [0x0000, 0x1000], so the matrix becomes
 *
 *     0  0x1000      0
 *     0       0 0x1000
 *     0       0 0x1000
 *
 * and projects every vertex with x' = y, y' = z, z' = z - degenerate quads.
 * Code that must run on m68k uses the explicit word form below so the s16
 * values match the PC layout (the per-word bytes are naturally big-endian on
 * m68k, which is what the rest of the engine reads).
 */
#ifndef MK4_PORTABLE_Q12_H
#define MK4_PORTABLE_Q12_H

/* Write a diagonal 3x3 Q12 matrix (`d` is the Q12 scale, i.e. 0x1000 for
 * 1.0).  The caller supplies nine writable s16 entries. */
#define MK4_Q12_MAT3_DIAG(m, d) do { \
    (m)[0] = (short)(d); (m)[1] = 0; (m)[2] = 0; \
    (m)[3] = 0; (m)[4] = (short)(d); (m)[5] = 0; \
    (m)[6] = 0; (m)[7] = 0; (m)[8] = (short)(d); \
} while (0)

#endif /* MK4_PORTABLE_Q12_H */
