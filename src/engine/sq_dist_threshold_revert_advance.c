/**
 * Auto-split from misc_matchesQQ.c
 */
#include "engine/scenegraph.h"
#include "portable/ghidra_types.h"
#include "game/tick.h"

extern unsigned int g_currentNodeIdx;
extern unsigned int g_baseSel;
extern unsigned int g_chainAccumCur;
extern unsigned int g_cj_0054205c;
extern unsigned int g_gameCountdown;
extern unsigned int g_xformScratch94;
extern unsigned int g_fightStateProgress;
extern unsigned int g_active_00537e88;
extern unsigned int g_active_0053a408;
extern unsigned int g_audioBankSel;

extern void StoreTwoCall(int, int);
extern void SetJmp_Thunk_LinkedListBitMaskSearch(void);
extern void Thunk_ChainNodeInit(void);
extern void ScaledZeroFour(void);
extern void WalkCbSubMul10(void);
extern void Mul10Tail(unsigned int a, unsigned int b);
extern void BootMod6487eClampAndChainMul10(void);
extern void SpawnListBatchLoader(void);
extern void MStackPush2TableNot(void);
extern void GuardedChainCmpDualBitXor(void);
extern void ScaledLoadDecJmp(void);
extern void ScaledStoreCurDirtyClear(void);
extern void MStackBitmaskIncMod(void);
extern void MStackBitmaskUpdate(void);
extern void Push1eCallTestDirtyLoop(void);
extern void MStackLoopFieldInit(void);
extern void TaggedSceneDispatch(void);
extern void CallPauseDirty4StackPushFn(void);
extern void CallPauseDirty1JmpDirty4StackPush_GuardedDoubleIncCmpJmp(void);
extern void Cmp2CallDirtyCall(void);
extern void QuadBlockArgInstallChain(void);
extern void InstallSelfChainSet84_80CallW(void);
extern void Wrapper_PackedAdvanceCallTailJmp_004e46d0(void);
extern void MoveFsmCluster(void);
extern void CallPauseTestByteJmpCalls(void);
extern void InstallSelfFullPath(void);
extern void InstallSelfCountdownChain(void);
extern void CopyJmp_SlotCmp3way_g_currentNodeIdx(void);
extern void DualTestDirtyToggle_004282c0(void);
extern void TripleVecAccCallStore(void);
extern void Thunk_LoadGeoAsset_Default(void);
extern void AllocSlotPushTripleGlobals(void);
extern void MStackPop4Rewrite(void);
extern void Push70CallScaleArith(void);
extern void StreamChainStringInstall(void);
extern void MStackFrameCdeclDouble(void);
extern void ChainTableWalkStore(void);
extern void Push16Call(void);
extern void DispatcherComplex260_MStackBracket1_TreeWalkRecursive2(void);
extern void ScaledLoadCmpStoreXfm(void);
extern void StackPopDispatchTagged(void);
extern unsigned int g_cj_00542058;
extern unsigned int g_rangeSqLimit;
extern unsigned int g_armedReloadA;
extern unsigned int g_armedReloadB;
extern unsigned int g_dualBitGate;
extern unsigned int g_eventArmReload;
extern unsigned int g_rangeBase;

