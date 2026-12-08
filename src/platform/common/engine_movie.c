/*
 * ECM cinematics: the intro, the character bios and the endings.
 *
 * The original plays an ECM file from SceneFrameStepWithInputs (0x4be250), a
 * blocking loop inside a game-state handler. A worker thread
 * (ECM_PlayThread, 0x4b0a50) reads one-second groups, decodes their IMA ADPCM
 * into a 4-second looping DirectSound buffer and their video ("EDL" Huffman
 * over an "MPC" vector-quantized block) into a 4-slot ring, and suspends
 * itself; the per-frame driver (EcmStreamTickAdvance, 0x4b0db0) resumes it
 * at every group boundary, expands one frame (EcmFrameDecode, 0x4bec30),
 * paces it to 15 fps and starts the audio. SmoothShiftBlit (0x4bea80) then
 * writes the 320x240 8-bit frame into the locked back buffer.
 *
 * This is the same sequence without the thread. The thread's work, reading
 * and decoding up to three groups ahead of the frame on screen, is cut into
 * small steps (a read of READ_CHUNK bytes, or the decode of a whole group)
 * that run in the wait before each frame's deadline, so a slow disk does not
 * stall the frame at a group boundary. Only when the group on screen is not
 * ready does the driver finish it at once. The reads also run ahead of the
 * decoding: the rest of the file is read into a RAM buffer as time allows
 * (the files are 1-18 MB), so a slow stretch of disk is absorbed by many
 * seconds of read-ahead. Without the memory for that buffer each group is
 * read just before it is decoded. Video, audio and timing follow
 * the original; the frame is shown through the platform (the PAL's software
 * blit, or the GPU backend's blit555) instead of a DirectDraw lock.
 *
 * Format: analysis/notes/architecture.md, "ECM cinematic format".
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "engine/ecm.h"
#include "platform/pal.h"
#include "platform/raster_backend.h"
#include "portable/mem_model.h"
#include "portable/log.h"
#include "dsound_shim.h"

/* ---- engine globals (arena) ---------------------------------------------- */

#define G32(va)              (*(u32 *)MK4_VA(u32, (va)))
#define G8(va)               (*(u8 *)MK4_VA(u8, (va)))

#define VA_MOVIE_TABLE       0x004f78c8u /* 39 x { name, start, last, next } */
#define VA_TITLE_STATE_E     0x00543a8cu /* g_titleStateE: sound is on */
#define VA_JOY_SEL_P0        0x00543b68u
#define VA_JOY_SEL_P1        0x00543b6cu
#define VA_GSM_ACTIVE        0x00ab4334u /* g_gsmActiveFlag */
#define VA_RENDERER_CHECK    0x00ab5748u /* g_rendererCheckVal: a movie is open */
#define VA_MODE4_PAUSE_GATE  0x004ffd78u
#define VA_DITHER_INDEX      0x00b0d000u /* g_dispatchSave1706: u8 */
#define VA_SIMILAR           0x00ab5778u /* 256 x 256 bytes */
#define VA_NEIGHBOUR         0x00afa340u /* 47 x s32 pixel offsets */
#define VA_PIXELS            0x00afa400u /* 320 x 240 bytes */
#define VA_MPC_SLOTS         0x0058f428u /* 4 x MPC_SLOT_STRIDE */
#define VA_INPUT             0x006f7680u /* one group as read from the file */
#define VA_HEADER            0x007aa230u /* g_ecmHeaderBuf: the file header */

#define MOVIE_TABLE_SIZE     39
#define GROUP_MAX            0x5ab5cu    /* the thread rejects larger groups */
#define READ_CHUNK           0x4000u     /* bytes read per step */
#define READ_AHEAD_MAX       (48u << 20) /* largest read-ahead buffer */
#define FILE_BUFFER          (256u << 10) /* stdio buffer of a movie file */
#define MPC_SLOT_STRIDE      0x5ab5cu
#define MPC_SIZE             0x58044u    /* decoded EDL payload */
#define ADPCM_OFFSET         4u          /* after "SEC\0" */
#define EDL_OFFSET           0x2b18u     /* 4 + 11028 bytes of ADPCM */
#define AUDIO_RATE           22050u
#define AUDIO_GROUP_BYTES    44100u      /* one second, 16-bit mono */
#define AUDIO_RING_BYTES     (4u * AUDIO_GROUP_BYTES)
#define AUDIO_FRAME_BYTES    2940u       /* 44100 / 15 */
#define FRAME_W              320
#define FRAME_H              240
#define SCREEN_W             640
#define SCREEN_H             480
#define CODEBOOK_OFFSET      0x23484u
#define CODEBOOK_SIZE        13500u
#define SOLID_CODE           65000u
#define NEIGHBOURS           47

