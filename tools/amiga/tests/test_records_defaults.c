/* Records_LoadDefaults (BitmapBlitRunLength, 0x4592f0) host test.
 *
 * Uses a HOST-ORDER synthetic arena: the state the engine sees after the BE
 * fixer on m68k (0x4d5158.. is swapped as u32) and the raw file on x86.
 * Checks the 15 x 4 dword records table at 0x53a53c, the last streak at
 * 0x53a628 that the streak check compares against, and that the matrix
 * stack and the saved scratch globals come back as the x86 leaves them. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "portable/mem_model.h"

extern void BitmapBlitRunLength(void);

unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

#define ARENA_SIZE 0x00400000u

static unsigned int *va(unsigned int a) { return MK4_VA(unsigned int, a); }

int main(void)
{
    static const char *names[15] = {
        "OWF", "VIA", "THE", "WEB", "YES", "YOU", "CAN", "PLA",
        "TOO", "EFF", "MXV", "IRS", "LEX", "SNO", "ROZ"
    };
    static const unsigned int wins[15] = {
        10, 9, 8, 8, 8, 7, 7, 6, 6, 5, 5, 4, 4, 4, 4
    };
    static const unsigned int saved[6] = {
        0x542070u, 0x542074u, 0x542078u, 0x54207cu, 0x542044u, 0x54204cu
    };
    unsigned int i, r, top;

    g_mk4Arena = (unsigned char *)calloc(1, ARENA_SIZE);
    g_mk4ArenaSize = ARENA_SIZE;
    assert(g_mk4Arena != 0);

    for (r = 0; r < 15; r++) {
        const unsigned char *n = (const unsigned char *)names[r];

        *va(0x4d51a0u + r * 8u) = n[0] | (n[1] << 8) | ((unsigned)n[2] << 16);
        *va(0x4d51a4u + r * 8u) = wins[r];
    }
    top = 0x5a0000u >> 2;              /* a matrix-stack slot inside the image */
    *va(0x4d57acu) = top;
    for (i = 0; i < 6; i++)
        *va(saved[i]) = 0xc0de0000u + i;

    BitmapBlitRunLength();

    for (r = 0; r < 15; r++) {
        unsigned int d = 0x53a53cu + r * 16u;

        for (i = 0; i < 3; i++)
            assert(*va(d + i * 4u) == (unsigned char)names[r][i]);
        assert(*va(d + 12u) == wins[r]);
    }
    /* the threshold 0x458c70 reads: a CPU streak of 0 must not qualify */
    assert((*va(0x53a628u) & 0xffu) == 4u);

    assert(*va(0x4d57acu) == top);
    for (i = 0; i < 6; i++) {
        assert(*va(saved[i]) == 0xc0de0000u + i);
        assert(*MK4_NODE(unsigned int, top + 1u + i) == 0xc0de0000u + i);
    }
    assert(*va(0x54206cu) == 0u);    /* "ROZ" >> 24 */
    free(g_mk4Arena);
    return 0;
}