extern void ScaledArrStore_ScaledChainJmp_004298c0(void);
extern void DualFieldAddSubStore(void);
extern void IterStepDualStore(int);
extern void ScaledXorStore_004900f0(void);
extern void ChainWalkInstall(void);
extern void FpuSqrtMul(void);
extern void PendingMatch_StoreTwoCall_0042b930(void);
extern void MStackPush2RunCountdown(void);
extern void MStackBracket7_DispatchAndChain(void);
extern void MStackBracketed3StoreCall(void);
extern void ChainDirtyBitWalker(void);
extern void Wrapper_ScaledChainPushCall_004ef858(void);
extern void Wrapper_ScaledChainPushCall_004ef8b0(void);
extern void Helper_DownloadSetup(void);
extern void MStackPush3CmpCall(void);
extern void Wrapper_IterLoad_0048fd30_004f12a0(void);
extern void FiveCallScaledChainTailJmp(void);
extern void SetJmp_StateDispatchYield_00438f50(void);
extern void SetJmp_StateDispatchYield_00438f60(void);
extern void GuardedDispatch_InstallSelfDualEsi(void);
extern void MStackPushZeroCallPop_PendingMatch(void);
extern void DirtyToggleByGate(void);
extern void GameDispatchValidateState(void);
extern void CrouchAttackFsmCluster(void);
extern void MStackPushVec3Mul10(void);
extern void LiteralPushCallEntZero(void);
extern void LeaPlus22StoreSelf(void);
extern void IterLoad_g_scaledInit_00542048_then_DualScaledStoreZero(void);
extern void GuardedDualConst2AndToggle(void);
extern void CallPauseScaledStorePushCall(void);
extern void LoadGeoAsset_Default(void);
extern void DispatcherComplex260_FramePauseScaledStore(void);
extern void PushSetCallPop(void);
extern unsigned int g_stateCountdown;
extern unsigned int g_installOwnerNode;
extern unsigned int g_cj_00542054;
extern unsigned int g_audioBoundNode;
extern unsigned int g_lastGatedValue;
extern unsigned int g_lastGatedTick;
extern unsigned int g_fightAxisNegX;
extern unsigned int g_fightAxisNegY;
extern unsigned int g_fightAxisPosX;
extern unsigned int g_fightAxisPosY;

/* @addr 0x00489d10 (380b game) - 2D squared-distance threshold + revert.
 *   Reads cached (x², y²) from [scaled+0x54]/[scaled+0x5c] via two
 *   Mul10Tail(x,x)+Mul10Tail(y,y) calls into g_eventQueueCurrent, stores
 *   into [g_eventQueueTotal*4] as the cur radius. Compares against
 *   g_rangeSqLimit; if greater-or-equal proceeds to the success path
 *   (advance position), else first stashes the un-advanced position
 *   into a save-slot keyed by g_pendingNodeType vs g_player1NodeIdx (either
 *   0x543560/8/4 or 0x543580/4/8) and continues.
 *
 *   Position advance: takes the cached (x,y)+(dx,dy) vector at
 *   [scaled+0x54]+[scaled+0x6c] etc., computes the new squared
 *   distance, compares against the cached radius. If exceeded, RESTORES
 *   the save-slot (revert advance) and conditionally clears velocity
 *   bytes at [scaled+0x6c]/+0x74 if bit 7 of [scaled+0x40] is clear.
 */
extern unsigned int g_dispatchTab64;
extern unsigned int g_dispatchVar32;
extern unsigned int g_installCountdownVar2;
extern unsigned int g_installCountdownVar;
extern unsigned int g_dispatchVar31;
extern unsigned int g_dispatchTab63;

#ifdef NON_MATCHING
#include "portable/mem_model.h"

#define SQ_PENDING_NODE (*(unsigned int *)MK4_VA(unsigned int, 0x54204cu))
#define SQ_SIDE_SLOT    (*(unsigned int *)MK4_VA(unsigned int, 0x542050u))
#define SQ_P1_NODE      (*(unsigned int *)MK4_VA(unsigned int, 0x538158u))
#define SQ_RANGE_LIMIT  (*(int *)MK4_VA(int, 0x53a180u))
#define SQ_SCRATCH_6C   (*(int *)MK4_VA(int, 0x54206cu))
#define SQ_SCRATCH_70   (*(int *)MK4_VA(int, 0x542070u))
#define SQ_SCRATCH_74   (*(int *)MK4_VA(int, 0x542074u))
#define SQ_SCRATCH_78   (*(int *)MK4_VA(int, 0x542078u))
#define SQ_SCRATCH_7C   (*(int *)MK4_VA(int, 0x54207cu))
#define SQ_SCRATCH_94   (*(unsigned int *)MK4_VA(unsigned int, 0x542094u))

/* Last in-bounds position and radius squared, one record per side:
 * P1 at 0x543554 (r^2), 0x543558 (z), 0x543560 (x); P2 at 0x543580 (x),
 * 0x543584 (z), 0x543588 (r^2). */
