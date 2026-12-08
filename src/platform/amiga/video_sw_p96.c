/**
 * Software renderer presentation (WP3.2/WP3.3).
 *
 * The engine rasterises into a 640x480 RGB555 framebuffer at
 * MK4_VIDEO_FB_VA inside the arena. This file opens an RTG (Picasso96) screen
 * and presents that framebuffer.
 *
 * Mode choice: the display database is enumerated through cybergraphics.library
 * because each P96 mode ID has one fixed depth and pixel format, so what a card
 * offers is only known per ID. 16/15-bit modes are preferred (cheapest match
 * for RGB555), then 32-bit, then 24-bit; the 3-3-2 8-bit path is the last
 * resort. A mode larger than 640x480 is used as-is with the image centred, so
 * a card configured only for HD modes still works.
 *
 * Present: Picasso96API's p96WritePixelArray takes the big-endian RGB555
 * framebuffer as it is, with the driver doing conversion and any locking. A
 * direct bitmap lock hung real PiStorm RTG on the first frame, so it is only
 * the fallback for systems without P96: lock the screen bitmap and write through a 15-bit table built for
 * the exact destination format. Bitmaps that cannot be locked, and 24-bit
 * ones, go through a 32-bit ARGB copy and WritePixelArray. WritePixelArray
 * takes a RECTFMT_* source format, not a PIXFMT_*: it has no RGB555 input, and
 * passing PIXFMT_RGB15 (== RECTFMT_RGBA) reads two pixels per dest pixel.
 *
 * A native chipset screen is deliberately NOT used: the PiStorm target has
 * no usable native display, and OpenScreen() on a native 8-bit mode was what
 * wedged the first real-FSM bring-up.
 *
 * Diagnostics: rtgdepth.flag next to the binary holds a decimal depth (8, 15,
 * 16, 24, 32) that is tried first, to exercise one path on a given card. The
 * chosen mode is always logged.
 *
 * `WriteChunkyPixels` is a V40+ graphics.library call. V45+ avoids its
 * per-call temporary bitmap; the PiStorm target runs OS3.2 (V45), and P96
 * may accelerate the path. If no RTG mode can be opened, the caller either
 * runs headless (diagnostics only) or fails; presentation is a no-op.
 */
#include <exec/exec.h>
#include <cybergraphx/cybergraphics.h>
#include <graphics/displayinfo.h>
#include <graphics/modeid.h>
#include <intuition/intuition.h>
#include <proto/cybergraphics.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include <inline/macros.h>
#include <stdio.h>
#include <string.h>

#include "types.h"
#include "platform/video_mode.h"
#include "portable/log.h"
#include "portable/mem_model.h"
#include "video_common.h"
#include "video_pixfmt.h"

#define MODE_TRIES 32u

/* No Picasso96 headers in the toolchain: the one call and its source
 * description, from the library's published interface. */
#define P96_RGBFB_R5G5B5 11     /* big-endian 0rrrrrgg gggbbbbb */

struct MK4RenderInfo {
    APTR Memory;
    WORD BytesPerRow;
    WORD pad;
    ULONG RGBFormat;
};

static struct Library *s_p96;
#define P96_BASE s_p96
#define p96WritePixelArray(ri, sx, sy, rp, dx, dy, w, h) \
    LP8NR(0x66, p96WritePixelArray, struct MK4RenderInfo *, ri, a0, \
          UWORD, sx, d0, UWORD, sy, d1, struct RastPort *, rp, a1, \
          WORD, dx, d2, WORD, dy, d3, WORD, w, d4, WORD, h, d5, , P96_BASE)

static struct Screen *s_screen;
static struct Window *s_window;
static unsigned char s_chunky[MK4_VIDEO_SW_W * MK4_VIDEO_SW_H];
static u16 s_lut16[MK4_PF_LUT_SIZE];
static u32 s_lut32[MK4_PF_LUT_SIZE];
static u32 *s_argb;         /* WritePixelArray fallback copy, on first use */
static int s_lut_fmt = -1;
static int s_argb_lut;      /* s_lut32 currently holds ARGB32 for the copy */
static unsigned s_depth;
static unsigned s_ox, s_oy; /* top-left of the image on a larger mode */
static unsigned s_cols = MK4_VIDEO_SW_W;    /* visible part of the image */
/* the game screen's own depth and centring, kept for when a window on it
 * replaces a Workbench window */
