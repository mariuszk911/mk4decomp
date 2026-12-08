/*
 * CD-track music on the Amiga: Music/TrackNN.ogg (the GOG rips) on the
 * mixer's music bus, the same tracks, loop points and CD volume as SDL
 * (src/platform/common/music.c, engine_audio.c's music_sync).
 *
 * The AHI mixer Process must stay off dos.library, the C library and the FPU
 * (audio_ahi.c), so Ogg decoding cannot run in the mixer's stream callback as
 * it does on SDL. A decoder Process does it instead:
 *
 *   game task --command--> decoder Process --s16 ring--> mixer Process
 *
 * - The decoder reads the whole .ogg into RAM with dos.library (3-5 MB per
 *   track), decodes it with the shared allocation-free decoder
 *   (music_decoder.c) and keeps a ~1.5 s ring of s16 stereo full. It uses
 *   exec, dos and the FPU, all fine on a Process, and no libnix heap or stdio
 *   (the libnix heap and stdio belong to the game task).
 * - The mixer's stream `read` only copies from the ring and signals the
 *   decoder when the ring is half empty: exec only.
 * - The game task (MK4Music_*) never waits on a file: a command is
 *   acknowledged as soon as the decoder has dropped the old track and
 *   emptied the ring; the new file loads in the background, with silence
 *   until its first frames are decoded.
 *
 * Commands detach the mixer stream first (MK4Mix_SetStream takes the audio
 * lock), so the ring is reset with no reader in it.
 *
 * Nothing fails loudly: no file, an unreadable or a damaged one means no
 * music. The decoder cannot log (no stdio there); it leaves a status that the
 * game task logs on its next call.
 *
 * Environment (ENV:, optional): MK4_NOMUSIC=1 turns the music off.
 */
#include <exec/memory.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/pal.h"
#include "portable/log.h"
#include "../common/audio_mixer.h"
#include "../common/music.h"
#include "../common/music_decoder.h"
#include "../common/music_ring.h"

#define RING_FRAMES     65536u  /* power of two: ~1.5 s at 44.1 kHz */
#define DECODE_FRAMES   4096u   /* per decode step, between command checks */
#define READ_CHUNK      (64u * 1024u)
#define DECODER_STACK   65536
#define PATH_MAX_LEN    512

/* Decoder status, left for the game task to log. */
enum { ST_IDLE, ST_LOADING, ST_PLAYING, ST_NOFILE, ST_NOMEM, ST_BAD };

static struct Task *s_parent;
/* Game-task signal for the decoder's acks. Private: SIGF_SINGLE also serves
 * exec's semaphores, and an ack that lands while the game is not waiting
 * would leave it set for the next contended ObtainSemaphore. */
static BYTE s_ackBit = -1;
static ULONG s_ackMask;
static volatile int s_started;
static struct Task *volatile s_decoder;
static BYTE s_wakeBit = -1;
static volatile ULONG s_wakeMask;
static volatile int s_quit;

/* Command: written by the game task, then cmdSeq is bumped. */
static char s_reqPath[PATH_MAX_LEN];
static unsigned s_reqStart, s_reqEnd;
static int s_reqOpen;
static volatile ULONG s_cmdSeq;
static volatile ULONG s_ackSeq;

static volatile int s_status = ST_IDLE;
/* Per track, for the log: frames decoded, and mixer reads the ring could not
 * fill once the track was decoding (the decoder fell behind). */
static volatile ULONG s_decoded;
static volatile ULONG s_starved;
static int s_statusLogged = ST_IDLE;

static MK4MusicRing s_ring;
static short *s_ringBuf;
static MK4MixStream s_stream;
static int s_attached; /* stream installed in the mixer (game task only) */
static int s_disabled;
static int s_atexit;

/* ---- decoder Process ---------------------------------------------------- */

static MK4MusicDec *s_dec;
static void *s_file;
static ULONG s_fileSize;
static void *s_work;
static ULONG s_workSize;

