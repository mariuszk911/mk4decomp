/* CopyByteUntilNull (0x4265a0) host test.
 *
 * Screen_BestKombatants builds each leaderboard row ".  OWF" at 0x535d70 as
 * one dword per character and packs it into the byte string at 0x538140
 * that the text-object builder draws. The characters must come out by value
 * (low byte of each cell) on both byte orders: on m68k the byte at the
 * cell's own address is the high byte, which made the row an empty string.
 * Also checks the x86 stop rule: the copy ends on a zero DWORD (copied as
 * the NUL), not on a zero low byte. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "portable/mem_model.h"

extern void CopyByteUntilNull(void);

unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

#define ARENA_SIZE 0x00400000u
#define SRC_VA     0x535d70u
#define DST_VA     0x538140u

static unsigned int *va(unsigned int a) { return MK4_VA(unsigned int, a); }

int main(void)
{
    static const char row[] = ".  OWF";
    unsigned char *dst;
    unsigned int i;

    g_mk4Arena = (unsigned char *)calloc(1, ARENA_SIZE);
    g_mk4ArenaSize = ARENA_SIZE;
    assert(g_mk4Arena != 0);

    /* the row as the screen builds it, then a zero terminator cell */
    for (i = 0; i < sizeof row - 1; i++)
        *va(SRC_VA + i * 4u) = (unsigned char)row[i];
    *va(SRC_VA + i * 4u) = 0;
    memset(MK4_VA(unsigned char, DST_VA), 0xaa, 16);
    *va(0x542044u) = SRC_VA >> 2;
    *va(0x542048u) = DST_VA >> 2;

    CopyByteUntilNull();

    dst = MK4_VA(unsigned char, DST_VA);
    assert(memcmp(dst, row, sizeof row) == 0);   /* text + NUL */
    assert(dst[sizeof row] == 0xaa);             /* nothing past the NUL */

    /* only the low byte is the character; a cell whose low byte is 0 but
     * whose dword is not 0 does not end the copy */
    *va(SRC_VA + 0u) = 0x1234ff41u;   /* 'A' */
    *va(SRC_VA + 4u) = 0x00000100u;   /* NUL byte, copy goes on */
    *va(SRC_VA + 8u) = 0x42u;         /* 'B' */
    *va(SRC_VA + 12u) = 0;
    memset(dst, 0xaa, 16);

    CopyByteUntilNull();

    assert(dst[0] == 'A' && dst[1] == 0 && dst[2] == 'B' && dst[3] == 0);
    assert(dst[4] == 0xaa);

    free(g_mk4Arena);
    return 0;
}
