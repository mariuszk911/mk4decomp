/**
 * The fighter router band: what a fighter's controller node runs once its
 * intro script is over.
 *
 * Every fighter script ends the same way - `33 <jump> ... 32 <VA>`: op 0x32
 * fetches a code VA and TAIL-JUMPS the node into it, and for both players
 * that VA is 0x46b4e0, Install3StateRouterTail. Natively the target was
 * unresolved ("target not linked natively"), so the jump was a no-op: the
 * node kept the tagged-pop trampoline 0x429680 as its callback and popped a
 * word off its own continuation stack every other frame with nothing ever
 * pushed back. +4 walked down through the node header - the TSTACK probe
 * shows base+0, base-4, base-8 ... - until at base-152 it read the previous
 * node's +0xd8 (the chase-cam, 0x464660) and ran it against a zero group
 * handle: the frame-2160 fault in InstallSelf5CallVecChain.
 *
 * Measured on the front-end path (MK4_FRONTEND_FIGHT=2000 NOWORLD/NOAUDIO=
 * 2005): the tower's pair 0x53e620/0x53e708 hits op 0x32 at frame 2083, the
 * fight's pair 0x53ec78/0x53ed60 at 2151 - 150 frames (one full clip) after
 * each pair's op 0x48 armed its animation.
 *
 * What the router does. State 0: StateDispatchTable picks the character's
 * default state (per-player table at 0x543048), parks it in 0x542054 with a
 * ramp step of 0x1999 in 0x542084, queues a tag-1 re-arm of itself and
 * hands the node to EsiInstallClampAddCall, which ramps 0x542088 to 1.0 in
 * ten visits and then pops the queued entry - state 1. State 1 runs
 * CallPauseScaledStoreCopyJmp once and parks in state 2. State 2 waits for
 * the flow flag (0x52aac4 == 2, the arcade fight) or the 4-way state
 * machine (0x541dc8 != 0), then tail-calls CjInstallSelfRouter: after
 * SlotPhaseResetInstallChain, a node that is not one of the two fighter
 * handles (0x538158/0x53815c) goes to CallPauseCmpStateJmp; a fighter reads
 * its player's active word (P1 0x53a408, P2 0x537e88) - non-zero (a human)
 * enters ZeroScaledZeroCallPauseJmp and the slot-phase dispatcher, zero
 * (the CPU) enters HitReactionStateCluster.
 *
 * All the global calling convention (staging words at 0x542044..0x542098);
 * NATIVE-ONLY twins, the matching build synthesizes the original bytes.
 */
#ifdef NON_MATCHING

#include "portable/mem_model.h"

extern void StateDispatchTable(void);
extern void EsiInstallClampAddCall(void);
extern void CallPauseScaledStoreCopyJmp(void);
extern void ArgSarStoreJmp(int);
extern void SlotPhaseResetInstallChain(void);
extern void CallPauseCmpStateJmp(void);
extern void HitReactionStateCluster(void);
extern void ZeroScaledZeroCallPauseJmp(void);
extern void CopyJmp_GuardedChainPushSetCallPop_g_currentNodeIdx(void);
void CjInstallSelfRouter(void);

#define g_currentNodeIdx    (*(unsigned int *)MK4_VA(unsigned int, 0x542044u))
#define g_xformEntityIdx    (*(unsigned int *)MK4_VA(unsigned int, 0x542048u))
#define g_pendingNodeType   (*(unsigned int *)MK4_VA(unsigned int, 0x54204cu))
#define g_eventQueueEnd     (*(unsigned int *)MK4_VA(unsigned int, 0x542054u))
#define g_groupHead         (*(unsigned int *)MK4_VA(unsigned int, 0x54205cu))
#define g_baseSel           (*(unsigned int *)MK4_VA(unsigned int, 0x542060u))
#define g_walkCallback      (*(unsigned int *)MK4_VA(unsigned int, 0x54206cu))
#define g_eventQueueNotMask (*(unsigned int *)MK4_VA(unsigned int, 0x54207cu))
#define g_currentNodeFlags  (*(unsigned int *)MK4_VA(unsigned int, 0x542084u))
#define g_framePauseFlag    (*(unsigned int *)MK4_VA(unsigned int, 0x541e6cu))
#define g_tickFlagF         (*(unsigned int *)MK4_VA(unsigned int, 0x52aac4u))
#define g_smState4Way       (*(unsigned int *)MK4_VA(unsigned int, 0x541dc8u))
#define g_fighterP1         (*(unsigned int *)MK4_VA(unsigned int, 0x538158u))
#define g_fighterP2         (*(unsigned int *)MK4_VA(unsigned int, 0x53815cu))