#define SQ_P1_R2 (*(int *)MK4_VA(int, 0x543554u))
#define SQ_P1_Z  (*(int *)MK4_VA(int, 0x543558u))
#define SQ_P1_X  (*(int *)MK4_VA(int, 0x543560u))
#define SQ_P2_X  (*(int *)MK4_VA(int, 0x543580u))
#define SQ_P2_Z  (*(int *)MK4_VA(int, 0x543584u))
#define SQ_P2_R2 (*(int *)MK4_VA(int, 0x543588u))

/* Mul10Tail: 16.16 fixed-point multiply (this file still carries the
 * naked-era void prototype, so it keeps a local copy). */
static int sq_mul16(int a, int b)
{
    return (int)(((long long)a * (long long)b) >> 16);
}

/* The arena wall. The fighter in 0x54204c may move freely while its x^2+z^2
 * is below the stage limit (radius^2 from the per-arena table, see
 * FourGlobalsEqualFInitTail); inside, its position is saved every tick. At
 * or beyond the limit, a step that would take it further out restores the
 * saved position and, unless node +0x40 bit 7 is set, stops its x/z
 * velocity. The radius^2 is also published through the side slot in
 * 0x542050 for PositionClampCluster. */
void SqDistThresholdRevertAdvance(void)
{
    unsigned int node = SQ_PENDING_NODE;
    int x = MK4_NODE_AT(int, node, 0x54);
    int z = MK4_NODE_AT(int, node, 0x5c);
    int r2, limit, nx, nz, nr2;

    SQ_SCRATCH_70 = z;
    SQ_SCRATCH_78 = x;
    SQ_SCRATCH_7C = z;
    r2 = sq_mul16(x, x) + sq_mul16(z, z);
    SQ_SCRATCH_6C = r2;
    MK4_NODE_AT(int, SQ_SIDE_SLOT, 0) = r2;

    limit = SQ_RANGE_LIMIT;
    SQ_SCRATCH_70 = limit;
    if (r2 < limit) {
        if (SQ_PENDING_NODE == SQ_P1_NODE) {
            SQ_P1_X = x;
            SQ_P1_Z = z;
            SQ_P1_R2 = r2;
        } else {
            SQ_P2_X = x;
            SQ_P2_Z = z;
            SQ_P2_R2 = r2;
        }
        return;
    }

    /* At the wall: would this tick's velocity take it further out? */
    SQ_SCRATCH_74 = MK4_NODE_AT(int, node, 0x6c);
    SQ_SCRATCH_78 = MK4_NODE_AT(int, node, 0x74);
    nx = (int)((unsigned int)x + (unsigned int)SQ_SCRATCH_74);
    nz = (int)((unsigned int)z + (unsigned int)SQ_SCRATCH_78);
    SQ_SCRATCH_70 = nz;
    nr2 = sq_mul16(nx, nx);
    SQ_SCRATCH_7C = nr2;
    nr2 += sq_mul16(nz, nz);
    SQ_SCRATCH_70 = nr2;
    if (nr2 <= r2)
        return;

    if (SQ_PENDING_NODE == SQ_P1_NODE) {
        MK4_NODE_AT(int, node, 0x54) = SQ_P1_X;
        MK4_NODE_AT(int, node, 0x5c) = SQ_P1_Z;
    } else {
        MK4_NODE_AT(int, node, 0x54) = SQ_P2_X;
        MK4_NODE_AT(int, node, 0x5c) = SQ_P2_Z;
    }
    SQ_SCRATCH_74 = MK4_NODE_AT(int, node, 0x40);
    SQ_SCRATCH_94 = (unsigned int)SQ_SCRATCH_74 & 0x80u;
    if (SQ_SCRATCH_94 == 0) {
        MK4_NODE_AT(int, node, 0x6c) = 0;
        MK4_NODE_AT(int, node, 0x74) = 0;
    }
}
#else
__declspec(naked) void SqDistThresholdRevertAdvance(void) {
    __asm {
        mov     eax, dword ptr [g_pendingNodeType]
        push    esi
        push    edi
        lea     esi, [eax*4]
        mov     eax, dword ptr [eax*4 + 0x54]
        mov     dword ptr [g_walkCallback], eax
        mov     ecx, dword ptr [esi + 0x5c]
        push    eax
        push    eax
        mov     dword ptr [g_eventQueueCurrent], ecx
        mov     dword ptr [g_chainAccumCur], eax
        mov     dword ptr [g_eventQueueNotMask], ecx
        call    Mul10Tail
        add     esp, 8
        mov     dword ptr [g_walkCallback], eax
        mov     eax, dword ptr [g_eventQueueCurrent]
        push    eax
        push    eax
        call    Mul10Tail
        mov     ecx, dword ptr [g_walkCallback]
        mov     edx, dword ptr [g_eventQueueTotal]
        add     ecx, eax
        add     esp, 8
        mov     dword ptr [g_walkCallback], ecx
        mov     dword ptr [edx*4], ecx
        mov     eax, dword ptr [g_rangeSqLimit]
        mov     ecx, dword ptr [g_walkCallback]
        cmp     ecx, eax
        mov     dword ptr [g_eventQueueCurrent], eax
        jge     short L_sdt_advance
        mov     edx, dword ptr [g_pendingNodeType]
        mov     edi, dword ptr [g_player1NodeIdx]
        cmp     edx, edi
        mov     edx, dword ptr [esi + 0x54]
        jne     short L_sdt_stashAlt
        mov     dword ptr [g_installCountdownVar2], edx
        mov     edx, dword ptr [esi + 0x5c]
        mov     dword ptr [g_dispatchVar32], edx
        mov     dword ptr [g_dispatchTab64], ecx
        jmp     short L_sdt_cmpRadius
    L_sdt_stashAlt:
        mov     dword ptr [g_installCountdownVar], edx
        mov     edx, dword ptr [esi + 0x5c]
        mov     dword ptr [g_dispatchVar31], edx
        mov     dword ptr [g_dispatchTab63], ecx
    L_sdt_cmpRadius:
        cmp     ecx, eax
        jl      L_sdt_done
    L_sdt_advance:
        mov     eax, dword ptr [esi + 0x54]
        mov     dword ptr [g_eventQueueNotMask], eax
        mov     ecx, dword ptr [esi + 0x5c]
        mov     dword ptr [g_eventQueueCurrent], ecx
        mov     edx, dword ptr [esi + 0x6c]
        mov     dword ptr [g_eventQueueWorkType], edx
        mov     edi, dword ptr [esi + 0x74]
        add     eax, edx
        add     ecx, edi
        push    eax
        push    eax
        mov     dword ptr [g_chainAccumCur], edi
        mov     dword ptr [g_eventQueueNotMask], eax
        mov     dword ptr [g_eventQueueCurrent], ecx
        call    Mul10Tail
        add     esp, 8
        mov     dword ptr [g_eventQueueNotMask], eax
        mov     eax, dword ptr [g_eventQueueCurrent]
        push    eax
        push    eax
        call    Mul10Tail
        mov     edx, dword ptr [g_eventQueueNotMask]
        mov     ecx, dword ptr [g_walkCallback]
        add     eax, edx
        add     esp, 8
        cmp     eax, ecx
        mov     dword ptr [g_eventQueueCurrent], eax
        jle     short L_sdt_done
        mov     eax, dword ptr [g_pendingNodeType]
        mov     ecx, dword ptr [g_player1NodeIdx]
        cmp     eax, ecx
        jne     short L_sdt_restoreAlt
        mov     ecx, dword ptr [g_installCountdownVar2]
        mov     dword ptr [esi + 0x54], ecx
        mov     edx, dword ptr [g_dispatchVar32]
        mov     dword ptr [esi + 0x5c], edx
        jmp     short L_sdt_checkBit
    L_sdt_restoreAlt:
        mov     eax, dword ptr [g_installCountdownVar]
        mov     dword ptr [esi + 0x54], eax
        mov     ecx, dword ptr [g_dispatchVar31]
        mov     dword ptr [esi + 0x5c], ecx
    L_sdt_checkBit:
        mov     eax, dword ptr [esi + 0x40]
        mov     dword ptr [g_eventQueueWorkType], eax
        and     eax, 0x80
        mov     dword ptr [g_xformScratch94], eax
        jne     short L_sdt_done
        xor     eax, eax
        mov     dword ptr [esi + 0x6c], eax
        mov     dword ptr [esi + 0x74], eax
    L_sdt_done:
        pop     edi
        pop     esi
        ret
    }
}
#endif
