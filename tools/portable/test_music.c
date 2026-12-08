/* Host test: optional Ogg music on the mixer's stream. It must never fail
 * loudly: missing, empty and garbage files just mean no music. A real
 * game/Music/Track02.ogg is used when it is there. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "platform/pal.h"
#include "../../src/platform/common/audio_mixer.h"
#include "../../src/platform/common/music.h"
#include "../../src/platform/common/music_decoder.h"
#include "../../src/platform/common/music_ring.h"
#include <stdlib.h>

int MK4_PalAudioStart(unsigned r, MK4AudioFill f, void *u) { (void)f; (void)u; return (int)r; }
void MK4_PalAudioStop(void) {}
void MK4_PalAudioLock(void) {}
void MK4_PalAudioUnlock(void) {}
const char *MK4_PalDataDir(void) { return "game/"; }

static int synth(void *user, short *dst, int frames)
{
    int i;

    (void)user;
    for (i = 0; i < frames; i++) {
        dst[2 * i] = 8000;
        dst[2 * i + 1] = -8000;
    }
    return frames;
}

static int silent(const short *p, int frames)
{
    int i;

    for (i = 0; i < frames * 2; i++)
        if (p[i])
            return 0;
    return 1;
}

/* The decode-ahead ring (Amiga): wrap, partial reads, a full ring. */
static void test_ring(void)
{
    static short buf[16 * 2], out[16 * 2];
    MK4MusicRing r;
    unsigned span, i, total = 0, check = 0;
    short *w;
    int round, got;

    MK4MusicRing_Init(&r, buf, 16);
    assert(MK4MusicRing_Read(&r, out, 4) == 0);
    for (round = 0; round < 50; round++) {
        /* write as much as fits, in at most two spans */
        for (i = 0; i < 2; i++) {
            unsigned k;

            w = MK4MusicRing_WriteSpan(&r, &span);
            assert(span <= 16 - MK4MusicRing_Fill(&r));
            if (span > 7)
                span = 7;
            for (k = 0; k < span; k++) {
                w[2 * k] = (short)total;
                w[2 * k + 1] = (short)~total;
                total++;
            }
            MK4MusicRing_Commit(&r, span);
        }
        assert(MK4MusicRing_Fill(&r) <= 16);
        got = MK4MusicRing_Read(&r, out, 5 + round % 9);
        for (i = 0; i < (unsigned)got; i++) {
            assert(out[2 * i] == (short)check && out[2 * i + 1] == (short)~check);
            check++;
        }
    }
    MK4MusicRing_WriteSpan(&r, &span);
    while ((got = MK4MusicRing_Read(&r, out, 16)) > 0)
        check += (unsigned)got;
    assert(check == total && MK4MusicRing_Fill(&r) == 0);
    MK4MusicRing_Reset(&r);
    assert(MK4MusicRing_Fill(&r) == 0);
    puts("test_music: ring OK");
}

/* The allocation-free decoder: a too-small heap is reported as such, and the
 * ring path gives exactly the samples a direct decode gives. */
