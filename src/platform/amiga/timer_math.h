/**
 * EClock arithmetic, host-testable and free of AmigaOS headers.
 *
 * timer.device's EClock counts at the video/CPU clock (709379 Hz PAL,
 * 715909 Hz NTSC). Convert the 64-bit count to microseconds.
 */
#ifndef MK4_AMIGA_TIMER_MATH_H
#define MK4_AMIGA_TIMER_MATH_H

#include "types.h"

u32 MK4_EclockToMicros(u32 hi, u32 lo, u32 freq);
u32 MK4_EclockToMillis(u32 hi, u32 lo, u32 freq);
void MK4_MsToTimer(unsigned long ms, u32 *secs, u32 *micro);

#endif /* MK4_AMIGA_TIMER_MATH_H */
