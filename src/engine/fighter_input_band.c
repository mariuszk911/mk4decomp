/**
 * The fighter input band: how a live fighter's controller reads the pad and
 * turns it into a state dispatch.
 *
 * Where it sits. Once the intro script tail-jumps a fighter node into
 * Install3StateRouterTail (see fighter_router_band.c) and the router hands a
 * HUMAN player to ZeroScaledZeroCallPauseJmp, the node's callback becomes
 * SlotPhaseDispatcherBigSwitch (0x45fac0) - the per-frame camera/pose phase
 * pump - and stays there. That pump calls two things every single pass, and
 * both were weak no-ops natively: CjMaskedFlagProbe and CallPauseTriCmpJmp,
 * 436 calls each over a 450-frame fight. Everything in this file is on that
 * per-frame path.
 *
 * The pad words. PushPopState70Mask is the button read:
 *
 *     walk = ~(((*0x4d50a8) << 16) | ((*0x4d50a4) & 0xffff))
 *
 * 0x4d50a4/a8 are the FIGHT's own pad words, not the two the front-end menus
 * use (0x4d50b4 directions, 0x4d50b8 "a button is down"). Input_TickPlayers
 * zeroes all four every frame, lets Input_PollPlayerKeyboard OR the pressed
 * bits in through the key map at 0x543ab8 and the mask/target table at
 * 0x4f4dc8, then INVERTS them in place and copies a4 -> 0x54336c and
 * a8 -> 0x543370 - which is where the front end's aggregates come from. So
 * they are active low by the time a fighter reads them, and the `not` above
 * puts them back the right way up. P1 owns the low byte of 0x4d50a4 and P2
 * the second byte, so CjMaskedFlagProbe's two masks - 0x20 for the node that
 * is player one's handle, 0x2000 for the other - are the SAME button for the
 * two players. A hit sets state bit 0 at 0x54208c; nothing pressed clears it.
 *
 * Where the press goes. CallPauseTriCmpJmp lets three walk values through
 * (0x1010, 0x1011, 0x400 - the states that own the frame themselves) and
 * otherwise falls into Push84CallTestInstallJmp, which queues
 * CjInstallSelfRouter (0x470480) as the node's continuation, parks the index
 * 5 on the matrix stack and tail-jumps through
 * MstackPopScaledChainPlusThunks - the trampoline that pops that index and
 * dispatches entry 5 of the handler table at 0x4ec008, the fighter's stance
 * FSM at 0x46b000.
 *
 * All the global calling convention (staging words at 0x542044..0x542098);
 * NATIVE-ONLY twins, the matching build synthesizes the original bytes.
 */
#ifdef NON_MATCHING

#include "portable/mem_model.h"

extern void *MK4_ResolveCode(unsigned va);

extern void DirtyToggleByGate(void);
extern void ScaledZeroFour(void);
extern void FiveCallScaledChainTailJmp(void);
extern void ChainSetupBitToggle(void);
extern void GuardedDualAndFlagToggle(void);
extern void HitReactionDispatcher(void);
void MstackPopScaledChainPlusThunks(void);
void Push84CallTestInstallJmp(void);
void PushPopState70Mask(void);
void ScaledChain3c74(void);

#define g_currentNodeIdx    (*(unsigned int *)MK4_VA(unsigned int, 0x542044u))
#define g_xformEntityIdx    (*(unsigned int *)MK4_VA(unsigned int, 0x542048u))
#define g_groupHead         (*(unsigned int *)MK4_VA(unsigned int, 0x54205cu))
#define g_baseSel           (*(unsigned int *)MK4_VA(unsigned int, 0x542060u))
#define g_eventQueueCurrent (*(unsigned int *)MK4_VA(unsigned int, 0x542070u))
#define g_slot74            (*(unsigned int *)MK4_VA(unsigned int, 0x542074u))
#define g_walkCallback      (*(unsigned int *)MK4_VA(unsigned int, 0x54206cu))
#define g_eventQueueNotMask (*(unsigned int *)MK4_VA(unsigned int, 0x54207cu))
#define g_currentNodeFlags  (*(unsigned int *)MK4_VA(unsigned int, 0x542084u))
#define g_xformDirtyFlags   (*(unsigned int *)MK4_VA(unsigned int, 0x54208cu))
#define g_xformScratch94    (*(unsigned int *)MK4_VA(unsigned int, 0x542094u))
#define g_framePauseFlag    (*(unsigned int *)MK4_VA(unsigned int, 0x541e6cu))
#define g_matrixStackTop    (*(unsigned int *)MK4_VA(unsigned int, 0x4d57acu))
#define g_padLoWord         (*(unsigned int *)MK4_VA(unsigned int, 0x4d50a4u))
#define g_padHiWord         (*(unsigned int *)MK4_VA(unsigned int, 0x4d50a8u))
#define g_fighterP1         (*(unsigned int *)MK4_VA(unsigned int, 0x538158u))

#define W(i)          (*(unsigned int *)MK4_PTR((unsigned int)(i) * 4u))
#define NODE_W(n,off) MK4_NODE_AT(unsigned int, (n), (off))

/* PushPopState70Mask - 0x00490650 (84b): the pad read, bracketed by a save
 * and restore of the staging word it uses as scratch. */
