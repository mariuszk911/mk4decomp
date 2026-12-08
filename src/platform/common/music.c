/* Optional Ogg Vorbis music; see music.h. The decoder runs in the audio
 * callback (SDL); the Amiga decodes ahead on its own Process instead
 * (src/platform/amiga/music_amiga.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/pal.h"
#include "audio_mixer.h"
#include "music.h"
#include "music_decoder.h"

typedef struct {
    MK4MusicDec *dec;
    void *file;      /* the whole .ogg */
    void *work;      /* the decoder's heap */
    MK4MixStream stream;
} Music;

static Music *s_cur;

/* Audio-callback side: fill stereo s16, looping at the end mark or EOF. */
static int music_read(void *user, short *dst, int frames)
{
    return MK4MusicDec_Read(((Music *)user)->dec, dst, frames);
}

static void music_free(Music *m)
{
    if (!m)
        return;
    MK4MusicDec_Close(m->dec);
    free(m->work);
    free(m->file);
    free(m);
}

void MK4Music_Stop(void)
{
    Music *old = s_cur;

    if (!old)
        return;
    MK4Mix_SetStream(NULL);
    s_cur = NULL;
    music_free(old);
}

/* The whole file in memory; NULL when it is missing, empty or unreadable. */
static void *load_file(const char *path, unsigned *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    void *buf = NULL;

    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)n);
        if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
            free(buf);
            buf = NULL;
        }
        *size = (unsigned)n;
    }
    fclose(f);
    return buf;
}

int MK4Music_PlayFile(const char *path, unsigned start_sec, unsigned end_sec)
{
    Music *m, *old;
    unsigned size = 0, work = MK4_MUSIC_DEC_WORK;
    int rc = MK4_MUSIC_DEC_BAD;

    m = (Music *)calloc(1, sizeof(*m));
    if (m)
        m->file = load_file(path, &size);
    while (m && m->file) {
        m->work = malloc(work);
        if (!m->work)
            break;
        rc = MK4MusicDec_Open(&m->dec, m->file, size, m->work, work, start_sec, end_sec);
        if (rc != MK4_MUSIC_DEC_SMALL || work >= MK4_MUSIC_DEC_WORK_MAX)
            break;
        free(m->work);
        m->work = NULL;
        work *= 2;
    }
    if (rc != MK4_MUSIC_DEC_OK) {
        music_free(m);
        MK4Music_Stop();
        return -1;
    }
    m->stream.rate = MK4MusicDec_Rate(m->dec);
    m->stream.read = music_read;
    m->stream.user = m;
    m->stream.paused = 0;

    old = s_cur;
    s_cur = m;
    MK4Mix_SetStream(&m->stream); /* returns once the callback no longer uses `old` */
    music_free(old);
    return 0;
}

int MK4Music_Play(int track, unsigned start_sec, unsigned end_sec)
{
    static const char *const names[] = {
        "%sMusic/Track%02d.ogg", "%smusic/track%02d.ogg", "%sMUSIC/TRACK%02d.OGG",
    };
    const char *dir = MK4_PalDataDir();
    char path[1100];
    unsigned i;

    if (track < 0 || track > 99)
        return -1;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        FILE *f;
        char base[1024];
        size_t n;

        snprintf(base, sizeof(base), "%s", dir ? dir : "");
        n = strlen(base);
        if (n && base[n - 1] != '/' && base[n - 1] != ':' && n + 1 < sizeof(base)) {
            base[n] = '/'; /* MK4_GAME_DIR may come without a separator */
            base[n + 1] = 0;
        }
        snprintf(path, sizeof(path), names[i], base, track);
        f = fopen(path, "rb");
        if (!f)
            continue;
        fclose(f);
        return MK4Music_PlayFile(path, start_sec, end_sec);
    }
    MK4Music_Stop();
    return -1;
}

void MK4Music_Pause(int paused)
{
    if (s_cur)
        s_cur->stream.paused = paused ? 1 : 0;
}

int MK4Music_Playing(void)
{
    return s_cur != NULL && !s_cur->stream.paused;
}
