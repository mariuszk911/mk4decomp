/* WP2.4 host test: 16-bpp TGA row and whole-file conversion. */
#include <assert.h>
#include <string.h>

#include "endian_loader.h"

#define TGA_SIZE 34u

static void build_tga(u8 *p)
{
    unsigned i;

    memset(p, 0, TGA_SIZE);
    p[2] = 2;                    /* uncompressed true-color */
    p[12] = 4;  p[13] = 0;       /* width */
    p[14] = 2;  p[15] = 0;       /* height */
    p[16] = 16;                  /* bpp */
    for (i = 0; i < 8u; i++)
        MK4_WriteLE16(p + 18u + i * 2u, (u16)(0x1000u + i));
}

static void check_tga(const u8 *p)
{
    unsigned i;

    /* Header stays byte-identical. */
    assert(p[0] == 0u && p[2] == 2u && p[12] == 4u && p[16] == 16u);
    for (i = 0; i < 8u; i++)
        assert(MK4_ReadBE16(p + 18u + i * 2u) == (u16)(0x1000u + i));
}

static void test_whole_tga(void)
{
    u8 buf[TGA_SIZE];
    u8 ref[TGA_SIZE];

    build_tga(buf);
    assert(MK4_BE_Texture(buf, TGA_SIZE, 0u) == 1);
    check_tga(buf);

    build_tga(buf);
    buf[16] = 24;                /* unsupported bpp */
    memcpy(ref, buf, TGA_SIZE);
    assert(MK4_BE_Texture(buf, TGA_SIZE, 0u) == 0);
    assert(memcmp(buf, ref, TGA_SIZE) == 0);

    build_tga(buf);
    assert(MK4_BE_Texture(buf, 16u, 0u) == 0);   /* header split */

    /* Huge dimensions must be rejected before w*h*2 overflows. */
    build_tga(buf);
    buf[12] = 0xffu; buf[13] = 0xffu;
    buf[14] = 0xffu; buf[15] = 0xffu;
    memcpy(ref, buf, TGA_SIZE);
    assert(MK4_BE_Texture(buf, TGA_SIZE, 0u) == 0);
    assert(memcmp(buf, ref, TGA_SIZE) == 0);
}

static void test_row(void)
{
    u8 row[0x200];
    unsigned i;

    for (i = 0; i < 0x100u; i++)
        MK4_WriteLE16(row + i * 2u, (u16)(0x2000u + i));

    assert(MK4_BE_Texture(row, sizeof row, 0x12u) == 1);
    for (i = 0; i < 0x100u; i++)
        assert(MK4_ReadBE16(row + i * 2u) == (u16)(0x2000u + i));
}

static void test_after_read(void)
{
    u8 buf[TGA_SIZE];
    u8 row[0x200];
    unsigned i;

    MK4_BE_Init();
    MK4_BE_NoteOpen(10, "menu.tga");
    MK4_BE_NoteEntry(10, 0u, TGA_SIZE);
    build_tga(buf);
    MK4_BE_AfterRead(10, buf, TGA_SIZE, 0u, 0u);
    check_tga(buf);

    MK4_BE_Init();
    MK4_BE_NoteOpen(11, "menu.tga");
    MK4_BE_NoteEntry(11, 0u, 0x200u);
    for (i = 0; i < 0x100u; i++)
        MK4_WriteLE16(row + i * 2u, (u16)(0x3000u + i));
    MK4_BE_AfterRead(11, row, sizeof row, 0u, 0x12u);
    for (i = 0; i < 0x100u; i++)
        assert(MK4_ReadBE16(row + i * 2u) == (u16)(0x3000u + i));
}

int main(void)
{
    test_whole_tga();
    test_row();
    test_after_read();
    return 0;
}