static unsigned s_scr_depth, s_scr_ox, s_scr_oy;

/* Also opened by the 8-bit path: it is only needed for the enumeration and
 * for presenting above 8 bits, so a missing library is not fatal. */
struct Library *CyberGfxBase;

#ifdef MK4_HAVE_GLES
extern int MK4_GLES_AmigaWantsTrueColour(void);   /* video_gles_amiga.c */
#endif

struct Screen *MK4_VideoSwScreen(void)
{
    return s_screen;
}

static unsigned screen_depth(struct Screen *scr)
{
    struct BitMap *bm = scr->RastPort.BitMap;

    if (CyberGfxBase != 0 && GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX))
        return (unsigned)GetCyberMapAttr(bm, CYBRMATTR_DEPTH);
    return (unsigned)GetBitMapAttr(bm, BMA_DEPTH);
}

/* Windowed mode needs a true-colour Workbench (or other public screen): the
 * 8-bit path writes its own 3-3-2 palette, which a shared screen must keep. */
int MK4_VideoSwCanWindow(struct Screen *pub)
{
    unsigned depth;

    if (pub == 0)
        return 0;
    depth = screen_depth(pub);
    MK4_LOG("video: public screen %dx%d, %u-bit", pub->Width, pub->Height,
            depth);
    return depth > 8u && (s_p96 != 0 || CyberGfxBase != 0);
}

/* The window presents go to. On the game's own screen the image is centred
 * on the screen; in a window on another screen it sits inside the window's
 * borders, clipped to its inner size. */
void MK4_VideoSwSetWindow(struct Window *w)
{
    s_window = w;
    if (w == 0)
        return;
    if (s_screen != 0 && w->WScreen == s_screen) {
        s_depth = s_scr_depth;
        s_ox = s_scr_ox;
        s_oy = s_scr_oy;
        s_cols = MK4_VIDEO_SW_W;
        return;
    }
    s_depth = screen_depth(w->WScreen);
    s_ox = (unsigned)w->BorderLeft;
    s_oy = (unsigned)w->BorderTop;
    s_cols = (unsigned)(w->Width - w->BorderLeft - w->BorderRight);
    if (s_cols > MK4_VIDEO_SW_W)
        s_cols = MK4_VIDEO_SW_W;
    s_lut_fmt = -1;
    MK4_LOG("video: window present %ux%u at %u,%u (%u-bit screen)", s_cols,
            (unsigned)(w->Height - w->BorderTop - w->BorderBottom), s_ox,
            s_oy, s_depth);
}

/* Close the game's own screen and keep the libraries, for windowed mode.
 * Its window must be closed first. */
void MK4_VideoSwCloseScreen(void)
{
    if (s_screen != 0) {
        CloseScreen(s_screen);
        s_screen = 0;
    }
    s_lut_fmt = -1;
}

typedef struct {
    ULONG id;
    unsigned w, h, depth, sa_depth, fmt;
} rtg_mode;

/* Higher is better; 0 refuses the mode. */
static unsigned mode_score(const rtg_mode *m, unsigned want_depth,
                           unsigned want_w, unsigned want_h)
{
    unsigned bytes = MK4_PixFmtBytes(m->fmt);
    unsigned score;

    if (bytes == 0u || m->w < MK4_VIDEO_SW_W || m->h < MK4_VIDEO_SW_H)
        return 0u;
    switch (bytes) {
    case 2u: score = (m->depth >= 16u) ? 50u : 49u; break;
    case 4u: score = 40u; break;
    case 3u: score = 30u; break;
    default: score = 20u; break;
    }
    if (want_depth != 0u && want_depth == m->depth)
        score += 1000u;
    if (want_w != 0u && want_h != 0u) {
        if (m->w == want_w && m->h == want_h) {
            score += 200u;
        } else {
            unsigned dw = m->w > want_w ? m->w - want_w : want_w - m->w;
            unsigned dh = m->h > want_h ? m->h - want_h : want_h - m->h;
            unsigned pen = (dw + dh) / 32u;

            if (pen > 90u)
                pen = 90u;
            score += 100u - pen;
        }
    } else {
        if (m->w == MK4_VIDEO_SW_W && m->h == MK4_VIDEO_SW_H)
            score += 100u;
        else if (m->w <= 1024u && m->h <= 768u)
            score += 50u;   /* keep some of the screen filled on an HD mode list */
    }
    return score;
}