static void test_decoder(const char *path)
{
    static short direct[2 * 8192], ringed[2 * 8192], rbuf[2 * 2048];
    MK4MusicDec *a, *b;
    MK4MusicRing r;
    unsigned char *file;
    void *wa, *wb;
    long n;
    int got = 0;
    FILE *f = fopen(path, "rb");

    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    file = (unsigned char *)malloc((size_t)n);
    assert(file && fread(file, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    wa = malloc(MK4_MUSIC_DEC_WORK);
    wb = malloc(MK4_MUSIC_DEC_WORK);
    assert(MK4MusicDec_Open(&a, file, (unsigned)n, wa, 64 * 1024, 0, 0) == MK4_MUSIC_DEC_SMALL);
    assert(MK4MusicDec_Open(&a, file, 100, wa, MK4_MUSIC_DEC_WORK, 0, 0) != MK4_MUSIC_DEC_OK);
    assert(MK4MusicDec_Open(&a, file, (unsigned)n, wa, MK4_MUSIC_DEC_WORK, 3, 4) == MK4_MUSIC_DEC_OK);
    assert(MK4MusicDec_Open(&b, file, (unsigned)n, wb, MK4_MUSIC_DEC_WORK, 3, 4) == MK4_MUSIC_DEC_OK);
    assert(MK4MusicDec_Rate(a) == 44100);
    assert(MK4MusicDec_Read(a, direct, 8192) == 8192);
    MK4MusicRing_Init(&r, rbuf, 2048);
    while (got < 8192) {
        unsigned span;
        short *w = MK4MusicRing_WriteSpan(&r, &span);

        if (span > 1000)
            span = 1000;
        if (span)
            MK4MusicRing_Commit(&r, (unsigned)MK4MusicDec_Read(b, w, (int)span));
        got += MK4MusicRing_Read(&r, ringed + got * 2, 8192 - got < 700 ? 8192 - got : 700);
    }
    assert(memcmp(direct, ringed, sizeof(direct)) == 0);
    /* a 1 s loop span keeps producing past its end */
    assert(MK4MusicDec_Read(a, direct, 8192) == 8192);
    assert(MK4MusicDec_Read(a, direct, 8192) == 8192);
    MK4MusicDec_Close(a);
    MK4MusicDec_Close(b);
    free(wa);
    free(wb);
    free(file);
    puts("test_music: decoder OK");
}

int main(void)
{
    static short out[2 * 4096];
    MK4MixStream st;
    FILE *f;
    int i;

    MK4Mix_Init(44100);

    /* Stream plumbing: resampled 22050 -> 44100, music bus and master apply. */
    st.rate = 22050;
    st.read = synth;
    st.user = 0;
    st.paused = 0;
    MK4Mix_SetStream(&st);
    MK4Mix_Render(0, out, 3000);
    assert(out[2 * 2000] == 8000 && out[2 * 2000 + 1] == -8000);
    MK4Mix_SetBusVolume(MK4_MIX_BUS_MUSIC, -600); /* -6 dB */
    MK4Mix_Render(0, out, 100);
    assert(out[0] > 3900 && out[0] < 4100);
    MK4Mix_SetBusVolume(MK4_MIX_BUS_MUSIC, 0);
    st.paused = 1;
    MK4Mix_Render(0, out, 100);
    assert(silent(out, 100));
    st.paused = 0;
    MK4Mix_SetStream(0);
    MK4Mix_Render(0, out, 100);
    assert(silent(out, 100));

    /* A very fast source must not read outside the mixer's buffer. */
    st.rate = 44100 * 2000;
    st.paused = 0;
    MK4Mix_SetStream(&st);
    for (i = 0; i < 20; i++)
        MK4Mix_Render(0, out, 1024);
    MK4Mix_SetStream(0);

    /* No usable file: refused quietly, nothing plays. */
    assert(MK4Music_PlayFile("/nonexistent/none.ogg", 0, 0) == -1);
    assert(!MK4Music_Playing());
    f = fopen("build/test/garbage.ogg", "wb");
    assert(f);
    for (i = 0; i < 5000; i++)
        fputc((i * 131 + 7) & 0xff, f);
    fclose(f);
    assert(MK4Music_PlayFile("build/test/garbage.ogg", 0, 0) == -1);
    f = fopen("build/test/empty.ogg", "wb");
    assert(f);
    fclose(f);
    assert(MK4Music_PlayFile("build/test/empty.ogg", 0, 0) == -1);
    assert(MK4Music_Play(99, 0, 0) == -1 && MK4Music_Play(-1, 0, 0) == -1);
    MK4Music_Stop();
    MK4Mix_Render(0, out, 100);
    assert(silent(out, 100));

    /* A real track, when present: plays, loops at the end mark, pauses. */
    f = fopen("game/Music/Track02.ogg", "rb");
    if (f) {
        int loud = 0, k;

        fclose(f);
        assert(MK4Music_Play(2, 0, 1) == 0 && MK4Music_Playing()); /* loop span: 1 s */
        for (k = 0; k < 120; k++) { /* ~2.7 s of output: past the end mark */
            MK4Mix_Render(0, out, 1024);
            if (!silent(out, 1024))
                loud++;
        }
        assert(loud > 100);
        MK4Music_Pause(1);
        MK4Mix_Render(0, out, 1024);
        assert(silent(out, 1024));
        MK4Music_Pause(0);
        MK4Music_Stop();
        assert(!MK4Music_Playing());
        puts("test_music: real Track02.ogg played and looped");

        /* A truncated and a damaged copy must neither crash nor hang. */
        {
            static unsigned char buf[300000];
            size_t n;

            f = fopen("game/Music/Track02.ogg", "rb");
            n = fread(buf, 1, sizeof(buf), f);
            fclose(f);
            f = fopen("build/test/trunc.ogg", "wb");
            fwrite(buf, 1, n, f);
            fclose(f);
            (void)MK4Music_PlayFile("build/test/trunc.ogg", 0, 0);
            for (k = 0; k < 400; k++)
                MK4Mix_Render(0, out, 1024);
            for (i = 20000; i < (int)n; i += 997)
                buf[i] ^= 0x5a;
            f = fopen("build/test/damaged.ogg", "wb");
            fwrite(buf, 1, n, f);
            fclose(f);
            (void)MK4Music_PlayFile("build/test/damaged.ogg", 0, 0);
            for (k = 0; k < 400; k++)
                MK4Mix_Render(0, out, 1024);
            MK4Music_Stop();
        }
    } else {
        puts("test_music: game/Music/Track02.ogg not present, skipped the real-file part");
    }
    test_ring();
    test_decoder("game/Music/Track02.ogg");
    puts("test_music: OK");
    return 0;
}