#define W(i)          (*(unsigned int *)MK4_PTR((unsigned int)(i) * 4u))
#define NODE_W(n,off) MK4_NODE_AT(unsigned int, (n), (off))

/* Install3StateRouterTail - 0x0046b4e0 (325b, body 0x120): the 3-state
 * router every fighter script tail-jumps into. */
void Install3StateRouterTail(void)
{
    unsigned int cam = g_baseSel;
    unsigned int cmd = NODE_W(cam, 0x84);
    unsigned int q;

    NODE_W(cam, 0x84) = 0;
    if (cmd == 0) {
        StateDispatchTable();
        if (g_framePauseFlag != 0)
            return;
        g_currentNodeFlags = 0x1999u;             /* the ramp step */
        g_eventQueueEnd = g_walkCallback;         /* the state picked */
        g_eventQueueNotMask = 0;
        NODE_W(cam, 8) = 0x46b4e0u;
        NODE_W(cam, 0x84) = 1;
        q = NODE_W(cam, 4);
        g_currentNodeIdx = q;
        W(q) = 0x46b4e0u + 0x1000000u;            /* tag 1 = state 1 */
        g_currentNodeIdx = q + 1;
        NODE_W(cam, 4) = q + 1;
        NODE_W(cam, 0x84) = 0;
        EsiInstallClampAddCall();
        g_framePauseFlag = 1;
        return;
    }
    if (cmd == 1) {
        CallPauseScaledStoreCopyJmp();
        if (g_framePauseFlag != 0)
            return;
    } else {
        g_walkCallback = g_tickFlagF;
        if (g_tickFlagF == 2) {
            CjInstallSelfRouter();                /* jmp in the original */
            return;
        }
        g_walkCallback = g_smState4Way;
        if (g_smState4Way != 0) {
            CjInstallSelfRouter();                /* jmp in the original */
            return;
        }
    }
    NODE_W(cam, 8) = 0x46b4e0u;
    NODE_W(cam, 0x84) = 2;
    g_pendingNodeType = 1;
    g_framePauseFlag = 1;
}

/* 0x0046b600 - packed at +0x120 of the router, entry 7 of the handler
 * table at 0x4ec008: run the script at 0x4eb008 with node+0x74 = 0x104. */
void RouterScriptEntry_0046b600(void)
{
    g_walkCallback = 0x104u;
    NODE_W(g_baseSel, 0x74) = 0x104u;
    ArgSarStoreJmp(0x4eb008);
}

/* CjInstallSelfRouter - 0x00470480 (114b): route the node to its
 * controller - a human's slot-phase dispatcher, the CPU's reaction
 * cluster, or the non-fighter state check. */
void CjInstallSelfRouter(void)
{
    unsigned int grp, sel, v;

    SlotPhaseResetInstallChain();
    if (g_framePauseFlag != 0)
        return;
    grp = g_groupHead;
    if (grp != g_fighterP1 && grp != g_fighterP2) {
        CallPauseCmpStateJmp();
        return;
    }
    g_xformEntityIdx = 0x53a408u >> 2;            /* P1 active word */
    g_pendingNodeType = 0x537e88u >> 2;           /* P2 active word */
    sel = (grp == g_fighterP1) ? (0x53a408u >> 2) : (0x537e88u >> 2);
    g_xformEntityIdx = sel;
    v = W(sel);
    g_walkCallback = v;
    if (v == 0) {
        HitReactionStateCluster();                /* the CPU */
        return;
    }
    ZeroScaledZeroCallPauseJmp();                 /* a human */
}

/* GuardedPushCall_CopyJmp_then_ArgSarStoreJmp_0046a560 - 0x0046a560
 * (28b): the far branch of CallPauseCmpStateJmp - run the script at
 * 0x4eabc8 once the chain push/set/call/pop is through. */
void GuardedPushCall_CopyJmp_then_ArgSarStoreJmp_0046a560(void)
{
    CopyJmp_GuardedChainPushSetCallPop_g_currentNodeIdx();
    if (g_framePauseFlag != 0)
        return;
    ArgSarStoreJmp(0x4eabc8);
}

#endif /* NON_MATCHING */
