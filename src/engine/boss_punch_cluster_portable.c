#ifdef NON_MATCHING
/**
 * BossPunchCluster (0x446c50) - portable build only; the matching build
 * keeps the original bytes in the band files.
 */
#include "portable/mem_model.h"

extern void ChainWalkPushPop(void);
extern void AudioVolumeRescale(void);
extern void DoublePushScaledInitJmp(void);
extern void PushImmCallSetCallAdjustCall(void);

#define GROUP      (*MK4_VA(unsigned int, 0x54205cu))
#define TOP        (*MK4_VA(unsigned int, 0x4d57acu))
#define ARG        (*MK4_VA(unsigned int, 0x542070u))
#define PAUSED     (*MK4_VA(unsigned int, 0x541e6cu) != 0)

/* One frame of a boss-punched object (the group in 0x54205c): walk its
 * chain, run the timed sound step (300 in 0x54206c), optionally the
 * dirty-bit-0 follow-up, then slow each of its three velocities
 * (+0x6c/+0x70/+0x74) through PushImmCallSetCallAdjustCall, which takes and
 * returns the value in 0x542070. A height +0x58 at or above -0.15
 * (0xffffd99a) is clamped there and stops the fall speed +0x70. The group
 * is saved on the matrix stack around it all. */
void BossPunchCluster(void)
{
    unsigned int node, off;
    int h;

    TOP++;
    *(unsigned int *)MK4_PTR(TOP * 4) = GROUP;
    ChainWalkPushPop();
    if (PAUSED)
        return;                         /* abort: the push leaks */
    *MK4_VA(unsigned int, 0x54206cu) = 0x12c;
    AudioVolumeRescale();
    if (PAUSED)
        return;
    if (*MK4_VA(unsigned int, 0x54208cu) & 1) {
        DoublePushScaledInitJmp();
        if (PAUSED)
            return;
    }

    node = GROUP;
    for (off = 0x6c; off <= 0x74; off += 4) {
        ARG = MK4_NODE_AT(unsigned int, node, off);
        PushImmCallSetCallAdjustCall();
        MK4_NODE_AT(unsigned int, node, off) = ARG;
    }

    h = (int)MK4_NODE_AT(unsigned int, GROUP, 0x58);
    *MK4_VA(unsigned int, 0x54206cu) = (unsigned int)h;
    if (h >= (int)0xffffd99a) {
        MK4_NODE_AT(unsigned int, GROUP, 0x58) = 0xffffd99au;
        *MK4_VA(unsigned int, 0x54206cu) = 0;
        MK4_NODE_AT(unsigned int, GROUP, 0x70) = 0;
    }

    GROUP = *(unsigned int *)MK4_PTR(TOP * 4);
    TOP--;
}
#endif /* NON_MATCHING */
