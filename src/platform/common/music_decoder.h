/*
 * Ogg Vorbis CD-track decoder over a file held in memory. Shared by the SDL
 * music (decoded in the audio callback, music.c) and the Amiga music (decoded
 * by its own Process into a ring, music_amiga.c).
 *
 * No malloc, no stdio: the decoder lives entirely in a caller-owned work
 * buffer, so it can run on a task that must not touch the C library's heap.
 * It does use the FPU (stb_vorbis is a float decoder).
 */
#ifndef MK4_PLATFORM_MUSIC_DECODER_H
#define MK4_PLATFORM_MUSIC_DECODER_H

/* Work buffer to try first; Open answers MK4_MUSIC_DEC_SMALL when a stream
 * needs more, and the caller retries with a bigger one. */
#define MK4_MUSIC_DEC_WORK    (320u * 1024u)
#define MK4_MUSIC_DEC_WORK_MAX (4u * 1024u * 1024u)

#define MK4_MUSIC_DEC_OK     0
#define MK4_MUSIC_DEC_BAD   -1 /* not Ogg Vorbis, damaged, or an odd format */
#define MK4_MUSIC_DEC_SMALL -2 /* work buffer too small */

typedef struct MK4MusicDec MK4MusicDec;

/* Open `data` (`size` bytes, kept alive by the caller until Close) and seek
 * to `start_sec`. Reads loop back to `start_sec` at `end_sec` (0 = the end of
 * the file). `work` must be 8-byte aligned. */
int MK4MusicDec_Open(MK4MusicDec **out, const void *data, unsigned size,
                     void *work, unsigned work_size,
                     unsigned start_sec, unsigned end_sec);

unsigned MK4MusicDec_Rate(const MK4MusicDec *d);

/* Interleaved s16 stereo (mono is duplicated). Returns the frames written;
 * fewer than `frames` only when the stream yields nothing (empty or broken
 * past the header), never because of a loop point. */
int MK4MusicDec_Read(MK4MusicDec *d, short *dst, int frames);

/* Releases nothing the caller owns; the work buffer and data may be freed
 * afterwards. */
void MK4MusicDec_Close(MK4MusicDec *d);

#endif