/* IDirectSound(Buffer) through the vtable, like the engine (dsound_shim.h) */
typedef long (*ComFn)();
#define COM(o, off, ...) \
    ((*(ComFn *)(*(uintptr_t *)(o) + (off)))((void *)(o), ##__VA_ARGS__))
#define IDS_CreateBuffer     0x0c
#define IUNK_Release         0x08
#define IDSB_GetCurrentPosition 0x10
#define IDSB_GetStatus       0x24
#define IDSB_Lock            0x2c
#define IDSB_Play            0x30
#define IDSB_SetPos          0x34
#define IDSB_SetVolume       0x3c
#define IDSB_SetPan          0x40
#define IDSB_SetFreq         0x44
#define IDSB_Stop            0x48
#define IDSB_Unlock          0x4c
#define DSBSTATUS_PLAYING    0x1u
#define DSBPLAY_LOOPING      0x1u

extern void DrawScene(void);
extern void Loop16Init(void);
extern void Audio_TimerTeardown(void);
extern void Helper_TitleAudioReset(void);
extern int  Renderer_GetMode(void);
extern void *DSound_GetContext(void);
extern int  Input_GetAsyncKey(int vk);
extern unsigned int Input_PollJoystick(int which);
extern int  Crt_rand(void);
extern void ESF_DecodeADPCM(const unsigned char *src, short *dst, int bytes,
                            uint32_t *state);
extern unsigned timeGetTime(void);
extern void Sleep(unsigned long ms);

/* ---- player state (ECM_Open .. ECM_Cleanup) ------------------------------ */

typedef struct ecm_player {
    FILE *file;
    u32   frames;           /* header frame count (g_dispatchSave1604) */
    u32   groupSize[900];
    void *audio;            /* IDirectSoundBuffer*, 0 without sound */
    long  volume;           /* hundredths of a dB */
    int   playState;        /* 0 ok, -1 read error, -2 bad group */
    /* the thread's side */
    int   decoded;          /* last group decoded (g_ecmFrameIdx), -1 none */
    u32   nextGroup;        /* next group to read */
    u32   inSize;           /* its size, 0 before its first read */
    u32   inPos;            /* bytes of it read so far */
    u8   *ahead;            /* read-ahead: the groups from the first one */
    u32   aheadSize;        /* played on, or 0 without the buffer */
    u32   aheadFill;        /* bytes of it read so far */
    u32   aheadGroup;       /* offset of group nextGroup in it */
    uint32_t adpcm;         /* IMA state, carried from group to group */
    u32   readCost;         /* recent worst step times, in ms, to decide */
    u32   decodeCost;       /* whether a step fits before the deadline */
    /* the driver's side */
    u32   frame;            /* next frame to show (g_ecmFrameSizeDiv8) */
    int   group;            /* its group (g_ecmFrameTotal) */
    int   runFlag;          /* g_ecmRunFlag: first frame not shown yet */
    int   late;             /* g_dispatchSave1603 */
    u32   start;            /* g_dispatchSave1602: clock at frame 0 */
    u32   deadline;         /* g_dispatchSave1605 */
    /* for the log line at the end */
    char  name[16];
    u32   shown, dropped;
    u32   slowestRead, slowestDecode, stalled;
} ecm_player;

static ecm_player s_ecm;
static u32  s_trackFrames;  /* ECM_OpenTrack's result (g_dispatchSave1592) */
static const u8  *s_framePixels;  /* g_dispatchSave1595 */
static const u16 *s_framePalette; /* g_dispatchSave1594 */
static u16 s_screen[SCREEN_W * SCREEN_H];

static u32 le32(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

static u16 le16(const u8 *p)
{
    return (u16)(p[0] | p[1] << 8);
}

/* Milliseconds for `frame` frames at 15 fps, rounded half up. */
static u32 frame_ms(u32 frame)
{
    return (frame * 1000u * 2u + 15u) / 30u;
}

/* ECM_Open's volume curve: 1650 * log10(volume / 100) hundredths of a dB,
 * clamped to -10000..0. log2 is taken in 1/256 steps, linear between powers
 * of two (within 0.4 dB of the original's x87 result). */
static long volume_db(u32 volume)
{
    u32 e = 0, l2;
    long db;

    if (volume >= 100u)
        return 0;
    if (volume == 0u)
        return -10000L;
    while ((volume >> (e + 1u)) != 0u)
        e++;
    l2 = e * 256u + ((volume - (1u << e)) * 256u >> e);
    db = ((long)l2 - 1701L) * 497L / 256L;     /* log2(100) = 6.644 */
    return db < -10000L ? -10000L : db;
}

/* The game directory, then the name as given, upper case and lower case
 * (the files are FAT names; the table spells them in lower case). The file
 * gets a large stdio buffer: with the default one libnix reads about
 * 1.2 MB/s on a PiStorm, where dos Read() of 16 KB blocks reads 10 MB/s. */
static FILE *open_movie(const char *name)
{
    const char *dir = MK4_PalDataDir();
    char path[512];
    size_t d = dir ? strlen(dir) : 0, i, n;
    int pass;

    if (d + strlen(name) + 2 > sizeof path)
        return 0;
    memcpy(path, dir, d);
    if (d && dir[d - 1] != '/' && dir[d - 1] != ':')
        path[d++] = '/';
    strcpy(path + d, name);
    n = strlen(path);
    for (pass = 0; pass < 3; pass++) {
        FILE *f;

        for (i = d; pass && i < n; i++)
            path[i] = (char)(pass == 1 ? toupper((unsigned char)path[i])
                                       : tolower((unsigned char)path[i]));
        f = fopen(path, "rb");
        if (f) {
            setvbuf(f, 0, _IOFBF, FILE_BUFFER);
            return f;
        }
    }
    return 0;
}

/* ---- the worker thread, run in place ------------------------------------- */

/* A step's cost estimate: the latest time, or a slow decay from a worse one,
 * so one fast step does not hide the slow ones. */
static void note_cost(u32 *cost, u32 *slowest, u32 ms)
{
    *cost = ms >= *cost ? ms : *cost - (*cost - ms + 7u) / 8u;
    if (ms > *slowest)
        *slowest = ms;
}

/* There is a group to decode: fewer than three are ready ahead. */
static int decode_wanted(const ecm_player *p)
{
    return p->playState == 0 && p->decoded - p->group < 3 &&
           p->nextGroup < 900u && p->nextGroup * 15u < p->frames;
}

/* The next group may be decoded now. The ring has four one-second slots and
 * group n decodes into slot (n & 3). Three groups past the one the next frame
 * needs, that slot still holds the group before it, which may still be
 * playing (the next frame is not on screen yet); the decode waits until the
 * sound has left the slot, or the rest of that second would be heard four
 * seconds early. Nearer groups are decoded whatever the sound does: if it
 * plays their slot it has run ahead of the picture and their audio is
 * already late. */
static int slot_free(const ecm_player *p)
{
    unsigned status = 0, play = 0;

    if (!p->audio || (int)p->nextGroup - p->group < 3)
        return 1;
    COM(p->audio, IDSB_GetStatus, &status);
    if (!(status & DSBSTATUS_PLAYING))
        return 1;
    COM(p->audio, IDSB_GetCurrentPosition, &play, (unsigned *)0);
    return (int)(play / AUDIO_GROUP_BYTES) != ((p->decoded + 1) & 3);
}

/* The next group is all read. */
static int group_ready(const ecm_player *p)
{
    if (p->ahead)
        return p->aheadFill - p->aheadGroup >= p->groupSize[p->nextGroup];
    return p->inSize != 0 && p->inPos >= p->inSize;
}

/* Read READ_CHUNK bytes: into the read-ahead buffer, or without it into the
 * input buffer for the next group. Returns 0 when there is nothing to read
 * (or the read failed: playState says which). */
static int ECM_ReadStep(ecm_player *p)
{
    u32 t0 = timeGetTime(), n;
    u8 *dst;

    if (p->playState != 0)
        return 0;
    if (p->ahead) {
        if (p->aheadFill >= p->aheadSize)
            return 0;
        n = p->aheadSize - p->aheadFill;
        dst = p->ahead + p->aheadFill;
    } else {
        if (!decode_wanted(p))
            return 0;
        if (p->inSize == 0) {
            u32 size = p->groupSize[p->nextGroup];

            if (size > GROUP_MAX || size < EDL_OFFSET + 12u) {
                p->playState = -1;
                return 0;
            }
            p->inSize = size;
            p->inPos = 0;
        }
        if (p->inPos >= p->inSize)
            return 0;
        n = p->inSize - p->inPos;
        dst = MK4_VA(u8, VA_INPUT) + p->inPos;
    }
    if (n > READ_CHUNK)
        n = READ_CHUNK;
    if (fread(dst, n, 1, p->file) != 1) {
        p->playState = -1;
        return 0;
    }
    if (p->ahead)
        p->aheadFill += n;
    else
        p->inPos += n;
    note_cost(&p->readCost, &p->slowestRead, timeGetTime() - t0);
    return 1;
}

/* Decode the next group, which must be all read. Its audio goes to slot
 * (group & 3) of the DirectSound ring and its MPC block to the same slot of
 * the video ring. */
static void ECM_DecodeStep(ecm_player *p)
{
    u8 *in = MK4_VA(u8, VA_INPUT);
    int slot = (p->decoded + 1) & 3;
    u32 size = p->groupSize[p->nextGroup];
    u32 t0 = timeGetTime();

    if (size > GROUP_MAX || size < EDL_OFFSET + 12u) {
        p->playState = -1;
        return;
    }
    /* the decoder reads the original's input buffer, as before */
    if (p->ahead) {
        memcpy(in, p->ahead + p->aheadGroup, size);
        p->aheadGroup += size;
        /* past the buffer (READ_AHEAD_MAX, or a damaged size): the file is
         * at the next group, which is read the direct way */
        if (p->aheadGroup >= p->aheadSize) {
            free(p->ahead);
            p->ahead = 0;
        }
    }
    /* The decoder writes as many bytes as the header asks for: check the
     * header first, so a damaged file cannot run past the slot (the
     * original trusted it). */
    if (memcmp(in + EDL_OFFSET, "EDL", 3) != 0 ||
        le32(in + EDL_OFFSET + 4) > size - EDL_OFFSET ||
        le32(in + EDL_OFFSET + 8) != MPC_SIZE ||
        ECM_DecodeFrame(in + EDL_OFFSET,
                        MK4_VA(u8, VA_MPC_SLOTS + slot * MPC_SLOT_STRIDE))
        != (s32)MPC_SIZE) {
        p->playState = -2;
    } else if (p->audio) {
        void *p1 = 0, *p2 = 0;
        unsigned n1 = 0, n2 = 0;

        if (COM(p->audio, IDSB_Lock, (unsigned)slot * AUDIO_GROUP_BYTES,
                AUDIO_GROUP_BYTES, &p1, &n1, &p2, &n2, 0u) == 0) {
            if (p1 && n1 >= AUDIO_GROUP_BYTES)
                ESF_DecodeADPCM(in + ADPCM_OFFSET, (short *)p1,
                                (int)AUDIO_GROUP_BYTES, &p->adpcm);
            COM(p->audio, IDSB_Unlock, p1, n1, p2, n2);
        }
    }
    p->inSize = 0;
    p->nextGroup++;
    p->decoded++;
    note_cost(&p->decodeCost, &p->slowestDecode, timeGetTime() - t0);
}

/* One step towards the next group: read for it, or decode it once it is all
 * read. Returns 0 when no group is wanted, or on an error. */
static int ECM_PlayThread_Step(ecm_player *p)
{
    if (!decode_wanted(p))
        return 0;
    if (!group_ready(p)) {
        if (!ECM_ReadStep(p) && p->playState == 0)
            p->playState = -1;      /* the file ends before the group */
        return p->playState == 0;
    }
    if (!slot_free(p))
        return 0;
    ECM_DecodeStep(p);
    return 1;
}

/* Work until the group on screen is ready (all three ahead with `all`). */
static void ECM_PlayThread_Run(ecm_player *p, int all)
{
    while ((all || p->decoded < p->group) && ECM_PlayThread_Step(p))
        ;
}

/* Use the time until `until` for steps that fit in it, decoding first and
 * reading ahead after, then sleep the rest. With one group or less ready
 * ahead of the one on screen the next step for it runs even when it does
 * not fit: a late frame now is better than a stall at the group boundary. */
static void ECM_PlayThread_Idle(ecm_player *p, u32 until)
{
    for (;;) {
        s32 left = (s32)(until - timeGetTime());
        int ready = decode_wanted(p) && group_ready(p);
        int decode = ready && slot_free(p);
        u32 cost = decode ? p->decodeCost : p->readCost;

        if (decode_wanted(p) && p->decoded - p->group <= 1 &&
            (!ready || decode)) {
            if (!ECM_PlayThread_Step(p))
                break;
            continue;
        }
        if (left <= 0 || (s32)cost >= left)
            break;
        if (decode)
            ECM_DecodeStep(p);
        else if (!ECM_ReadStep(p))
            break;
    }
    {
        s32 left = (s32)(until - timeGetTime());

        if (left > 0)
            Sleep((unsigned long)left);
    }
}

/* ---- ECM_Open / ECM_Cleanup ---------------------------------------------- */

void ECM_Cleanup(void)
{
    ecm_player *p = &s_ecm;

    if (p->file)
        MK4_LOG("movie: %s stopped at frame %u of %u: %u shown, %u late, "
                "%u KB read ahead of %u, slowest read %u ms, slowest decode "
                "%u ms, stalled %u ms, %s",
                p->name, (unsigned)p->frame, (unsigned)p->frames,
                (unsigned)p->shown, (unsigned)p->dropped,
                (unsigned)(p->aheadFill >> 10), (unsigned)(p->aheadSize >> 10),
                (unsigned)p->slowestRead, (unsigned)p->slowestDecode,
                (unsigned)p->stalled, p->audio ? "with sound" : "silent");
    if (p->audio) {
        COM(p->audio, IDSB_SetVolume, -10000L);
        COM(p->audio, IDSB_Stop);
        COM(p->audio, IUNK_Release);
        p->audio = 0;
    }
    memset(MK4_VA(u8, VA_HEADER), 0, ECM_HEADER_SIZE);
    if (p->file)
        fclose(p->file);
    free(p->ahead);
    memset(p, 0, sizeof(*p));
}

/* Open `filename`, set up the sound buffer (dsound may be 0: no sound) and
 * decode the first groups. `volume` is 0..100, `start` the first frame
 * (1-based). Returns the frame count, or 0 when the file cannot be played. */
u32 ECM_Open(const char *filename, void *dsound, u32 volume, u32 start)
{
    ecm_player *p = &s_ecm;
    u8 header[ECM_HEADER_SIZE];
    u32 skip = 0, g;

    ECM_Cleanup();
    if (start < 1)
        start = 1;
    p->file = open_movie(filename);
    if (!p->file || fread(header, sizeof header, 1, p->file) != 1 ||
        le32(header) != ECM_MAGIC) {
        MK4_LOG("movie: cannot play %s", filename);
        ECM_Cleanup();
        return 0;
    }
    strncpy(p->name, filename, sizeof p->name - 1);
    p->frames = le32(header + 4);
    if (start >= p->frames) {
        ECM_Cleanup();
        return 0;
    }
    for (g = 0; g < 900; g++)
        p->groupSize[g] = le32(header + 8 + g * 4);
    /* the header copy the original keeps (g_ecmHeaderBuf) */
    memcpy(MK4_VA(u8, VA_HEADER), header, sizeof header);

    if (dsound) {
        MK4WaveFormat wf;
        MK4DSBufferDesc desc;
        void *buf = 0;

        memset(&wf, 0, sizeof wf);
        wf.tag = 1;
        wf.channels = 1;
        wf.samples_per_sec = AUDIO_RATE;
        wf.avg_bytes_per_sec = AUDIO_RATE * 2u;
        wf.block_align = 2;
        wf.bits = 16;
        memset(&desc, 0, sizeof desc);
        desc.size = 0x14;
        desc.flags = 0x100e0u;  /* CTRLFREQUENCY | CTRLPAN | CTRLVOLUME |
                                   GETCURRENTPOSITION2 */
        desc.buffer_bytes = AUDIO_RING_BYTES;
        desc.wfx = &wf;
        if (COM(dsound, IDS_CreateBuffer, &desc, &buf, 0) == 0 && buf) {
            p->audio = buf;
            p->volume = volume_db(volume);
            COM(buf, IDSB_SetPos, 0u);
            COM(buf, IDSB_SetFreq, 0u);
            COM(buf, IDSB_SetPan, 0L);
            COM(buf, IDSB_SetVolume, p->volume);
        }
    }

    p->frame = start - 1;
    for (g = 0; g < (start - 1) / 15u; g++)
        skip += p->groupSize[g];
    if (skip)
        fseek(p->file, (long)skip, SEEK_CUR);
    p->nextGroup = (start - 1) / 15u;
    /* the read-ahead buffer: every group from here to the end, up to the
     * first damaged size (that group fails when its turn comes) */
    {
        u32 total = 0;

        for (g = p->nextGroup; g < 900u && g * 15u < p->frames; g++) {
            u32 size = p->groupSize[g];

            if (size > GROUP_MAX || size < EDL_OFFSET + 12u ||
                total + size > READ_AHEAD_MAX)
                break;
            total += size;
        }
        p->ahead = total ? (u8 *)malloc(total) : 0;
        if (p->ahead)
            p->aheadSize = total;
        else if (total)
            MK4_LOG("movie: no memory to read %s ahead (%u KB)", filename,
                    (unsigned)(total >> 10));
    }
    p->runFlag = 1;
    p->decoded = (int)p->nextGroup - 1;
    p->group = (int)p->nextGroup;
    ECM_PlayThread_Run(p, 1);
    if (p->playState != 0 && p->decoded < p->group) {
        ECM_Cleanup();
        return 0;
    }
    return p->frames;
}

/* ---- EcmFrameDecode: MPC block -> 320x240 8-bit frame -------------------- */

/* The 5-bit channel widened the way the original builds its distance table. */
static int widen5(int c)
{
    return (c << 3) | (c & 7);
}

static int colour_distance(u16 a, u16 b)
{
    int d0 = widen5(a & 0x1f) - widen5(b & 0x1f);
    int d1 = widen5((a >> 5) & 0x1f) - widen5((b >> 5) & 0x1f);
    int d2 = widen5((a >> 10) & 0x1f) - widen5((b >> 10) & 0x1f);

    return d0 * d0 + d1 * d1 + d2 * d2;
}

/* Expand frame `index` (0..14) of the MPC block at `mpc`. The first frame of
 * a group also rebuilds the tables of the dither pass: which palette entries
 * look alike, and 47 random neighbour offsets within +-2 pixels (from the
 * game's own rand, like the original). Returns 0, -1 for a null argument or
 * -2 for a damaged block. */
int EcmFrameDecode(const u8 *mpc, int index, const u8 **pixels,
                   const u16 **palette)
{
    static u16 pal[256];
    u8 *out = MK4_VA(u8, VA_PIXELS);
    u8 *similar = MK4_VA(u8, VA_SIMILAR);
    s32 *neighbour = MK4_VA(s32, VA_NEIGHBOUR);
    const u8 *codes;
    int bx, by, i, j;
    u8 dither;

    if (!mpc || !pixels || !palette)
        return -1;
    *pixels = out;
    for (i = 0; i < 256; i++)
        pal[i] = le16(mpc + 4 + i * 2);
    *palette = pal;
    if (mpc[0] != 'M' || mpc[1] != 'P' || mpc[2] != 'C')
        return -2;

    if (index == 0) {
        for (i = 0; i < 256; i++)
            for (j = i; j < 256; j++) {
                u8 s = colour_distance(pal[i], pal[j]) <= 1000;

                similar[i * 256 + j] = s;
                similar[j * 256 + i] = s;
            }
        for (i = 0; i < NEIGHBOURS; i++) {
            int dx = Crt_rand() % 5;
            int dy = Crt_rand() % 5;

            neighbour[i] = dx + dy * FRAME_W - (2 * FRAME_W + 2);
        }
    }

    codes = mpc + 0x204 + (u32)index * 9600u;
    for (by = 0; by < FRAME_H / 4; by++)
        for (bx = 0; bx < FRAME_W / 4; bx++) {
            u32 v = le16(codes + (by * (FRAME_W / 4) + bx) * 2);
            u8 *dst = out + by * 4 * FRAME_W + bx * 4;
            int y;

            if (v >= SOLID_CODE) {
                u8 c = (u8)(v - SOLID_CODE);

                for (y = 0; y < 4; y++)
                    memset(dst + y * FRAME_W, c, 4);
            } else if (v < CODEBOOK_SIZE) {
                const u8 *blk = mpc + CODEBOOK_OFFSET + v * 16u;

                for (y = 0; y < 4; y++)
                    memcpy(dst + y * FRAME_W, blk + y * 4, 4);
            } else {
                return -2;
            }
        }

    /* Soften flat areas: inside each solid block away from the border, a
     * pixel takes a nearby pixel's colour when that colour looks like the
     * block's. */
    dither = G8(VA_DITHER_INDEX);
    for (by = 1; by < FRAME_H / 4 - 1; by++)
        for (bx = 1; bx < FRAME_W / 4 - 1; bx++) {
            u32 v = le16(codes + (by * (FRAME_W / 4) + bx) * 2);
            const u8 *row;
            int x, y;

            if (v < SOLID_CODE)
                continue;
            row = similar + ((v - SOLID_CODE) & 0xff) * 256;
            for (y = 0; y < 4; y++)
                for (x = 0; x < 4; x++) {
                    int at = (by * 4 + y) * FRAME_W + bx * 4 + x;
                    u8 n;

                    if (++dither >= NEIGHBOURS)
                        dither = 0;
                    n = out[at + neighbour[dither]];
                    if (row[n])
                        out[at] = n;
                }
        }
    G8(VA_DITHER_INDEX) = dither;
    return 0;
}

/* ---- EcmStreamTickAdvance / TestPushPushCall ----------------------------- */

/* Decode the next frame and wait for its time. Returns the number of the
 * frame after it (frame + 1), negated when the frame is already late and
 * should not be drawn, or 0 at the end or on an error. */
int EcmStreamTickAdvance(const u16 **palette, const u8 **pixels)
{
    ecm_player *p = &s_ecm;
    u32 now;

    if (!p->file || p->frame >= p->frames || !palette || !pixels)
        return 0;
    if (p->decoded < p->group) {
        now = timeGetTime();
        ECM_PlayThread_Run(p, 0);
        p->stalled += timeGetTime() - now;
    }
    /* The original waits up to 3 s for the thread here, with the sound
     * stopped, and then restarts the clock. The work runs here instead:
     * after the call above the group is either there or never will be. */
    if (p->decoded < p->group || p->playState != 0) {
        ECM_Cleanup();
        return 0;
    }
    if (EcmFrameDecode(MK4_VA(u8, VA_MPC_SLOTS +
                              (u32)(p->group & 3) * MPC_SLOT_STRIDE),
                       (int)(p->frame % 15u), pixels, palette) != 0)
        return 0;

    /* the first frame has no deadline yet: it waits for nothing */
    ECM_PlayThread_Idle(p, p->runFlag ? timeGetTime() : p->deadline - 1u);
    if (p->audio) {
        unsigned status = 0;

        COM(p->audio, IDSB_GetStatus, &status);
        if (!(status & DSBSTATUS_PLAYING)) {
            COM(p->audio, IDSB_SetVolume, p->volume);
            COM(p->audio, IDSB_SetPos,
                (p->frame * AUDIO_FRAME_BYTES) % AUDIO_RING_BYTES);
            COM(p->audio, IDSB_Play, 0u, 0u, DSBPLAY_LOOPING);
        }
    }
    if (p->runFlag) {
        p->start = timeGetTime();
        p->runFlag = 0;
    }
    p->deadline = p->start + frame_ms(p->frame);
    p->late = !p->late && timeGetTime() >= p->deadline &&
              p->frame != 0 && p->frame != p->frames - 1u;
    if (p->late)
        p->dropped++;
    p->frame++;
    p->group = (int)(p->frame / 15u);
    return p->late ? -(int)p->frame : (int)p->frame;
}

int TestPushPushCall(void)
{
    if (!s_trackFrames)
        return 0;
    s_framePalette = 0;
    s_framePixels = 0;
    return EcmStreamTickAdvance(&s_framePalette, &s_framePixels);
}

/* ---- presenting a frame --------------------------------------------------- */

/* SmoothShiftBlit in the hi-res modes (Glide, Direct3D, windowed software):
 * each pixel doubled across, the frame on the even lines, the odd lines
 * black. */
static void SmoothShiftBlit(const u8 *pixels, const u16 *palette)
{
    int x, y;

    for (y = 0; y < FRAME_H; y++) {
        const u8 *src = pixels + y * FRAME_W;
        u16 *dst = s_screen + y * 2 * SCREEN_W;

        for (x = 0; x < FRAME_W; x++)
            dst[2 * x] = dst[2 * x + 1] = palette[src[x]] & 0x7fffu;
    }
}

static void movie_present(void)
{
    if (!s_framePixels || !s_framePalette)
        return;
    SmoothShiftBlit(s_framePixels, s_framePalette);
    if (g_mk4Raster) {
        int base, pitch, unused;

        if (!g_mk4Raster->blit555)
            return;
        if (g_mk4Raster->begin_frame)
            g_mk4Raster->begin_frame(&base, &pitch, &unused);
        g_mk4Raster->blit555(s_screen, SCREEN_W, SCREEN_H);
        if (g_mk4Raster->end_frame)
            g_mk4Raster->end_frame();
        if (g_mk4Raster->present)
            g_mk4Raster->present();
    } else {
        MK4_PalBlit555(s_screen, SCREEN_W, SCREEN_H);
    }
    MK4_PalFramePresent();
    s_ecm.shown++;
    s_framePixels = 0;
    s_framePalette = 0;
}

/* ---- the movie table and the loop ---------------------------------------- */

typedef struct movie_entry {
    const char *name;
    u32 start;
    s32 last;       /* last frame shown */
    s32 next;       /* entry played after this one, -1 none */
} movie_entry;

static int movie_entry_at(int index, movie_entry *e)
{
    u32 va = VA_MOVIE_TABLE + (u32)index * 16u;

    if (index < 0 || index >= MOVIE_TABLE_SIZE)
        return 0;
    e->name = (const char *)MK4_VA(char, G32(va));
    e->start = G32(va + 4);
    e->last = (s32)G32(va + 8);
    e->next = (s32)G32(va + 12);
    return 1;
}

/* The original looks the name up in the current directory and then in
 * \data on every CD-ROM drive. Here the files sit in the game directory.
 * Returns the name, or 0 when there is no such movie. */
const char *SceneRecordLookupRandInit(int index)
{
    movie_entry e;
    FILE *f;

    if (!movie_entry_at(index, &e) || G32(VA_MOVIE_TABLE + (u32)index * 16u) == 0)
        return 0;
    f = open_movie(e.name);
    if (!f)
        return 0;
    fclose(f);
    return e.name;
}

/* Enter, space, Escape or any joystick button, when skipping is allowed. */
int Input_AnyConfirmPressed(int allowed)
{
    if (!allowed)
        return 0;
    if (Input_GetAsyncKey(0x0d) || Input_GetAsyncKey(0x20) ||
        Input_GetAsyncKey(0x1b))
        return 1;
    return ((Input_PollJoystick((int)G32(VA_JOY_SEL_P0)) |
             Input_PollJoystick((int)G32(VA_JOY_SEL_P1))) & 0x0fffffffu) != 0;
}

void ECM_OpenTrack(const char *name, void *dsound, u32 volume, u32 start)
{
    s_trackFrames = ECM_Open(name, dsound, volume, start);
    G32(VA_RENDERER_CHECK) = s_trackFrames;     /* g_titleAudioState */
}

void CallZero(void)
{
    ECM_Cleanup();
    s_trackFrames = 0;
    G32(VA_RENDERER_CHECK) = 0;
}

/* Play movie `index` and the ones chained after it. `allowSkip` lets the
 * player skip with a key or button. Returns 10 when skipped, else 0. */
int SceneFrameStepWithInputs(int index, int allowSkip)
{
    int skipped = 0;

    DrawScene();
    Loop16Init();
    Audio_TimerTeardown();
    Helper_TitleAudioReset();
    if (G32(VA_GSM_ACTIVE) != 0)
        return 0;

    for (;;) {
        const char *name = SceneRecordLookupRandInit(index);
        movie_entry e;
        int frame;

        if (!name || !movie_entry_at(index, &e))
            return 0;
        ECM_OpenTrack(name, G32(VA_TITLE_STATE_E) ? DSound_GetContext() : 0,
                      100, e.start);
        frame = TestPushPushCall();
        while (frame != 0) {
            if (!MK4_PalPumpEvents()) {     /* window closed: stop here */
                skipped = 1;
                break;
            }
            skipped = Input_AnyConfirmPressed(allowSkip);
            if (skipped || frame > e.last)
                break;
            if (Renderer_GetMode() == 4 && G32(VA_MODE4_PAUSE_GATE) == 0)
                break;
            if (frame > 0)
                movie_present();
            frame = TestPushPushCall();
        }
        CallZero();
        if (skipped || e.next == -1)
            break;
        index = e.next;
    }
    /* as on entry: the key that skipped the movie must be released before
     * the next screen takes it */
    Helper_TitleAudioReset();
    return skipped ? 10 : 0;
}
