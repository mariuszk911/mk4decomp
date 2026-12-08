/* Software mixer; see audio_mixer.h. */
#include <math.h>
#include <string.h>

#include "audio_mixer.h"

#define DB_STEPS 101 /* 0 .. -100 dB in 1 dB steps; interpolated between */
#define MK4_MIX_CHUNK 256 /* frames per pass: keeps the callback stack small (AHI) */

static int s_gain_q15[DB_STEPS];
static unsigned s_out_rate = 44100;
static MK4MixVoice *s_voices[MK4_MIX_MAX_VOICES];
static int s_master_q15 = 32768;
static int s_bus_q15[MK4_MIX_BUSES] = { 32768, 32768 };
static int mul_q15(int a, int g);

#define STREAM_CHUNK 1024
static MK4MixStream *s_stream;
static short s_sbuf[(STREAM_CHUNK + 1) * 2];
static int s_sfill, s_spos;
static unsigned s_sfrac;
static void (*s_lock)(void);
static void (*s_unlock)(void);

void MK4Mix_SetLock(void (*lock)(void), void (*unlock)(void))
{
    s_lock = lock;
    s_unlock = unlock;
}

void MK4Mix_Lock(void)
{
    if (s_lock)
        s_lock();
}

void MK4Mix_Unlock(void)
{
    if (s_unlock)
        s_unlock();
}

/* 1/100 dB -> Q15 linear gain. 0 dB is exactly 32768. */
static int mb_to_q15(int mb)
{
    int i, frac, a, b;

    if (mb >= 0)
        return 32768;
    if (mb <= -(DB_STEPS - 1) * 100)
        return 0;
    mb = -mb;
    i = mb / 100;
    frac = mb % 100;
    a = s_gain_q15[i];
    b = s_gain_q15[i + 1];
    return a + (b - a) * frac / 100;
}

void MK4Mix_Init(unsigned out_rate)
{
    int i;

    /* Voices still linked by a previous owner must not look linked any more. */
    for (i = 0; i < MK4_MIX_MAX_VOICES; i++) {
        if (s_voices[i])
            s_voices[i]->linked = 0;
    }

    s_out_rate = out_rate ? out_rate : 44100;
    /* init-time only: the render path stays integer */
    for (i = 0; i < DB_STEPS; i++)
        s_gain_q15[i] = (int)(32768.0 * pow(10.0, -(double)i / 20.0) + 0.5);
    s_gain_q15[DB_STEPS - 1] = 0;
    memset(s_voices, 0, sizeof(s_voices));
    s_master_q15 = 32768;
    s_bus_q15[0] = s_bus_q15[1] = 32768;
}

unsigned MK4Mix_OutRate(void)
{
    return s_out_rate;
}

void MK4Mix_SetStream(MK4MixStream *st)
{
    MK4Mix_Lock();
    s_stream = st;
    s_sfill = 0;
    s_spos = 0;
    s_sfrac = 0;
    MK4Mix_Unlock();
}

/* Pull the stream through a one-chunk buffer and resample it linearly. */
static void mix_stream(int *acc, int frames)
{
    MK4MixStream *st = s_stream;
    unsigned step;
    int g, i;

    if (!st || st->paused || st->rate == 0)
        return;
    g = mul_q15(s_bus_q15[MK4_MIX_BUS_MUSIC], s_master_q15);
    step = ((st->rate / s_out_rate) << 16) + (((st->rate % s_out_rate) << 16) / s_out_rate);
    for (i = 0; i < frames; i++) {
        int l, r, l1, r1;

        if (s_spos + 1 >= s_sfill) {
            int got;

            /* keep the last frame so interpolation spans the refill */
            if (s_sfill > 0) {
                s_sbuf[0] = s_sbuf[(s_sfill - 1) * 2];
                s_sbuf[1] = s_sbuf[(s_sfill - 1) * 2 + 1];
                s_spos -= s_sfill - 1;
                s_sfill = 1;
            } else {
                s_sbuf[0] = s_sbuf[1] = 0;
                s_sfill = 1;
                s_spos = 0;
            }
            got = st->read(st->user, s_sbuf + 2, STREAM_CHUNK);
            if (got <= 0)
                return; /* nothing yet: silence for the rest of this pass */
            if (got > STREAM_CHUNK)
                got = STREAM_CHUNK;
            s_sfill += got;
            if (s_spos > s_sfill - 2)
                s_spos = s_sfill - 2; /* a very fast source: never read past the data */
        }
        l = s_sbuf[s_spos * 2];
        r = s_sbuf[s_spos * 2 + 1];
        l1 = s_sbuf[(s_spos + 1) * 2];
        r1 = s_sbuf[(s_spos + 1) * 2 + 1];
        l += ((l1 - l) * (int)(s_sfrac >> 1)) >> 15;
        r += ((r1 - r) * (int)(s_sfrac >> 1)) >> 15;
        acc[2 * i] += mul_q15(l, g);
        acc[2 * i + 1] += mul_q15(r, g);
        s_sfrac += step;
        s_spos += (int)(s_sfrac >> 16);
        s_sfrac &= 0xffffu;
    }
}

