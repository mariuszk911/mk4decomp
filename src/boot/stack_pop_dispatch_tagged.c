/**
 * Auto-split from misc_matchesPP.c
 */
#include "engine/scenegraph.h"
#include "game/tick.h"

#ifndef MK4_ARENA   /* aliased below for the relocated targets */
extern unsigned int g_currentNodeIdx;
extern unsigned int g_baseSel;
#endif

/* --- MK4_ARENA: fixed-VA globals as arena aliases (alias_globals.py) --- */
#ifdef MK4_ARENA
#include "portable/mem_model.h"
#define g_baseSel (*(unsigned int *)MK4_VA(unsigned int, 0x542060u))
#define g_currentNodeIdx (*(unsigned int *)MK4_VA(unsigned int, 0x542044u))
#define g_walkCallback (*(unsigned int *)MK4_VA(unsigned int, 0x54206cu))
#endif


/* @addr 0x0041f780 (77b)
 *   eax = [g_baseSel*4+4] - 1 → g_scaledInit; edx = [eax*4+0]
 *   → g_walkCallback; [g_baseSel*4+4] = eax (decrement);
 *   eax = walk; eax >>= 24; → [g_baseSel*4+0x84];
 *   eax = walk & 0xffffff → walk; jmp eax.
 *   Hand-rolled tail-dispatch: pops a 24-bit "next" + 8-bit "tag"
 *   from a stack-of-callbacks, invokes the next.
 */
void StackPopDispatchTagged(void) {
    unsigned int base = g_baseSel;
    unsigned int top = *(unsigned int *)MK4_PTR((base * 4 + 4)) - 1;
    unsigned int walk;
    g_currentNodeIdx = top;
    g_walkCallback = (void (*)(void))*(unsigned int *)MK4_PTR((top * 4));
    *(unsigned int *)MK4_PTR((base * 4 + 4)) = top;
    ((ScenegraphNode *)MK4_PTR((g_baseSel * 4)))->install_flag = (unsigned int)((int)g_walkCallback >> 24);
    walk = (unsigned int)g_walkCallback & 0xffffff;
    g_walkCallback = (void (*)(void))walk;
#ifdef TARGET_SDL
    /* MK4_TRACE_TSTACK: every tagged pop. The pop does NOT store the new top;
     * the continuation is expected to either re-push itself (install-self)
     * or to commit the pop by writing +4. A continuation that does neither
     * is re-run forever; one that commits without ever pushing walks +4 down
     * below the stack base (node+0x88) into the previous node's tail. */
    { extern void SDL_Log(const char *, ...); extern char *getenv(const char *);
      extern unsigned int g_mk4FrameNo; static int tr = -1;
      if (tr < 0) tr = getenv("MK4_TRACE_TSTACK") != 0;
      if (tr) SDL_Log("TSTACK f=%u node=%x top=%x(base+%d) walk=%06x tag=%x",
                      g_mk4FrameNo, base * 4, top * 4, (int)(top * 4 - (base * 4 + 0x88)),
                      walk, (unsigned int)(top ? *(unsigned int *)MK4_PTR(top * 4) >> 24 : 0)); }
#endif
    ((void (*)(void))MK4_ResolveCode(walk))();
}
