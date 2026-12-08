/* RTG pixel-format conversion for the software present path.
 *
 * Pure C with no AmigaOS headers so the tables can be host-tested. The
 * MK4_PF_* values are the cybergraphics.h PIXFMT_* numbers; note that
 * RECTFMT_* (the WritePixelArray source format) is a different enum. */
#ifndef MK4_AMIGA_VIDEO_PIXFMT_H
#define MK4_AMIGA_VIDEO_PIXFMT_H

enum {
    MK4_PF_LUT8 = 0,
    MK4_PF_RGB15, MK4_PF_BGR15, MK4_PF_RGB15PC, MK4_PF_BGR15PC,
    MK4_PF_RGB16, MK4_PF_BGR16, MK4_PF_RGB16PC, MK4_PF_BGR16PC,
    MK4_PF_RGB24, MK4_PF_BGR24,
    MK4_PF_ARGB32, MK4_PF_BGRA32, MK4_PF_RGBA32
};

#define MK4_PF_LUT_SIZE 32768u

/* Bytes per pixel of a format, or 0 if it is unknown. */
unsigned MK4_PixFmtBytes(unsigned fmt);

/* Fill a 15-bit RGB555 -> destination table. The result is the value to
 * store with a native (big-endian) u16/u32 write. Return 0 and leave the
 * table alone when `fmt` is not a 2- or 4-byte format. */
int MK4_PixFmtLut16(unsigned short *lut, unsigned fmt);
int MK4_PixFmtLut32(unsigned int *lut, unsigned fmt);

#endif /* MK4_AMIGA_VIDEO_PIXFMT_H */
