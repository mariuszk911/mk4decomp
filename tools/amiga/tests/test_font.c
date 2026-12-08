/* WP3.6 host/target test: mk4font_.geo glyph-sheet conversion + routing.
 *
 * The font is a standard "0.1v" GEO whose data between the 0xc header and the
 * texture chunk is 16-byte glyph records, not mesh blocks. MK4_BE_Font must
 * convert only the header +4/+8 and the s16 metrics at +4/+6/+8/+0xa, leave
 * the byte fields alone, and hand the texture chunk to the same converter as
 * geo_walk. The loader must route only the exact basename mk4font_.geo here;
 * any other *font*.geo mesh stays on MK4_BE_Geo.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "endian_loader.h"

#define FONT_SIZE  0x3au
#define FONT_TEX   0x28u            /* chunk at 4 + 0x28 = 0x2c */

static void put_le16(u8 *p, unsigned off, u16 v)
{
    MK4_WriteLE16(p + off, v);
}

static void put_le32(u8 *p, unsigned off, u32 v)
{
    MK4_WriteLE32(p + off, v);
}

static void build_font(u8 *p)
{
    memset(p, 0, FONT_SIZE);
    memcpy(p, "0.1v", 4);
    put_le32(p, 4u, FONT_TEX);
    put_le32(p, 8u, FONT_SIZE);

    /* glyph 0 at 0xc: +0..+3 bytes, four s16 metrics, +0xc..+0xf tail */
    p[0x0c] = 0x14; p[0x0d] = 0x02; p[0x0e] = 0x00; p[0x0f] = 0x80;
    put_le16(p, 0x10u, 0x0008u);
    put_le16(p, 0x12u, 0x0010u);
    put_le16(p, 0x14u, 0xfff0u);
    put_le16(p, 0x16u, 0x0000u);
    p[0x18] = 0x10; p[0x19] = 0x08; p[0x1a] = 0x46; p[0x1b] = 0xf5;

    /* glyph 1 at 0x1c */
    p[0x1c] = 0x22; p[0x1d] = 0x01; p[0x1e] = 0x03; p[0x1f] = 0x80;
    put_le16(p, 0x20u, 0x0004u);
    put_le16(p, 0x22u, 0x0006u);
    put_le16(p, 0x24u, 0xfff8u);
    put_le16(p, 0x26u, 0x0002u);
    p[0x28] = 0xaa; p[0x29] = 0xbb; p[0x2a] = 0xcc; p[0x2b] = 0xdd;

    /* texture chunk at 0x2c: one 1x1 literal */
    put_le16(p, 0x2cu, 1u);          /* count */
    put_le16(p, 0x2eu, 0u);          /* pad */
    put_le16(p, 0x30u, 1u);          /* w */
    put_le16(p, 0x32u, 1u);          /* h */
    put_le32(p, 0x34u, 2u);          /* data_size */
    put_le16(p, 0x38u, 0x1234u);     /* literal texel (not byte-symmetric) */
}