static void dec_drop(void)
{
    MK4MusicDec_Close(s_dec);
    s_dec = NULL;
    if (s_work != NULL) {
        FreeVec(s_work);
        s_work = NULL;
    }
    if (s_file != NULL) {
        FreeVec(s_file);
        s_file = NULL;
    }
}

static int cmd_pending(void)
{
    return s_cmdSeq != s_ackSeq || s_quit;
}

/* Whole file into RAM. Gives up early when a newer command arrives. */
static int dec_load(const char *path)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    LONG size, got = 0;

    if (fh == 0) {
        s_status = ST_NOFILE;
        return 0;
    }
    Seek(fh, 0, OFFSET_END);
    size = Seek(fh, 0, OFFSET_BEGINNING);
    if (size <= 0) {
        Close(fh);
        s_status = ST_BAD;
        return 0;
    }
    s_file = AllocVec((ULONG)size, MEMF_ANY);
    if (s_file == NULL) {
        Close(fh);
        s_status = ST_NOMEM;
        return 0;
    }
    while (got < size && !cmd_pending()) {
        LONG want = size - got, n;

        if (want > (LONG)READ_CHUNK)
            want = (LONG)READ_CHUNK;
        n = Read(fh, (UBYTE *)s_file + got, want);
        if (n <= 0)
            break;
        got += n;
    }
    Close(fh);
    if (got != size) {
        if (!cmd_pending())
            s_status = ST_BAD;
        return 0;
    }
    s_fileSize = (ULONG)size;
    return 1;
}

static int dec_open(unsigned start_sec, unsigned end_sec)
{
    ULONG size = MK4_MUSIC_DEC_WORK;
    int rc = MK4_MUSIC_DEC_BAD;

    for (;;) {
        s_work = AllocVec(size, MEMF_ANY);
        if (s_work == NULL) {
            s_status = ST_NOMEM;
            return 0;
        }
        s_workSize = size;
        rc = MK4MusicDec_Open(&s_dec, s_file, s_fileSize, s_work, size, start_sec, end_sec);
        if (rc != MK4_MUSIC_DEC_SMALL || size >= MK4_MUSIC_DEC_WORK_MAX)
            break;
        FreeVec(s_work);
        s_work = NULL;
        size *= 2;
    }
    if (rc != MK4_MUSIC_DEC_OK) {
        s_status = ST_BAD;
        return 0;
    }
    s_status = ST_PLAYING;
    return 1;
}

static void dec_command(void)
{
    const ULONG seq = s_cmdSeq;
    char path[PATH_MAX_LEN];
    int open;
    unsigned start, end;

    MK4_MUSIC_RING_BARRIER(); /* the request fields after the sequence */
    open = s_reqOpen;
    start = s_reqStart;
    end = s_reqEnd;
    memcpy(path, s_reqPath, sizeof(path));
    dec_drop();
    MK4MusicRing_Reset(&s_ring);
    s_stream.rate = 0;
    s_decoded = 0;
    s_starved = 0;
    s_status = open ? ST_LOADING : ST_IDLE;
    s_ackSeq = seq;
    Signal(s_parent, s_ackMask);

    if (!open)
        return;
    if (!dec_load(path) || !dec_open(start, end)) {
        dec_drop();
        return;
    }
    s_stream.rate = MK4MusicDec_Rate(s_dec); /* before the first frame */
}

/* One step; returns 0 when the ring is full or there is nothing to play. */
static int dec_step(void)
{
    unsigned span, got;
    short *dst;

    if (s_dec == NULL)
        return 0;
    dst = MK4MusicRing_WriteSpan(&s_ring, &span);
    if (span < DECODE_FRAMES && MK4MusicRing_Fill(&s_ring) + DECODE_FRAMES > s_ring.cap)
        return 0;
    if (span > DECODE_FRAMES)
        span = DECODE_FRAMES;
    got = (unsigned)MK4MusicDec_Read(s_dec, dst, (int)span);
    if (got == 0) {
        s_status = ST_BAD; /* decodes to nothing: stop trying */
        dec_drop();
        return 0;
    }
    MK4MusicRing_Commit(&s_ring, got);
    s_decoded += got;
    return 1;
}

