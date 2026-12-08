#ifdef NON_MATCHING
/**
 * PendingMatch_MStackPush2RunCountdown_0044c530 - portable build only; the
 * matching build keeps the original bytes in the band files.
 */
#include "portable/mem_model.h"

extern void MStackPush2RunCountdown(void);
extern void MStackBracket7_DispatchAndChain(void);
extern void ChainDirtyBitWalker(void);
extern void GuardedSeq_DualSetShiftCall_then_DoubleStackPushAndJmp7d(void);

#define PAUSED  (*MK4_VA(unsigned int, 0x541e6cu) != 0)

/* 0x44c530. With the controller's phase word (+0x64) as the group, runs
 * the countdown, the bracketed dispatch and the dirty-bit walk (12 in
 * 0x54206c). If the entity's +0x40 has then dropped to -0.19 (0xffffcf5d)
 * or below, it starts the follow-up sequence with 12 in 0x542078 and 3 in
 * 0x54206c. */
void PendingMatch_MStackPush2RunCountdown_0044c530(void)
{
    int v;

    *MK4_VA(unsigned int, 0x54205cu) =
        MK4_NODE_AT(unsigned int, *MK4_VA(unsigned int, 0x542060u), 0x64);
    MStackPush2RunCountdown();
    if (PAUSED)
        return;
    MStackBracket7_DispatchAndChain();
    if (PAUSED)
        return;
    *MK4_VA(unsigned int, 0x54206cu) = 0xc;
    ChainDirtyBitWalker();
    if (PAUSED)
        return;

    v = (int)MK4_NODE_AT(unsigned int, *MK4_VA(unsigned int, 0x542048u), 0x40);
    *MK4_VA(unsigned int, 0x54206cu) = (unsigned int)v;
    if (v > (int)0xffffcf5d)
        return;
    *MK4_VA(unsigned int, 0x542078u) = 0xc;
    *MK4_VA(unsigned int, 0x54206cu) = 3;
    GuardedSeq_DualSetShiftCall_then_DoubleStackPushAndJmp7d();
}
#endif /* NON_MATCHING */