void PushPopState70Mask(void)
{
    unsigned int hi, lo;

    g_matrixStackTop++;
    W(g_matrixStackTop) = g_eventQueueCurrent;

    hi = g_padHiWord << 16;
    lo = g_padLoWord & 0xffffu;
    g_eventQueueCurrent = hi;
    g_walkCallback = ~(lo | hi);

    g_eventQueueCurrent = W(g_matrixStackTop);
    g_matrixStackTop--;
}

/* CjMaskedFlagProbe - 0x0048ecf0 (128b): read this node's own button out of
 * the pad word and publish the answer as state bit 0. */
void CjMaskedFlagProbe(void)
{
    unsigned int mask;

    DirtyToggleByGate();
    if (g_framePauseFlag != 0)
        return;
    if ((g_xformDirtyFlags & 4u) != 0)
        goto clear;

    g_eventQueueCurrent = 0x20u;        /* player one's bit */
    g_slot74 = 0x2000u;                 /* player two's */
    PushPopState70Mask();
    if (g_framePauseFlag != 0)
        return;

    mask = (g_groupHead == g_fighterP1) ? g_eventQueueCurrent : g_slot74;
    g_eventQueueCurrent = mask;
    mask &= g_walkCallback;
    g_xformScratch94 = mask;
    if (mask == 0)
        goto clear;
    g_xformDirtyFlags |= 1u;
    return;
clear:
    g_xformDirtyFlags &= ~1u;
}

/* ScaledChain3c74 - 0x0048f910 (31b): follow the camera node's +0x3c link
 * and stage that node's +0x74 as the walk value. */
void ScaledChain3c74(void)
{
    unsigned int n = NODE_W(g_baseSel, 0x3c);

    g_currentNodeIdx = n;
    g_walkCallback = NODE_W(n, 0x74);
}

/* CallPauseTriCmpJmp - 0x00460910 (46b): three walk values own the frame
 * themselves; anything else falls through to the state dispatch. */
void CallPauseTriCmpJmp(void)
{
    unsigned int w;

    ScaledChain3c74();
    if (g_framePauseFlag != 0)
        return;
    w = g_walkCallback;
    if (w == 0x1010u || w == 0x1011u || w == 0x400u)
        return;
    Push84CallTestInstallJmp();         /* jmp in the original */
}

/* Push84CallTestInstallJmp - 0x00460940 (120b): unless the toggles raised
 * dirty bit 0, queue the router and dispatch handler-table entry 5. */
void Push84CallTestInstallJmp(void)
{
    g_matrixStackTop++;
    W(g_matrixStackTop) = g_currentNodeFlags;

    ChainSetupBitToggle();
    if (g_framePauseFlag != 0)
        return;
    GuardedDualAndFlagToggle();
    if (g_framePauseFlag != 0)
        return;

    g_currentNodeFlags = W(g_matrixStackTop);
    g_matrixStackTop--;
    if ((g_xformDirtyFlags & 1u) != 0)
        return;

    g_walkCallback = 5u;
    g_matrixStackTop++;
    W(g_matrixStackTop) = 0x470480u;    /* CjInstallSelfRouter */
    MstackPopScaledChainPlusThunks();   /* jmp in the original */
}

/* MstackPopScaledChainPlusThunks - 0x00471250 (239b): pop the queued
 * continuation onto the node's tagged queue, then pop the index the caller
 * parked and tail-dispatch that entry of the handler table at 0x4ec008. */
void MstackPopScaledChainPlusThunks(void)
{
    unsigned int cont, cam, q, idx, handler;

    cont = W(g_matrixStackTop);
    g_matrixStackTop--;
    g_xformEntityIdx = cont;

    cam = g_baseSel;
    q = NODE_W(cam, 4);
    g_currentNodeIdx = q;
    W(q) = cont;
    g_currentNodeIdx = q + 1;
    NODE_W(cam, 4) = q + 1;

    g_matrixStackTop++;
    W(g_matrixStackTop) = g_walkCallback;

    ScaledZeroFour();
    if (g_framePauseFlag != 0)
        return;
    FiveCallScaledChainTailJmp();
    if (g_framePauseFlag != 0)
        return;

    idx = W(g_matrixStackTop);
    g_matrixStackTop--;
    g_walkCallback = idx;
    g_currentNodeIdx = (0x4ec008u >> 2) + idx;
    handler = W((0x4ec008u >> 2) + idx);
    g_currentNodeIdx = handler;
    ((void (*)(void))MK4_ResolveCode(handler))();   /* jmp eax */
}

/* The three packed thunks at +0xc0/+0xd0/+0xe0. Each stages one reaction
 * mask and tail-jumps into the reaction dispatcher; the tables at 0x4ebeb0
 * and 0x4ed8d8 point at them, so they need codeptr entries of their own. */
void ReactionThunk80004_00471310(void)
{
    g_eventQueueNotMask = 0x80004u;
    HitReactionDispatcher();
}

void ReactionThunk80000_00471320(void)
{
    g_eventQueueNotMask = 0x80000u;
    HitReactionDispatcher();
}

void ReactionThunk80001_00471330(void)
{
    g_eventQueueNotMask = 0x80001u;
    HitReactionDispatcher();
}

#endif /* NON_MATCHING */
