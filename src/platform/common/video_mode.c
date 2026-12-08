/**
 * Generic display resolution and Hor+ widescreen helpers (platform-neutral).
 */
#include "platform/video_mode.h"
#include "platform/pal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MK4_VIDEO_MIN_W  320
#define MK4_VIDEO_MIN_H  240
#define MK4_VIDEO_MAX_W  7680
#define MK4_VIDEO_MAX_H  4320
/* Cap Hor+ virtual width at 3:1 (1440x480 -> pad_x = 400) so extreme aspect
 * ratios do not push coordinates near s16 limits or overflow the draw queue. */
#define MK4_VIDEO_MAX_PAD_X 400

int g_mk4ClipPadX = 0;

int   g_mk4SubRingXY[6];
short g_mk4SubRingInt[6];
int   g_mk4SubQueueXY[MK4_SUBPIXEL_QUEUE_MAX][6];

void MK4_VideoSubRingSet(int slot, short ix, short iy, int x4, int y4)
{
    if (slot < 0 || slot >= 3)
        return;
    g_mk4SubRingInt[slot * 2 + 0] = ix;
    g_mk4SubRingInt[slot * 2 + 1] = iy;
    g_mk4SubRingXY[slot * 2 + 0]  = x4;
    g_mk4SubRingXY[slot * 2 + 1]  = y4;
}

void MK4_VideoSubRingAdvance(void)
{
    g_mk4SubRingInt[0] = g_mk4SubRingInt[2];
    g_mk4SubRingInt[1] = g_mk4SubRingInt[3];
    g_mk4SubRingInt[2] = g_mk4SubRingInt[4];
    g_mk4SubRingInt[3] = g_mk4SubRingInt[5];
    g_mk4SubRingXY[0]  = g_mk4SubRingXY[2];
    g_mk4SubRingXY[1]  = g_mk4SubRingXY[3];
    g_mk4SubRingXY[2]  = g_mk4SubRingXY[4];
    g_mk4SubRingXY[3]  = g_mk4SubRingXY[5];
}

void MK4_VideoSubQueueCapture(unsigned int qidx, const short *pe)
{
    int *dst;
    int k;

    if (qidx >= MK4_SUBPIXEL_QUEUE_MAX || !pe)
        return;
    dst = g_mk4SubQueueXY[qidx];
    for (k = 0; k < 3; k++) {
        short x = pe[k * 2 + 0];
        short y = pe[k * 2 + 1];
        /* Self-validating tag: use the subpixel coordinate only when the
         * entry's integer coordinate still matches the projected ring slot
         * (automatically falls back for 2D rects, raw menu text, or
         * horizon-clamped Y). */
        dst[k * 2 + 0] = (x == g_mk4SubRingInt[k * 2 + 0])
                         ? g_mk4SubRingXY[k * 2 + 0]
                         : ((int)x << 4);
        dst[k * 2 + 1] = (y == g_mk4SubRingInt[k * 2 + 1])
                         ? g_mk4SubRingXY[k * 2 + 1]
                         : ((int)y << 4);
    }
}

static int s_loaded = 0;
static int s_ini_w = 0;
static int s_ini_h = 0;
static int s_ini_ws = 0;

