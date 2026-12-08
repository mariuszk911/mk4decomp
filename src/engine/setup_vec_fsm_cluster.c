/**
 * Auto-split from misc_matchesQQ.c
 */
#include "engine/scenegraph.h"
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
#ifndef NON_MATCHING
extern void Mul10Tail(unsigned int a, unsigned int b);
#endif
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

extern void SetupVecFsmCluster(void);
extern void MStackDualDiffSequencer(void);

/* @addr 0x0043e2d0 (259b game) - mstack-push cj, then helper call + 3 Mul10Tail.
 *   mstack-push g_cj_0054205c; g_cj_0054205c = g_currentNodeIdx;
 *   g_eventQueueEnd = baseSel[+0x64]; call SetupVecFsmCluster; if pause? final-ret.
 *   esi = scaledInit*4 base. 3x Mul10Tail for fields +0x78/+0x7c/+0x80 with 0x9999 mod;
 *   then g_xformEntityIdx = g_eventQueueSeed + 0x15; g_eventQueueCurrent = 0x2b85;
 *   g_eventQueueWorkType = 0x20; call MStackDualDiffSequencer; if pause? final-ret.
 *   mstack-pop g_cj_0054205c; ret.
 */
extern unsigned int g_eventQueueSeed;

#ifdef NON_MATCHING
#include "portable/mem_model.h"

extern int Mul10Tail(int a, int b);
extern void SetupVecFsmCluster(void);
extern void MStackDualDiffSequencer(void);

/* 0x43e2d0. With the current node as the group, runs SetupVecFsmCluster on
 * the controller's phase word (+0x64), damps the node's velocity
 * (+0x78/+0x7c/+0x80) to 0.6 (0x9999), then runs the diff sequencer on the
 * launch source's position (0x52ab10 + 0x15) with gain 0x2b85 and 0x20
 * steps. The previous group is saved on the matrix stack and restored. */
#define HM_TOP     (*MK4_VA(unsigned int, 0x4d57acu))
#define HM_GROUP   (*MK4_VA(unsigned int, 0x54205cu))
#define HM_NODE    (*MK4_VA(unsigned int, 0x542044u))
#define HM_PAUSED  (*MK4_VA(unsigned int, 0x541e6cu) != 0)

void HelperCallTripleMul10(void)
{
    unsigned int node, off;

    HM_TOP++;
    *(unsigned int *)MK4_PTR(HM_TOP * 4) = HM_GROUP;
    HM_GROUP = HM_NODE;
    *MK4_VA(unsigned int, 0x542054u) =
        MK4_NODE_AT(unsigned int, *MK4_VA(unsigned int, 0x542060u), 0x64);
    SetupVecFsmCluster();
    if (HM_PAUSED)
        return;                     /* abort: the push leaks */

    node = HM_NODE;
    for (off = 0x78; off <= 0x80; off += 4) {
        int v = (int)MK4_NODE_AT(unsigned int, node, off);

        *MK4_VA(unsigned int, 0x54206cu) = (unsigned int)v;
        v = Mul10Tail(0x9999, v);
        *MK4_VA(unsigned int, 0x54206cu) = (unsigned int)v;
        MK4_NODE_AT(unsigned int, node, off) = (unsigned int)v;
    }

    *MK4_VA(unsigned int, 0x542070u) = 0x2b85;
    *MK4_VA(unsigned int, 0x542048u) = *MK4_VA(unsigned int, 0x52ab10u) + 0x15;
    *MK4_VA(unsigned int, 0x542074u) = 0x20;
    MStackDualDiffSequencer();
    if (HM_PAUSED)
        return;

    HM_GROUP = *(unsigned int *)MK4_PTR(HM_TOP * 4);
    HM_TOP--;
}
#else
__declspec(naked) void HelperCallTripleMul10(void) {
    __asm {
        mov     eax, dword ptr [g_matrixStackTop]
        mov     ecx, dword ptr [g_cj_0054205c]
        inc     eax
        push    esi
        mov     dword ptr [g_matrixStackTop], eax
        mov     dword ptr [eax*4 + 0], ecx
        mov     edx, dword ptr [g_currentNodeIdx]
        mov     eax, dword ptr [g_baseSel]
        mov     dword ptr [g_cj_0054205c], edx
        mov     ecx, dword ptr [eax*4 + 0x64]
        mov     dword ptr [g_eventQueueEnd], ecx
        call    SetupVecFsmCluster
        mov     eax, dword ptr [g_framePauseFlag]
        test    eax, eax
        _emit   0fh
        _emit   85h
        _emit   0b8h
        _emit   00h
        _emit   00h
        _emit   00h
        mov     edx, dword ptr [g_currentNodeIdx]
        mov     eax, dword ptr [edx*4 + 0x78]
        lea     esi, [edx*4 + 0]
        push    eax
        push    0x9999
        mov     dword ptr [g_walkCallback], eax
        call    Mul10Tail
        mov     dword ptr [g_walkCallback], eax
        add     esp, 8
        mov     dword ptr [esi + 0x78], eax
        mov     eax, dword ptr [esi + 0x7c]
        push    eax
        push    0x9999
        mov     dword ptr [g_walkCallback], eax
        call    Mul10Tail
        mov     dword ptr [g_walkCallback], eax
        add     esp, 8
        mov     dword ptr [esi + 0x7c], eax
        mov     eax, dword ptr [esi + 0x80]
        push    eax
        push    0x9999
        mov     dword ptr [g_walkCallback], eax
        call    Mul10Tail
        mov     dword ptr [g_walkCallback], eax
        mov     dword ptr [esi + 0x80], eax
        mov     eax, dword ptr [g_eventQueueSeed]
        add     esp, 8
        add     eax, 0x15
        mov     dword ptr [g_eventQueueCurrent], 0x2b85
        mov     dword ptr [g_xformEntityIdx], eax
        mov     dword ptr [g_eventQueueWorkType], 0x20
        call    MStackDualDiffSequencer
        mov     eax, dword ptr [g_framePauseFlag]
        test    eax, eax
        _emit   75h
        _emit   18h
        mov     eax, dword ptr [g_matrixStackTop]
        mov     ecx, dword ptr [eax*4 + 0]
        dec     eax
        mov     dword ptr [g_cj_0054205c], ecx
        mov     dword ptr [g_matrixStackTop], eax
        pop     esi
        ret
    }
}
#endif
