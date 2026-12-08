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

/* @addr 0x00490cc0 (315b game) - cj-chain validate + indirect callback + threshold check + chain reset.
 *   If g_cj==0: ret. If [cj*4+0x44]!=0: indirect call; if pause ret. If [cj*4+0x4c]!=0: add to [cj*4+0x70].
 *   If negative: ret. Validate threshold via scaledInit chain.
 *   Zero out chain entries 0x6c/0x70/0x74/0x78/0x7c/0x80/0x4c; sync. Select 538038/53803c.
 *   Call ScaledLoadJmpIfNonzero; pop edi/esi; ret.
 */
extern void ScaledLoadJmpIfNonzero(void);

#ifdef NON_MATCHING
#include "portable/mem_model.h"

#define CJ_NODE         (*(unsigned int *)MK4_VA(unsigned int, 0x54205cu))
#define CJ_CUR_NODE     (*(unsigned int *)MK4_VA(unsigned int, 0x542044u))
#define CJ_ENTITY_IDX   (*(unsigned int *)MK4_VA(unsigned int, 0x542048u))
#define CJ_SCRATCH_6C   (*(unsigned int *)MK4_VA(unsigned int, 0x54206cu))
#define CJ_SCRATCH_70   (*(unsigned int *)MK4_VA(unsigned int, 0x542070u))
#define CJ_SCRATCH_74   (*(unsigned int *)MK4_VA(unsigned int, 0x542074u))
#define CJ_SCRATCH_78   (*(unsigned int *)MK4_VA(unsigned int, 0x542078u))
#define CJ_FRAME_PAUSE  (*(unsigned int *)MK4_VA(unsigned int, 0x541e6cu))
#define CJ_P1_NODE      (*(unsigned int *)MK4_VA(unsigned int, 0x538158u))
#define CJ_P1_PROBE     (*(unsigned int *)MK4_VA(unsigned int, 0x538038u))
#define CJ_P2_PROBE     (*(unsigned int *)MK4_VA(unsigned int, 0x53803cu))

/* One fighter's per-tick chain step (node in 0x54205c; called once per side
 * by DualInstallCallSwap_CjChainResetThreshold_then_CjChainResetThreshold).
 * Runs the node's +0x44 callback first; a frame pause raised by it ends the
 * tick. While +0x4c is set it is accumulated into +0x70. When the sum is
 * non-negative and +0x58 + +0x70 + (node +0x18)->+0x34 reaches +0x48, the
 * step ends: +0x6c..+0x80 and +0x4c are cleared, +0x58 takes +0x48, the
 * linked node's +0x34 is cleared, and the side's probe node (0x538038 for
 * P1, 0x53803c for P2) runs its +0x4c continuation via
 * ScaledLoadJmpIfNonzero. Both tests are signed, as in the original (js, jl).
 * The scratch globals 0x542044..0x542078 are written as the original does;
 * later code may read them. */
