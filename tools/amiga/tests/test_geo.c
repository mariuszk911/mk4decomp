/* WP2.3 host test: synthetic .geo conversion (two blocks, two textures,
 * literal + zero-length + normal RLE runs, fail-closed behaviour). */
#include <assert.h>
#include <string.h>

#include "endian_loader.h"

#define GEO_SIZE 0xcdU

static void put_le16(u8 *p, unsigned off, u16 v)
{
    MK4_WriteLE16(p + off, v);
}

static void put_le32(u8 *p, unsigned off, u32 v)
{
    MK4_WriteLE32(p + off, v);
}

static void build_geo(u8 *p)
{
    unsigned j;

    memset(p, 0, GEO_SIZE);
    memcpy(p, "0.1v", 4);
    put_le32(p, 4u, 0xa8u);      /* tex_offset */
    put_le32(p, 8u, GEO_SIZE);   /* file_size */

    /* block 0: type 1, 2 triangles; verts 0x2c, strips 0x6c, tris 0x5c */
    put_le16(p, 0x0cu, 1u);
    put_le16(p, 0x0eu, 2u);
    put_le32(p, 0x10u, 0x1cu);
    put_le32(p, 0x14u, 0x58u);
    put_le32(p, 0x18u, 0x44u);

    /* block 1: type 0, 1 triangle; verts 0x74, strips 0xa0, tris 0x98 */
    put_le16(p, 0x1cu, 0u);
    put_le16(p, 0x1eu, 1u);
    put_le32(p, 0x20u, 0x54u);
    put_le32(p, 0x24u, 0x7cu);
    put_le32(p, 0x28u, 0x70u);

    /* block 0 vertices: 4 * 6 s16 */
    for (j = 0; j < 24u; j++)
        put_le16(p, 0x2cu + j * 2u, (u16)(0x2000u + j));
    /* block 1 vertices: 3 * 6 s16 */
    for (j = 0; j < 18u; j++)
        put_le16(p, 0x74u + j * 2u, (u16)(0x3000u + j));

    memset(p + 0x5cu, 0xa5, 16);     /* block 0 triangle table */
    memset(p + 0x98u, 0x5a, 8);      /* block 1 triangle table */

    /* block 0 strips: count 1, then terminator */
    put_le16(p, 0x6cu, 1u);
    put_le16(p, 0x6eu, 1u);
    put_le16(p, 0x70u, 2u);
    put_le16(p, 0x72u, 0xffffu);

    /* block 1 strips: count 0, then terminator */
    put_le16(p, 0xa0u, 3u);
    put_le16(p, 0xa2u, 0u);
    put_le16(p, 0xa4u, 4u);
    put_le16(p, 0xa6u, 0xffffu);

    /* texture chunk at 4 + 0xa8 = 0xac */
    put_le16(p, 0xacu, 2u);          /* count */
    put_le16(p, 0xaeu, 0u);          /* pad */

    /* entry 0: 256-clamped 4x1, literal, zero-run, literal, run */
    put_le16(p, 0xb0u, 4u);
    put_le16(p, 0xb2u, 1u);
    put_le32(p, 0xb4u, 10u);
    put_le16(p, 0xb8u, 0x1111u);     /* literal */
    put_le16(p, 0xbau, 0xa222u);     /* run 0x2222 */
    p[0xbcu] = 0u;                   /* zero-length run */
    put_le16(p, 0xbdu, 0x3333u);     /* literal */
    put_le16(p, 0xbfu, 0xc444u);     /* run 0x4444 */
    p[0xc1u] = 2u;

    /* entry 1: 2x1, one run of 2 */
    put_le16(p, 0xc2u, 2u);
    put_le16(p, 0xc4u, 1u);
    put_le32(p, 0xc6u, 3u);
    put_le16(p, 0xcau, 0xe666u);
    p[0xccu] = 2u;
}