void MK4Mix_SetOutRate(unsigned out_rate)
{
    if (!out_rate)
        return;
    MK4Mix_Lock();
    s_out_rate = out_rate;
    MK4Mix_Unlock();
}

void MK4Mix_SetMasterVolume(int mb)
{
    MK4Mix_Lock();
    s_master_q15 = mb_to_q15(mb);
    MK4Mix_Unlock();
}

void MK4Mix_SetBusVolume(int bus, int mb)
{
    if (bus < 0 || bus >= MK4_MIX_BUSES)
        return;
    MK4Mix_Lock();
    s_bus_q15[bus] = mb_to_q15(mb);
    MK4Mix_Unlock();
}

int MK4Mix_Add(MK4MixVoice *v)
{
    int i, ok = 0;

    MK4Mix_Lock();
    if (v->linked) {
        ok = 1;
    } else {
        for (i = 0; i < MK4_MIX_MAX_VOICES; i++) {
            if (!s_voices[i]) {
                s_voices[i] = v;
                v->linked = 1;
                ok = 1;
                break;
            }
        }
    }
    MK4Mix_Unlock();
    return ok;
}

void MK4Mix_Remove(MK4MixVoice *v)
{
    int i;

    MK4Mix_Lock();
    if (v->linked) {
        for (i = 0; i < MK4_MIX_MAX_VOICES; i++) {
            if (s_voices[i] == v)
                s_voices[i] = 0;
        }
        v->linked = 0;
    }
    MK4Mix_Unlock();
}

static int mul_q15(int a, int g)
{
    return (a * g) >> 15;
}

/* One source sample for channel `c`, frame `f`. */
static int fetch(const MK4MixVoice *v, unsigned f, int c)
{
    unsigned idx = f * v->channels + (unsigned)c;

    if (v->bits == 8)
        return ((int)((const unsigned char *)v->data)[idx] - 128) << 8;
    return ((const short *)v->data)[idx];
}

static void mix_voice(MK4MixVoice *v, int *acc, int frames)
{
    unsigned nframes, step, f0, f1;
    int gl, gr, volL, volR, i;

    if (!v->playing || !v->data || v->rate == 0 || v->channels == 0)
        return;
    nframes = v->size / (unsigned)(v->channels * (v->bits >> 3));
    if (nframes == 0) {
        v->playing = 0;
        return;
    }
    volL = v->volume + (v->pan > 0 ? -v->pan : 0);
    volR = v->volume + (v->pan < 0 ? v->pan : 0);
    gl = mul_q15(mul_q15(mb_to_q15(volL), s_bus_q15[v->bus & 1]), s_master_q15);
    gr = mul_q15(mul_q15(mb_to_q15(volR), s_bus_q15[v->bus & 1]), s_master_q15);
    /* 16.16 source frames per output frame; overflow-safe for out rates < 65536 */
    step = ((v->rate / s_out_rate) << 16) + (((v->rate % s_out_rate) << 16) / s_out_rate);

    for (i = 0; i < frames; i++) {
        int l0, r0, l1, r1, l, r;

        f0 = v->pos;
        if (f0 >= nframes) {
            if (!v->looping) {
                v->playing = 0; /* DirectSound rewinds a finished buffer */
                v->pos = 0;
                v->frac = 0;
                return;
            }
            f0 %= nframes;
            v->pos = f0;
        }
        f1 = f0 + 1;
        if (f1 >= nframes)
            f1 = v->looping ? 0 : f0;

        l0 = fetch(v, f0, 0);
        l1 = fetch(v, f1, 0);
        if (v->channels == 2) {
            r0 = fetch(v, f0, 1);
            r1 = fetch(v, f1, 1);
        } else {
            r0 = l0;
            r1 = l1;
        }
        l = l0 + (((l1 - l0) * (int)(v->frac >> 1)) >> 15); /* frac>>1 keeps the product in int */
        r = r0 + (((r1 - r0) * (int)(v->frac >> 1)) >> 15);
        acc[2 * i] += mul_q15(l, gl);
        acc[2 * i + 1] += mul_q15(r, gr);

        v->frac += step;
        v->pos += v->frac >> 16;
        v->frac &= 0xffffu;
        if (v->looping && v->pos >= nframes)
            v->pos %= nframes; /* keeps GetCurrentPosition inside the buffer */
    }
}

void MK4Mix_Render(void *user, short *out, int frames)
{
    int acc[MK4_MIX_CHUNK * 2];
    int i, n, done = 0;

    (void)user;
    while (done < frames) {
        n = frames - done;
        if (n > MK4_MIX_CHUNK)
            n = MK4_MIX_CHUNK;
        memset(acc, 0, (size_t)n * 2 * sizeof(int));
        for (i = 0; i < MK4_MIX_MAX_VOICES; i++) {
            if (s_voices[i]) {
                mix_voice(s_voices[i], acc, n);
                if (!s_voices[i]->playing) {
                    s_voices[i]->linked = 0;
                    s_voices[i] = 0;
                }
            }
        }
        mix_stream(acc, n);
        for (i = 0; i < n * 2; i++) {
            int s = acc[i];

            out[(done * 2) + i] = (short)(s > 32767 ? 32767 : (s < -32768 ? -32768 : s));
        }
        done += n;
    }
}