void CjChainResetThreshold(void)
{
    unsigned int node = CJ_NODE;
    unsigned int cb, step, sum, link, height, limit;

    if (node == 0)
        return;

    cb = MK4_NODE_AT(unsigned int, node, 0x44);
    CJ_SCRATCH_6C = cb;
    if (cb != 0) {
        CJ_CUR_NODE = cb;
        ((void (*)(void))MK4_ResolveCode(cb))();
        if (CJ_FRAME_PAUSE != 0)
            return;
        node = CJ_NODE;
    }

    step = MK4_NODE_AT(unsigned int, node, 0x4c);
    CJ_SCRATCH_70 = step;
    if (step == 0)
        return;
    sum = step + MK4_NODE_AT(unsigned int, node, 0x70);
    CJ_SCRATCH_6C = sum;
    MK4_NODE_AT(unsigned int, node, 0x70) = sum;
    if ((int)sum < 0)
        return;

    node = CJ_NODE;
    link = MK4_NODE_AT(unsigned int, node, 0x18);
    CJ_CUR_NODE = link;
    CJ_SCRATCH_78 = MK4_NODE_AT(unsigned int, link, 0x34);
    limit = MK4_NODE_AT(unsigned int, node, 0x48);
    CJ_SCRATCH_70 = limit;
    height = MK4_NODE_AT(unsigned int, node, 0x58) + CJ_SCRATCH_78 + CJ_SCRATCH_6C;
    CJ_SCRATCH_74 = height;
    if ((int)height < (int)limit)
        return;

    MK4_NODE_AT(unsigned int, node, 0x6c) = 0;
    MK4_NODE_AT(unsigned int, node, 0x70) = 0;
    MK4_NODE_AT(unsigned int, node, 0x74) = 0;
    MK4_NODE_AT(unsigned int, node, 0x78) = 0;
    MK4_NODE_AT(unsigned int, node, 0x7c) = 0;
    MK4_NODE_AT(unsigned int, node, 0x80) = 0;
    MK4_NODE_AT(unsigned int, node, 0x4c) = 0;
    limit = MK4_NODE_AT(unsigned int, node, 0x48);
    CJ_SCRATCH_6C = limit;
    MK4_NODE_AT(unsigned int, node, 0x58) = limit;
    CJ_SCRATCH_70 = 0;

    link = MK4_NODE_AT(unsigned int, CJ_NODE, 0x18);
    CJ_CUR_NODE = link;
    CJ_SCRATCH_6C = MK4_NODE_AT(unsigned int, link, 0x34);
    MK4_NODE_AT(unsigned int, link, 0x34) = 0;

    CJ_ENTITY_IDX = (CJ_NODE == CJ_P1_NODE) ? CJ_P1_PROBE : CJ_P2_PROBE;
    ScaledLoadJmpIfNonzero();
}
#else
__declspec(naked) void CjChainResetThreshold(void) {
    __asm {
        mov     ecx, dword ptr [g_cj_0054205c]
        push    esi
        xor     esi, esi
        push    edi
        cmp     ecx, esi
        _emit   0fh
        _emit   84h
        _emit   26h
        _emit   01h
        _emit   00h
        _emit   00h
        mov     eax, dword ptr [ecx*4 + 0x44]
        cmp     eax, esi
        mov     dword ptr [g_walkCallback], eax
        _emit   74h
        _emit   19h
        mov     dword ptr [g_currentNodeIdx], eax
        call    eax
        cmp     dword ptr [g_framePauseFlag], esi
        _emit   0fh
        _emit   85h
        _emit   03h
        _emit   01h
        _emit   00h
        _emit   00h
        mov     ecx, dword ptr [g_cj_0054205c]
        mov     eax, dword ptr [ecx*4 + 0x4c]
        cmp     eax, esi
        mov     dword ptr [g_eventQueueCurrent], eax
        _emit   0fh
        _emit   84h
        _emit   0e9h
        _emit   00h
        _emit   00h
        _emit   00h
        add     eax, dword ptr [ecx*4 + 0x70]
        mov     dword ptr [g_walkCallback], eax
        mov     dword ptr [ecx*4 + 0x70], eax
        _emit   0fh
        _emit   88h
        _emit   0d0h
        _emit   00h
        _emit   00h
        _emit   00h
        mov     ecx, dword ptr [g_cj_0054205c]
        mov     eax, dword ptr [ecx*4 + 0x18]
        mov     dword ptr [g_currentNodeIdx], eax
        mov     edx, dword ptr [eax*4 + 0x34]
        mov     dword ptr [g_chainAccumCur], edx
        mov     edi, dword ptr [ecx*4 + 0x48]
        mov     dword ptr [g_eventQueueCurrent], edi
        mov     eax, dword ptr [ecx*4 + 0x58]
        add     eax, edx
        mov     edx, dword ptr [g_walkCallback]
        add     eax, edx
        cmp     eax, edi
        mov     dword ptr [g_eventQueueWorkType], eax
        _emit   0fh
        _emit   8ch
        _emit   86h
        _emit   00h
        _emit   00h
        _emit   00h
        lea     eax, [ecx*4 + 0]
        mov     ecx, dword ptr [ecx*4 + 0x48]
        mov     dword ptr [eax + 0x6c], esi
        mov     dword ptr [eax + 0x70], esi
        mov     dword ptr [eax + 0x74], esi
        mov     dword ptr [eax + 0x78], esi
        mov     dword ptr [eax + 0x7c], esi
        mov     dword ptr [eax + 0x80], esi
        mov     dword ptr [eax + 0x4c], esi
        mov     dword ptr [g_walkCallback], ecx
        mov     dword ptr [eax + 0x58], ecx
        mov     eax, dword ptr [g_cj_0054205c]
        mov     dword ptr [g_eventQueueCurrent], esi
        mov     eax, dword ptr [eax*4 + 0x18]
        mov     dword ptr [g_currentNodeIdx], eax
        mov     ecx, dword ptr [eax*4 + 0x34]
        mov     dword ptr [g_walkCallback], ecx
        mov     dword ptr [eax*4 + 0x34], esi
        mov     eax, dword ptr [g_cj_0054205c]
        mov     ecx, dword ptr [g_player1NodeIdx]
        mov     edx, dword ptr [g_gtPlayerProbe2]
        cmp     eax, ecx
        mov     dword ptr [g_xformEntityIdx], edx
        _emit   74h
        _emit   0ch
        mov     ecx, dword ptr [g_gtPlayerProbe1]
        mov     dword ptr [g_xformEntityIdx], ecx
        call    ScaledLoadJmpIfNonzero
        pop     edi
        pop     esi
        ret
    }
}
#endif
