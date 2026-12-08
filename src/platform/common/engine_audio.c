/*
 * Engine-side audio on top of the DirectSound shim (dsound_shim.c).
 *
 * The original audio layer, ported to portable C from the original bytes
 * (0x4c3490..0x4c4410, 0x4b1090..0x4b1200, 0x4ac200, 0x4be870). It keeps the
 * engine's state where the engine and its callers expect it (the fixed-VA
 * channel table and voice queue, reached through the arena seam), and drives
 * the COM objects only through their vtables, so it runs unchanged over the
 * shim on every platform that provides MK4_PalAudioStart.
 *
 * Channel table, 0x00f8fac8, 0x898 sounds x 28 bytes:
 *   +0x00 u32[4] IDirectSoundBuffer* (voice 0 is the original, 1..3 duplicates)
 *   +0x10 u32    PCM size in bytes
 *   +0x14 u16    next voice to use (round robin 0..3)
 *   +0x16 u8     flags: bit0 = loop, bit1 = release deferred until it ends
 *   +0x17 u8[4]  per-voice "started" flags
 * Voice queue, 0x00f9eb80: 16 x { s16 sound, s16 voice }, sound -1 = free.
 *
 * Known deviations: DSound_Init skips Helper_DSI_post1 (it only saves the primary
 * buffer's format and levels for shutdown); an ESF missing from the archive
 * stays silent where the original raised a fatal FSYS_fopen error. Helper_AudioStop
 * after a failed Duplicate drops the live counters below the value they never
 * reached, as the original does.
 *
 * Music (MCI / CD audio) is not here: Audio_TimerSet / Audio_TimerTick stay
 * the weak no-op stubs until the music bus is fed from the disc tracks.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "portable/mem_model.h"
#include "platform/pal.h"
#include "engine/fsys.h"
#include "portable/log.h"
#include "platform/install.h"
#include "audio_mixer.h"
#include "dsound_shim.h"
#include "music.h"

extern int TableSearch(short id);
extern void Audio_TimerTeardown(void);

#define A(T, va) (*(T *)MK4_VA(T, (va)))

#define VA_CHANNELS   0x00f8fac8u
#define VA_QUEUE      0x00f9eb80u
#define VA_VOLTBL     0x00f85b60u  /* 101 x 101 cells of { s16 volume, s16 pan } */
#define VA_ESF_PATH   0x004ffd50u  /* "c:\source\mk4\win\sound\pcmk%04ld.esf" */

#define MAX_SOUNDS    0x898u
#define QUEUE_LEN     16
#define VOICES        4

typedef struct {
    uint32_t buf[VOICES];
    uint32_t size;
    uint16_t next;
    uint8_t flags;
    uint8_t started[VOICES];
    uint8_t pad;
} Channel;

typedef struct {
    int16_t sound;
    int16_t voice;
} QueueEntry;

_Static_assert(sizeof(void *) == 4, "buffer pointers are stored as 32-bit arena values");
_Static_assert(sizeof(Channel) == 28, "channel table stride");

#define F_LOOP    0x01
#define F_DEFER   0x02

#define g_audioMute    A(uint8_t, 0x00f9efd4u)
#define g_dsoundHwnd   A(uint32_t, 0x00f9efd0u)
#define g_ctx          A(uint32_t, 0x00f9efc8u)  /* IDirectSound* */
#define g_primary      A(uint32_t, 0x00f9efccu)  /* primary IDirectSoundBuffer* */
#define g_lastSlot     A(int8_t, 0x00f9efdcu)
#define g_compactCount A(uint32_t, 0x00f9efd8u)
#define g_pending      A(uint32_t, 0x00f9efe0u)  /* set by Helper_TitleAudioStop */
#define g_bytesLive    A(uint32_t, 0x00f9efe4u)
#define g_soundsLive   A(uint32_t, 0x00f9efe8u)
#define g_shutdown     A(uint32_t, 0x00f9eff0u)
#define g_masterVol    A(uint8_t, 0x00f9efecu)

