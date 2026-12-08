/*
 * AHI output device for the shared DirectSound shim + mixer (PAL audio half,
 * include/platform/pal.h). See docs/internal/AHI_BACKEND.md.
 *
 * One AHI channel. AHI lowers each channel's level as the channel count of the
 * allocation grows, so instead of one AHI channel per DirectSound buffer the
 * shared mixer sums every voice and the music into one s16 stereo stream, and
 * AHI plays that single stream at unity volume, centre pan.
 *
 * The low-level API (AHI_AllocAudio), not ahi.device CMD_WRITE: a device unit
 * takes its channel count from the user's AHI prefs, which would attenuate us.
 *
 * Pacing (from OpenCMR2's amiga_ahi.c, proven on Emu68): one dynamic sound is
 * a ring of AHI_RING_BLOCKS blocks. AHI's sound hook runs as each block starts
 * (an interrupt, or the driver's own task); it queues the next ready block, or
 * the separate silence sound when the renderer is behind, and signals the
 * mixer Process. The Process renders blocks through `fill` while holding the
 * semaphore that MK4_PalAudioLock takes, so the lock is real exclusion and the
 * hook never waits on it. A late renderer costs a silent block, never a
 * replayed one (a replay is an audible crunch). The ring has to outlast one
 * driver mix pass: about 92 ms on the Emu68 HDMI driver.
 *
 * The mixer Process calls only exec.library and `fill`: no dos.library, no
 * libnix, no FPU. The shared mixer is integer only, so this holds.
 *
 * Environment (ENV:, all optional):
 *   MK4_NOSOUND=1       no device; the game runs silent
 *   MK4_AHI_FREQ=hz     mixing rate request (default: the shim's rate)
 *   MK4_AHI_MODE=0x...  AHI audio mode ID (default: AHI prefs' default mode)
 *   MK4_AHI_BLOCK_MS=n  block length, 10..40 ms (default 20)
 */
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <exec/tasks.h>
#include <devices/ahi.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <utility/hooks.h>
#include <proto/ahi.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <stdlib.h>

#include "platform/pal.h"
#include "portable/log.h"

#define AHI_RING_BLOCKS     8
#define AHI_RENDERER_BLOCKS (AHI_RING_BLOCKS - 2) /* one playing, one queued */
#define AHI_RING_SOUND      0
#define AHI_SILENCE_SOUND   1
#define AHI_FRAME_BYTES     4                     /* s16 stereo */
#define AHI_UNITY           0x10000
#define AHI_PAN_CENTRE      0x8000
#define AHI_MIXER_STACK     16384
/* Over the game and any idle work, under the file systems and input.device. */
#define AHI_MIXER_PRIORITY  5
#define AHI_BLOCK_MS_DEF    20
#define AHI_BLOCK_MS_MIN    10
#define AHI_BLOCK_MS_MAX    40
#define AHI_MAX_BLOCK_FRAMES 2048

struct Library *AHIBase;

static struct SignalSemaphore s_lock;
static int s_lockReady;
static struct MsgPort *s_port;
static struct AHIRequest *s_request;
static struct AHIAudioCtrl *s_control;
static struct Hook s_soundHook;
static struct Task *s_parent;
static struct Task *volatile s_mixer;
static MK4AudioFill s_fill;
static void *s_fillUser;
static short *s_ring;
static short *s_silence;
static ULONG s_blockFrames;
static BYTE s_wakeBit = -1;
static volatile ULONG s_wakeMask;
static volatile ULONG s_queued;   /* blocks handed to AHI: hook only */
static volatile ULONG s_rendered; /* blocks written: renderer only */
static volatile ULONG s_underruns;
/* The hook may run on the driver's own task (Emu68's HDMI driver has one), so
 * it can still be running, or run once more, while Stop halts playback and
 * the mixer Process. It acts only while this is set. */
static volatile int s_hookLive;
static volatile ULONG s_lateHooks;
static int s_atexit;

static ULONG env_number(const char *name, ULONG fallback)
{
    const char *v = getenv(name);
    char *end;
    unsigned long n;

    if (v == NULL || *v == '\0')
        return fallback;
    n = strtoul(v, &end, 0);
    return end != v ? (ULONG)n : fallback;
}

/* AHI calls this as a block starts. AHI_SetSound without AHISF_IMM queues the
 * next block behind the one now starting. Interrupt rules: exec signals only. */
static ULONG SoundFunc(register struct Hook *hook __asm("a0"),
                       register struct AHIAudioCtrl *control __asm("a2"),
                       register struct AHISoundMessage *message __asm("a1"))
{
    struct Task *mixer = s_mixer;

    (void)hook;
    (void)message;
    if (!s_hookLive || mixer == NULL) {
        ++s_lateHooks;
        return 0;
    }
    if (s_queued != s_rendered) {
        AHI_SetSound(0, AHI_RING_SOUND, (s_queued % AHI_RING_BLOCKS) * s_blockFrames,
                     s_blockFrames, control, 0);
        ++s_queued;
    } else {
        AHI_SetSound(0, AHI_SILENCE_SOUND, 0, s_blockFrames, control, 0);
        ++s_underruns;
    }
    Signal(mixer, s_wakeMask);
    return 0;
}

