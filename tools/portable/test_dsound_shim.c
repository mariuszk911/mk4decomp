/* Host test: DirectSound shim + mixer, driven the way the engine drives them
 * (raw vtable slot calls by byte offset). No audio device needed. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "platform/pal.h"
#include "../../src/platform/common/audio_mixer.h"
#include "../../src/platform/common/dsound_shim.h"

/* The PAL is not linked here; the shim only needs these four. */
int MK4_PalAudioStart(unsigned r, MK4AudioFill f, void *u) { (void)r; (void)f; (void)u; return -1; }
void MK4_PalAudioStop(void) {}
void MK4_PalAudioLock(void) {}
void MK4_PalAudioUnlock(void) {}

typedef long (*Fn)();
#define VT(o) (*(Fn *)((char *)(*(void **)(o)) + (OFF)))
#define CALL(obj, off, ...) ((long (*)())(*(Fn *)((char *)(*(void **)(obj)) + (off))))((obj), ##__VA_ARGS__)

#define RATE 11025u

static void *mkbuf(void *ds, unsigned bytes, unsigned rate, int ch, int bits)
{
    MK4WaveFormat wf;
    MK4DSBufferDesc d;
    void *b = 0;

    wf.tag = 1;
    wf.channels = (unsigned short)ch;
    wf.samples_per_sec = rate;
    wf.bits = (unsigned short)bits;
    wf.block_align = (unsigned short)(ch * bits / 8);
    wf.avg_bytes_per_sec = rate * wf.block_align;
    wf.extra = 0;
    d.size = 0x14;
    d.flags = 0xe2;
    d.buffer_bytes = bytes;
    d.reserved = 0;
    d.wfx = &wf;
    assert(CALL(ds, 0x0c, &d, &b, 0) == 0 && b);
    return b;
}

static void fill8(void *b, unsigned char v)
{
    void *p1 = 0, *p2 = 0;
    unsigned n1 = 0, n2 = 0;

    assert(CALL(b, 0x2c, 0, 0, &p1, &n1, &p2, &n2, 2) == 0);
    assert(p1 && n1 && !p2 && n2 == 0);
    memset(p1, v, n1);
    assert(CALL(b, 0x4c, p1, n1, p2, n2) == 0);
}

static void render(short *out, int frames)
{
    MK4Mix_Render(0, out, frames);
}

static int near(int a, int b, int tol)
{
    return a >= b - tol && a <= b + tol;
}

