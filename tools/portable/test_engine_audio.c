/* Host test: the engine-side audio port (src/platform/common/engine_audio.c)
 * over the DirectSound shim and mixer, on the real arena image.
 *
 * Needs build/data/arena.bin (`make arena-blob`) and, like the shim test, a
 * 32-bit build. FSYS is mocked: one synthetic ESF (raw 8-bit, looping). */
#define MK4_ARENA 1
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "portable/arena.h"
#include "portable/mem_model.h"
#include "platform/pal.h"
#include "../../src/platform/common/audio_mixer.h"
#include "../../src/platform/common/dsound_shim.h"

/* ---- PAL: pretend a device exists; the test pulls samples itself -------- */
int MK4_PalAudioStart(unsigned r, MK4AudioFill f, void *u) { (void)f; (void)u; return (int)r; }
void MK4_PalAudioStop(void) {}
void MK4_PalAudioLock(void) {}
void MK4_PalAudioUnlock(void) {}
void MK4_PlatformLog(const char *fmt, ...) { (void)fmt; }
unsigned MK4_PalTicksMs(void) { return 0; }
const char *MK4_PalDataDir(void) { return "game/"; }
void Audio_TimerTeardown(void) {}

/* ---- FSYS mock: handle 1 is a 100-byte looping raw-8-bit ESF ----------- */
static unsigned char s_file[8 + 100];
static unsigned s_pos;

static void make_file(void)
{
    unsigned state = 100u | (1u << 31); /* 100 bytes, raw 8-bit, 11025 Hz, loop */
    int i;

    memcpy(s_file, "ESF\x06", 4);
    s_file[4] = (unsigned char)state;
    s_file[5] = (unsigned char)(state >> 8);
    s_file[6] = (unsigned char)(state >> 16);
    s_file[7] = (unsigned char)(state >> 24);
    for (i = 0; i < 100; i++)
        s_file[8 + i] = (unsigned char)(0x80 + (i & 1 ? 40 : -40));
}

unsigned FSYS_HashName(const char *p) { (void)p; return 0x1234u; }
char *FSYS_NormalizePath(const char *p) { return (char *)p; }
int FSYS_fopen(const char *p, const char *m) { (void)m; s_pos = 0; (void)p; return 1; }
int FSYS_fseek(int fh, unsigned off, int whence) { (void)fh; (void)whence; s_pos = off; return 0; }
int FSYS_fclose(int fh) { (void)fh; return 0; }
int FSYS_fread(void *buf, unsigned size, unsigned count, int fh)
{
    unsigned n = size * count;

    (void)fh;
    memcpy(buf, s_file + s_pos, n);
    s_pos += n;
    return (int)count;
}
void ShowErrorMessage(const char *m) { (void)m; assert(!"unexpected engine error"); }
int TableSearch(short id) { (void)id; return 0; }

extern int DSound_Init(void *hwnd);
extern int Audio_PlaySoundId(int id, int left, int right);
extern void Audio_UpdateChannels(void);
extern void Helper_AudioRelease(unsigned id);
extern void Helper_AudioStop(unsigned id);
extern void Snd3DSourceCleanup(unsigned id, unsigned arg);
extern void Helper_TitleSetMaxVolume(unsigned vol);
extern void MK4_AudioFrame(void);
extern void ESF_DecodeADPCM(const unsigned char *src, short *dst, int bytes, unsigned *state);

#define CELL(l, r) ((short *)MK4_VA(short, 0xf85b60u + ((l) * 101u + (r)) * 4u))
#define QUEUE(i) ((short *)MK4_VA(short, 0x00f9eb80u + (i) * 4u))
#define CHAN(id) ((unsigned char *)MK4_VA(unsigned char, 0x00f8fac8u + (id) * 28u))

