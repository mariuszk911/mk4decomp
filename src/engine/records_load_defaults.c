#ifdef NON_MATCHING
/**
 * Records_LoadDefaults (symbol BitmapBlitRunLength, 0x004592f0): portable twin.
 *
 * The x86 at 0x4592f0 is not a bitmap blit. It loads the 15 default
 * "WINS IN A ROW" records (OWF 10, VIA 9, ... ROZ 4) from the table at
 * 0x4d51a0 into the live records table at 0x53a53c. Callers:
 *   - 0x458f40 (NestedLoopDispatch): the records table fails validation
 *     (an initial below 0x20 or above 0x5f, not counting '{' '|' '}').
 *   - 0x4335d0 (GuardedSeq_BitmapBlitRunLength_then_FiveTableInitChainBracketed).
 *
 * Source: 15 records x 2 dwords - the three initials packed low byte first,
 * then the streak count.
 * Destination: 15 records x 4 dwords - one dword per initial, then the count.
 *
 * Until this twin the portable builds linked only the weak stub, so the table
 * stayed all zero. The streak check at 0x458c70 compares a streak with the
 * last record's count (0x53a628): with 0 there, even the CPU's streak of 0
 * qualified, and every one-player Arcade win opened "ENTER INITIALS / GREAT
 * WINNING STREAK / PLAYER 2" instead of the next ladder fight.
 *
 * The matching build keeps the __asm body in five_block_dispatch_variants.c
 * (and its siblings); the whole TU is NON_MATCHING-only, so MSVC sees nothing.
 *
 * Endian: the source dwords are read as u32 and split with shifts, as the
 * x86 does; on the Amiga the BE fixups swap 0x4d5158.. (49 u32s, which
 * covers 0x4d51a0..0x4d5217), so the low byte is still the first initial.
 */
#include "portable/mem_model.h"

extern void BitmapBlitRunLength(void);

/* 15 default records, two dwords each: initials packed low byte first, wins */
typedef struct { unsigned int initials, wins; } DefaultRecord;
/* the live table: one dword per initial, then the wins */
typedef struct { unsigned int initial[3], wins; } StreakRecord;

#define RECORD_COUNT      15
#define g_defaultRecords  MK4_VA(DefaultRecord, 0x4d51a0u)
#define g_streakRecords   MK4_VA(StreakRecord, 0x53a53cu)
#define g_matrixStackTop  (*MK4_VA(unsigned int, 0x4d57acu))   /* dword index */
#define g_walkCallback    (*MK4_VA(unsigned int, 0x54206cu))   /* scratch */

void BitmapBlitRunLength(void)
{
    /* The x86 pushes these six scratch globals on the matrix stack and pops
     * them again, so for the caller only the slots above the stack top and
     * the scratch 0x54206c change. */
    static const unsigned int pushed[6] = {
        0x542070u, 0x542074u, 0x542078u, 0x54207cu, 0x542044u, 0x54204cu
    };
    unsigned int initials = 0;
    int rec, ch;

    /* The x86 also returns early (stack unpopped) if the pause flag is set
     * after a store; plain stores never set it, so that path is not taken. */

    for (ch = 0; ch < 6; ch++)
        *MK4_NODE(unsigned int, g_matrixStackTop + 1u + (unsigned)ch) =
            *MK4_VA(unsigned int, pushed[ch]);

    for (rec = 0; rec < RECORD_COUNT; rec++) {
        initials = g_defaultRecords[rec].initials;
        for (ch = 0; ch < 3; ch++) {
            g_streakRecords[rec].initial[ch] = initials & 0xffu;
            initials = (unsigned int)((int)initials >> 8);
        }
        g_streakRecords[rec].wins = g_defaultRecords[rec].wins;
    }

    g_walkCallback = initials;   /* what the x86 leaves: last initials >> 24 */
}

#endif /* NON_MATCHING */
