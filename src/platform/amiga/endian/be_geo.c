/**
 * GEO endian conversion (WP2.3).
 *
 * Layout (tools/geo_mesh.py, co-exec verified against the tristrip emitters):
 *
 *   0x00  '0.1v'
 *   0x04  u32 tex_offset
 *   0x08  u32 file_size
 *   0x0c  mesh block table, 16-byte entries:
 *           u16 type, u16 triangle_count,
 *           s32 ofs_a (vertices, rel. to block+4),
 *           s32 ofs_b (strip list, rel. to block+8),
 *           s32 ofs_c (triangle table, rel. to block+12)
 *   vertices   12 bytes: 6 x s16 (position + normal)
 *   strip list 4 bytes:  u16 flag, s16 count (negative terminates)
 *   triangles  8 bytes:  u8 pad, u8 tex, 3 x (u8 u, u8 v) - BYTES, never swapped
 *   texture chunk at 4 + tex_offset:
 *           u16 count, 2 bytes pad,
 *           per entry: u16 w, u16 h, u32 data_size, RLE stream
 *   RLE stream:  u16 code; bit 15 = run, then one u8 length byte.
 *
 * Conversion reads from the immutable source and writes to a separate copy, so
 * overlapping or self-referential fields can never change a later read. The
 * copy is only committed on success; a malformed asset leaves the source
 * untouched. The walk runs twice: validate (read-only), then convert.
 */
#include <stdlib.h>
#include <string.h>

#include "endian_loader.h"

#define GEO_HEADER   12u
#define GEO_BLOCK    16u
#define GEO_MAX_DIM  256u

static int geo_range(unsigned off, unsigned len, unsigned limit)
{
    return off <= limit && len <= limit - off;
}

static int geo_rle(const u8 *src, u8 *dst, unsigned size,
                   unsigned rows, unsigned width, int convert)
{
    unsigned pos = 0;
    unsigned r;

    for (r = 0; r < rows; r++) {
        unsigned x = 0;

        while (x < width) {
            u16 code;

            if (pos + 2u > size)
                return 0;
            code = MK4_ReadLE16(src + pos);
            if (convert)
                MK4_WriteBE16(dst + pos, code);
            pos += 2u;

            if (code & 0x8000u) {
                if (pos + 1u > size)
                    return 0;
                /* n == 0 is legal: the decoder emits nothing and advances
                 * its source byte. It must not make us reject the file. */
                x += src[pos];
                pos += 1u;
            } else {
                x += 1u;
            }
        }
    }
    return 1;
}

static int geo_texture_chunk(const u8 *src, u8 *dst, unsigned file_size,
                             u32 tex_off, int convert)
{
    unsigned chunk = 4u + tex_off;
    u16 tcount;
    unsigned c;
    unsigned i;

    if (!geo_range(chunk, 4u, file_size))
        return 0;
    tcount = MK4_ReadLE16(src + chunk);
    c = chunk + 4u;
    if (convert)
        MK4_WriteBE16(dst + chunk, tcount);

    for (i = 0; i < tcount; i++) {
        u16 w;
        u16 h;
        u32 dsize;

        if (!geo_range(c, 8u, file_size))
            return 0;
        w = MK4_ReadLE16(src + c);
        h = MK4_ReadLE16(src + c + 2u);
        dsize = MK4_ReadLE32(src + c + 4u);

        if (w == 0u || h == 0u || w > GEO_MAX_DIM || h > GEO_MAX_DIM)
            return 0;
        if (convert) {
            MK4_WriteBE16(dst + c, w);
            MK4_WriteBE16(dst + c + 2u, h);
            MK4_WriteBE32(dst + c + 4u, dsize);
        }
        if (!geo_range(c + 8u, dsize, file_size)) {
            /* The shipped menu GEOs (attract_, opt_geo, MKlogo_g) declare
             * the last RLE stream one byte longer than the archive entry.
             * The original decoder reads that byte from the next allocation
             * word and still lands on the row end. Mem_Malloc rounds the
             * block, so the read stays inside it; accept at most one byte. */
            if (c + 8u > file_size ||
                dsize > (file_size - (c + 8u)) + 1u)
                return 0;
        }
        if (!geo_rle(src + c + 8u, dst + c + 8u, dsize, h, w, convert))
            return 0;
        c += 8u + dsize;
    }
    return 1;
}

/* MK4 font sheet: standard "0.1v" header, then 16-byte glyph records up to
 * the texture chunk at 4+tex_off. The text renderer reads the record metrics
 * as s16 at +4/+6/+8/+0xa and the block's +4/+8 offsets as u32; all are
 * original LE. The byte fields at +1/+2 and the +0xc/+0xe tail are left
 * alone, and the texture chunk uses the same conversion as geo_walk. */
