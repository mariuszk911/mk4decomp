/**
 * Auto-split from misc_matchesJ.c
 */
#include "engine/scenegraph.h"
#include "game/tick.h"

#ifndef MK4_ARENA   /* aliased below for the relocated targets */
extern unsigned int g_baseSel;
extern unsigned int g_currentNodeIdx;
#endif

/* @addr 0x00488c00 (37b)
 *   mov     eax, 0x00500d4c
 *   push    0x004ef1f8
 *   shr     eax, 2
 *   mov     [g_xformEntityIdx], eax
 *   mov     [g_walkCallback], 0
 *   call    F
 *   add     esp, 4
 *   ret
 */
#ifndef MK4_ARENA   /* aliased below for the relocated targets */
extern void *g_dispatchSave1314;
#endif
#ifdef MK4_ARENA
extern void Cascade5StageInit(int va);   /* takes a VA: it uses va >> 2 as a node */
#else
extern int Cascade5StageInit(void *);
#endif
#ifndef MK4_ARENA   /* aliased below for the relocated targets */
extern int g_dispatchSave406;
#endif

/* --- MK4_ARENA: fixed-VA globals as arena aliases (alias_globals.py) --- */
#ifdef MK4_ARENA
#include "portable/mem_model.h"
#define g_baseSel (*(unsigned int *)MK4_VA(unsigned int, 0x542060u))
#define g_currentNodeIdx (*(unsigned int *)MK4_VA(unsigned int, 0x542044u))
#define g_dispatchSave1314 (*(unsigned int *)MK4_VA(unsigned int, 0x4ef1f8u))
#define g_dispatchSave406 (*(int *)MK4_VA(int, 0x500d4cu))
#define g_walkCallback (*(unsigned int *)MK4_VA(unsigned int, 0x54206cu))
#define g_xformEntityIdx (*(unsigned int *)MK4_VA(unsigned int, 0x542048u))
#endif

void LiteralPushCallEntZero(void) {
#ifdef MK4_ARENA   /* VA of g_dispatchSave406, not its host address */
    g_xformEntityIdx = 0x500d4cu >> 2;
#else
    g_xformEntityIdx = ((unsigned int)&g_dispatchSave406) >> 2;
#endif
    g_walkCallback = (void (*)(void))0;
#ifdef MK4_ARENA
    Cascade5StageInit(0x4ef1f8);          /* VA of g_dispatchSave1314 */
#else
    Cascade5StageInit(&g_dispatchSave1314);
#endif
}
