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

/* @addr 0x00428b20 (166b game) - install-self with accumulator overflow check:
 *   chain[sel].slot84 -> eax; clear. If !=0: eax = g_xformScratch2088 + g_currentNodeFlags;
 *     g_xformScratch2088 = eax. If eax > 0x10000: jmp StackPopDispatchTagged; ret.
 *   Else: GuardedClampStoreJmp; pause? ret.
 *   Then: walkCallback = g_xformScratch2088; g_eventQueueCurrent = g_eventQueueChild;
 *     MStackPushZeroCallPop; pause? ret;
 *     if (g_eventQueueIdx != 0) call g_eventQueueIdx; pause? ret;
 *     install self, slot84=1, g_pendingNodeType=1, framePauseFlag=1.
 */
extern void GuardedClampStoreJmp(void);

extern void FiveCallGuardSetTail(void);

#ifdef NON_MATCHING
#include "portable/mem_model.h"
#include "portable/code_va.h"

extern void GuardedClampStoreJmp(void);
extern void MStackPushZeroCallPop_PendingMatch(void);

/* 0x428b20. A wait that steps an accumulator: 0x542088 += 0x542084 each
 * frame until it passes 1.0 (0x10000), then the dispatcher takes over. The
 * first call seeds it through GuardedClampStoreJmp. Every frame hands the
 * value (0x54206c) and 0x542080 (0x542070) to the step routine, runs the
 * optional per-step callback whose code VA is in 0x542058, re-installs
 * itself as the per-frame callback and pauses. */
#define AO_NODE(off)  MK4_NODE_AT(unsigned int, *MK4_VA(unsigned int, 0x542060u), (off))
#define AO_ACC        (*MK4_VA(unsigned int, 0x542088u))
#define AO_STEP       (*MK4_VA(unsigned int, 0x542084u))
#define AO_PAUSED     (*MK4_VA(unsigned int, 0x541e6cu) != 0)

void InstallSelfAccumOverflow(void)
{
    unsigned int resumed = AO_NODE(0x84);
    unsigned int callback;

    AO_NODE(0x84) = 0;
    if (resumed != 0) {
        AO_ACC += AO_STEP;
        if ((int)AO_ACC > 0x10000) {
            StackPopDispatchTagged();
            return;
        }
    } else {
        GuardedClampStoreJmp();
        if (AO_PAUSED)
            return;
    }

    *MK4_VA(unsigned int, 0x54206cu) = AO_ACC;
    *MK4_VA(unsigned int, 0x542070u) = *MK4_VA(unsigned int, 0x542080u);
    MStackPushZeroCallPop_PendingMatch();
    if (AO_PAUSED)
        return;
    callback = *MK4_VA(unsigned int, 0x542058u);
    if (callback != 0)
        ((void (*)(void))MK4_ResolveCode(callback))();
    if (AO_PAUSED)
        return;

    AO_NODE(0x08) = MK4_CODE_VA(InstallSelfAccumOverflow);
    AO_NODE(0x84) = 1;
    *MK4_VA(unsigned int, 0x54204cu) = 1;
    *MK4_VA(unsigned int, 0x541e6cu) = 1;
}
#else
__declspec(naked) void InstallSelfAccumOverflow(void) {
    __asm {
        mov     eax, dword ptr [g_baseSel]
        push    esi
        lea     esi, [eax*4]
        mov     eax, [eax*4 + 0x84]
        mov     dword ptr [esi + 0x84], 0
        test    eax, eax
        _emit   74h
        _emit   20h
        mov     eax, dword ptr [g_xformScratch2088]
        mov     edx, dword ptr [g_currentNodeFlags]
        add     eax, edx
        cmp     eax, 0x10000
        mov     dword ptr [g_xformScratch2088], eax
        _emit   7eh
        _emit   1ah
        call    StackPopDispatchTagged
        pop     esi
        ret
        call    GuardedClampStoreJmp
        mov     eax, dword ptr [g_framePauseFlag]
        test    eax, eax
        _emit   75h
        _emit   54h
        mov     eax, dword ptr [g_xformScratch2088]
        mov     ecx, dword ptr [g_eventQueueChild]
        mov     dword ptr [g_walkCallback], eax
        mov     dword ptr [g_eventQueueCurrent], ecx
        call    MStackPushZeroCallPop_PendingMatch
        mov     eax, dword ptr [g_framePauseFlag]
        test    eax, eax
        _emit   75h
        _emit   30h
        mov     eax, dword ptr [g_eventQueueIdx]
        test    eax, eax
        _emit   74h
        _emit   02h
        call    eax
        mov     eax, dword ptr [g_framePauseFlag]
        test    eax, eax
        _emit   75h
        _emit   1ch
        mov     eax, 1
        mov     dword ptr [esi + 8], offset InstallSelfAccumOverflow
        mov     dword ptr [esi + 0x84], eax
        mov     dword ptr [g_pendingNodeType], eax
        mov     dword ptr [g_framePauseFlag], eax
        pop     esi
        ret
    }
}
#endif