static int read_cgx_mode(ULONG id, rtg_mode *m)
{
    struct DimensionInfo dim;

    if (CyberGfxBase == 0 || !IsCyberModeID(id))
        return 0;
    m->id = id;
    m->w = (unsigned)GetCyberIDAttr(CYBRIDATTR_WIDTH, id);
    m->h = (unsigned)GetCyberIDAttr(CYBRIDATTR_HEIGHT, id);
    m->depth = (unsigned)GetCyberIDAttr(CYBRIDATTR_DEPTH, id);
    m->fmt = (unsigned)GetCyberIDAttr(CYBRIDATTR_PIXFMT, id);
    /* P96 reports 32 for the alpha formats, but OpenScreen refuses a depth
     * above DimensionInfo.MaxDepth, which is 24 for true colour. */
    if (GetDisplayInfoData(0, (APTR)&dim, sizeof dim, DTAG_DIMS, id) != 0 &&
        dim.MaxDepth != 0 && dim.MaxDepth < m->depth)
        m->sa_depth = dim.MaxDepth;
    else
        m->sa_depth = m->depth;
    return 1;
}

static int mode_tried(ULONG id, const ULONG *tried, unsigned n)
{
    unsigned i;

    for (i = 0; i < n; i++)
        if (tried[i] == id)
            return 1;
    return 0;
}

static int best_cgx_mode(rtg_mode *out, unsigned want_depth,
                         unsigned want_w, unsigned want_h,
                         const ULONG *tried, unsigned ntried)
{
    ULONG id;
    unsigned best = 0u;

    for (id = NextDisplayInfo((ULONG)INVALID_ID);
         id != (ULONG)INVALID_ID;
         id = NextDisplayInfo(id)) {
        rtg_mode m;
        unsigned score;

        if (!read_cgx_mode(id, &m) || mode_tried(id, tried, ntried))
            continue;
        score = mode_score(&m, want_depth, want_w, want_h);
        if (score > best) {
            best = score;
            *out = m;
        }
    }
    return best != 0u;
}

/* Without cybergraphics.library the depth and format of a mode are unknown,
 * so only the 8-bit path can run. P96 marks RTG modes DIPF_IS_FOREIGN;
 * Amiberry's uaegfx mode records use 0x02000000 instead. Accept both, but
 * the exact 640x480 Nominal match below still keeps native modes out. */
static ULONG find_rtg_mode_8(void)
{
    ULONG id;
    ULONG fallback = (ULONG)INVALID_ID;

    for (id = NextDisplayInfo((ULONG)INVALID_ID);
         id != (ULONG)INVALID_ID;
         id = NextDisplayInfo(id)) {
        struct DisplayInfo di;
        struct DimensionInfo dim;
        unsigned w, h;

        if (GetDisplayInfoData(0, (APTR)&di, sizeof di, DTAG_DISP, id) == 0 ||
            GetDisplayInfoData(0, (APTR)&dim, sizeof dim, DTAG_DIMS, id) == 0)
            continue;
        if ((di.PropertyFlags & (DIPF_IS_FOREIGN | 0x02000000u)) == 0)
            continue;
        if (dim.MaxDepth < 8u)
            continue;

        w = (unsigned)(dim.Nominal.MaxX - dim.Nominal.MinX + 1);
        h = (unsigned)(dim.Nominal.MaxY - dim.Nominal.MinY + 1);
        if (w == MK4_VIDEO_SW_W && h == MK4_VIDEO_SW_H)
            return id;
        if (fallback == (ULONG)INVALID_ID &&
            w >= MK4_VIDEO_SW_W && h >= MK4_VIDEO_SW_H)
            fallback = id;
    }
    return fallback;
}

