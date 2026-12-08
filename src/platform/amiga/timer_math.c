#include "timer_math.h"

u32 MK4_EclockToMicros(u32 hi, u32 lo, u32 freq)
{
    unsigned long long ticks;
    unsigned long long secs;
    unsigned long long rem;

    if (freq == 0)
        return 0;

    ticks = ((unsigned long long)hi << 32) | (unsigned long long)lo;
    /* Reduce before scaling: ticks * 1e6 overflows 64 bits after ~301 days. */
    secs = ticks / (unsigned long long)freq;
    rem = ticks % (unsigned long long)freq;
    return (u32)(secs * 1000000ULL +
                 (rem * 1000000ULL) / (unsigned long long)freq);
}

u32 MK4_EclockToMillis(u32 hi, u32 lo, u32 freq)
{
    unsigned long long ticks;
    unsigned long long secs;
    unsigned long long rem;

    if (freq == 0)
        return 0;

    ticks = ((unsigned long long)hi << 32) | (unsigned long long)lo;
    secs = ticks / (unsigned long long)freq;
    rem = ticks % (unsigned long long)freq;
    return (u32)(secs * 1000ULL +
                 (rem * 1000ULL) / (unsigned long long)freq);
}

void MK4_MsToTimer(unsigned long ms, u32 *secs, u32 *micro)
{
    if (secs != 0)
        *secs = (u32)(ms / 1000ul);
    if (micro != 0)
        *micro = (u32)((ms % 1000ul) * 1000ul);
}