static int clamp_dim(int v, int lo, int hi)
{
    if (v <= 0)
        return 0;
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

/* Parse [video] keys from mk4.ini early, before the window/screen is opened
 * (MK4_ConfigLoad runs later, after the arena is loaded). */
static void load_early_ini(void)
{
    char path[1100];
    char line[128];
    const char *dir;
    FILE *f;
    int in_video = 0;

    if (s_loaded)
        return;
    s_loaded = 1;

    dir = MK4_PalDataDir();
    if (!dir)
        dir = "";
    {
        size_t n = strlen(dir);
        const char *sep = (n != 0 && dir[n - 1] != '/' && dir[n - 1] != ':'
                           && dir[n - 1] != '\\') ? "/" : "";
        if (n + strlen(sep) + 8u >= sizeof path)
            return;
        snprintf(path, sizeof path, "%s%smk4.ini", dir, sep);
    }
    f = fopen(path, "r");
    if (!f)
        return;

    while (fgets(line, sizeof line, f) != NULL) {
        char *eq, *end;
        long v;

        if (line[0] == ';')
            continue;
        if (line[0] == '[') {
            char c = (strncmp(line, "[video]", 7) == 0) ? line[7] : 'x';
            in_video = (c == '\0' || c == '\n' || c == '\r' || c == ' ' || c == '\t');
            continue;
        }
        if (!in_video)
            continue;
        eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        v = strtol(eq + 1, &end, 10);
        if (end == eq + 1)
            continue;
        if (strcmp(line, "width") == 0)
            s_ini_w = clamp_dim((int)v, MK4_VIDEO_MIN_W, MK4_VIDEO_MAX_W);
        else if (strcmp(line, "height") == 0)
            s_ini_h = clamp_dim((int)v, MK4_VIDEO_MIN_H, MK4_VIDEO_MAX_H);
        else if (strcmp(line, "widescreen") == 0)
            s_ini_ws = (v != 0) ? 1 : 0;
    }
    fclose(f);
}

static int env_int_opt(const char *name, int *out)
{
    const char *s = getenv(name);

    if (!s || !*s)
        return 0;
    *out = atoi(s);
    return 1;
}

void MK4_VideoSetClipPadX(int pad_x)
{
    if (pad_x < 0)
        pad_x = 0;
    if (pad_x > MK4_VIDEO_MAX_PAD_X)
        pad_x = MK4_VIDEO_MAX_PAD_X;
    g_mk4ClipPadX = pad_x;
}

void MK4_VideoGetRequestedSize(int *w, int *h)
{
    int rw, rh, ev;

    load_early_ini();
    rw = s_ini_w;
    rh = s_ini_h;
    if (env_int_opt("MK4_WIDTH", &ev))
        rw = clamp_dim(ev, MK4_VIDEO_MIN_W, MK4_VIDEO_MAX_W);
    if (env_int_opt("MK4_HEIGHT", &ev))
        rh = clamp_dim(ev, MK4_VIDEO_MIN_H, MK4_VIDEO_MAX_H);
    if (w) *w = rw;
    if (h) *h = rh;
}

int MK4_VideoWidescreenEnabled(void)
{
    int ev;

    load_early_ini();
    if (env_int_opt("MK4_WIDESCREEN", &ev))
        return ev != 0 ? 1 : 0;
    return s_ini_ws;
}

void MK4_VideoGetIniValues(int *w, int *h, int *widescreen)
{
    load_early_ini();
    if (w) *w = s_ini_w;
    if (h) *h = s_ini_h;
    if (widescreen) *widescreen = s_ini_ws;
}

void MK4_VideoSetIniValues(int w, int h, int widescreen)
{
    s_loaded = 1;
    s_ini_w = clamp_dim(w, MK4_VIDEO_MIN_W, MK4_VIDEO_MAX_W);
    s_ini_h = clamp_dim(h, MK4_VIDEO_MIN_H, MK4_VIDEO_MAX_H);
    s_ini_ws = widescreen ? 1 : 0;
}

void MK4_VideoComputeViewport(int drawable_w, int drawable_h,
                              int base_w, int base_h,
                              int *vx, int *vy, int *vw, int *vh,
                              int *pad_x)
{
    int virt_w = base_w;
    int pad = 0;
    int out_w, out_h;

    if (drawable_w <= 0 || drawable_h <= 0 || base_w <= 0 || base_h <= 0) {
        if (vx) *vx = 0;
        if (vy) *vy = 0;
        if (vw) *vw = base_w;
        if (vh) *vh = base_h;
        if (pad_x) *pad_x = 0;
        return;
    }

    if (MK4_VideoWidescreenEnabled() &&
        (long)drawable_w * base_h > (long)drawable_h * base_w) {
        long target_w = ((long)base_h * drawable_w + drawable_h / 2) / drawable_h;
        long p = (target_w - base_w + 1) / 2;

        if (p < 0)
            p = 0;
        if (p <= MK4_VIDEO_MAX_PAD_X) {
            /* Aspect is within [4:3 .. max Hor+]: fill the entire drawable. */
            if (vx) *vx = 0;
            if (vy) *vy = 0;
            if (vw) *vw = drawable_w;
            if (vh) *vh = drawable_h;
            if (pad_x) *pad_x = (int)p;
            return;
        }
        pad = MK4_VIDEO_MAX_PAD_X;
        virt_w = base_w + 2 * pad;
    }

    if ((long)drawable_w * base_h > (long)drawable_h * virt_w) {
        out_w = (int)((long)drawable_h * virt_w / base_h);
        out_h = drawable_h;
    } else {
        out_h = (int)((long)drawable_w * base_h / virt_w);
        out_w = drawable_w;
    }

    if (vx) *vx = (drawable_w - out_w) / 2;
    if (vy) *vy = (drawable_h - out_h) / 2;
    if (vw) *vw = out_w;
    if (vh) *vh = out_h;
    if (pad_x) *pad_x = pad;
}