static unsigned forced_depth(void)
{
    unsigned depth = 0u;
    FILE *f = fopen("rtgdepth.flag", "rb");

    if (f != 0) {
        if (fscanf(f, "%u", &depth) != 1)
            depth = 0u;
        fclose(f);
    }
    return depth;
}

static struct Screen *open_rtg_screen(const rtg_mode *m)
{
    struct TagItem tags[16];
    unsigned n = 0;

    tags[n].ti_Tag = SA_DisplayID;  tags[n++].ti_Data = m->id;
    tags[n].ti_Tag = SA_Left;       tags[n++].ti_Data = 0;
    tags[n].ti_Tag = SA_Top;        tags[n++].ti_Data = 0;
    tags[n].ti_Tag = SA_Width;      tags[n++].ti_Data = m->w;
    tags[n].ti_Tag = SA_Height;     tags[n++].ti_Data = m->h;
    tags[n].ti_Tag = SA_Depth;      tags[n++].ti_Data = m->sa_depth;
    tags[n].ti_Tag = SA_Type;       tags[n++].ti_Data = CUSTOMSCREEN;
    tags[n].ti_Tag = SA_DetailPen;  tags[n++].ti_Data = 0;
    tags[n].ti_Tag = SA_BlockPen;   tags[n++].ti_Data = 1;
    tags[n].ti_Tag = SA_Title;      tags[n++].ti_Data = (ULONG)"Mortal Kombat 4";
    tags[n].ti_Tag = SA_ShowTitle;  tags[n++].ti_Data = FALSE;
    tags[n].ti_Tag = SA_AutoScroll; tags[n++].ti_Data = FALSE;
    tags[n].ti_Tag = TAG_DONE;      tags[n++].ti_Data = 0;
    return OpenScreenTagList(0, tags);
}

static void close_cgx(void)
{
    if (CyberGfxBase != 0) {
        CloseLibrary(CyberGfxBase);
        CyberGfxBase = 0;
    }
}

int MK4_VideoSwInit(void)
{
    ULONG tried[MODE_TRIES];
    unsigned ntried = 0u;
    unsigned want;
    unsigned want_w = 0u, want_h = 0u;
    int req_w = 0, req_h = 0;
    unsigned i;
    rtg_mode m;

    if (s_screen != 0)
        return 1;

    if (CyberGfxBase == 0) {
        CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);
        if (CyberGfxBase == 0)
            MK4_LOG("video: no cybergraphics.library; 8-bit RTG only");
    }
    if (s_p96 == 0) {
        s_p96 = OpenLibrary((STRPTR)"Picasso96API.library", 2);
        MK4_LOG("video: Picasso96API %s", s_p96 != 0 ? "open" : "missing");
    }

    want = forced_depth();
    MK4_VideoGetRequestedSize(&req_w, &req_h);
    if (req_w > 0 && req_h > 0) {
        want_w = (unsigned)req_w;
        want_h = (unsigned)req_h;
    }
#ifdef MK4_HAVE_GLES
    /* ogles2 renders only into a 32-bit screen; the software present works
     * on one as well, so a GLES build can switch renderers at any time. */
    if (want == 0u && MK4_GLES_AmigaWantsTrueColour()) {
        want = 32u;
        if (want_w == 0u && want_h == 0u && MK4_VideoWidescreenEnabled()) {
            want_w = 1280u;
            want_h = 720u;
        }
        MK4_LOG("video: ogles2 available, preferring a 32-bit RTG mode");
    }
