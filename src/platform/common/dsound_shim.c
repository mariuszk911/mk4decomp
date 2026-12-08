/* DirectSound COM shim over the shared mixer; see dsound_shim.h. */
#include <stdlib.h>
#include <string.h>

#include "audio_mixer.h"
#include "dsound_shim.h"
#include "platform/pal.h"

#ifndef MK4_AUDIO_RATE
#define MK4_AUDIO_RATE 44100u
#endif

typedef long (*Fn)();

typedef struct Shared {
    unsigned char *data;
    unsigned size;
    int refs;
    MK4WaveFormat fmt;
} Shared;

typedef struct Buf {
    const Fn *vtbl;         /* must stay first: the engine reads *obj */
    int refs;
    int primary;
    unsigned flags;
    Shared *sh;
    MK4MixVoice v;
    unsigned orig_rate;
} Buf;

typedef struct DSObj {
    const Fn *vtbl;
    int refs;
} DSObj;

static int s_live_buffers;
static int s_live_ds;
static int s_device_open;

static unsigned block_align(const Buf *b)
{
    unsigned a = b->v.channels * (b->v.bits >> 3);

    return a ? a : 1;
}

/* ---- IDirectSoundBuffer ------------------------------------------------ */

static long buf_qi(Buf *b, void *iid, void **out)
{
    (void)b; (void)iid;
    if (out)
        *out = 0;
    return MK4DS_E_NOINTERFACE;
}

static long buf_addref(Buf *b)
{
    return ++b->refs;
}

static void shared_unref(Shared *s)
{
    if (s && --s->refs == 0) {
        free(s->data);
        free(s);
    }
}

static long buf_release(Buf *b)
{
    long n = --b->refs;

    if (n == 0) {
        MK4Mix_Remove(&b->v);
        shared_unref(b->sh);
        s_live_buffers--;
        free(b);
    }
    return n;
}

static long buf_getcaps(Buf *b, unsigned *caps)
{
    if (!caps || caps[0] < 16)
        return MK4DS_E_INVALIDPARAM;
    caps[1] = b->flags;
    caps[2] = b->sh ? b->sh->size : 0;
    caps[3] = 0;
    caps[4] = 0;
    return MK4DS_OK;
}

static long buf_getpos(Buf *b, unsigned *play, unsigned *write)
{
    unsigned p = b->v.pos * block_align(b);

    if (play)
        *play = p;
    if (write)
        *write = p;
    return MK4DS_OK;
}

static long buf_getformat(Buf *b, MK4WaveFormat *out, unsigned size, unsigned *written)
{
    MK4WaveFormat f;

    if (b->sh) {
        f = b->sh->fmt;
    } else {
        memset(&f, 0, sizeof(f));
        f.tag = 1;
        f.channels = 2;
        f.samples_per_sec = MK4Mix_OutRate();
        f.bits = 16;
        f.block_align = 4;
        f.avg_bytes_per_sec = f.samples_per_sec * 4u;
    }
    if (out && size >= 16)
        memcpy(out, &f, size < sizeof(f) ? size : sizeof(f));
    if (written)
        *written = size < 18u ? size : 18u;
    return MK4DS_OK;
}

static long buf_getvolume(Buf *b, long *out)
{
    if (out)
        *out = b->v.volume;
    return MK4DS_OK;
}

static long buf_getpan(Buf *b, long *out)
{
    if (out)
        *out = b->v.pan;
    return MK4DS_OK;
}

static long buf_getfreq(Buf *b, unsigned *out)
{
    if (out)
        *out = b->v.rate;
    return MK4DS_OK;
}

static long buf_getstatus(Buf *b, unsigned *out)
{
    unsigned st = 0;

    if (b->v.playing) {
        st |= MK4DSBSTATUS_PLAYING;
        if (b->v.looping)
            st |= MK4DSBSTATUS_LOOPING;
    }
    if (out)
        *out = st;
    return MK4DS_OK;
}