int main(void)
{
    short out[2 * 512];
    unsigned st = 0;
    int slot, i, l, r;

    if (!MK4_ArenaInitFromFile("build/data/arena.bin")) {
        puts("FATAL: build/data/arena.bin missing (make arena-blob)");
        return 2;
    }
    make_file();
    /* One archive entry: key 0x1234, so the mock "file" is in the archive. */
    *(unsigned *)MK4_VA(unsigned, 0x007af4e4u) = 1;
    *(unsigned *)MK4_VA(unsigned, 0x007ab0e0u) = 0x1234u;

    assert(DSound_Init(0) == 1);

    /* Level table, checked against the original DSound_Init run in an x86
     * emulator: cell (l, r) = { volume, pan } in 1/100 dB. */
    assert(CELL(0, 1)[0] == -3500 && CELL(0, 1)[1] == 10000);
    assert(CELL(1, 0)[0] == -3500 && CELL(1, 0)[1] == -10000);
    assert(CELL(100, 100)[0] == -200 && CELL(100, 100)[1] == 0);
    assert(CELL(50, 50)[1] == 0);
    for (l = 0; l <= 100; l += 7)
        for (r = 0; r <= 100; r += 11)
            if (l || r) /* cell (0,0) is silence, its pan is moot */
                assert(CELL(l, r)[0] == CELL(r, l)[0] && CELL(l, r)[1] == -CELL(r, l)[1]);

    /* Queue starts empty; an unloaded sound does not play. */
    for (i = 0; i < 16; i++)
        assert(QUEUE(i)[0] == -1);
    assert(Audio_PlaySoundId(7, 100, 100) == 0xff);

    /* Load sound 7: four voices, size from the ESF, loop flag from bit 31. */
    Helper_AudioRelease(7);
    assert(*(unsigned *)(CHAN(7)) != 0 && *(unsigned *)(CHAN(7) + 12) != 0);
    assert(*(unsigned *)(CHAN(7) + 16) == 100);
    assert(CHAN(7)[0x16] & 1);

    /* Play: the finder starts after the last slot used (0 after init), so the
     * first sound gets slot 1. */
    slot = Audio_PlaySoundId(7, 100, 100);
    assert(slot == 1 && QUEUE(1)[0] == 7 && QUEUE(1)[1] == 0);
    MK4Mix_Render(0, out, 64);
    /* first sample is -40 << 8; buffer level -2 dB plus master -2 dB */
    assert(out[0] < -6400 && out[0] > -6500);
    /* A second trigger uses the next voice and the next queue slot. */
    assert(Audio_PlaySoundId(7, 100, 100) == 2);
    /* Looping sounds stay queued across a sweep. */
    Audio_UpdateChannels();
    assert(QUEUE(1)[0] == 7 && QUEUE(2)[0] == 7);

    /* Cleanup of one queued voice and of the whole sound. */
    Snd3DSourceCleanup(0xffff, 1);
    assert(QUEUE(1)[0] == -1);
    Snd3DSourceCleanup(7, 0);
    Audio_UpdateChannels();
    assert(QUEUE(2)[0] == -1);

    /* Stop frees the buffers (looping sounds are freed at once). */
    Helper_AudioStop(7);
    assert(*(unsigned *)(CHAN(7)) == 0);
    assert(MK4DS_LiveBuffers() == 1); /* the primary buffer is all that is left */

    /* Master volume goes through the primary buffer. */
    Helper_TitleSetMaxVolume(50);
    assert(*(unsigned char *)MK4_VA(unsigned char, 0x00f9efecu) == 50);

    /* The options-menu levels (0x543a90 SFX, 0..100) reach the master volume. */
    *(int *)MK4_VA(int, 0x00543a90u) = 100;
    *(int *)MK4_VA(int, 0x00543a88u) = 100;
    MK4_AudioFrame();
    assert(*(unsigned char *)MK4_VA(unsigned char, 0x00f9efecu) == 100);
    *(int *)MK4_VA(int, 0x00543a90u) = 30;
    MK4_AudioFrame();
    assert(*(unsigned char *)MK4_VA(unsigned char, 0x00f9efecu) == 30);

    /* IMA ADPCM: nibble 7 from state 0: +11 (step 7), then +30 (step 16). */
    {
        unsigned char src[1] = { 0x77 };
        short dst[2];

        st = 0;
        ESF_DecodeADPCM(src, dst, 4, &st);
        assert(dst[0] == 11 && dst[1] == 41);
        assert((st & 0xff) == 16);
    }

    puts("test_engine_audio: OK");
    return 0;
}
