/*
 * DirectSound COM shim. The engine drives IDirectSound / IDirectSoundBuffer
 * through MK4ComMethod vtable calls; these objects answer them on top of the
 * shared mixer, so engine code stays untouched and each platform only
 * provides the output device (MK4_PalAudioStart).
 *
 * Objects are plain C structs whose first member is the vtable pointer, with
 * the standard DirectSound slot order (byte offset = 4 * index):
 *
 *   IUnknown   0x00 QueryInterface  0x04 AddRef  0x08 Release
 *   IDirectSound        0x0c CreateSoundBuffer  0x10 GetCaps
 *     0x14 DuplicateSoundBuffer  0x18 SetCooperativeLevel  0x1c Compact
 *     0x20 GetSpeakerConfig  0x24 SetSpeakerConfig  0x28 Initialize
 *   IDirectSoundBuffer  0x0c GetCaps  0x10 GetCurrentPosition  0x14 GetFormat
 *     0x18 GetVolume  0x1c GetPan  0x20 GetFrequency  0x24 GetStatus
 *     0x28 Initialize  0x2c Lock  0x30 Play  0x34 SetCurrentPosition
 *     0x38 SetFormat  0x3c SetVolume  0x40 SetPan  0x44 SetFrequency
 *     0x48 Stop  0x4c Unlock  0x50 Restore
 *
 * All methods are cdecl (the non-Windows MK4ComMethod in portable/com.h).
 * Addresses of the PCM, the DSBUFFERDESC and WAVEFORMATEX are read in the
 * host's byte order: the engine builds them natively.
 */
#ifndef MK4_PLATFORM_DSOUND_SHIM_H
#define MK4_PLATFORM_DSOUND_SHIM_H

#define MK4DS_OK                0L
#define MK4DS_E_NOINTERFACE     ((long)0x80004002L)
#define MK4DS_E_GENERIC         ((long)0x80004005L)
#define MK4DS_E_INVALIDPARAM    ((long)0x80070057L)
#define MK4DS_E_NODRIVER        ((long)0x88780078L)
#define MK4DS_E_ALLOCATED       ((long)0x8878000AL)

#define MK4DSBCAPS_PRIMARYBUFFER 0x00000001u
#define MK4DSBCAPS_CTRLFREQUENCY 0x00000020u
#define MK4DSBCAPS_CTRLPAN       0x00000040u
#define MK4DSBCAPS_CTRLVOLUME    0x00000080u

#define MK4DSBSTATUS_PLAYING     0x1u
#define MK4DSBSTATUS_BUFFERLOST  0x2u
#define MK4DSBSTATUS_LOOPING     0x4u

#define MK4DSBPLAY_LOOPING       0x1u
#define MK4DSBLOCK_FROMWRITECURSOR 0x1u
#define MK4DSBLOCK_ENTIREBUFFER    0x2u

typedef struct {
    unsigned size;          /* sizeof == 0x14 */
    unsigned flags;
    unsigned buffer_bytes;
    unsigned reserved;
    void *wfx;              /* WAVEFORMATEX*; NULL for the primary buffer */
} MK4DSBufferDesc;

typedef struct {
    unsigned short tag;     /* 1 = PCM */
    unsigned short channels;
    unsigned samples_per_sec;
    unsigned avg_bytes_per_sec;
    unsigned short block_align;
    unsigned short bits;
    unsigned short extra;
} MK4WaveFormat;

/* Open the mixer and start the PAL audio device. `*out` receives an
 * IDirectSound*. Returns MK4DS_OK, or MK4DS_E_NODRIVER (no device: the game
 * continues silent, exactly like a failed DirectSoundCreate). */
long MK4_DirectSoundCreate(void *guid, void **out, void *outer);

/* Test hook: leave the PAL out of it (the caller drives MK4Mix_Render). */
long MK4_DirectSoundCreateNoDevice(unsigned out_rate, void **out);

/* Live buffers (leak check for tests). */
int MK4DS_LiveBuffers(void);

#endif