static void lock_init(void)
{
    if (!s_lockReady) {
        InitSemaphore(&s_lock);
        s_lockReady = 1;
    }
}

static void render_next(void)
{
    short *block = s_ring + (s_rendered % AHI_RING_BLOCKS) * s_blockFrames * 2;

    ObtainSemaphore(&s_lock);
    s_fill(s_fillUser, block, (int)s_blockFrames);
    ReleaseSemaphore(&s_lock);
    ++s_rendered;
}

static void mixer_entry(void)
{
    const BYTE bit = AllocSignal(-1);

    s_wakeBit = bit;
    s_wakeMask = bit >= 0 ? 1ul << bit : 0;
    s_mixer = FindTask(NULL);
    Signal(s_parent, SIGF_SINGLE);
    if (bit < 0)
        return;

    for (;;) {
        const ULONG got = Wait(s_wakeMask | SIGBREAKF_CTRL_C);

        if (got & SIGBREAKF_CTRL_C)
            break;
        while (s_rendered - s_queued < AHI_RENDERER_BLOCKS)
            render_next();
    }

    FreeSignal(bit);
    /* Forbid holds until this Process is gone, so Stop can free the code. */
    Forbid();
    s_mixer = NULL;
    Signal(s_parent, SIGF_SINGLE);
}

static int start_mixer(void)
{
    s_parent = FindTask(NULL);
    SetSignal(0, SIGF_SINGLE);
    if (CreateNewProcTags(NP_Entry, (ULONG)mixer_entry,
                          NP_Name, (ULONG)"MK4 audio",
                          NP_StackSize, AHI_MIXER_STACK,
                          NP_Priority, s_parent->tc_Node.ln_Pri + AHI_MIXER_PRIORITY,
                          TAG_DONE) == NULL) {
        MK4_LOG("audio: cannot create the mixer process (%ld)", (long)IoErr());
        return 0;
    }
    Wait(SIGF_SINGLE);
    if (s_wakeBit < 0) {
        s_mixer = NULL;
        MK4_LOG("audio: no free signal for the mixer process");
        return 0;
    }
    return 1;
}

static void stop_mixer(void)
{
    if (s_mixer == NULL)
        return;
    SetSignal(0, SIGF_SINGLE);
    Signal(s_mixer, SIGBREAKF_CTRL_C);
    Wait(SIGF_SINGLE);
}

static int load_blocks(void)
{
    struct AHISampleInfo info;

    info.ahisi_Type = AHIST_S16S;
    info.ahisi_Address = s_ring;
    info.ahisi_Length = s_blockFrames * AHI_RING_BLOCKS;
    if (AHI_LoadSound(AHI_RING_SOUND, AHIST_DYNAMICSAMPLE, &info, s_control) != AHIE_OK)
        return 0;
    info.ahisi_Address = s_silence;
    info.ahisi_Length = s_blockFrames;
    return AHI_LoadSound(AHI_SILENCE_SOUND, AHIST_SAMPLE, &info, s_control) == AHIE_OK;
}

static void free_resources(void)
{
    if (s_control != NULL) {
        AHI_FreeAudio(s_control);
        s_control = NULL;
    }
    if (s_ring != NULL) {
        FreeVec(s_ring);
        s_ring = NULL;
    }
    if (s_silence != NULL) {
        FreeVec(s_silence);
        s_silence = NULL;
    }
    if (AHIBase != NULL) {
        CloseDevice((struct IORequest *)s_request);
        AHIBase = NULL;
    }
    if (s_request != NULL) {
        DeleteIORequest((struct IORequest *)s_request);
        s_request = NULL;
    }
    if (s_port != NULL) {
        DeleteMsgPort(s_port);
        s_port = NULL;
    }
    s_fill = NULL;
}

static int open_device_and_mode(ULONG *rate)
{
    ULONG mode = env_number("MK4_AHI_MODE", AHI_DEFAULT_ID);
    ULONG actual = 0;

    s_port = CreateMsgPort();
    if (s_port == NULL)
        return 0;
    s_request = (struct AHIRequest *)CreateIORequest(s_port, sizeof(struct AHIRequest));
    if (s_request == NULL)
        return 0;
    s_request->ahir_Version = 4; /* AHIST_S16S */
    if (OpenDevice((CONST_STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)s_request, 0) != 0) {
        MK4_LOG("audio: no ahi.device v4 (%ld), running silent",
                (long)s_request->ahir_Std.io_Error);
        return 0;
    }
    AHIBase = (struct Library *)s_request->ahir_Std.io_Device;

    s_soundHook.h_Entry = (HOOKFUNC)SoundFunc;
    s_control = AHI_AllocAudio(AHIA_AudioID, mode,
                               AHIA_MixFreq, *rate,
                               AHIA_Channels, 1,
                               AHIA_Sounds, 2,
                               AHIA_SoundFunc, (ULONG)&s_soundHook,
                               TAG_DONE);
    if (s_control == NULL) {
        MK4_LOG("audio: AHI_AllocAudio failed (mode 0x%08lx, %lu Hz)",
                (unsigned long)mode, (unsigned long)*rate);
        return 0;
    }
    AHI_ControlAudio(s_control, AHIC_MixFreq_Query, (ULONG)&actual, TAG_DONE);
    if (actual != 0)
        *rate = actual;
    return 1;
}

