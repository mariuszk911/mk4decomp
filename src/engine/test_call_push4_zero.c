/**
 * Auto-split from misc_matchesA.c
 */
#include "engine/scenegraph.h"

#ifndef MK4_ARENA   /* aliased below for the relocated targets */
extern unsigned int g_baseSel;
extern unsigned int g_currentNodeIdx;
#endif

/* @addr 0x004bd590 (30b): same shape with different addr
 *   mov     eax, [g_dispatchSave266]
 *   test    eax, eax
 *   je      .skip
 *   push    4
 *   call    F
 *   add     esp, 4
 * .skip:
 *   mov     [g_dispatchSave266], 0
 *   ret
 */
#ifndef MK4_ARENA   /* aliased below for the relocated targets */
extern unsigned int g_dispatchSave266;
#endif

/* --- MK4_ARENA: fixed-VA globals as arena aliases (alias_globals.py) --- */
#ifdef MK4_ARENA
#include "portable/mem_model.h"
#define g_baseSel (*(unsigned int *)MK4_VA(unsigned int, 0x542060u))
#define g_currentNodeIdx (*(unsigned int *)MK4_VA(unsigned int, 0x542044u))
#define g_dispatchSave1582 (*(unsigned int *)MK4_VA(unsigned int, 0xab5200u))
#endif

extern void PackedListVisitor(int);
#ifdef NON_MATCHING
#ifndef MK4_ARENA
extern unsigned int g_dispatchSave1582;
#endif

/* The flag at 0xab5200 is the one CleanupCallTwice (0x4bd530) sets. The
 * matching source below names it g_dispatchSave266 and gets the right
 * address only from config/reloc_sites.yaml; the portable build has no such
 * patch, so it uses the real name. */
void TestCallPush4Zero(void) {
    if (g_dispatchSave1582 != 0) {
        PackedListVisitor(4);
        g_dispatchSave1582 = 0;
    }
}
#else
void TestCallPush4Zero(void) {
    if (g_dispatchSave266 != 0) {
        PackedListVisitor(4);
        g_dispatchSave266 = 0;
    }
}
#endif
