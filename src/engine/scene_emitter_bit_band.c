/**
 * PendingMatch_BootStateTriple - 0x00429ef0, the scene build's emitter bit.
 *
 * ScenePostInitSequencer calls this in the middle of building a scene, and
 * in the native build it was a weak no-op: one STUBHIT per run, at exactly
 * the one scene build a match performs. The symbol is 3861 bytes, but that
 * is a blob - the ENTRY is three instructions, and the rest are packed
 * bodies with their own callers (0x429f20 and 0x429f30 are the constructors
 * the scene table at 0x4e2948 holds at +8 of entries 3 and 4).
 *
 * What it does: raise bit 3 on the particle emitter node's +0x34 flags, and
 * leave the emitter as the current node. The emitter handle lives at
 * 0x535e6c and ScenePostInitSequencer has just filled the node's +0x54 /
 * +0x58 / +0x5c / +0x3c from the scene record, so this is the "emitter is
 * configured" bit going up at the end of that block.
 *
 * NATIVE-ONLY twin: the matching build synthesizes the original bytes.
 */
#ifdef NON_MATCHING

#include "portable/mem_model.h"

#define g_particleEmitterNode (*(unsigned int *)MK4_VA(unsigned int, 0x535e6cu))
#define g_currentNodeIdx      (*(unsigned int *)MK4_VA(unsigned int, 0x542044u))
#define g_walkCallback        (*(unsigned int *)MK4_VA(unsigned int, 0x54206cu))

void PendingMatch_BootStateTriple(void)
{
    unsigned int node = g_particleEmitterNode;
    unsigned int v;

    g_currentNodeIdx = node;
    v = MK4_NODE_AT(unsigned int, node, 0x34) | 8u;
    g_walkCallback = v;
    MK4_NODE_AT(unsigned int, node, 0x34) = v;
}

#endif /* NON_MATCHING */
