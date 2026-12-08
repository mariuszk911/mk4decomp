/* See video_pixfmt.h. */
#include "video_pixfmt.h"

unsigned MK4_PixFmtBytes(unsigned fmt)
{
    if (fmt == MK4_PF_LUT8)
        return 1u;
    if (fmt >= MK4_PF_RGB15 && fmt <= MK4_PF_BGR16PC)
        return 2u;
    if (fmt == MK4_PF_RGB24 || fmt == MK4_PF_BGR24)
        return 3u;
    if (fmt >= MK4_PF_ARGB32 && fmt <= MK4_PF_RGBA32)
        return 4u;
    return 0u;
}

static unsigned expand5(unsigned v)
{
    return (v << 3) | (v >> 2);
}

int MK4_PixFmtLut16(unsigned short *lut, unsigned fmt)
{
    int bgr = fmt == MK4_PF_BGR15 || fmt == MK4_PF_BGR15PC ||
              fmt == MK4_PF_BGR16 || fmt == MK4_PF_BGR16PC;
    int pc = fmt == MK4_PF_RGB15PC || fmt == MK4_PF_BGR15PC ||
             fmt == MK4_PF_RGB16PC || fmt == MK4_PF_BGR16PC;
    int wide = fmt >= MK4_PF_RGB16 && fmt <= MK4_PF_BGR16PC;
    unsigned i;

    if (MK4_PixFmtBytes(fmt) != 2u)
        return 0;

    for (i = 0; i < MK4_PF_LUT_SIZE; i++) {
        unsigned r = (i >> 10) & 0x1fu;
        unsigned g = (i >> 5) & 0x1fu;
        unsigned b = i & 0x1fu;
        unsigned out;

        if (bgr) {
            unsigned t = r;
            r = b;
            b = t;
        }
        if (wide)
            out = (r << 11) | (((g << 1) | (g >> 4)) << 5) | b;
        else
            out = (r << 10) | (g << 5) | b;
        if (pc)
            out = ((out >> 8) & 0xffu) | ((out & 0xffu) << 8);
        lut[i] = (unsigned short)out;
    }
    return 1;
}

int MK4_PixFmtLut32(unsigned int *lut, unsigned fmt)
{
    unsigned i;

    if (MK4_PixFmtBytes(fmt) != 4u)
        return 0;

    for (i = 0; i < MK4_PF_LUT_SIZE; i++) {
        unsigned r = expand5((i >> 10) & 0x1fu);
        unsigned g = expand5((i >> 5) & 0x1fu);
        unsigned b = expand5(i & 0x1fu);

        if (fmt == MK4_PF_ARGB32)
            lut[i] = 0xff000000u | (r << 16) | (g << 8) | b;
        else if (fmt == MK4_PF_BGRA32)
            lut[i] = (b << 24) | (g << 16) | (r << 8) | 0xffu;
        else
            lut[i] = (r << 24) | (g << 16) | (b << 8) | 0xffu;
    }
    return 1;
}