static void audio_atexit(void)
{
    MK4_PalAudioStop();
}

int MK4_PalAudioStart(unsigned rate, MK4AudioFill fill, void *user)
{
    ULONG got, blockMs;

    if (s_control != NULL || fill == NULL)
        return -1;
    if (env_number("MK4_NOSOUND", 0) != 0) {
        MK4_LOG("audio: MK4_NOSOUND set, running silent");
        return -1;
    }
    lock_init();
    got = env_number("MK4_AHI_FREQ", rate);
    if (!open_device_and_mode(&got)) {
        free_resources();
        return -1;
    }

    blockMs = env_number("MK4_AHI_BLOCK_MS", AHI_BLOCK_MS_DEF);
    if (blockMs < AHI_BLOCK_MS_MIN)
        blockMs = AHI_BLOCK_MS_MIN;
    if (blockMs > AHI_BLOCK_MS_MAX)
        blockMs = AHI_BLOCK_MS_MAX;
    s_blockFrames = got * blockMs / 1000u;
    if (s_blockFrames > AHI_MAX_BLOCK_FRAMES)
        s_blockFrames = AHI_MAX_BLOCK_FRAMES;
    if (s_blockFrames < 64)
        s_blockFrames = 64;
    s_fill = fill;
    s_fillUser = user;
    s_underruns = 0;
    s_lateHooks = 0;
    s_ring = (short *)AllocVec(s_blockFrames * AHI_RING_BLOCKS * AHI_FRAME_BYTES,
                               MEMF_PUBLIC | MEMF_CLEAR);
    s_silence = (short *)AllocVec(s_blockFrames * AHI_FRAME_BYTES, MEMF_PUBLIC | MEMF_CLEAR);
    if (s_ring == NULL || s_silence == NULL || !load_blocks() || !start_mixer()) {
        MK4_LOG("audio: cannot prepare the output blocks");
        free_resources();
        return -1;
    }

    /* Prime the ring with silence rather than calling `fill`: the caller only
     * learns the granted rate when this returns (MK4Mix_SetOutRate), and no
     * voice can be playing yet. Block 0 goes straight to AHI_Play, and the
     * first hook call consumes block 1, so it has to exist already. */
    s_queued = 1;
    s_rendered = AHI_RENDERER_BLOCKS + 1;
    AHI_ControlAudio(s_control, AHIC_OutputVolume, AHI_UNITY, TAG_DONE);
    AHI_Play(s_control,
             AHIP_BeginChannel, 0,
             AHIP_Freq, got,
             AHIP_Vol, AHI_UNITY,
             AHIP_Pan, AHI_PAN_CENTRE,
             AHIP_Sound, AHI_RING_SOUND,
             AHIP_Offset, 0,
             AHIP_Length, s_blockFrames,
             AHIP_EndChannel, 0,
             TAG_DONE);
    s_hookLive = 1;
    if (AHI_ControlAudio(s_control, AHIC_Play, TRUE, TAG_DONE) != AHIE_OK) {
        MK4_LOG("audio: AHI refused to start playback");
        s_hookLive = 0;
        AHI_ControlAudio(s_control, AHIC_Play, FALSE, TAG_DONE);
        stop_mixer();
        free_resources();
        return -1;
    }
    /* An exit() from anywhere must not leave the hook pointing into freed
     * code. MK4_PalAudioStop is idempotent. */
    if (!s_atexit && atexit(audio_atexit) == 0)
        s_atexit = 1;
    MK4_LOG("audio: AHI %lu Hz, 1 channel, %lu frames x %d blocks",
            (unsigned long)got, (unsigned long)s_blockFrames, AHI_RING_BLOCKS);
    return (int)got;
}

void MK4_PalAudioStop(void)
{
    if (s_control == NULL)
        return;
    /* The hook goes quiet before playback stops: on a driver with its own
     * task it may run once more, and must not signal a Process that is gone.
     * AHI_FreeAudio before the Process stops closes the last window: once it
     * returns no hook can be running, so none can still hold the old
     * s_mixer or the control. The Process only waits or writes the ring,
     * which stays allocated until free_resources. */
    s_hookLive = 0;
    AHI_ControlAudio(s_control, AHIC_Play, FALSE, TAG_DONE);
    AHI_FreeAudio(s_control);
    s_control = NULL;
    stop_mixer();
    MK4_LOG("audio: closed after %lu blocks, %lu late, %lu hook calls while closing",
            (unsigned long)s_rendered, (unsigned long)s_underruns,
            (unsigned long)s_lateHooks);
    free_resources();
}

/* Valid before Start and after Stop (the mixer edits voices either side). */
void MK4_PalAudioLock(void)
{
    lock_init();
    ObtainSemaphore(&s_lock);
}

void MK4_PalAudioUnlock(void)
{
    ReleaseSemaphore(&s_lock);
}