static void decoder_entry(void)
{
    const BYTE bit = AllocSignal(-1);

    s_wakeBit = bit;
    s_wakeMask = bit >= 0 ? 1ul << bit : 0;
    if (bit >= 0)
        s_decoder = FindTask(NULL);
    s_started = 1;
    Signal(s_parent, s_ackMask);
    if (bit < 0)
        return;

    while (!s_quit) {
        if (s_cmdSeq != s_ackSeq) {
            dec_command();
            continue;
        }
        if (dec_step())
            continue;
        if (Wait(s_wakeMask | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
            break;
    }

    dec_drop();
    FreeSignal(bit);
    /* Forbid holds until this Process is gone, so the game can unload. */
    Forbid();
    s_decoder = NULL;
    Signal(s_parent, s_ackMask);
}

/* ---- mixer side --------------------------------------------------------- */

/* The mixer Process: copy only, then wake the decoder if the ring runs low. */
static int music_read(void *user, short *dst, int frames)
{
    struct Task *decoder = s_decoder;
    int got = MK4MusicRing_Read(&s_ring, dst, frames);

    (void)user;
    if (got < frames && s_decoded != 0)
        ++s_starved;
    if (decoder != NULL && MK4MusicRing_Fill(&s_ring) < s_ring.cap / 2u)
        Signal(decoder, s_wakeMask);
    return got;
}

/* ---- game task ---------------------------------------------------------- */

static void report_counts(void)
{
    if (s_decoded != 0)
        MK4_LOG("music: %s: %lu frames decoded, %lu short reads", s_reqPath,
                (unsigned long)s_decoded, (unsigned long)s_starved);
}

static void music_shutdown(void)
{
    if (s_decoder == NULL)
        return;
    MK4Mix_SetStream(NULL);
    s_attached = 0;
    report_counts();
    s_quit = 1;
    Signal(s_decoder, SIGBREAKF_CTRL_C);
    while (s_decoder != NULL)
        Wait(s_ackMask);
    SetSignal(0, s_ackMask);
    FreeSignal(s_ackBit);
    s_ackBit = -1;
    s_ackMask = 0;
    if (s_ringBuf != NULL) {
        FreeVec(s_ringBuf);
        s_ringBuf = NULL;
    }
}

static int start_decoder(void)
{
    const char *off;

    if (s_decoder != NULL)
        return 1;
    if (s_disabled)
        return 0;
    off = getenv("MK4_NOMUSIC");
    if (off != NULL && *off != '\0' && *off != '0') {
        MK4_LOG("music: MK4_NOMUSIC set, no music");
        s_disabled = 1;
        return 0;
    }
    s_ringBuf = (short *)AllocVec(RING_FRAMES * 4u, MEMF_ANY | MEMF_CLEAR);
    if (s_ringBuf == NULL) {
        MK4_LOG("music: no memory for the ring, no music");
        s_disabled = 1;
        return 0;
    }
    MK4MusicRing_Init(&s_ring, s_ringBuf, RING_FRAMES);
    s_stream.rate = 0;
    s_stream.read = music_read;
    s_stream.user = NULL;
    s_stream.paused = 0;
    s_quit = 0;
    s_cmdSeq = s_ackSeq = 0;

    s_parent = FindTask(NULL);
    s_ackBit = AllocSignal(-1);
    if (s_ackBit < 0) {
        MK4_LOG("music: no free signal on the game task, no music");
        FreeVec(s_ringBuf);
        s_ringBuf = NULL;
        s_disabled = 1;
        return 0;
    }
    s_ackMask = 1ul << s_ackBit;
    s_started = 0;
    /* Same priority as the game: Exec shares the CPU between them, the
     * game's per-frame sleeps go to the decoder, and neither can starve the
     * other. The ring covers a time slice many times over. */
    if (CreateNewProcTags(NP_Entry, (ULONG)decoder_entry,
                          NP_Name, (ULONG)"MK4 music",
                          NP_StackSize, DECODER_STACK,
                          NP_Priority, s_parent->tc_Node.ln_Pri,
                          TAG_DONE) == NULL) {
        MK4_LOG("music: cannot create the decoder process (%ld), no music", (long)IoErr());
        FreeSignal(s_ackBit);
        s_ackBit = -1;
        FreeVec(s_ringBuf);
        s_ringBuf = NULL;
        s_disabled = 1;
        return 0;
    }
    while (!s_started)
        Wait(s_ackMask);
    SetSignal(0, s_ackMask);
    if (s_wakeBit < 0) { /* the Process has already left */
        MK4_LOG("music: no free signal for the decoder, no music");
        FreeSignal(s_ackBit);
        s_ackBit = -1;
        FreeVec(s_ringBuf);
        s_ringBuf = NULL;
        s_disabled = 1;
        return 0;
    }
    if (!s_atexit && atexit(music_shutdown) == 0)
        s_atexit = 1;
    return 1;
}

/* Hand the decoder a command and wait for it to drop the current track. */
static void send_command(int open)
{
    const ULONG seq = s_cmdSeq + 1;

    MK4Mix_SetStream(NULL); /* no reader in the ring from here */
    s_attached = 0;
    report_counts();
    s_reqOpen = open;
    MK4_MUSIC_RING_BARRIER(); /* the request fields before the sequence */
    s_cmdSeq = seq;
    Signal(s_decoder, s_wakeMask);
    while (s_ackSeq != seq)
        Wait(s_ackMask);
    SetSignal(0, s_ackMask); /* an ack that came before the Wait */
}

static void report_status(void)
{
    const int st = s_status;

    if (st == s_statusLogged)
        return;
    s_statusLogged = st;
    if (st == ST_PLAYING)
        MK4_LOG("music: playing %s", s_reqPath);
    else if (st == ST_NOFILE)
        MK4_LOG("music: cannot open %s, no music", s_reqPath);
    else if (st == ST_NOMEM)
        MK4_LOG("music: no memory for %s, no music", s_reqPath);
    else if (st == ST_BAD)
        MK4_LOG("music: %s is not a usable Ogg Vorbis file, no music", s_reqPath);
}

int MK4Music_PlayFile(const char *path, unsigned start_sec, unsigned end_sec)
{
    BPTR lock;

    report_status();
    if (path == NULL || !start_decoder()) {
        MK4Music_Stop();
        return -1;
    }
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == 0) {
        MK4Music_Stop();
        return -1;
    }
    /* An absolute name: the decoder does not share the game's current dir. */
    if (!NameFromLock(lock, (STRPTR)s_reqPath, sizeof(s_reqPath))) {
        strncpy(s_reqPath, path, sizeof(s_reqPath) - 1);
        s_reqPath[sizeof(s_reqPath) - 1] = '\0';
    }
    UnLock(lock);
    s_reqStart = start_sec;
    s_reqEnd = end_sec;
    send_command(1);
    s_statusLogged = ST_LOADING;
    s_stream.paused = 0;
    MK4Mix_SetStream(&s_stream);
    s_attached = 1;
    return 0;
}

int MK4Music_Play(int track, unsigned start_sec, unsigned end_sec)
{
    const char *dir = MK4_PalDataDir();
    char path[PATH_MAX_LEN];
    size_t n;

    if (track < 0 || track > 99) {
        MK4Music_Stop();
        return -1;
    }
    snprintf(path, sizeof(path), "%s", dir ? dir : "");
    n = strlen(path);
    if (n && path[n - 1] != '/' && path[n - 1] != ':' && n + 1 < sizeof(path))
        path[n++] = '/';
    snprintf(path + n, sizeof(path) - n, "Music/Track%02d.ogg", track); /* DOS: any case */
    return MK4Music_PlayFile(path, start_sec, end_sec);
}

void MK4Music_Stop(void)
{
    report_status();
    if (s_decoder == NULL || (!s_attached && s_status == ST_IDLE))
        return;
    send_command(0);
}

void MK4Music_Pause(int paused)
{
    report_status();
    if (s_attached)
        s_stream.paused = paused ? 1 : 0;
}

int MK4Music_Playing(void)
{
    return s_attached && !s_stream.paused;
}
