/* WP1.2 host test: EClock tick -> microsecond conversion.
 * QueryMicroTimer returns u32 microseconds (same 32-bit accumulator as the
 * SDL/native port), so very large counts truncate intentionally. */
#include <assert.h>

#include "timer_math.h"

int main(void)
{
    /* PAL EClock = 709379 Hz. */
    assert(MK4_EclockToMicros(0u, 0u, 709379u) == 0u);
    assert(MK4_EclockToMicros(0u, 1u, 709379u) == 1u);
    assert(MK4_EclockToMicros(0u, 5u, 709379u) == 7u);
    assert(MK4_EclockToMicros(0u, 70938u, 709379u) == 100000u);
    assert(MK4_EclockToMicros(0u, 709379u, 709379u) == 1000000u);
    assert(MK4_EclockToMicros(0u, 5u, 0u) == 0u);

    /* 2^32 ticks: the u32 micro API truncates (wraps ~71 min), same as SDL. */
    assert(MK4_EclockToMicros(1u, 0u, 709379u) == 1759578011u);
    assert(MK4_EclockToMillis(1u, 0u, 709379u) == 6054545u);

    /* Long uptime: reduce-before-scale must not overflow 64 bits. */
    assert(MK4_EclockToMicros(0xffffffffu, 0xffffffffu, 709379u) == 4030189919u);
    assert(MK4_EclockToMillis(0xffffffffu, 0xffffffffu, 709379u) == 1322585149u);
    assert(MK4_EclockToMicros(0x12345678u, 0x9abcdef0u, 709379u) == 515656181u);
    assert(MK4_EclockToMillis(0x12345678u, 0x9abcdef0u, 709379u) == 1907481135u);
    assert(MK4_EclockToMillis(0u, 709379u, 709379u) == 1000u);

    {
        u32 secs, micro;

        MK4_MsToTimer(0ul, &secs, &micro);
        assert(secs == 0u && micro == 0u);
        MK4_MsToTimer(1ul, &secs, &micro);
        assert(secs == 0u && micro == 1000u);
        MK4_MsToTimer(999ul, &secs, &micro);
        assert(secs == 0u && micro == 999000u);
        MK4_MsToTimer(1000ul, &secs, &micro);
        assert(secs == 1u && micro == 0u);
        MK4_MsToTimer(1234ul, &secs, &micro);
        assert(secs == 1u && micro == 234000u);
        MK4_MsToTimer(60000ul, &secs, &micro);
        assert(secs == 60u && micro == 0u);
    }
    return 0;
}