static void check_geo(const u8 *p)
{
    unsigned j;

    assert(MK4_ReadBE32(p + 4u) == 0xa8u);
    assert(MK4_ReadBE32(p + 8u) == GEO_SIZE);

    /* Type is left little-endian: its first byte is the runtime emitter tag. */
    assert(MK4_ReadLE16(p + 0x0cu) == 1u);
    assert(MK4_ReadBE16(p + 0x0eu) == 2u);
    assert(MK4_ReadBES32(p + 0x10u) == 0x1c);
    assert(MK4_ReadBES32(p + 0x14u) == 0x58);
    assert(MK4_ReadBES32(p + 0x18u) == 0x44);

    assert(MK4_ReadLE16(p + 0x1cu) == 0u);
    assert(MK4_ReadBE16(p + 0x1eu) == 1u);
    assert(MK4_ReadBES32(p + 0x20u) == 0x54);
    assert(MK4_ReadBES32(p + 0x24u) == 0x7c);
    assert(MK4_ReadBES32(p + 0x28u) == 0x70);

    for (j = 0; j < 24u; j++)
        assert(MK4_ReadBES16(p + 0x2cu + j * 2u) == (s16)(0x2000u + j));
    for (j = 0; j < 18u; j++)
        assert(MK4_ReadBES16(p + 0x74u + j * 2u) == (s16)(0x3000u + j));

    for (j = 0; j < 16u; j++)
        assert(p[0x5cu + j] == 0xa5u);
    for (j = 0; j < 8u; j++)
        assert(p[0x98u + j] == 0x5au);

    assert(MK4_ReadBE16(p + 0x6cu) == 1u);
    assert(MK4_ReadBES16(p + 0x6eu) == 1);
    assert(MK4_ReadBE16(p + 0x70u) == 2u);
    assert(MK4_ReadBES16(p + 0x72u) == -1);
    assert(MK4_ReadBE16(p + 0xa0u) == 3u);
    assert(MK4_ReadBES16(p + 0xa2u) == 0);
    assert(MK4_ReadBE16(p + 0xa4u) == 4u);
    assert(MK4_ReadBES16(p + 0xa6u) == -1);

    assert(MK4_ReadBE16(p + 0xacu) == 2u);
    assert(MK4_ReadBE16(p + 0xb0u) == 4u);
    assert(MK4_ReadBE16(p + 0xb2u) == 1u);
    assert(MK4_ReadBE32(p + 0xb4u) == 10u);
    assert(MK4_ReadBE16(p + 0xb8u) == 0x1111u);
    assert(MK4_ReadBE16(p + 0xbau) == 0xa222u);
    assert(p[0xbcu] == 0u);
    assert(MK4_ReadBE16(p + 0xbdu) == 0x3333u);
    assert(MK4_ReadBE16(p + 0xbfu) == 0xc444u);
    assert(p[0xc1u] == 2u);
    assert(MK4_ReadBE16(p + 0xc2u) == 2u);
    assert(MK4_ReadBE16(p + 0xc4u) == 1u);
    assert(MK4_ReadBE32(p + 0xc6u) == 3u);
    assert(MK4_ReadBE16(p + 0xcau) == 0xe666u);
    assert(p[0xccu] == 2u);
}

static void test_converter(void)
{
    u8 buf[GEO_SIZE];
    u8 ref[GEO_SIZE];

    build_geo(buf);
    assert(MK4_BE_Geo(buf, GEO_SIZE) == 1);
    check_geo(buf);

    build_geo(buf);
    memcpy(ref, buf, GEO_SIZE);
    assert(MK4_BE_Geo(buf, GEO_SIZE - 1u) == 0);
    assert(memcmp(buf, ref, GEO_SIZE) == 0);

    build_geo(buf);
    buf[0] = 'X';
    memcpy(ref, buf, GEO_SIZE);
    assert(MK4_BE_Geo(buf, GEO_SIZE) == 0);
    assert(memcmp(buf, ref, GEO_SIZE) == 0);
}

static void test_after_read(void)
{
    u8 buf[GEO_SIZE];
    unsigned i;

    MK4_BE_Init();
    MK4_BE_NoteOpen(7, "sc_geo.geo");
    MK4_BE_NoteEntry(7, 0u, GEO_SIZE);
    build_geo(buf);
    MK4_BE_AfterRead(7, buf, GEO_SIZE, 0u, 0u);
    check_geo(buf);

    /* A partial read must not convert (the GEO loader reads whole files). */
    MK4_BE_Init();
    MK4_BE_NoteOpen(8, "sc_geo.geo");
    MK4_BE_NoteEntry(8, 0u, GEO_SIZE);
    build_geo(buf);
    MK4_BE_AfterRead(8, buf, 16u, 0u, 0u);
    assert(MK4_ReadLE32(buf + 4u) == 0xa8u);

    /* A malformed GEO is failed closed: the loader buffer is zeroed. */
    MK4_BE_Init();
    MK4_BE_NoteOpen(9, "bad.geo");
    MK4_BE_NoteEntry(9, 0u, GEO_SIZE);
    build_geo(buf);
    MK4_WriteLE32(buf + 8u, 0xffffffffu);
    MK4_BE_AfterRead(9, buf, GEO_SIZE, 0u, 0u);
    for (i = 0; i < GEO_SIZE; i++)
        assert(buf[i] == 0u);
}

