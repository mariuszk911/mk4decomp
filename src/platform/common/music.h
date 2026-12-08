/*
 * Optional CD-track music. The original played the game's music from CD audio
 * tracks; the GOG release ships them as Music/TrackNN.ogg. If a file is there
 * it plays, looping, on the mixer's music bus; if it is not (or cannot be
 * decoded) the game simply runs without music. Nothing here can fail loudly.
 *
 * Implementations: music.c decodes inside the audio callback (SDL);
 * src/platform/amiga/music_amiga.c decodes ahead on its own Process, since
 * the AHI mixer must stay off DOS, the C library and the FPU. Both use
 * music_decoder.c.
 */
#ifndef MK4_PLATFORM_MUSIC_H
#define MK4_PLATFORM_MUSIC_H

/* Play CD track `track` (2..) from `start_sec`, looping back to `start_sec`
 * at `end_sec` (0 = the end of the file). Replaces any current music.
 * Returns 0 when playing, -1 when there is no usable file (music is then
 * stopped). */
int MK4Music_Play(int track, unsigned start_sec, unsigned end_sec);

void MK4Music_Stop(void);
void MK4Music_Pause(int paused);
int MK4Music_Playing(void);

/* Same as MK4Music_Play but for an explicit file path (tests). */
int MK4Music_PlayFile(const char *path, unsigned start_sec, unsigned end_sec);

#endif