static int font_walk(const u8 *src, u8 *dst, unsigned bytes, int convert)
{
    u32 tex_off;
    u32 file_size;
    unsigned o;
    unsigned glyph_end;

    if (src == 0 || bytes < GEO_HEADER)
        return 0;
    if (!(src[0] == '0' && src[1] == '.' && src[2] == '1' && src[3] == 'v'))
        return 0;

    tex_off = MK4_ReadLE32(src + 4u);
    file_size = MK4_ReadLE32(src + 8u);
    if (file_size < GEO_HEADER || file_size > bytes)
        return 0;
    if (tex_off < GEO_HEADER || tex_off > file_size)
        return 0;
    /* The texture chunk is at 4 + tex_off; keep that inside file_size so the
     * block/sheet walks cannot read past the caller's buffer. */
    if (tex_off > file_size - 4u)
        return 0;

    glyph_end = 4u + tex_off;
    if (glyph_end > bytes)
        return 0;

    if (convert) {
        MK4_WriteBE32(dst + 4u, tex_off);
        MK4_WriteBE32(dst + 8u, file_size);
    }
    for (o = GEO_HEADER; o + 0x10u <= glyph_end; o += 0x10u) {
        if (convert) {
            MK4_WriteBE16(dst + o + 4u, MK4_ReadLE16(src + o + 4u));
            MK4_WriteBE16(dst + o + 6u, MK4_ReadLE16(src + o + 6u));
            MK4_WriteBE16(dst + o + 8u, MK4_ReadLE16(src + o + 8u));
            MK4_WriteBE16(dst + o + 0xau, MK4_ReadLE16(src + o + 0xau));
        }
    }
    return geo_texture_chunk(src, dst, file_size, tex_off, convert);
}

