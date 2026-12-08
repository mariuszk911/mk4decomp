/*
 * Single-producer / single-consumer ring of interleaved s16 stereo frames,
 * for music decoded ahead of the mixer (the Amiga's decoder Process writes,
 * the mixer Process reads). No locks: each side owns one index, and indices
 * are aligned 32-bit words, written once per transfer after the data. The
 * capacity is a power of two; indices run freely and wrap.
 *
 * Reset only while neither side is in the ring (the Amiga glue detaches the
 * mixer stream first and resets from the producer).
 */
#ifndef MK4_PLATFORM_MUSIC_RING_H
#define MK4_PLATFORM_MUSIC_RING_H

#include <string.h>

/* Keep the data copies on the right side of the index stores. Single core
 * (68k, Emu68's JIT): a compiler barrier is enough. */
#if defined(__GNUC__)
#define MK4_MUSIC_RING_BARRIER() __asm__ __volatile__("" ::: "memory")
#else
#define MK4_MUSIC_RING_BARRIER() ((void)0)
#endif

typedef struct MK4MusicRing {
    short *buf;            /* cap * 2 shorts */
    unsigned cap;          /* frames, a power of two */
    volatile unsigned wr;  /* producer only */
    volatile unsigned rd;  /* consumer only */
} MK4MusicRing;

static void MK4MusicRing_Init(MK4MusicRing *r, short *buf, unsigned cap_frames)
{
    r->buf = buf;
    r->cap = cap_frames;
    r->wr = 0;
    r->rd = 0;
}

static void MK4MusicRing_Reset(MK4MusicRing *r)
{
    r->wr = 0;
    r->rd = 0;
}

static unsigned MK4MusicRing_Fill(const MK4MusicRing *r)
{
    return r->wr - r->rd;
}

/* Producer: the contiguous free span at the write position, in frames. */
static short *MK4MusicRing_WriteSpan(MK4MusicRing *r, unsigned *frames)
{
    unsigned wr = r->wr, at = wr & (r->cap - 1u);
    unsigned free_ = r->cap - (wr - r->rd);
    unsigned run = r->cap - at;

    *frames = free_ < run ? free_ : run;
    return r->buf + at * 2u;
}

/* Producer: publish `frames` written into the span. */
static void MK4MusicRing_Commit(MK4MusicRing *r, unsigned frames)
{
    MK4_MUSIC_RING_BARRIER();
    r->wr = r->wr + frames;
}

/* Consumer: copy up to `frames`; returns the frames copied. */
static int MK4MusicRing_Read(MK4MusicRing *r, short *dst, int frames)
{
    unsigned rd = r->rd, avail = r->wr - rd, n, at, run;

    if (frames <= 0 || avail == 0)
        return 0;
    MK4_MUSIC_RING_BARRIER(); /* read the data only after the index */
    n = avail < (unsigned)frames ? avail : (unsigned)frames;
    at = rd & (r->cap - 1u);
    run = r->cap - at;
    if (run > n)
        run = n;
    memcpy(dst, r->buf + at * 2u, run * 4u);
    if (n > run)
        memcpy(dst + run * 2u, r->buf, (n - run) * 4u);
    MK4_MUSIC_RING_BARRIER();
    r->rd = rd + n;
    return (int)n;
}

#endif
