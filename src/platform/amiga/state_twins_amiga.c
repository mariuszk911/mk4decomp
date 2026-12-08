/* Functions the state-handler lifter cannot translate: they hand
 * arena strings to a host C function that wants real pointers.
 *
 * The twin in src/engine/sprintf2_way_select.c is not usable here either: it
 * passes the addresses of its host globals rather than the arena strings at
 * 0x53a1c0 and 0x4d56c8/d0, and it is not part of the native closure. */
#include "portable/mem_model.h"

extern int Helper_Sprintf(char *buf, const char *fmt, ...);

#define G(va) (*(unsigned int *)MK4_PTR(va))

/* @addr 0x00426550: format the number in g_walkCallback for the text node. */
void Sprintf2WaySelect(void)
{
    const char *fmt = (const char *)MK4_PTR(G(0x542084u) == 2u ? 0x4d56c8u
                                                               : 0x4d56d0u);

    G(0x542044u) = 0x53a1c0u >> 2;
    Helper_Sprintf((char *)MK4_PTR(0x53a1c0u), fmt, (int)G(0x54206cu));
}

/* @addr 0x004b4600: the Glide renderer's busy reset. It calls a stdcall
 * import (callee pops its two arguments), which the lifter cannot model, so
 * every caller (InstallSelfStateMachine6 among them) was left an empty stub.
 * Glide (renderer 1) never runs on the Amiga: with g_renderer1_active
 * (0x7affe4) or g_renderer1_busy (0x7afff0) clear the original returns at
 * once; otherwise only the busy flag is cleared, as there is no import. */
void EarlyOutDualPushIATStore(void)
{
    if (G(0x7affe4u) == 0u || G(0x7afff0u) == 0u)
        return;
    G(0x7afff0u) = 0u;
}