#endif
    if (want_w != 0u && want_h != 0u)
        MK4_LOG("video: targeting RTG mode %ux%u (widescreen=%d)",
                want_w, want_h, MK4_VideoWidescreenEnabled());
    while (ntried < MODE_TRIES &&
           best_cgx_mode(&m, want, want_w, want_h, tried, ntried)) {
        tried[ntried++] = m.id;
        MK4_LOG("video: trying mode %08x %ux%ux%u fmt=%u", (unsigned)m.id,
                m.w, m.h, m.depth, m.fmt);
        s_screen = open_rtg_screen(&m);
        if (s_screen != 0)
            break;
        MK4_LOG("video: OpenScreenTagList failed for mode %08x",
                (unsigned)m.id);
    }

    if (s_screen == 0) {
        m.id = find_rtg_mode_8();
        m.w = MK4_VIDEO_SW_W;
        m.h = MK4_VIDEO_SW_H;
        m.depth = 8u;
        m.sa_depth = 8u;
        m.fmt = MK4_PF_LUT8;
        if (m.id == (ULONG)INVALID_ID) {
            MK4_LOG("video: no RTG mode of at least 640x480");
            close_cgx();
            return 0;
        }
        s_screen = open_rtg_screen(&m);
        if (s_screen == 0) {
            MK4_LOG("video: OpenScreenTagList 640x480x8 failed");
            close_cgx();
            return 0;
        }
    }

    /* Pen 0 is the screen's background until the first frame: black, not
     * the default palette's grey (the start-up loads behind it). */
    if (m.depth > 8u)
        SetRGB32(&s_screen->ViewPort, 0, 0, 0, 0);

    s_depth = s_scr_depth = m.depth;
    s_ox = s_scr_ox = ((unsigned)s_screen->Width - MK4_VIDEO_SW_W) / 2u;
    s_oy = s_scr_oy = ((unsigned)s_screen->Height - MK4_VIDEO_SW_H) / 2u;
    s_cols = MK4_VIDEO_SW_W;

    if (s_depth == 8u) {
        for (i = 0; i < 256u; i++) {
            unsigned r = (i >> 5) & 7u;
            unsigned g = (i >> 2) & 7u;
            unsigned b = i & 3u;

            SetRGB4(&s_screen->ViewPort, (LONG)i,
                    (r * 15u) / 7u, (g * 15u) / 7u, (b * 15u) / 3u);
        }
    }

    MK4_LOG("video: RTG %u-bit screen opened (%dx%d, mode %08x, fmt %u)",
            s_depth, s_screen->Width, s_screen->Height, (unsigned)m.id, m.fmt);
    return 1;
}

void MK4_VideoSwShutdown(void)
{
    s_window = 0;
    if (s_screen != 0) {
        CloseScreen(s_screen);
        s_screen = 0;
    }
    if (s_argb != 0) {
        FreeMem(s_argb, MK4_VIDEO_SW_W * MK4_VIDEO_SW_H * 4u);
        s_argb = 0;
    }
    close_cgx();
    if (s_p96 != 0) {
        CloseLibrary(s_p96);
        s_p96 = 0;
    }
}

static void present_p96(struct RastPort *rp, const u16 *src, unsigned rows)
{
    static int logged;
    struct MK4RenderInfo ri;

    ri.Memory = (APTR)src;
    ri.BytesPerRow = MK4_VIDEO_FB_PITCH;
    ri.pad = 0;
    ri.RGBFormat = P96_RGBFB_R5G5B5;
    if (!logged)
        MK4_LOG("video: first p96WritePixelArray");
    p96WritePixelArray(&ri, 0, 0, rp, (WORD)s_ox, (WORD)s_oy,
                       (WORD)s_cols, (WORD)rows);
    if (!logged) {
        logged = 1;
        MK4_LOG("video: first p96WritePixelArray done");
    }
}

static int present_locked(struct RastPort *rp, const u16 *src, unsigned rows)
{
    ULONG base = 0;
    ULONG xmod = 0;
    ULONG bpp = 0;
    ULONG fmt = 0;
    int ok = 0;
    APTR handle;

    handle = LockBitMapTags(rp->BitMap,
                            (Tag)LBMI_BASEADDRESS, (Tag)&base,
                            (Tag)LBMI_BYTESPERROW, (Tag)&xmod,
                            (Tag)LBMI_BYTESPERPIX, (Tag)&bpp,
                            (Tag)LBMI_PIXFMT, (Tag)&fmt,
                            TAG_DONE);
    if (handle == 0)
        return 0;

    if (base != 0 && (bpp == 2u || bpp == 4u) && MK4_PixFmtBytes(fmt) == bpp &&
        xmod >= MK4_VIDEO_SW_W * bpp) {
        unsigned char *row = (unsigned char *)base + s_oy * xmod + s_ox * bpp;
        unsigned y, x;

        if (s_lut_fmt != (int)fmt) {
            if (bpp == 2u)
                MK4_PixFmtLut16(s_lut16, fmt);
            else
                MK4_PixFmtLut32(s_lut32, fmt);
            s_lut_fmt = (int)fmt;
            s_argb_lut = 0;
            MK4_LOG("video: direct present fmt=%u bpp=%u pitch=%u",
                    (unsigned)fmt, (unsigned)bpp, (unsigned)xmod);
        }
        for (y = 0; y < rows; y++, row += xmod, src += MK4_VIDEO_FB_W) {
            if (bpp == 2u) {
                u16 *d = (u16 *)row;

                for (x = 0; x < MK4_VIDEO_SW_W; x++)
                    d[x] = s_lut16[src[x] & 0x7fffu];
            } else {
                u32 *d = (u32 *)row;

                for (x = 0; x < MK4_VIDEO_SW_W; x++)
                    d[x] = s_lut32[src[x] & 0x7fffu];
            }
        }
        ok = 1;
    }
    UnLockBitMapTags(handle, TAG_DONE);
    return ok;
}

