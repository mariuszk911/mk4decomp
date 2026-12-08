/* Ogg Vorbis over a memory image; see music_decoder.h. */
#include <stddef.h>

#include "music_decoder.h"

/* A failed internal assert must not reach the C library's stdio/abort from
 * the Amiga decoder Process; stb_vorbis copes with damaged files without them. */
#ifndef NDEBUG
#define NDEBUG
#endif
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_MAX_CHANNELS 2
/* Every allocation comes from the work buffer, so alloca is never reached,
 * but it is still referenced; targets without <alloca.h> get the builtin. */
#if defined(__GNUC__) && !defined(alloca)
#define alloca __builtin_alloca
#endif
#include "third_party/stb_vorbis.c"

struct MK4MusicDec {
    stb_vorbis *v;
    unsigned rate;
    unsigned start_frame;
    unsigned end_frame; /* 0 = end of file */
    unsigned pos;       /* next frame the decoder will return */
};

#define DEC_HEAD ((sizeof(struct MK4MusicDec) + 15u) & ~15u)

/* Rewind to the loop start. */
static void dec_restart(MK4MusicDec *d)
{
    if (d->start_frame == 0 || !stb_vorbis_seek(d->v, d->start_frame)) {
        stb_vorbis_seek_start(d->v);
        d->pos = 0;
        return;
    }
    d->pos = d->start_frame;
}

int MK4MusicDec_Open(MK4MusicDec **out, const void *data, unsigned size,
                     void *work, unsigned work_size,
                     unsigned start_sec, unsigned end_sec)
{
    MK4MusicDec *d = (MK4MusicDec *)work;
    stb_vorbis_alloc heap;
    stb_vorbis_info info;
    int err = 0;

    *out = NULL;
    if (data == NULL || size == 0 || work == NULL || work_size <= DEC_HEAD + 1024u)
        return MK4_MUSIC_DEC_BAD;
    heap.alloc_buffer = (char *)work + DEC_HEAD;
    heap.alloc_buffer_length_in_bytes = (int)(work_size - DEC_HEAD);
    d->v = stb_vorbis_open_memory((const unsigned char *)data, (int)size, &err, &heap);
    if (d->v == NULL)
        return err == VORBIS_outofmem ? MK4_MUSIC_DEC_SMALL : MK4_MUSIC_DEC_BAD;
    info = stb_vorbis_get_info(d->v);
    if (info.sample_rate < 8000 || info.sample_rate > 192000 ||
        info.channels < 1 || info.channels > 2) {
        stb_vorbis_close(d->v);
        return MK4_MUSIC_DEC_BAD;
    }
    d->rate = info.sample_rate;
    d->start_frame = start_sec * info.sample_rate;
    d->end_frame = end_sec > start_sec ? end_sec * info.sample_rate : 0;
    dec_restart(d);
    *out = d;
    return MK4_MUSIC_DEC_OK;
}

unsigned MK4MusicDec_Rate(const MK4MusicDec *d)
{
    return d->rate;
}

int MK4MusicDec_Read(MK4MusicDec *d, short *dst, int frames)
{
    int done = 0, empty_rounds = 0;

    while (done < frames) {
        int want = frames - done, got;

        if (d->end_frame != 0 && d->pos >= d->end_frame) {
            dec_restart(d);
            if (++empty_rounds > 2)
                break;
            continue;
        }
        if (d->end_frame != 0 && d->pos + (unsigned)want > d->end_frame)
            want = (int)(d->end_frame - d->pos);
        got = stb_vorbis_get_samples_short_interleaved(d->v, 2, dst + done * 2, want * 2);
        if (got <= 0) {
            dec_restart(d); /* end of file */
            if (++empty_rounds > 2)
                break; /* an empty or broken file must not spin the caller */
            continue;
        }
        empty_rounds = 0;
        done += got;
        d->pos += (unsigned)got;
    }
    return done;
}

void MK4MusicDec_Close(MK4MusicDec *d)
{
    if (d != NULL && d->v != NULL) {
        stb_vorbis_close(d->v);
        d->v = NULL;
    }
}
