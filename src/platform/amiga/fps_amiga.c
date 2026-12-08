/**
 * Frame-rate counter, MK4_FPS=1 (ENV:).
 *
 * The frames shown per second, in seven-segment digits made of rectangles,
 * in the bottom-right corner. It needs no font and no texture: the software
 * present fills the rectangles into the 640x480 framebuffer, the GPU present
 * clears scissored rectangles after the resolve (video_gles_amiga.c). The
 * value is refreshed twice a second.
 */
#include <stdlib.h>

#include "types.h"
#include "portable/mem_model.h"
#include "video_common.h"

extern unsigned MK4_PalTicksMs(void);

typedef void (*fps_fill_fn)(int x, int y, int w, int h, unsigned rgb);

#define DIGIT_W   10
#define DIGIT_H   18
#define STROKE    2
#define GAP       4
#define MARGIN    6
#define PAD       3

#define FPS_FG    0xffd800u     /* yellow */
#define FPS_BG    0x000000u

static int      s_on = -1;
static unsigned s_frames, s_t0, s_fps;

/* bit 0..6 = segments a..g */
static const unsigned char s_seg[10] = {
    0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f
};

/* Once per presented frame. Returns 1 when the counter is shown. */
int MK4_FpsTick(void)
{
    unsigned now;

    if (s_on < 0) {
        const char *v = getenv("MK4_FPS");
        s_on = v && atoi(v) != 0;
    }
    if (!s_on)
        return 0;
    now = MK4_PalTicksMs();
    if (s_t0 == 0)
        s_t0 = now;
    s_frames++;
    if (now - s_t0 >= 500u) {
        s_fps = (s_frames * 1000u + (now - s_t0) / 2u) / (now - s_t0);
        s_frames = 0;
        s_t0 = now;
    }
    return 1;
}

static void draw_digit(int x, int y, unsigned d, fps_fill_fn fill)
{
    unsigned m = s_seg[d % 10u];
    int h2 = DIGIT_H / 2;

    if (m & 0x01) fill(x, y, DIGIT_W, STROKE, FPS_FG);                    /* a */
    if (m & 0x02) fill(x + DIGIT_W - STROKE, y, STROKE, h2, FPS_FG);      /* b */
    if (m & 0x04) fill(x + DIGIT_W - STROKE, y + h2, STROKE, h2, FPS_FG); /* c */
    if (m & 0x08) fill(x, y + DIGIT_H - STROKE, DIGIT_W, STROKE, FPS_FG); /* d */
    if (m & 0x10) fill(x, y + h2, STROKE, h2, FPS_FG);                    /* e */
    if (m & 0x20) fill(x, y, STROKE, h2, FPS_FG);                         /* f */
    if (m & 0x40) fill(x, y + h2 - STROKE / 2, DIGIT_W, STROKE, FPS_FG);  /* g */
}

/* Draw the counter against the bottom-right corner of a w x h surface,
 * top-left origin. */
void MK4_FpsDraw(int w, int h, fps_fill_fn fill)
{
    unsigned v = s_fps > 999u ? 999u : s_fps;
    int n = v >= 100u ? 3 : v >= 10u ? 2 : 1;
    int bw = n * DIGIT_W + (n - 1) * GAP + 2 * PAD;
    int bh = DIGIT_H + 2 * PAD;
    int x = w - MARGIN - bw, y = h - MARGIN - bh;
    int i;

    if (x < 0 || y < 0)
        return;
    fill(x, y, bw, bh, FPS_BG);
    for (i = n - 1; i >= 0; i--) {
        draw_digit(x + PAD + i * (DIGIT_W + GAP), y + PAD, v % 10u, fill);
        v /= 10u;
    }
}

/* Software present: fill into the engine's RGB555 framebuffer. */
static void fill_fb(int x, int y, int w, int h, unsigned rgb)
{
    u16 c = (u16)(((rgb >> 19) & 0x1fu) << 10 | ((rgb >> 11) & 0x1fu) << 5 |
                  ((rgb >> 3) & 0x1fu));
    u16 *fb = (u16 *)MK4_VA(u16, MK4_VIDEO_FB_VA);
    int i, j;

    for (j = y; j < y + h && j < MK4_VIDEO_FB_H; j++)
        for (i = x; i < x + w && i < MK4_VIDEO_FB_W; i++)
            fb[j * MK4_VIDEO_FB_W + i] = c;
}

void MK4_FpsDrawSoftware(void)
{
    MK4_FpsDraw(MK4_VIDEO_FB_W, MK4_VIDEO_FB_H, fill_fb);
}