int main(void)
{
    void *ds = 0, *prim = 0, *b, *b2, *d;
    short out[2 * 400];
    unsigned st = 99, hz = 0, pos = 0, wr = 0;
    long vol = 1;
    MK4DSBufferDesc pd = { 0x14, 0x81, 0, 0, 0 };
    int i;

    assert(MK4_DirectSoundCreateNoDevice(RATE, &ds) == 0 && ds);
    assert(CALL(ds, 0x18, 0, 3) == 0); /* SetCooperativeLevel */
    assert(CALL(ds, 0x0c, &pd, &prim, 0) == 0 && prim);
    assert(CALL(prim, 0x3c, 0) == 0);  /* SetVolume on the primary = master */

    /* Plays at unity: 8-bit 0xC0 -> (192-128)<<8 = 16384 on both channels. */
    b = mkbuf(ds, 1000, RATE, 1, 8);
    fill8(b, 0xC0);
    assert(CALL(b, 0x3c, 0) == 0);
    assert(CALL(b, 0x24, &st) == 0 && st == 0);
    assert(CALL(b, 0x30, 0, 0, 0) == 0);
    assert(CALL(b, 0x24, &st) == 0 && st == MK4DSBSTATUS_PLAYING);
    render(out, 100);
    for (i = 0; i < 100; i++)
        assert(out[2 * i] == 16384 && out[2 * i + 1] == 16384);
    assert(CALL(b, 0x10, &pos, &wr) == 0 && pos == 100);

    /* Volume -6 dB ~ half. */
    assert(CALL(b, 0x34, 0) == 0);
    assert(CALL(b, 0x3c, -600) == 0);
    assert(CALL(b, 0x18, &vol) == 0 && vol == -600);
    render(out, 10);
    assert(near(out[0], 8211, 40));

    /* Pan hard right: left channel silent, right at the volume. */
    assert(CALL(b, 0x3c, 0) == 0);
    assert(CALL(b, 0x40, 10000) == 0);
    render(out, 10);
    assert(out[0] == 0 && out[1] == 16384);
    assert(CALL(b, 0x40, -10000) == 0);
    render(out, 10);
    assert(out[0] == 16384 && out[1] == 0);
    assert(CALL(b, 0x40, 0) == 0);

    /* Stop removes it. */
    assert(CALL(b, 0x48) == 0);
    render(out, 10);
    assert(out[0] == 0);
    assert(CALL(b, 0x24, &st) == 0 && st == 0);

    /* Short one-shot finishes, rewinds, reports not playing. */
    b2 = mkbuf(ds, 100, RATE, 1, 8);
    fill8(b2, 0xC0);
    assert(CALL(b2, 0x30, 0, 0, 0) == 0);
    render(out, 200);
    assert(out[2 * 99] == 16384 && out[2 * 100] == 0 && out[2 * 199] == 0);
    assert(CALL(b2, 0x24, &st) == 0 && st == 0);
    assert(CALL(b2, 0x10, &pos, &wr) == 0 && pos == 0);

    /* Looping keeps going past the end. */
    assert(CALL(b2, 0x30, 0, 0, MK4DSBPLAY_LOOPING) == 0);
    render(out, 400);
    assert(out[2 * 399] == 16384);
    assert(CALL(b2, 0x24, &st) == 0 && st == (MK4DSBSTATUS_PLAYING | MK4DSBSTATUS_LOOPING));
    assert(CALL(b2, 0x48) == 0);

    /* Frequency: a source at 2x the output rate ends in half the frames. */
    assert(CALL(b2, 0x44, RATE * 2) == 0);
    assert(CALL(b2, 0x20, &hz) == 0 && hz == RATE * 2);
    assert(CALL(b2, 0x30, 0, 0, 0) == 0);
    render(out, 100);
    assert(out[2 * 49] == 16384 && out[2 * 51] == 0);
    assert(CALL(b2, 0x44, 0) == 0 && (CALL(b2, 0x20, &hz), hz == RATE));

    /* Duplicate shares the PCM but plays on its own; two voices sum+clip. */
    assert(CALL(ds, 0x14, b, &d) == 0 && d);
    assert(CALL(b, 0x3c, 0) == 0 && CALL(d, 0x3c, 0) == 0);
    fill8(b, 0xFF); /* (255-128)<<8 = 32512 */
    assert(CALL(b, 0x30, 0, 0, 0) == 0 && CALL(d, 0x30, 0, 0, 0) == 0);
    render(out, 10);
    assert(out[0] == 32767);
    assert(CALL(b, 0x48) == 0 && CALL(d, 0x48) == 0);

    /* Master volume (primary) scales everything. */
    assert(CALL(prim, 0x3c, -600) == 0);
    assert(CALL(b, 0x34, 0) == 0 && CALL(b, 0x30, 0, 0, 0) == 0);
    render(out, 4);
    assert(near(out[0], 16300, 80));
    assert(CALL(b, 0x48) == 0);
    assert(CALL(prim, 0x3c, 0) == 0);

    /* 16-bit stereo, native shorts. */
    {
        void *s = mkbuf(ds, 4 * 20, RATE, 2, 16), *p1, *p2;
        unsigned n1, n2;
        short *pcm;

        assert(CALL(s, 0x2c, 0, 0, &p1, &n1, &p2, &n2, 2) == 0 && n1 == 80);
        pcm = (short *)p1;
        for (i = 0; i < 20; i++) {
            pcm[2 * i] = 1000;
            pcm[2 * i + 1] = -2000;
        }
        assert(CALL(s, 0x4c, p1, n1, p2, n2) == 0);
        assert(CALL(s, 0x30, 0, 0, 0) == 0);
        render(out, 10);
        assert(out[0] == 1000 && out[1] == -2000);
        assert(CALL(s, 0x08) == 0);
    }

    /* Worst-case interpolation delta must not overflow or click. */
    {
        void *w = mkbuf(ds, 4 * 8, RATE * 2 / 3, 2, 16), *p1, *p2;
        unsigned n1, n2;
        short *pcm;

        assert(CALL(w, 0x2c, 0, 0, &p1, &n1, &p2, &n2, 2) == 0);
        pcm = (short *)p1;
        for (i = 0; i < 8; i++) {
            pcm[2 * i] = (i & 1) ? 32767 : -32768;
            pcm[2 * i + 1] = pcm[2 * i];
        }
        assert(CALL(w, 0x30, 0, 0, MK4DSBPLAY_LOOPING) == 0);
        render(out, 400);
        for (i = 0; i < 400; i++)
            assert(out[2 * i] >= -32768 && out[2 * i] <= 32767 && out[2 * i] == out[2 * i + 1]);
        /* Midpoint between -32768 and 32767 is ~0: monotonic ramp, no wrap. */
        assert(CALL(w, 0x34, 0) == 0);
        render(out, 3);
        assert(out[0] == -32768 && out[2] > out[0] && out[4] > out[2] - 40000);
        assert(CALL(w, 0x08) == 0);
    }

    /* Invalid input is refused, not crashed on. */
    {
        MK4DSBufferDesc bad = { 0x14, 0xe2, 100, 0, 0 };
        void *x = 0;

        assert(CALL(ds, 0x0c, &bad, &x, 0) == MK4DS_E_INVALIDPARAM && !x);
    }

    /* Release everything: nothing leaks. */
    assert(CALL(b, 0x08) == 0 && CALL(b2, 0x08) == 0 && CALL(d, 0x08) == 0);
    assert(CALL(prim, 0x08) == 0);
    assert(MK4DS_LiveBuffers() == 0);
    assert(CALL(ds, 0x08) == 0);

    puts("test_dsound_shim: OK");
    return 0;
}