/* Shipped menu GEO shape: a type-4 mesh block (the old parser only accepted
 * types 0/1), a billboard sheet table between the mesh block table and the
 * first mesh-data offset, and a final RLE stream one byte longer than the
 * archive entry. */
#define GEO2_SIZE 0x7eU
#define GEO2_TEX  0x6cU

static void build_geo2(u8 *p)
{
    unsigned j;

    memset(p, 0, GEO2_SIZE + 1u);
    memcpy(p, "0.1v", 4);
    put_le32(p, 4u, GEO2_TEX);
    put_le32(p, 8u, GEO2_SIZE);

    /* One mesh block, type 4 (shipped menu GEOs), one triangle. */
    put_le16(p, 0x0cu, 4u);
    put_le16(p, 0x0eu, 1u);
    put_le32(p, 0x10u, 0x34u);   /* verts at 0x44 */
    put_le32(p, 0x14u, 0x28u);   /* strips at 0x3c */
    put_le32(p, 0x18u, 0x50u);   /* tris at 0x68 */

    /* Two 16-byte billboard sheets at 0x1c / 0x2c (after the block table). */
    p[0x1c] = 0x81u;
    put_le16(p, 0x20u, 0x0100u);
    put_le16(p, 0x22u, 0x0200u);
    put_le16(p, 0x24u, 0xff9cu);
    put_le16(p, 0x26u, 0xff80u);
    p[0x28] = 0x11u; p[0x29] = 0x22u; p[0x2a] = 0x33u; p[0x2b] = 0x44u;

    p[0x2c] = 0x80u;
    p[0x2e] = 1u;
    put_le16(p, 0x30u, 0x0032u);
    put_le16(p, 0x32u, 0x0040u);
    put_le16(p, 0x34u, 0xfff0u);
    put_le16(p, 0x36u, 0xfff8u);
    p[0x38] = 0x55u; p[0x39] = 0x66u; p[0x3a] = 0x77u; p[0x3b] = 0x88u;

    /* Strip list, then vertices, then the triangle table. */
    put_le16(p, 0x3cu, 1u);
    put_le16(p, 0x3eu, 0u);
    put_le16(p, 0x40u, 2u);
    put_le16(p, 0x42u, 0xffffu);
    for (j = 0; j < 18u; j++)
        put_le16(p, 0x44u + j * 2u, (u16)(0x4000u + j));
    memset(p + 0x68u, 0x3c, 8u);

    /* Texture chunk at 4 + tex_off = 0x70: one 1x1 texture whose declared
     * stream is 3 bytes but only 2 are present (the shipped one-byte
     * overrun). The third byte is the run length, supplied by the pad. */
    put_le16(p, 0x70u, 1u);
    put_le16(p, 0x72u, 0u);
    put_le16(p, 0x74u, 1u);
    put_le16(p, 0x76u, 1u);
    put_le32(p, 0x78u, 3u);
    put_le16(p, 0x7cu, 0x8000u);
    p[0x7e] = 1u;
}

static void check_geo2(const u8 *p)
{
    unsigned j;

    assert(MK4_ReadBE32(p + 4u) == GEO2_TEX);
    assert(MK4_ReadBE32(p + 8u) == GEO2_SIZE);

    assert(MK4_ReadLE16(p + 0x0cu) == 4u);
    assert(MK4_ReadBE16(p + 0x0eu) == 1u);
    assert(MK4_ReadBES32(p + 0x10u) == 0x34);
    assert(MK4_ReadBES32(p + 0x14u) == 0x28);
    assert(MK4_ReadBES32(p + 0x18u) == 0x50);

    assert(p[0x1c] == 0x81u);
    assert(MK4_ReadBE16(p + 0x1du) == 0u);   /* flags/texture bytes stay */
    assert(p[0x2c] == 0x80u);
    assert(p[0x2e] == 1u);

    assert(MK4_ReadBE16(p + 0x20u) == 0x0100u);
    assert(MK4_ReadBE16(p + 0x22u) == 0x0200u);
    assert(MK4_ReadBES16(p + 0x24u) == (s16)0xff9c);
    assert(MK4_ReadBES16(p + 0x26u) == (s16)0xff80);
    assert(MK4_ReadBE16(p + 0x30u) == 0x0032u);
    assert(MK4_ReadBE16(p + 0x32u) == 0x0040u);
    assert(MK4_ReadBES16(p + 0x34u) == (s16)0xfff0);
    assert(MK4_ReadBES16(p + 0x36u) == (s16)0xfff8);

    for (j = 0; j < 18u; j++)
        assert(MK4_ReadBES16(p + 0x44u + j * 2u) == (s16)(0x4000u + j));
    assert(MK4_ReadBE16(p + 0x3cu) == 1u);
    assert(MK4_ReadBES16(p + 0x3eu) == 0);
    assert(MK4_ReadBE16(p + 0x40u) == 2u);
    assert(MK4_ReadBES16(p + 0x42u) == -1);

    assert(MK4_ReadBE16(p + 0x70u) == 1u);
    assert(MK4_ReadBE16(p + 0x74u) == 1u);
    assert(MK4_ReadBE16(p + 0x76u) == 1u);
    assert(MK4_ReadBE32(p + 0x78u) == 3u);
    assert(MK4_ReadBE16(p + 0x7cu) == 0x8000u);
    assert(p[0x7e] == 1u);   /* overrun length byte supplied by the pad */
}