static long buf_initialize(Buf *b, void *ds, void *desc)
{
    (void)b; (void)ds; (void)desc;
    return MK4DS_E_ALLOCATED; /* already initialised, like the real one */
}

/* Every Lock the engine makes is the whole buffer (flags 2). Partial locks
 * hand back data + off: callers must keep 16-bit data on even offsets (68000
 * faults on odd word access). */
static long buf_lock(Buf *b, unsigned off, unsigned bytes, void **p1, unsigned *n1,
                     void **p2, unsigned *n2, unsigned flags)
{
    unsigned size, first;

    if (!b->sh || !p1 || !n1)
        return MK4DS_E_INVALIDPARAM;
    size = b->sh->size;
    if (flags & MK4DSBLOCK_ENTIREBUFFER) {
        off = 0;
        bytes = size;
    }
    if (off >= size || bytes > size)
        return MK4DS_E_INVALIDPARAM;
    first = size - off;
    if (first > bytes)
        first = bytes;
    *p1 = b->sh->data + off;
    *n1 = first;
    if (p2)
        *p2 = bytes > first ? (void *)b->sh->data : 0;
    if (n2)
        *n2 = bytes - first;
    return MK4DS_OK;
}

static long buf_play(Buf *b, unsigned rsv, unsigned prio, unsigned flags)
{
    (void)rsv; (void)prio;
    if (!b->sh)
        return b->primary ? MK4DS_OK : MK4DS_E_INVALIDPARAM;
    MK4Mix_Lock();
    b->v.looping = (flags & MK4DSBPLAY_LOOPING) ? 1 : 0;
    b->v.playing = 1;
    MK4Mix_Unlock();
    if (!MK4Mix_Add(&b->v)) {
        MK4Mix_Lock();
        b->v.playing = 0; /* voice table full: do not report PLAYING forever */
        MK4Mix_Unlock();
        return MK4DS_E_GENERIC;
    }
    return MK4DS_OK;
}

static long buf_setpos(Buf *b, unsigned bytes)
{
    MK4Mix_Lock();
    b->v.pos = bytes / block_align(b);
    b->v.frac = 0;
    MK4Mix_Unlock();
    return MK4DS_OK;
}

static long buf_setformat(Buf *b, void *wfx)
{
    (void)b; (void)wfx;
    return MK4DS_OK; /* the mixer's output format is fixed */
}

static int clampi(long v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : (int)v);
}

static long buf_setvolume(Buf *b, long vol)
{
    vol = clampi(vol, -10000, 0);
    b->v.volume = (int)vol;
    if (b->primary)
        MK4Mix_SetMasterVolume((int)vol);
    return MK4DS_OK;
}

static long buf_setpan(Buf *b, long pan)
{
    b->v.pan = clampi(pan, -10000, 10000);
    return MK4DS_OK;
}

static long buf_setfreq(Buf *b, unsigned hz)
{
    if (hz == 0)
        hz = b->orig_rate;
    if (hz < 100u)
        hz = 100u;
    if (hz > 200000u)
        hz = 200000u;
    b->v.rate = hz;
    return MK4DS_OK;
}

static long buf_stop(Buf *b)
{
    b->v.playing = 0; /* the mixer unlinks it on its next pass */
    MK4Mix_Remove(&b->v);
    return MK4DS_OK;
}

static long buf_unlock(Buf *b, void *p1, unsigned n1, void *p2, unsigned n2)
{
    (void)b; (void)p1; (void)n1; (void)p2; (void)n2;
    return MK4DS_OK; /* the engine wrote straight into the shared PCM */
}

static long buf_restore(Buf *b)
{
    (void)b;
    return MK4DS_OK;
}

