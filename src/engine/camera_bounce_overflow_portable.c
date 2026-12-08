#ifdef NON_MATCHING
/**
 * CameraBounceOverflow (0x442f90) - portable build only; the matching
 * build keeps the original bytes in the band files.
 */
#include "portable/mem_model.h"

extern int  Mul10Tail(int a, int b);
extern void GatedWordPushCall(void);
extern void EntryThunkBodyStateMachine(void);
extern void MStackBracketed3StoreCall(void);
extern void SetJmp_AudioBridgeMStackChainCopy_00440720(void);

#define CUR        (*MK4_VA(unsigned int, 0x542044u))
#define SCRATCH    (*MK4_VA(unsigned int, 0x54206cu))
#define TOP        (*MK4_VA(unsigned int, 0x4d57acu))
#define PAUSED     (*MK4_VA(unsigned int, 0x541e6cu) != 0)
#define F(n, off)  MK4_NODE_AT(unsigned int, (n), (off))

/* Play the landing sound (0x17) and run the landing state machine for the
 * current object, which is saved on the matrix stack around it. Returns 0
 * when either one paused. */
static int bounce_land(void)
{
    SCRATCH = 0x17;
    GatedWordPushCall();
    if (PAUSED)
        return 0;
    TOP++;
    *(unsigned int *)MK4_PTR(TOP * 4) = CUR;
    *MK4_VA(unsigned int, 0x54207cu) = 7;
    EntryThunkBodyStateMachine();
    if (PAUSED)
        return 0;
    CUR = *(unsigned int *)MK4_PTR(TOP * 4);
    TOP--;
    return 1;
}

/* One gravity step of a falling object (the current node): add gravity
 * +0x4c to the fall speed +0x70 (capped at 0x30a3). While the height +0x58
 * is negative it is still in the air; once it is far enough above the
 * floor (below -0.5) the fall continues at 0x440720. On reaching the floor
 * (+0x58 >= 0) it is put at -0x28f and bounces back at -0.6 of its speed:
 * a fast bounce keeps going with the spin (+0x78/+0x7c/+0x80) reversed, a
 * slow one comes to rest with all motion cleared. */
void CameraBounceOverflow(void)
{
    unsigned int n = CUR;
    int speed, h;

    speed = (int)F(n, 0x70) + (int)F(n, 0x4c);
    SCRATCH = (unsigned int)speed;
    F(n, 0x70) = (unsigned int)speed;
    if (speed >= 0x30a3) {
        SCRATCH = 0x30a3;
        F(CUR, 0x70) = 0x30a3;
    }

    h = (int)F(CUR, 0x58);
    SCRATCH = (unsigned int)h;
    if (h >= 0) {
        int rebound;

        F(CUR, 0x58) = 0xfffffd71u;
        rebound = Mul10Tail((int)0xffff6667, (int)F(CUR, 0x70));   /* * -0.6 */
        SCRATCH = (unsigned int)rebound;
        if (rebound > (int)0xffffee15) {
            /* too slow to bounce: settle */
            SCRATCH = F(CUR, 0x70);
            if (SCRATCH == 0 || !bounce_land())
                return;
            n = CUR;
            SCRATCH = 0;
            F(n, 0x6c) = 0;
            F(n, 0x70) = 0;
            F(n, 0x74) = 0;
            F(n, 0x7c) = 0;
            F(n, 0x78) = 0;
            F(n, 0x80) = 0;
            F(n, 0x4c) = 0;
            SCRATCH = F(n, 0x54);
            *MK4_VA(unsigned int, 0x542070u) = F(n, 0x5c);
            MStackBracketed3StoreCall();
            return;
        }
        F(CUR, 0x70) = (unsigned int)rebound;
        if (!bounce_land())
            return;
        n = CUR;
        F(n, 0x7c) = -F(n, 0x7c);
        F(n, 0x78) = -F(n, 0x78);
        F(n, 0x80) = -F(n, 0x80);
        SCRATCH = F(n, 0x80);
        h = (int)SCRATCH;
    }
    if (h < (int)0xffff8000)
        SetJmp_AudioBridgeMStackChainCopy_00440720();
}
#endif /* NON_MATCHING */