static void check_glyphs_converted(const u8 *p)
{
    assert(MK4_ReadBE32(p + 4u) == FONT_TEX);
    assert(MK4_ReadBE32(p + 8u) == FONT_SIZE);

    assert(MK4_ReadBE16(p + 0x10u) == 0x0008u);
    assert(MK4_ReadBE16(p + 0x12u) == 0x0010u);
    assert(MK4_ReadBE16(p + 0x14u) == 0xfff0u);
    assert(MK4_ReadBE16(p + 0x16u) == 0x0000u);

    /* byte fields and tail untouched */
    assert(p[0x0c] == 0x14 && p[0x0d] == 0x02 &&
           p[0x0e] == 0x00 && p[0x0f] == 0x80);
    assert(p[0x18] == 0x10 && p[0x19] == 0x08 &&
           p[0x1a] == 0x46 && p[0x1b] == 0xf5);

    assert(MK4_ReadBE16(p + 0x20u) == 0x0004u);
    assert(MK4_ReadBE16(p + 0x22u) == 0x0006u);
    assert(MK4_ReadBE16(p + 0x24u) == 0xfff8u);
    assert(MK4_ReadBE16(p + 0x26u) == 0x0002u);
    assert(p[0x1c] == 0x22 && p[0x1d] == 0x01 &&
           p[0x1e] == 0x03 && p[0x1f] == 0x80);
    assert(p[0x28] == 0xaa && p[0x29] == 0xbb &&
           p[0x2a] == 0xcc && p[0x2b] == 0xdd);

    /* texture chunk converted by the shared geo_texture_chunk */
    assert(MK4_ReadBE16(p + 0x2cu) == 1u);
    assert(MK4_ReadBE16(p + 0x30u) == 1u);
    assert(MK4_ReadBE16(p + 0x32u) == 1u);
    assert(MK4_ReadBE32(p + 0x34u) == 2u);
    assert(MK4_ReadBE16(p + 0x38u) == 0x1234u);
}

static void test_direct(void)
{
    u8 buf[FONT_SIZE];

    build_font(buf);
    assert(MK4_BE_Font(buf, sizeof(buf)) == 1);
    check_glyphs_converted(buf);
}

static void test_routing(void)
{
    u8 buf[FONT_SIZE];

    /* exact basename -> font converter */
    build_font(buf);
    MK4_BE_Init();
    MK4_BE_NoteOpen(1, "geogfx/mk4font_.geo");
    MK4_BE_NoteEntry(1, 0u, FONT_SIZE);
    MK4_BE_AfterRead(1, buf, FONT_SIZE, 0u, 0u);
    check_glyphs_converted(buf);

    /* Another *font*.geo mesh must not take the font path. It is a valid
     * .geo kind, so MK4_BE_Geo runs: the header is converted, while the glyph
     * metrics stay little-endian (host BE reads 0x0800, not 0x0008). */
    build_font(buf);
    MK4_BE_Init();
    MK4_BE_NoteOpen(1, "PROGDIR:geogfx/font3d_g.geo");
    MK4_BE_NoteEntry(1, 0u, FONT_SIZE);
    MK4_BE_AfterRead(1, buf, FONT_SIZE, 0u, 0u);
    assert(MK4_ReadBE32(buf + 4u) == FONT_TEX);
    assert(MK4_ReadBE32(buf + 8u) == FONT_SIZE);
    assert(MK4_ReadBE16(buf + 0x10u) == 0x0800u);

    /* A non-exact basename with the .geo extension also reaches the matcher
     * (KindFromName is GEO) and must stay on MK4_BE_Geo. */
    build_font(buf);
    MK4_BE_Init();
    MK4_BE_NoteOpen(1, "xmk4font_.geo");
    MK4_BE_NoteEntry(1, 0u, FONT_SIZE);
    MK4_BE_AfterRead(1, buf, FONT_SIZE, 0u, 0u);
    assert(MK4_ReadBE32(buf + 4u) == FONT_TEX);
    assert(MK4_ReadBE32(buf + 8u) == FONT_SIZE);
    assert(MK4_ReadBE16(buf + 0x10u) == 0x0800u);

    /* Extra suffix after the exact basename must not match a prefix-only
     * matcher either. */
    build_font(buf);
    MK4_BE_Init();
    MK4_BE_NoteOpen(1, "mk4font_.geo.extra.geo");
    MK4_BE_NoteEntry(1, 0u, FONT_SIZE);
    MK4_BE_AfterRead(1, buf, FONT_SIZE, 0u, 0u);
    assert(MK4_ReadBE32(buf + 4u) == FONT_TEX);
    assert(MK4_ReadBE16(buf + 0x10u) == 0x0800u);
}

int main(void)
{
    test_direct();
    test_routing();
    printf("test_font OK\n");
    return 0;
}