static const Fn k_buf_vtbl[21] = {
    (Fn)buf_qi, (Fn)buf_addref, (Fn)buf_release,        /* 0x00 0x04 0x08 */
    (Fn)buf_getcaps, (Fn)buf_getpos, (Fn)buf_getformat, /* 0x0c 0x10 0x14 */
    (Fn)buf_getvolume, (Fn)buf_getpan, (Fn)buf_getfreq, /* 0x18 0x1c 0x20 */
    (Fn)buf_getstatus, (Fn)buf_initialize, (Fn)buf_lock, /* 0x24 0x28 0x2c */
    (Fn)buf_play, (Fn)buf_setpos, (Fn)buf_setformat,    /* 0x30 0x34 0x38 */
    (Fn)buf_setvolume, (Fn)buf_setpan, (Fn)buf_setfreq, /* 0x3c 0x40 0x44 */
    (Fn)buf_stop, (Fn)buf_unlock, (Fn)buf_restore       /* 0x48 0x4c 0x50 */
};

static Buf *buf_new(unsigned flags, Shared *sh, int primary)
{
    Buf *b = (Buf *)calloc(1, sizeof(Buf));

    if (!b)
        return 0;
    b->vtbl = k_buf_vtbl;
    b->refs = 1;
    b->primary = primary;
    b->flags = flags;
    b->sh = sh;
    b->v.bus = MK4_MIX_BUS_SFX;
    if (sh) {
        sh->refs++;
        b->v.data = sh->data;
        b->v.size = sh->size;
        b->v.rate = sh->fmt.samples_per_sec;
        b->v.channels = (unsigned char)sh->fmt.channels;
        b->v.bits = (unsigned char)sh->fmt.bits;
    }
    b->orig_rate = b->v.rate;
    s_live_buffers++;
    return b;
}

/* ---- IDirectSound ------------------------------------------------------ */

static long ds_qi(DSObj *d, void *iid, void **out)
{
    (void)d; (void)iid;
    if (out)
        *out = 0;
    return MK4DS_E_NOINTERFACE;
}

static long ds_addref(DSObj *d)
{
    return ++d->refs;
}

static long ds_release(DSObj *d)
{
    long n = --d->refs;

    if (n == 0) {
        free(d);
        if (--s_live_ds == 0 && s_device_open) {
            MK4_PalAudioStop();
            s_device_open = 0;
        }
    }
    return n;
}

static long ds_createbuffer(DSObj *d, const MK4DSBufferDesc *desc, void **out, void *outer)
{
    Buf *b;
    Shared *sh;
    const MK4WaveFormat *wf;

    (void)d; (void)outer;
    if (!desc || !out || desc->size < 0x14u)
        return MK4DS_E_INVALIDPARAM;
    *out = 0;
    if (desc->flags & MK4DSBCAPS_PRIMARYBUFFER) {
        b = buf_new(desc->flags, 0, 1);
        if (!b)
            return MK4DS_E_GENERIC;
        *out = b;
        return MK4DS_OK;
    }
    wf = (const MK4WaveFormat *)desc->wfx;
    if (!wf || desc->buffer_bytes == 0 || wf->tag != 1 ||
        (wf->channels != 1 && wf->channels != 2) || (wf->bits != 8 && wf->bits != 16) ||
        wf->samples_per_sec == 0)
        return MK4DS_E_INVALIDPARAM;
    sh = (Shared *)calloc(1, sizeof(Shared));
    if (!sh)
        return MK4DS_E_GENERIC;
    sh->data = (unsigned char *)calloc(1, desc->buffer_bytes + 4u);
    if (!sh->data) {
        free(sh);
        return MK4DS_E_GENERIC;
    }
    sh->size = desc->buffer_bytes;
    memset(&sh->fmt, 0, sizeof(sh->fmt));
    memcpy(&sh->fmt, wf, 14); /* PCMWAVEFORMAT is 16 bytes; read no more than the common 14 + bits */
    sh->fmt.bits = wf->bits;
    if (wf->bits == 8)
        memset(sh->data, 0x80, desc->buffer_bytes); /* 8-bit PCM silence */
    b = buf_new(desc->flags, sh, 0);
    if (!b) {
        free(sh->data);
        free(sh);
        return MK4DS_E_GENERIC;
    }
    *out = b;
    return MK4DS_OK;
}

