/* Host test: RGB555 -> RTG destination tables. Expected values are the byte
 * order each cybergraphics PIXFMT_* stores in video memory, read back as a
 * native big-endian word on the Amiga. */
#include <assert.h>

#include "video_pixfmt.h"

static unsigned short lut16[MK4_PF_LUT_SIZE];
static unsigned int lut32[MK4_PF_LUT_SIZE];

/* Pure red, green and blue in RGB555. */
#define R 0x7c00u
#define G 0x03e0u
#define B 0x001fu

static void check16(unsigned fmt, unsigned r, unsigned g, unsigned b)
{
    assert(MK4_PixFmtLut16(lut16, fmt) == 1);
    assert(lut16[R] == r);
    assert(lut16[G] == g);
    assert(lut16[B] == b);
    assert(lut16[0] == 0);
}

static void check32(unsigned fmt, unsigned r, unsigned g, unsigned b)
{
    assert(MK4_PixFmtLut32(lut32, fmt) == 1);
    assert(lut32[R] == r);
    assert(lut32[G] == g);
    assert(lut32[B] == b);
}

int main(void)
{
    assert(MK4_PixFmtBytes(MK4_PF_LUT8) == 1u);
    assert(MK4_PixFmtBytes(MK4_PF_RGB15) == 2u);
    assert(MK4_PixFmtBytes(MK4_PF_BGR16PC) == 2u);
    assert(MK4_PixFmtBytes(MK4_PF_BGR24) == 3u);
    assert(MK4_PixFmtBytes(MK4_PF_RGBA32) == 4u);
    assert(MK4_PixFmtBytes(99u) == 0u);

    check16(MK4_PF_RGB15, 0x7c00u, 0x03e0u, 0x001fu);
    check16(MK4_PF_BGR15, 0x001fu, 0x03e0u, 0x7c00u);
    check16(MK4_PF_RGB15PC, 0x007cu, 0xe003u, 0x1f00u);
    check16(MK4_PF_BGR15PC, 0x1f00u, 0xe003u, 0x007cu);
    check16(MK4_PF_RGB16, 0xf800u, 0x07e0u, 0x001fu);
    check16(MK4_PF_BGR16, 0x001fu, 0x07e0u, 0xf800u);
    check16(MK4_PF_RGB16PC, 0x00f8u, 0xe007u, 0x1f00u);
    check16(MK4_PF_BGR16PC, 0x1f00u, 0xe007u, 0x00f8u);

    check32(MK4_PF_ARGB32, 0xffff0000u, 0xff00ff00u, 0xff0000ffu);
    check32(MK4_PF_BGRA32, 0x0000ffffu, 0x00ff00ffu, 0xff0000ffu);
    check32(MK4_PF_RGBA32, 0xff0000ffu, 0x00ff00ffu, 0x0000ffffu);

    /* Full-scale white must reach full-scale in the wider formats. */
    assert(MK4_PixFmtLut16(lut16, MK4_PF_RGB16) == 1);
    assert(lut16[0x7fffu] == 0xffffu);

    /* Formats of the wrong width are refused. */
    assert(MK4_PixFmtLut16(lut16, MK4_PF_ARGB32) == 0);
    assert(MK4_PixFmtLut32(lut32, MK4_PF_RGB16) == 0);
    return 0;
}