static void test_menu_geo(void)
{
    u8 buf[GEO2_SIZE + 1u];
    u8 ref[GEO2_SIZE + 1u];

    build_geo2(buf);
    assert(MK4_BE_Geo(buf, GEO2_SIZE) == 1);
    check_geo2(buf);

    /* tex_off == file_size leaves no room for the 4-byte chunk header; the
     * walk must reject it instead of using 4 + tex_off as a data bound. */
    build_geo2(buf);
    put_le32(buf, 4u, GEO2_SIZE);
    memcpy(ref, buf, sizeof buf);
    assert(MK4_BE_Geo(buf, GEO2_SIZE) == 0);
    assert(memcmp(buf, ref, sizeof buf) == 0);
}

/* Sheet-only GEO (opt_geo.geo shape): no mesh block table, two billboard
 * sheets, then the texture chunk. Exercises the !have_mesh sheet path. */
#define GEO3_SIZE 0x3eU
#define GEO3_TEX  0x2cU

static void build_geo3(u8 *p)
{
    memset(p, 0, GEO3_SIZE);
    memcpy(p, "0.1v", 4);
    put_le32(p, 4u, GEO3_TEX);
    put_le32(p, 8u, GEO3_SIZE);

    p[0x0c] = 0x81u;
    put_le16(p, 0x10u, 0x0100u);
    put_le16(p, 0x12u, 0x0200u);
    put_le16(p, 0x14u, 0xff9cu);
    put_le16(p, 0x16u, 0xff80u);

    p[0x1c] = 0x80u;
    p[0x1e] = 1u;
    put_le16(p, 0x20u, 0x0032u);
    put_le16(p, 0x22u, 0x0040u);
    put_le16(p, 0x24u, 0xfff0u);
    put_le16(p, 0x26u, 0xfff8u);

    put_le16(p, 0x30u, 1u);
    put_le16(p, 0x32u, 0u);
    put_le16(p, 0x34u, 1u);
    put_le16(p, 0x36u, 1u);
    put_le32(p, 0x38u, 2u);
    put_le16(p, 0x3cu, 0x1234u);
}

static void check_geo3(const u8 *p)
{
    assert(MK4_ReadBE32(p + 4u) == GEO3_TEX);
    assert(MK4_ReadBE32(p + 8u) == GEO3_SIZE);

    assert(p[0x0c] == 0x81u);
    assert(p[0x1c] == 0x80u);
    assert(MK4_ReadBE16(p + 0x10u) == 0x0100u);
    assert(MK4_ReadBE16(p + 0x12u) == 0x0200u);
    assert(MK4_ReadBES16(p + 0x14u) == (s16)0xff9c);
    assert(MK4_ReadBES16(p + 0x16u) == (s16)0xff80);
    assert(MK4_ReadBE16(p + 0x20u) == 0x0032u);
    assert(MK4_ReadBE16(p + 0x22u) == 0x0040u);
    assert(MK4_ReadBES16(p + 0x24u) == (s16)0xfff0);
    assert(MK4_ReadBES16(p + 0x26u) == (s16)0xfff8);

    assert(MK4_ReadBE16(p + 0x30u) == 1u);
    assert(MK4_ReadBE16(p + 0x34u) == 1u);
    assert(MK4_ReadBE16(p + 0x36u) == 1u);
    assert(MK4_ReadBE32(p + 0x38u) == 2u);
    assert(MK4_ReadBE16(p + 0x3cu) == 0x1234u);
}

static void test_sheet_only_geo(void)
{
    u8 buf[GEO3_SIZE];

    build_geo3(buf);
    assert(MK4_BE_Geo(buf, GEO3_SIZE) == 1);
    check_geo3(buf);
}

int main(void)
{
    test_converter();
    test_after_read();
    test_menu_geo();
    test_sheet_only_geo();
    return 0;
}