/* CD-music timer state (the original drove MCI with it). */
#define g_timerActive  A(uint32_t, 0x005438ecu)  /* CD track, 0 = none */
#define g_timerStart   A(uint32_t, 0x005438f0u)  /* seconds */
#define g_timerEnd     A(uint32_t, 0x005438f4u)
#define g_timerHandle  A(uint32_t, 0x005438f8u)
#define g_timerLastNow A(uint32_t, 0x005438fcu)
#define g_musicPaused  A(uint32_t, 0x0054390cu)  /* set while the game is paused */

static Channel *channel(unsigned id)
{
    return (Channel *)MK4_VA(Channel, VA_CHANNELS + id * (unsigned)sizeof(Channel));
}

static QueueEntry *queue(unsigned i)
{
    return (QueueEntry *)MK4_VA(QueueEntry, VA_QUEUE + i * (unsigned)sizeof(QueueEntry));
}

/* Level pair (left, right), each 0..100 -> { volume, pan } in 1/100 dB. */
static int16_t *voltbl(unsigned left, unsigned right)
{
    return (int16_t *)MK4_VA(int16_t, VA_VOLTBL + (left * 101u + right) * 4u);
}

/* ---- COM through the vtable, like the engine ---------------------------- */

typedef long (*ComFn)();
#define COM_FN(o, off) (*(ComFn *)(*(uintptr_t *)(uintptr_t)(o) + (off)))
#define COM(o, off, ...) (COM_FN(o, off)((void *)(uintptr_t)(o), ##__VA_ARGS__))

#define IDS_CreateBuffer 0x0c
#define IDS_Duplicate    0x14
#define IDS_SetCoop      0x18
#define IDS_Compact      0x1c
#define IUNK_Release     0x08
#define IDSB_GetStatus   0x24
#define IDSB_Lock        0x2c
#define IDSB_Play        0x30
#define IDSB_SetPos      0x34
#define IDSB_SetFormat   0x38
#define IDSB_SetVolume   0x3c
#define IDSB_SetPan      0x40
#define IDSB_SetFreq     0x44
#define IDSB_Stop        0x48
#define IDSB_Unlock      0x4c

/* ---- ESF: one open file at a time, as in the original ------------------- */

static int s_esf_handle;
static uint32_t s_esf_state;

#define ESF_MAGIC 0x06465345u

static const int8_t k_ima_index[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
static const int16_t k_ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19,
    21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55,
    60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157,
    173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449,
    494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282,
    1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
    4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767,
};

void ESF_Close(void)
{
    if (s_esf_handle != 0)
        FSYS_fclose(s_esf_handle);
    s_esf_handle = 0;
}

/* True when the FILESYS.DAT directory (12-byte entries at 0x7ab0e0, sorted by
 * hash) has `path`. FSYS_fopen treats a miss as fatal; the stage effect tables
 * name sounds this release does not ship, and those must just stay silent. */
static int in_archive(const char *path)
{
    unsigned key = FSYS_HashName(FSYS_NormalizePath(path));
    int lo = 0, hi = (int)A(uint32_t, 0x007af4e4u) - 1;

    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        unsigned probe = A(uint32_t, 0x007ab0e0u + (unsigned)mid * 12u);

        if (probe == key)
            return 1;
        if (probe < key)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}

/* Header: "ESF\6" then a state word. bits 0..28 = decoded byte count, 29 =
 * IMA ADPCM (else raw 8-bit), 30 = 22050 Hz (else 11025), 31 = loop. The words
 * are little endian in the file, assembled from bytes so any host reads them. */
