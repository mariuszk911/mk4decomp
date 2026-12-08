/*
 * Software mixer shared by every port (SDL today, AHI later).
 *
 * Pull model: the backend's audio callback calls MK4Mix_Render(). Voices are
 * owned by the caller (the DirectSound shim embeds one per buffer) and only
 * linked in while they play. Output is interleaved s16 stereo in host byte
 * order. Integer only in the render path (no float, no 64-bit math).
 *
 * Sample data is read in the host's byte order: 8-bit is unsigned, 16-bit is
 * a native signed short (the engine's ADPCM decoder writes them natively).
 */
#ifndef MK4_PLATFORM_AUDIO_MIXER_H
#define MK4_PLATFORM_AUDIO_MIXER_H

#define MK4_MIX_MAX_VOICES 96  /* engine: 16 sounds x 4 buffers = 64 live at most */
#define MK4_MIX_BUS_MUSIC  0
#define MK4_MIX_BUS_SFX    1
#define MK4_MIX_BUSES      2

typedef struct MK4MixVoice {
    const void *data;           /* PCM; owned by the caller */
    unsigned size;              /* bytes */
    unsigned rate;              /* source rate in Hz */
    unsigned char channels;     /* 1 or 2 */
    unsigned char bits;         /* 8 or 16 */
    unsigned char bus;          /* MK4_MIX_BUS_* */
    unsigned char looping;
    volatile unsigned char playing;  /* cleared by the mixer at end of data */
    unsigned char linked;       /* in the mixer's list */
    int volume;                 /* DirectSound 1/100 dB, 0 .. -10000 */
    int pan;                    /* DirectSound 1/100 dB, -10000 .. 10000 */
    volatile unsigned pos;      /* playback frame */
    unsigned frac;              /* 16-bit fraction of `pos` */
} MK4MixVoice;

/* One streamed stereo source (music), resampled to the output rate and scaled
 * by the music bus and the master volume. `read` runs on the audio callback:
 * it fills interleaved s16 stereo at `rate` and returns the frames produced
 * (0 = nothing now, treated as silence). */
typedef struct MK4MixStream {
    unsigned rate;
    int (*read)(void *user, short *dst, int frames);
    void *user;
    volatile int paused;
} MK4MixStream;

/* Install (or, with NULL, remove) the stream. The caller keeps ownership of
 * the old stream and may free it once this returns. */
void MK4Mix_SetStream(MK4MixStream *s);

void MK4Mix_Init(unsigned out_rate);
unsigned MK4Mix_OutRate(void);
void MK4Mix_SetOutRate(unsigned out_rate); /* the device may grant another rate */

/* Serialise voice edits against Render(). Default no-ops; the PAL installs
 * its audio lock. */
void MK4Mix_SetLock(void (*lock)(void), void (*unlock)(void));
void MK4Mix_Lock(void);
void MK4Mix_Unlock(void);

/* Link a voice in / out. Both are idempotent and take the lock themselves. */
int  MK4Mix_Add(MK4MixVoice *v);
void MK4Mix_Remove(MK4MixVoice *v);

/* DirectSound 1/100 dB, 0 = full. Master scales every bus. */
void MK4Mix_SetMasterVolume(int mB);
void MK4Mix_SetBusVolume(int bus, int mB);

/* The backend callback (matches MK4AudioFill). */
void MK4Mix_Render(void *user, short *out, int frames);

#endif