static long ds_getcaps(DSObj *d, unsigned *caps)
{
    unsigned n, i;

    (void)d;
    if (!caps)
        return MK4DS_E_INVALIDPARAM;
    n = caps[0] / 4u;
    for (i = 1; i < n; i++)
        caps[i] = 0;
    return MK4DS_OK;
}

static long ds_duplicate(DSObj *d, Buf *src, void **out)
{
    Buf *b;

    (void)d;
    if (out)
        *out = 0;
    if (!src || !out || src->primary || !src->sh)
        return MK4DS_E_INVALIDPARAM;
    b = buf_new(src->flags, src->sh, 0);
    if (!b)
        return MK4DS_E_GENERIC;
    b->v.volume = src->v.volume;
    b->v.pan = src->v.pan;
    b->v.rate = src->v.rate;
    b->v.bus = src->v.bus;
    *out = b;
    return MK4DS_OK;
}

static long ds_setcoop(DSObj *d, void *hwnd, unsigned level)
{
    (void)d; (void)hwnd; (void)level;
    return MK4DS_OK;
}

static long ds_compact(DSObj *d)
{
    (void)d;
    return MK4DS_OK;
}

static long ds_getspeaker(DSObj *d, unsigned *cfg)
{
    (void)d;
    if (cfg)
        *cfg = 3; /* DSSPEAKER_STEREO */
    return MK4DS_OK;
}

static long ds_setspeaker(DSObj *d, unsigned cfg)
{
    (void)d; (void)cfg;
    return MK4DS_OK;
}

static long ds_initialize(DSObj *d, void *guid)
{
    (void)d; (void)guid;
    return MK4DS_OK;
}

static const Fn k_ds_vtbl[11] = {
    (Fn)ds_qi, (Fn)ds_addref, (Fn)ds_release,                 /* 0x00 0x04 0x08 */
    (Fn)ds_createbuffer, (Fn)ds_getcaps, (Fn)ds_duplicate,    /* 0x0c 0x10 0x14 */
    (Fn)ds_setcoop, (Fn)ds_compact, (Fn)ds_getspeaker,        /* 0x18 0x1c 0x20 */
    (Fn)ds_setspeaker, (Fn)ds_initialize                      /* 0x24 0x28 */
};

static long ds_new(void **out)
{
    DSObj *d = (DSObj *)calloc(1, sizeof(DSObj));

    if (!d)
        return MK4DS_E_GENERIC;
    d->vtbl = k_ds_vtbl;
    d->refs = 1;
    s_live_ds++;
    *out = d;
    return MK4DS_OK;
}

/* Release every buffer before the last IDirectSound: the device stops with
 * the last object (the engine does it in that order). */
long MK4_DirectSoundCreate(void *guid, void **out, void *outer)
{
    int got;

    (void)guid; (void)outer;
    if (!out)
        return MK4DS_E_INVALIDPARAM;
    *out = 0;
    if (!s_device_open) {
        MK4Mix_Init(MK4_AUDIO_RATE);
        MK4Mix_SetLock(MK4_PalAudioLock, MK4_PalAudioUnlock);
        got = MK4_PalAudioStart(MK4_AUDIO_RATE, MK4Mix_Render, 0);
        if (got <= 0)
            return MK4DS_E_NODRIVER;
        MK4Mix_SetOutRate((unsigned)got);
        s_device_open = 1;
    }
    return ds_new(out);
}

long MK4_DirectSoundCreateNoDevice(unsigned out_rate, void **out)
{
    if (!out)
        return MK4DS_E_INVALIDPARAM;
    MK4Mix_Init(out_rate);
    return ds_new(out);
}

int MK4DS_LiveBuffers(void)
{
    return s_live_buffers;
}