static void present_argb(struct RastPort *rp, const u16 *src, unsigned rows)
{
    unsigned x, y;
    u32 *d;

    if (s_argb == 0) {
        s_argb = (u32 *)AllocMem(MK4_VIDEO_SW_W * MK4_VIDEO_SW_H * 4u,
                                 MEMF_ANY);
        if (s_argb == 0)
            return;
        MK4_LOG("video: WritePixelArray ARGB present");
    }
    if (!s_argb_lut) {
        MK4_PixFmtLut32(s_lut32, MK4_PF_ARGB32);
        s_argb_lut = 1;
        s_lut_fmt = -1;
    }
    d = s_argb;
    for (y = 0; y < rows; y++, src += MK4_VIDEO_FB_W, d += MK4_VIDEO_SW_W)
        for (x = 0; x < MK4_VIDEO_SW_W; x++)
            d[x] = s_lut32[src[x] & 0x7fffu];
    WritePixelArray(s_argb, 0, 0, MK4_VIDEO_SW_W * 4u, rp, s_ox, s_oy,
                    s_cols, rows, RECTFMT_ARGB);
}

void MK4_VideoSwPresent(void)
{
    const u16 *src;
    unsigned char *dst = s_chunky;
    struct RastPort *rp;
    unsigned rows;
    unsigned y;

    if (s_screen == 0 && s_window == 0)
        return;

    rp = (s_window != 0 && s_window->RPort != 0) ?
         s_window->RPort : &s_screen->RastPort;

    if (s_screen != 0)
        rows = (unsigned)s_screen->Height;
    else            /* a window on another screen: its inner height */
        rows = (unsigned)(s_window->Height - s_window->BorderTop -
                          s_window->BorderBottom);
    if (rows > MK4_VIDEO_SW_H)
        rows = MK4_VIDEO_SW_H;
    if (rows == 0)
        return;

    src = (const u16 *)MK4_VA(u16, MK4_VIDEO_FB_VA);

    if (s_depth > 8u && s_p96 != 0) {
        present_p96(rp, src, rows);
        return;
    }
    if (s_depth > 8u) {
        /* a direct bitmap lock bypasses the layers: own screen only */
        if (s_screen == 0 || !present_locked(rp, src, rows))
            present_argb(rp, src, rows);
        return;
    }
    if (s_screen == 0)
        return;             /* the 3-3-2 palette is the game screen's own */

    for (y = 0; y < rows; y++) {
        const u16 *row = src + y * MK4_VIDEO_FB_W;
        unsigned x;

        for (x = 0; x < MK4_VIDEO_SW_W; x++) {
            u16 c = row[x];
            unsigned r = (c >> 10) & 0x1fu;
            unsigned g = (c >> 5) & 0x1fu;
            unsigned b = c & 0x1fu;

            dst[x] = (unsigned char)(((r >> 2) << 5) |
                                     ((g >> 2) << 2) |
                                     (b >> 3));
        }
        dst += MK4_VIDEO_SW_W;
    }

    WriteChunkyPixels(rp, s_ox, s_oy, s_ox + MK4_VIDEO_SW_W - 1,
                      s_oy + rows - 1, s_chunky, MK4_VIDEO_SW_W);
}
