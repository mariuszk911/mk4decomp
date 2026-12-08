/**
 * Generic display resolution and Hor+ widescreen helpers, shared by every port
 * (SDL, Amiga, and future backends).
 *
 * The engine keeps its native 640x480 coordinate space (y in [0..480],
 * 4:3 safe area x in [0..640]). When Hor+ widescreen is enabled, the virtual
 * canvas widens symmetrically to [-pad_x .. 640 + pad_x] while keeping square
 * virtual pixels and the original vertical FOV, so:
 *   - 3D projection math (Helper_EmitLine) needs no changes,
 *   - 2D HUD / menus / fonts stay centered and unstretched in [0..640],
 *   - only Helper_DrawCursor's X clip envelope widens by g_mk4ClipPadX.
 *
 * Configuration precedence: environment variables (MK4_WIDTH, MK4_HEIGHT,
 * MK4_WIDESCREEN) override [video] keys in mk4.ini.
 */
#ifndef MK4_PLATFORM_VIDEO_MODE_H
#define MK4_PLATFORM_VIDEO_MODE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Active horizontal clip padding in virtual 640x480 units (0 = 4:3).
 * Read by Helper_DrawCursor (src/engine/submit_draw.c) under MK4_ARENA. */
extern int g_mk4ClipPadX;

/* Subpixel (Q12.4, 1/16th of a 640x480 pixel) vertex sideband.
 * Populated by Helper_EmitLine / AdvanceTriStripRing / Helper_DrawCursor under
 * MK4_ARENA without changing the 28-byte DrawEntry layout, and consumed by
 * high-res GPU backends (mk4_gles_render.c) to eliminate integer vertex snap. */
#define MK4_SUBPIXEL_QUEUE_MAX 3000
extern int   g_mk4SubRingXY[6];                      /* 3 slots x (x4, y4) */
extern short g_mk4SubRingInt[6];                     /* matching integer (x, y) */
extern int   g_mk4SubQueueXY[MK4_SUBPIXEL_QUEUE_MAX][6];

void MK4_VideoSubRingSet(int slot, short ix, short iy, int x4, int y4);
void MK4_VideoSubRingAdvance(void);
void MK4_VideoSubQueueCapture(unsigned int qidx, const short *pe);

/* Update the active horizontal clip padding (clamped to >= 0). */
void MK4_VideoSetClipPadX(int pad_x);

/* Requested window / fullscreen mode size (0, 0 = platform default).
 * Reads mk4.ini [video] once on first call, with MK4_WIDTH/MK4_HEIGHT env
 * overrides. */
void MK4_VideoGetRequestedSize(int *w, int *h);

/* 1 if Hor+ widescreen is enabled (MK4_WIDESCREEN=1 or mk4.ini widescreen=1),
 * 0 for classic 4:3 (default). */
int MK4_VideoWidescreenEnabled(void);

/* Persistable values for config_ini.c (excluding per-run env overrides). */
void MK4_VideoGetIniValues(int *w, int *h, int *widescreen);
void MK4_VideoSetIniValues(int w, int h, int widescreen);

/* Compute the display viewport (vx, vy, vw, vh) and Hor+ X padding (*pad_x)
 * for a drawable of size (drawable_w, drawable_h) and base game size
 * (base_w, base_h) — typically 640x480.
 *
 * In 4:3 mode: pillarboxes/letterboxes base_w:base_h and sets *pad_x = 0.
 * In widescreen mode: widens X symmetrically up to 3:1 ultrawide (filling the
 * drawable between 4:3 and 3:1; letterboxing if narrower than 4:3). */
void MK4_VideoComputeViewport(int drawable_w, int drawable_h,
                              int base_w, int base_h,
                              int *vx, int *vy, int *vw, int *vh,
                              int *pad_x);

#ifdef __cplusplus
}
#endif

#endif /* MK4_PLATFORM_VIDEO_MODE_H */
