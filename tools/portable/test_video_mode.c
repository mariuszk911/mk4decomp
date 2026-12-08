/* Host unit test for src/platform/common/video_mode.c. */
#include "platform/video_mode.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

const char *MK4_PalDataDir(void) { return ""; }

static void check_vp(int dw, int dh, int ws,
                     int exp_vx, int exp_vy, int exp_vw, int exp_vh,
                     int exp_pad)
{
    int vx = -1, vy = -1, vw = -1, vh = -1, pad = -1;

    setenv("MK4_WIDESCREEN", ws ? "1" : "0", 1);
    MK4_VideoComputeViewport(dw, dh, 640, 480, &vx, &vy, &vw, &vh, &pad);
    if (vx != exp_vx || vy != exp_vy || vw != exp_vw || vh != exp_vh || pad != exp_pad) {
        fprintf(stderr,
                "FAIL %dx%d ws=%d: got vp=(%d,%d,%d,%d) pad=%d, "
                "expected vp=(%d,%d,%d,%d) pad=%d\n",
                dw, dh, ws, vx, vy, vw, vh, pad,
                exp_vx, exp_vy, exp_vw, exp_vh, exp_pad);
        exit(1);
    }
}

int main(void)
{
    /* 4:3 mode (widescreen off) */
    check_vp(640, 480, 0,   0, 0, 640, 480, 0);
    check_vp(1280, 960, 0,  0, 0, 1280, 960, 0);
    check_vp(1920, 1080, 0, 240, 0, 1440, 1080, 0);
    check_vp(3840, 2160, 0, 480, 0, 2880, 2160, 0);
    check_vp(640, 800, 0,   0, 160, 640, 480, 0);

    /* Hor+ widescreen mode */
    check_vp(640, 480, 1,   0, 0, 640, 480, 0);
    check_vp(1280, 720, 1,  0, 0, 1280, 720, 107);   /* 854x480 -> full 1280x720 */
    check_vp(1920, 1080, 1, 0, 0, 1920, 1080, 107);  /* 16:9 */
    check_vp(3840, 2160, 1, 0, 0, 3840, 2160, 107);  /* 4K 16:9 */
    check_vp(1920, 1200, 1, 0, 0, 1920, 1200, 64);   /* 16:10 -> 768x480 */
    check_vp(2560, 1080, 1, 0, 0, 2560, 1080, 249);  /* 21:9 -> 1138x480 */
    check_vp(640, 800, 1,   0, 160, 640, 480, 0);    /* portrait -> 4:3 letterbox */

    /* Extreme ultrawide (> 3:1) caps at pad=400 (1440x480 = 3:1) and pillarboxes */
    check_vp(3840, 1080, 1, 300, 0, 3240, 1080, 400);

    /* Clip pad clamping */
    MK4_VideoSetClipPadX(-10);
    assert(g_mk4ClipPadX == 0);
    MK4_VideoSetClipPadX(106);
    assert(g_mk4ClipPadX == 106);
    MK4_VideoSetClipPadX(9999);
    assert(g_mk4ClipPadX == 400);

    /* Env size overrides */
    setenv("MK4_WIDTH", "1920", 1);
    setenv("MK4_HEIGHT", "1080", 1);
    {
        int w = 0, h = 0;
        MK4_VideoGetRequestedSize(&w, &h);
        assert(w == 1920 && h == 1080);
    }

    /* Subpixel ring advance + self-validating queue capture */
    {
        short rec[6] = { 100, 200, 150, 250, 300, 400 };
        MK4_VideoSubRingSet(0, 10, 20, 165, 325);
        MK4_VideoSubRingSet(1, 100, 200, 1607, 3209);
        MK4_VideoSubRingSet(2, 150, 250, 2403, 4011);
        MK4_VideoSubRingAdvance();
        MK4_VideoSubRingSet(2, 300, 410, 4805, 6560);   /* Y=410 != 400 (clamped) */
        MK4_VideoSubQueueCapture(42, rec);
        assert(g_mk4SubQueueXY[42][0] == 1607);
        assert(g_mk4SubQueueXY[42][1] == 3209);
        assert(g_mk4SubQueueXY[42][2] == 2403);
        assert(g_mk4SubQueueXY[42][3] == 4011);
        assert(g_mk4SubQueueXY[42][4] == 4805);         /* X matched */
        assert(g_mk4SubQueueXY[42][5] == (400 << 4));   /* Y fell back cleanly */
    }

    printf("test_video_mode: all checks passed\n");
    return 0;
}