int ESF_Open(const char *path, int *bits, int *rate, int *loop)
{
    unsigned char hdr[8];
    uint32_t magic;

    ESF_Close();
    s_esf_state = 0;
    if (!in_archive(path)) {
        static unsigned reported;

        if (reported++ < 4)
            MK4_LOG("audio: %s is not in the archive, that sound stays silent", path);
        return 0;
    }
    s_esf_handle = FSYS_fopen(path, "rb");
    memset(hdr, 0, sizeof(hdr));
    FSYS_fread(hdr, 8, 1, s_esf_handle);
    magic = hdr[0] | (hdr[1] << 8) | (hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
    s_esf_state = hdr[4] | (hdr[5] << 8) | (hdr[6] << 16) | ((uint32_t)hdr[7] << 24);
    if (magic != ESF_MAGIC)
        ShowErrorMessage("ESF_Open()");
    if (bits)
        *bits = (s_esf_state >> 29) & 1 ? 16 : 8;
    if (rate)
        *rate = (s_esf_state >> 30) & 1 ? 22050 : 11025;
    if (loop)
        *loop = (int)(s_esf_state >> 31);
    return (int)(s_esf_state & 0x1fffffffu);
}

/* IMA ADPCM, high nibble first. `bytes` is the decoded size: two bytes (one
 * s16) per nibble. Native-endian samples, which is what the mixer reads. */
void ESF_DecodeADPCM(const unsigned char *src, short *dst, int bytes, uint32_t *state)
{
    int index = (int)(*state & 0xff);
    int pred = (int32_t)*state >> 8;
    int step = k_ima_step[index];
    int n = bytes >> 1, i, byte = 0;

    for (i = 0; i < n; i++) {
        int nib, diff;

        if ((i & 1) == 0) {
            byte = *src++;
            nib = byte >> 4;
        } else {
            nib = byte & 0xf;
        }
        index += k_ima_index[nib];
        index = index < 0 ? 0 : (index > 88 ? 88 : index);
        diff = step >> 3;
        if (nib & 4)
            diff += step;
        if (nib & 2)
            diff += step >> 1;
        if (nib & 1)
            diff += step >> 2;
        pred += (nib & 8) ? -diff : diff;
        pred = pred > 32767 ? 32767 : (pred < -32768 ? -32768 : pred);
        *dst++ = (short)pred;
        step = k_ima_step[index];
    }
    *state = ((uint32_t)pred << 8) | (uint32_t)(index & 0xff);
}

/* Fill `dst` (the whole decoded size) from the open file. ADPCM is read into
 * the tail of the destination and expanded forward in place. */
void ESF_ReadData(void *dst)
{
    uint32_t bytes = s_esf_state & 0x1fffffffu;

    if (s_esf_handle == 0 || bytes == 0)
        return;
    FSYS_fseek(s_esf_handle, 8, 0);
    if ((s_esf_state >> 29) & 1) {
        uint32_t comp = (s_esf_state >> 2) & 0x7ffffffu;
        unsigned char *src = (unsigned char *)dst + bytes - comp - 1;
        uint32_t adpcm = 0;

        FSYS_fread(src, comp, 1, s_esf_handle);
        ESF_DecodeADPCM(src, (short *)dst, (int)bytes, &adpcm);
    } else {
        FSYS_fread(dst, bytes, 1, s_esf_handle);
    }
}

/* ---- voice queue --------------------------------------------------------- */

/* Next free queue slot after the last one used, or 0xff when all 16 are busy. */
static int free_slot(void)
{
    int al = (g_lastSlot + 1) & 15;

    for (;;) {
        if (queue((unsigned)al)->sound == -1) {
            g_lastSlot = (int8_t)al;
            return al;
        }
        if (al == g_lastSlot)
            return 0xff;
        al = (al + 1) & 15;
    }
}

int FreeSlotFinder(void)
{
    return free_slot();
}

/* Frees a sound's buffers, or marks it for release once a one-shot ends. */
void Helper_AudioStop(unsigned id)
{
    Channel *c;
    int i;

    if ((uint16_t)id >= MAX_SOUNDS)
        return;
    c = channel((uint16_t)id);
    if (c->buf[0] == 0)
        return;
    if (g_shutdown == 0) {
        for (i = 0; i < VOICES; i++) {
            if (c->buf[i] != 0 && c->started[i] != 0 && !(c->flags & F_LOOP)) {
                c->flags |= F_DEFER;
                return;
            }
        }
    }
    for (i = VOICES - 1; i >= 0; i--) {
        if (c->buf[i] != 0) {
            COM(c->buf[i], IDSB_Stop);
            COM(c->buf[i], IUNK_Release);
            c->buf[i] = 0;
        }
    }
    g_bytesLive -= c->size;
    g_soundsLive -= 1;
    g_compactCount += 1;
}

/* Load sound `id` from its ESF and create its four voices. A sound already
 * loaded is left alone; one marked for deferred release just loses the mark. */
void Helper_AudioRelease(unsigned id)
{
    Channel *c;
    char path[256];
    MK4WaveFormat wf;
    MK4DSBufferDesc desc;
    int bits = 0, rate = 0, loop = 0, i;
    void *p1 = 0, *p2 = 0;
    unsigned n1 = 0, n2 = 0;

    if ((uint16_t)id >= MAX_SOUNDS)
        return;
    c = channel((uint16_t)id);
    if (c->flags & F_DEFER) {
        c->flags &= (uint8_t)~F_DEFER;
        return;
    }
    if (c->buf[0] != 0)
        return;

    memset(c, 0, sizeof(*c));
    if (g_compactCount > 100) {
        g_compactCount = 0;
        if (g_ctx != 0)
            COM(g_ctx, IDS_Compact);
    }
    snprintf(path, sizeof(path), (const char *)MK4_VA(char, VA_ESF_PATH), (long)(uint16_t)id);
    c->size = (uint32_t)ESF_Open(path, &bits, &rate, &loop);
    c->next = 0;
    c->flags = (uint8_t)((c->flags & 0xf9) | (loop ? F_LOOP : 0));

    memset(&wf, 0, sizeof(wf));
    wf.tag = 1;
    wf.channels = 1;
    wf.samples_per_sec = (unsigned)rate;
    wf.block_align = (unsigned short)(bits >> 3);
    wf.avg_bytes_per_sec = (unsigned)rate * (unsigned)(bits >> 3);
    wf.bits = (unsigned short)bits;
    memset(&desc, 0, sizeof(desc));
    desc.size = 0x14;
    desc.flags = 0xe2; /* static | volume | pan | frequency */
    desc.buffer_bytes = c->size;
    desc.wfx = &wf;
    if (g_ctx != 0) {
        void *made = 0;

        COM(g_ctx, IDS_CreateBuffer, &desc, &made, 0);
        c->buf[0] = (uint32_t)(uintptr_t)made;
    }

    if (c->buf[0] != 0) {
        uint32_t b = c->buf[0];

        COM(b, IDSB_SetPos, 0);
        COM(b, IDSB_SetFreq, 0);
        COM(b, IDSB_SetPan, 0);
        COM(b, IDSB_SetVolume, 0);
        COM(b, IDSB_Lock, 0, 0, &p1, &n1, &p2, &n2, 2);
        if (p1 != 0 && n1 >= c->size)
            ESF_ReadData(p1);
        COM(b, IDSB_Unlock, p1, n1, 0, 0);
        for (i = 1; i < VOICES; i++) {
            void *dup = 0;

            COM(g_ctx, IDS_Duplicate, b, &dup);
            c->buf[i] = (uint32_t)(uintptr_t)dup;
            if (c->buf[i] == 0) {
                Helper_AudioStop(id);
                break;
            }
        }
        if (c->buf[0] != 0) {
            g_bytesLive += c->size;
            g_soundsLive += 1;
        }
    }
    ESF_Close();
}

static void apply_levels(uint32_t buf, unsigned left, unsigned right)
{
    const int16_t *cell = voltbl(left, right);

    COM(buf, IDSB_SetVolume, (long)cell[0]);
    COM(buf, IDSB_SetPan, (long)cell[1]);
}

/* Start sound `id` on its next voice. `left` / `right` are levels 0..100
 * (anything above leaves the buffer as it is). Returns the voice-queue slot,
 * or 0xff. */
int Audio_PlaySoundId(int id, int left, int right)
{
    Channel *c;
    int slot, cur;
    unsigned char l = (unsigned char)left, r = (unsigned char)right;

    if ((uint16_t)id >= MAX_SOUNDS)
        return 0xff;
    c = channel((uint16_t)id);
    if (c->buf[0] == 0)
        return 0xff;
    if (g_audioMute && !(c->flags & F_LOOP))
        return 0xff;
    cur = (int16_t)c->next;
    if (c->started[cur] != 0)
        return 0xff; /* that voice is still playing */
    slot = free_slot();
    if (slot == 0xff)
        return 0xff;
    queue((unsigned)slot)->sound = (int16_t)(uint16_t)id;
    queue((unsigned)slot)->voice = (int16_t)cur;
    if (l <= 100 && r <= 100)
        apply_levels(c->buf[cur], l, r);
    if (!g_audioMute)
        COM(c->buf[cur], IDSB_Play, 0, 0, c->flags & F_LOOP);
    c->started[cur] = 1;
    c->next = (uint16_t)((cur + 1) & 3);
    return slot;
}

/* Per-tick sweep: reap finished voices and free their queue slots. */
void Audio_UpdateChannels(void)
{
    unsigned i;

    for (i = 0; i < QUEUE_LEN; i++) {
        QueueEntry *q = queue(i);
        Channel *c;
        unsigned status = 0;
        unsigned sound;

        if (q->sound == -1)
            continue;
        sound = (unsigned)q->sound;
        c = channel(sound);
        if (c->buf[0] == 0) {
            q->sound = -1;
            continue;
        }
        COM(c->buf[q->voice], IDSB_GetStatus, &status);
        if ((c->flags & F_DEFER) && !((status & MK4DSBSTATUS_PLAYING) && !g_audioMute))
            Helper_AudioStop(sound);
        if (g_audioMute)
            continue;
        if ((status & MK4DSBSTATUS_PLAYING) && !(status & MK4DSBSTATUS_BUFFERLOST))
            continue; /* still playing */
        c->started[q->voice] = 0;
        q->sound = -1;
        if (!(status & MK4DSBSTATUS_BUFFERLOST))
            continue;
        /* Lost buffer: free it, and reload unless a release is pending. */
        Helper_AudioStop(sound);
        if (!(c->flags & F_DEFER))
            Helper_AudioRelease(sound);
    }
}

/* Re-arm voices after a pause: restart everything that was queued. */
void Helper_AudioStart(void)
{
    unsigned i;

    g_audioMute = 0;
    if (g_pending == 0)
        return;
    g_pending = 0;
    for (i = 0; i < QUEUE_LEN; i++) {
        QueueEntry *q = queue(i);
        Channel *c;

        if (q->sound == -1)
            continue;
        c = channel((unsigned)q->sound);
        if (c->buf[0] != 0 && !g_audioMute)
            COM(c->buf[q->voice], IDSB_Play, 0, 0, c->flags & F_LOOP);
    }
}

/* Pause: sweep, then stop every queued voice. */
void Helper_TitleAudioStop(void)
{
    unsigned i;

    if (g_pending != 0)
        return;
    g_pending = 1;
    Audio_UpdateChannels();
    for (i = 0; i < QUEUE_LEN; i++) {
        QueueEntry *q = queue(i);
        Channel *c;

        if (q->sound == -1)
            continue;
        c = channel((unsigned)q->sound);
        if (c->buf[0] != 0)
            COM(c->buf[q->voice], IDSB_Stop);
    }
}

/* Stop one voice (queue slot in `arg`, when `id` >= 0x898) or every voice of a
 * sound (`id` < 0x898), and rewind it. */
void Snd3DSourceCleanup(unsigned id, unsigned arg)
{
    int i;

    if ((uint16_t)id < MAX_SOUNDS) {
        Channel *c = channel((uint16_t)id);

        if (c->buf[0] == 0)
            return;
        for (i = 0; i < VOICES; i++) {
            c->started[i] = 0;
            COM(c->buf[i], IDSB_Stop);
            COM(c->buf[i], IDSB_SetPos, 0);
        }
        return;
    }
    if ((unsigned char)arg < QUEUE_LEN) {
        QueueEntry *q = queue((unsigned char)arg);
        Channel *c;

        if (q->sound == -1)
            return;
        c = channel((unsigned)q->sound);
        if (c->buf[0] == 0)
            return;
        COM(c->buf[q->voice], IDSB_Stop);
        COM(c->buf[q->voice], IDSB_SetPos, 0);
        c->started[q->voice] = 0;
        q->sound = -1;
    }
}

/* Levels (left, right 0..100) for a whole sound or for one queued voice. */
void Snd3DVolumePanSet(unsigned id, unsigned arg, unsigned left, unsigned right)
{
    unsigned l = (unsigned char)left > 100 ? 100 : (unsigned char)left;
    unsigned r = (unsigned char)right > 100 ? 100 : (unsigned char)right;

    if ((uint16_t)id < MAX_SOUNDS) {
        Channel *c = channel((uint16_t)id);
        int i;

        if (c->buf[0] == 0)
            return;
        for (i = 0; i < VOICES; i++)
            apply_levels(c->buf[i], l, r);
        return;
    }
    if ((unsigned char)arg < QUEUE_LEN) {
        QueueEntry *q = queue((unsigned char)arg);

        if (q->sound == -1 || channel((unsigned)q->sound)->buf[0] == 0)
            return;
        apply_levels(channel((unsigned)q->sound)->buf[q->voice], l, r);
    }
}

/* ---- init ---------------------------------------------------------------- */

/* The level table: cell (l, r), indexed l * 101 + r, holds { volume, pan } in
 * 1/100 dB. Volume follows the louder side on a log scale, pan the relative
 * imbalance (negative when the left side is louder). */
static void build_volume_table(void)
{
    int a, b;

    for (a = 0; a <= 100; a++) {
        for (b = a; b <= 100; b++) {
            double m = (double)b;
            double d = (double)(b - a);
            double pan = (a == 0) ? 10000.0 : (10000.0 * d * d) / (m * m);
            double vol = (b == 0) ? -1e30 : 1650.0 * log10(m * 0.01);

            if (pan > 10000.0)
                pan = 10000.0;
            if (vol < -10000.0)
                vol = -10000.0;
            if (vol > 0.0)
                vol = 0.0;
            vol -= 200.0;
            voltbl((unsigned)a, (unsigned)b)[0] = (int16_t)(int)vol;
            voltbl((unsigned)a, (unsigned)b)[1] = (int16_t)(int)pan;
            voltbl((unsigned)b, (unsigned)a)[0] = (int16_t)(int)vol;
            voltbl((unsigned)b, (unsigned)a)[1] = (int16_t)(-(int)pan);
        }
    }
}

/* Master volume 0..100, through the primary buffer. */
void Helper_TitleSetMaxVolume(unsigned vol)
{
    unsigned char v = (unsigned char)vol;

    if (g_primary == 0)
        return;
    if (v > 100)
        v = 100;
    COM(g_primary, IDSB_SetVolume, (long)voltbl(v, v)[0]);
    g_masterVol = v;
}

static int s_music_track = -1; /* what MK4_AudioFrame has loaded */

/* Start CD track `track` from `start` to `end` seconds. The original handed
 * this to MCI and re-fired it from Audio_TimerTick when the span had elapsed;
 * here the music loops itself, so the tick stays a no-op. The playback itself
 * is started by MK4_AudioFrame, which follows these globals. Optional: with no
 * Music/TrackNN.ogg the game just has no music. */
void Audio_TimerSet(int track, int start, int end, int handle)
{
    Audio_TimerTeardown();
    g_timerHandle = (uint32_t)handle;
    g_timerActive = (uint32_t)track;
    g_timerStart = (uint32_t)start;
    g_timerEnd = (uint32_t)end;
    g_timerLastNow = MK4_PalTicksMs();
    s_music_track = -1; /* restart even when it is the same track */
}

static void music_sync(void)
{
    unsigned track = g_timerActive;

    if (track == 0) {
        if (s_music_track != 0) {
            MK4Music_Stop();
            s_music_track = 0;
        }
        return;
    }
    if (g_musicPaused) {
        MK4Music_Pause(1);
        return;
    }
    if (s_music_track != (int)track) {
        s_music_track = (int)track;
        MK4Music_Play((int)track, g_timerStart, g_timerEnd); /* -1: no file, silent */
    } else {
        MK4Music_Pause(0);
    }
}

static unsigned s_primary_rate;

/* The audio half of UpdateWindowTitle (0x4b22e0), which the Win32 message pump
 * calls every loop: the options menu only writes the SFX and CD volumes
 * (0x543a90 / 0x543a88, 0..100), and this is what applies them. SFX goes to
 * the primary buffer like the original; the CD level drives the music bus.
 * The window-title and focus half stays with the Win32 layer. Call once per
 * frame; the first call applies the configured levels. */
void MK4_AudioFrame(void)
{
    static int primed;
    static int sfx = -1, cd = -1;
    int cfg_sfx = A(int, 0x00543a90u), cfg_cd = A(int, 0x00543a88u);

    if (g_primary == 0)
        return;
    if (!primed || cfg_sfx != sfx) {
        Helper_TitleSetMaxVolume((unsigned)cfg_sfx);
        sfx = cfg_sfx;
    }
    if (!primed || cfg_cd != cd) {
        unsigned v = cfg_cd < 0 ? 0 : (cfg_cd > 100 ? 100 : (unsigned)cfg_cd);

        MK4Mix_SetBusVolume(MK4_MIX_BUS_MUSIC, voltbl(v, v)[0]);
        cd = cfg_cd;
    }
    primed = 1;
    music_sync();
}

/* Primary buffer format. Returns the previous rate. */
unsigned Helper_DSI_post2(unsigned rate)
{
    unsigned old = s_primary_rate;
    MK4WaveFormat wf;

    if (g_primary == 0)
        return 0;
    memset(&wf, 0, sizeof(wf));
    wf.tag = 1;
    wf.channels = 2;
    wf.samples_per_sec = rate;
    wf.block_align = 4;
    wf.avg_bytes_per_sec = rate * 4u;
    wf.bits = 16;
    COM(g_primary, IDSB_SetFormat, &wf);
    s_primary_rate = rate;
    return old;
}

/* Replaces the original asm DSound_Init (0x4c3ef0). Returns 1 with sound,
 * 0 when there is no device (the game then continues silent). */
int DSound_Init(void *hwnd)
{
    MK4DSBufferDesc desc;
    unsigned i;
    void *ctx = 0, *prim = 0;

    g_dsoundHwnd = (uint32_t)(uintptr_t)hwnd;
    g_pending = 0;
    g_audioMute = 0;
    g_soundsLive = 0;
    g_bytesLive = 0;
    build_volume_table();
    memset(MK4_VA(unsigned char, VA_CHANNELS), 0, 0x3c28u * 4u);
    for (i = 0; i < QUEUE_LEN; i++) {
        queue(i)->sound = -1;
        queue(i)->voice = -1;
    }
    g_lastSlot = 0;
    g_ctx = 0;
    g_primary = 0;

    if (MK4_DirectSoundCreate(0, &ctx, 0) == MK4DS_OK && ctx != 0) {
        g_ctx = (uint32_t)(uintptr_t)ctx;
        COM(g_ctx, IDS_SetCoop, hwnd, 3);
        memset(&desc, 0, sizeof(desc));
        desc.size = 0x14;
        desc.flags = 0x81; /* primary | volume */
        COM(g_ctx, IDS_CreateBuffer, &desc, &prim, 0);
        g_primary = (uint32_t)(uintptr_t)prim;
    }
    Helper_DSI_post2(22050);
    Helper_TitleSetMaxVolume(100);
    return g_ctx != 0 && g_primary != 0;
}

/* ---- sound effects preloaded per stage ----------------------------------- */

/* Effect table `n` (of 47, at 0x4f7dc0): up to 170 x { s16 sound, s16 level },
 * ended by sound -1. Loads each sound that isn't already resident and sets its
 * level. */
void EffectTableWalker(unsigned n)
{
    unsigned i;

    if (n >= 0x2f)
        return;
    for (i = 0; i < 0xaa; i++) {
        int16_t *e = MK4_VA(int16_t, 0x004f7dc0u + n * 680u + i * 4u);
        int sound = e[0], file, level;

        if (sound == -1)
            break;
        if (TableSearch((short)sound) != 0)
            continue;
        file = sound <= 100 ? sound + 2000 : sound / 5;
        Helper_AudioRelease((unsigned)file);
        level = (int)((double)e[1] * 0.7874015748031495) & 0xff;
        Snd3DVolumePanSet((unsigned)file, (unsigned)-1, (unsigned)level, (unsigned)level);
    }
}