static int geo_walk(const u8 *src, u8 *dst, unsigned bytes, int convert)
{
    u32 tex_off;
    u32 file_size;
    unsigned o;

    if (src == 0 || bytes < GEO_HEADER)
        return 0;
    if (src[0] != '0' || src[1] != '.' || src[2] != '1' || src[3] != 'v')
        return 0;

    tex_off = MK4_ReadLE32(src + 4u);
    file_size = MK4_ReadLE32(src + 8u);
    if (file_size < GEO_HEADER || file_size > bytes)
        return 0;
    if (tex_off < GEO_HEADER || tex_off > file_size)
        return 0;
    /* The texture chunk is at 4 + tex_off; keep that inside file_size so the
     * block/sheet walks cannot read past the caller's buffer. */
    if (tex_off > file_size - 4u)
        return 0;

    if (convert) {
        MK4_WriteBE32(dst + 4u, tex_off);
        MK4_WriteBE32(dst + 8u, file_size);
    }

    /* Mesh/sheet data runs up to the texture chunk at 4 + tex_off, not to
     * tex_off itself. The shipped menu GEOs end their last block exactly at
     * 4 + tex_off. */
    unsigned tex_limit = 4u + tex_off;
    unsigned mesh_min = 0;
    int have_mesh = 0;

    for (o = GEO_HEADER; o + GEO_BLOCK <= tex_limit; o += GEO_BLOCK) {
        u16 count = MK4_ReadLE16(src + o + 2u);
        s32 ofs_a = MK4_ReadLES32(src + o + 4u);
        s32 ofs_b = MK4_ReadLES32(src + o + 8u);
        s32 ofs_c = MK4_ReadLES32(src + o + 12u);
        unsigned vtx, strip, tri;
        unsigned nvert = 0;
        unsigned tris = 0;
        unsigned s;
        int valid = 1;

        /* The block table ends at the zero terminator or the first window that
         * does not satisfy the parser's invariants; that window is block data,
         * not a header. Never convert a candidate before it has validated.
         * The shipped menu GEOs use type 4 for the mesh blocks (the asset
         * naming in geo_mesh.py mentions 0/1); the offsets are the real
         * discriminator, so do not gate on the type. */
        if (count == 0u)
            break;

        vtx = (unsigned)((s32)(o + 4u) + ofs_a);
        strip = (unsigned)((s32)(o + 8u) + ofs_b);
        tri = (unsigned)((s32)(o + 12u) + ofs_c);
        if (!geo_range(vtx, 0u, tex_limit) ||
            !geo_range(strip, 0u, tex_limit) ||
            !geo_range(tri, 0u, tex_limit))
            valid = 0;

        if (valid) {
            s = strip;
            while (s + 4u <= tex_limit) {
                u16 flag = MK4_ReadLE16(src + s);
                s16 scount = MK4_ReadLES16(src + s + 2u);

                (void)flag;
                s += 4u;
                if (scount < 0)
                    break;

                nvert += (unsigned)scount + 3u;
                tris += (unsigned)scount + 1u;
                if (nvert > 0x100000u || tris > 0x100000u) {
                    valid = 0;
                    break;
                }
            }

            if (tris != (unsigned)count ||
                !geo_range(vtx, nvert * 12u, tex_limit) ||
                (unsigned)(vtx + nvert * 12u) != tri ||
                !geo_range(tri, (unsigned)count * 8u, tex_limit))
                valid = 0;
        }

        if (!valid)
            break;      /* end of the block table, matching geo_mesh.py */

        if (!have_mesh || vtx < mesh_min) mesh_min = vtx;
        if (!have_mesh || strip < mesh_min) mesh_min = strip;
        if (!have_mesh || tri < mesh_min) mesh_min = tri;
        have_mesh = 1;

        if (convert) {
            unsigned k;

            /* Leave the type bytes: the runtime reads the first byte as the
             * emitter tag (merge blocks use type 1/4, billboards 0x80/0x81). */
            MK4_WriteBE16(dst + o + 2u, count);
            MK4_WriteBE32(dst + o + 4u, (u32)ofs_a);
            MK4_WriteBE32(dst + o + 8u, (u32)ofs_b);
            MK4_WriteBE32(dst + o + 12u, (u32)ofs_c);

            s = strip;
            while (s + 4u <= tex_limit) {
                u16 flag = MK4_ReadLE16(src + s);
                s16 scount = MK4_ReadLES16(src + s + 2u);

                MK4_WriteBE16(dst + s, flag);
                MK4_WriteBE16(dst + s + 2u, (u16)scount);
                s += 4u;
                if (scount < 0)
                    break;
            }

            for (k = 0; k < nvert * 6u; k++) {
                unsigned off = vtx + k * 2u;

                MK4_WriteBE16(dst + off, MK4_ReadLE16(src + off));
            }
        }
    }

    /* Billboard sheet table: starts where the mesh block table ends and runs
     * up to the first mesh-data offset. Each 16-byte sheet has s16 width,
     * height and origin at +4/+6/+8/+0xa; the tag and UV bytes stay. The
     * title/sub records index this table (0x13/0x15) and BillboardSheetDualEmit
     * reads those s16 fields directly. */
    {
        unsigned sheet_end = have_mesh ? mesh_min : tex_limit;
        unsigned s;

        /* Sheet-only GEOs (opt_geo.geo) have no mesh block table; their
         * sheets run from the first window to the texture chunk. Require the
         * first window's billboard tag bit so malformed data is not touched. */
        if (o >= GEO_HEADER && sheet_end > o && sheet_end <= tex_limit &&
            (have_mesh || (src[o] & 0x80u) != 0u)) {
            for (s = o; s + GEO_BLOCK <= sheet_end; s += GEO_BLOCK) {
                if (convert) {
                    MK4_WriteBE16(dst + s + 4u, MK4_ReadLE16(src + s + 4u));
                    MK4_WriteBE16(dst + s + 6u, MK4_ReadLE16(src + s + 6u));
                    MK4_WriteBE16(dst + s + 8u, MK4_ReadLE16(src + s + 8u));
                    MK4_WriteBE16(dst + s + 0xau, MK4_ReadLE16(src + s + 0xau));
                }
            }
        }
    }

    return geo_texture_chunk(src, dst, file_size, tex_off, convert);
}

int MK4_BE_Font(void *buf, unsigned bytes)
{
    u8 *src = (u8 *)buf;
    u8 *dst;

    if (!font_walk(src, 0, bytes, 0))
        return 0;

    dst = (u8 *)malloc(bytes);
    if (dst == 0)
        return 0;
    memcpy(dst, src, bytes);
    if (!font_walk(src, dst, bytes, 1)) {
        free(dst);
        return 0;
    }
    memcpy(buf, dst, bytes);
    free(dst);
    return 1;
}

int MK4_BE_Geo(void *buf, unsigned bytes)
{
    u8 *src = (u8 *)buf;
    u8 *dst;

    if (!geo_walk(src, 0, bytes, 0))
        return 0;

    dst = (u8 *)malloc(bytes + 1u);
    if (dst == 0)
        return 0;
    /* Everything not explicitly converted (magic, triangle bytes, run
     * lengths, trailing data) must survive. The extra byte is the zero pad
     * for the one-byte RLE overrun described in geo_texture_chunk. */
    memcpy(dst, src, bytes);
    dst[bytes] = 0;

    if (!geo_walk(src, dst, bytes, 1)) {
        free(dst);
        return 0;
    }

    memcpy(buf, dst, bytes);
    free(dst);
    return 1;
}
