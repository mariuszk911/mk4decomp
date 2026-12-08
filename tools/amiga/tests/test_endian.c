/* WP2.1 host tests: endian helpers and per-handle loader state.
 * Compiles and runs on the host (LE or BE) without the Amiga toolchain. */
#include <assert.h>
#include <string.h>

#include "endian_loader.h"

static void test_scalars(void)
{
    u8 buf[8];
    unsigned i;

    memset(buf, 0xcc, sizeof buf);

    MK4_WriteLE32(buf + 1, 0x12345678u);
    assert(buf[1] == 0x78 && buf[2] == 0x56 && buf[3] == 0x34 && buf[4] == 0x12);
    assert(MK4_ReadLE32(buf + 1) == 0x12345678u);
    assert(MK4_ReadLE16(buf + 1) == 0x5678u);

    MK4_WriteBE32(buf + 3, 0x89abcdefu);
    assert(buf[3] == 0x89 && buf[4] == 0xab && buf[5] == 0xcd && buf[6] == 0xef);
    assert(MK4_ReadBE32(buf + 3) == 0x89abcdefu);
    assert(MK4_ReadBE16(buf + 4) == 0xabcdu);

    MK4_WriteLE16(buf, 0x1234u);
    assert(buf[0] == 0x34 && buf[1] == 0x12);
    MK4_WriteBE16(buf, 0x1234u);
    assert(buf[0] == 0x12 && buf[1] == 0x34);

    assert(MK4_ReadLES16((const u8[]){0xff, 0xff}) == (s16)-1);
    assert(MK4_ReadLES32((const u8[]){0, 0, 0, 0x80}) == (s32)0x80000000u);
    assert(MK4_ReadBES16((const u8[]){0xff, 0xff}) == (s16)-1);
    assert(MK4_ReadBES32((const u8[]){0x80, 0, 0, 0}) == (s32)0x80000000u);

    assert(MK4_Swap16(0x1234u) == 0x3412u);
    assert(MK4_Swap32(0x12345678u) == 0x78563412u);

    for (i = 0; i < 8; i++)
        buf[i] = 0;
}

static void test_host_roundtrip(void)
{
    u8 buf[8];

    MK4_WriteHost32(buf + 1, 0xdeadbeefu);
    assert(MK4_ReadHost32(buf + 1) == 0xdeadbeefu);
    MK4_WriteHost16(buf + 5, 0xbeefu);
    assert(MK4_ReadHost16(buf + 5) == 0xbeefu);
}

static void test_arrays(void)
{
    u8 le[8] = {1, 0, 0, 0, 2, 0, 0, 0};
    u8 be[8] = {0, 0, 0, 1, 0, 0, 0, 2};

    MK4_LE32ArrayToHost(le, 2);
    assert(MK4_ReadHost32(le) == 1u);
    assert(MK4_ReadHost32(le + 4) == 2u);

    MK4_BE32ArrayToHost(be, 2);
    assert(MK4_ReadHost32(be) == 1u);
    assert(MK4_ReadHost32(be + 4) == 2u);
}

static void test_handle_state(void)
{
    const char *name = "PROGDIR:geogfx/sc_geo.geo";
    u8 chunk[16];
    MK4BeHandle *h;

    MK4_BE_Init();
    assert(MK4_BE_GetHandle(-1) == 0);
    assert(MK4_BE_GetHandle(MK4_BE_MAX_HANDLES) == 0);

    assert(MK4_BE_KindFromName(name) == MK4_BE_KIND_GEO);
    assert(MK4_BE_KindFromName("menu.TGA") == MK4_BE_KIND_TEXTURE);
    assert(MK4_BE_KindFromName("x.ESF") == MK4_BE_KIND_ESF);
    assert(MK4_BE_KindFromName("x.ap0") == MK4_BE_KIND_AP0);
    assert(MK4_BE_KindFromName("x.ap1") == MK4_BE_KIND_AP1);
    assert(MK4_BE_KindFromName("x.ecm") == MK4_BE_KIND_ECM);
    assert(MK4_BE_KindFromName("noextension") == MK4_BE_KIND_OTHER);
    assert(MK4_BE_KindFromName(0) == MK4_BE_KIND_UNKNOWN);

    MK4_BE_NoteOpen(3, name);
    MK4_BE_NoteEntry(3, 0x123400u, 0x5678u);
    MK4_BE_AfterRead(3, chunk, 10u, 0x123400u, 0x20u);

    h = MK4_BE_GetHandle(3);
    assert(h != 0);
    assert(h->kind == (u16)MK4_BE_KIND_GEO);
    assert(h->entry_offset == 0x123400u);
    assert(h->size == 0x5678u);
    assert(h->pos == 0x2au);
    assert(strcmp(h->name, name) == 0);

    /* Re-opening the same FSYS handle must reset streaming state. */
    MK4_BE_AfterRead(3, chunk, 0x5678u, 0x123400u, 0x10u);
    assert(MK4_BE_GetHandle(3)->pos == 0x5688u);
    MK4_BE_NoteOpen(3, "menu.tga");
    h = MK4_BE_GetHandle(3);
    assert(h->pos == 0u);
    assert(h->entry_offset == 0u);
    assert(h->size == 0u);
    assert(h->kind == (u16)MK4_BE_KIND_TEXTURE);

    /* Out-of-range hooks are no-ops, not crashes. */
    MK4_BE_NoteOpen(-1, name);
    MK4_BE_NoteEntry(MK4_BE_MAX_HANDLES, 1u, 2u);
    MK4_BE_AfterRead(-1, chunk, 1u, 0u, 0u);

    MK4_BE_Init();
    h = MK4_BE_GetHandle(3);
    assert(h->kind == (u16)MK4_BE_KIND_UNKNOWN);
    assert(h->name[0] == 0);
    assert(h->entry_offset == 0u);
    assert(h->pos == 0u);

    /* Later-WP hooks are callable and inert. */
    MK4_BE_ArchiveDir(chunk, sizeof chunk);
    MK4_BE_Arena(chunk, sizeof chunk);
}

static void test_name_truncation(void)
{
    char longname[MK4_BE_NAME_MAX + 32];
    MK4BeHandle *h;
    unsigned i;

    for (i = 0; i < sizeof longname - 1u; i++)
        longname[i] = 'a';
    longname[sizeof longname - 1u] = 0;
    longname[sizeof longname - 5u] = '.';
    longname[sizeof longname - 4u] = 'g';
    longname[sizeof longname - 3u] = 'e';
    longname[sizeof longname - 2u] = 'o';

    MK4_BE_Init();
    MK4_BE_NoteOpen(1, longname);
    h = MK4_BE_GetHandle(1);
    assert(h->name_len == MK4_BE_NAME_MAX - 1u);
    assert(h->name[MK4_BE_NAME_MAX - 1u] == 0);
    assert(strlen(h->name) == MK4_BE_NAME_MAX - 1u);
}

static void put_dir_entry(u8 *dir, unsigned i, u32 hash, u32 off, u32 size)
{
    u8 *e = dir + i * 12u;

    MK4_WriteLE32(e, hash);
    MK4_WriteLE32(e + 4u, off);
    MK4_WriteLE32(e + 8u, size);
}

static void test_archive_dir(void)
{
    u8 raw[0x3000 + 16];
    u8 *dir = raw + 1;              /* deliberately unaligned */
    unsigned i, n;
    u32 hashes[4] = {0x80000001u, 0x80000010u, 0x80000100u, 0x80001000u};
    u32 offs[4] = {0x3000u, 0x4000u, 0x5000u, 0x6000u};
    u32 sizes[4] = {0x100u, 0x200u, 0x300u, 0x400u};

    memset(raw, 0xcc, sizeof raw);
    memset(dir, 0, 0x3000);
    for (i = 0; i < 4; i++)
        put_dir_entry(dir, i, hashes[i], offs[i], sizes[i]);

    /* A record after the zero terminator must be left untouched. */
    put_dir_entry(dir, 5, 0x81234567u, 0x11111111u, 0x22222222u);

    MK4_BE_ArchiveDir(dir, 0x3000);

    for (i = 0; i < 4; i++) {
        u8 *e = dir + i * 12u;

        assert(MK4_ReadHost32(e) == hashes[i]);
        assert(MK4_ReadHost32(e + 4u) == offs[i]);
        assert(MK4_ReadHost32(e + 8u) == sizes[i]);
#ifdef MK4_TEST_FORCE_BE_HOST
        /* Prove the conversion actually happened, not just that the host
         * reader agrees with an untouched LE buffer. */
        assert(e[0] == (u8)(hashes[i] >> 24));
        assert(e[1] == (u8)(hashes[i] >> 16));
        assert(e[2] == (u8)(hashes[i] >> 8));
        assert(e[3] == (u8)hashes[i]);
        assert(e[4] == (u8)(offs[i] >> 24));
        assert(e[8] == (u8)(sizes[i] >> 24));
#else
        /* LE host: the "host" representation is unchanged LE. */
        assert(MK4_ReadLE32(e) == hashes[i]);
#endif
    }
    assert(MK4_ReadHost32(dir + 4u * 12u) == 0u);
    /* index 5 was past the terminator: still the original LE bytes */
    assert(MK4_ReadLE32(dir + 5u * 12u) == 0x81234567u);
    assert(MK4_ReadLE32(dir + 5u * 12u + 4u) == 0x11111111u);
    assert(MK4_ReadLE32(dir + 5u * 12u + 8u) == 0x22222222u);

    /* The post-conversion directory count/sort is what AppInit_PreInstall
     * validates. */
    n = 0;
    while (n < 0x400u && MK4_ReadHost32(dir + n * 12u) != 0u)
        n++;
    assert(n == 4u);
    for (i = 1; i < n; i++)
        assert(MK4_ReadHost32(dir + i * 12u) >
               MK4_ReadHost32(dir + (i - 1u) * 12u));

    /* A short read converts floor(bytes/12) records and ignores the tail. */
    memset(dir, 0, 0x3000);
    for (i = 0; i < 2; i++)
        put_dir_entry(dir, i, hashes[i], offs[i], sizes[i]);
    MK4_BE_ArchiveDir(dir, 2u * 12u - 1u);
    assert(MK4_ReadHost32(dir) == hashes[0]);
    /* record 1 is past floor(23/12)=1 converted record: still raw LE */
    assert(MK4_ReadLE32(dir + 12u) == hashes[1]);

    MK4_BE_ArchiveDir(0, 16u);      /* no crash */
}

static void test_streaming_state(void)
{
    u8 chunk[0x200];
    MK4BeHandle *h;

    MK4_BE_Init();
    MK4_BE_NoteOpen(6, "anim.ap0");
    MK4_BE_NoteEntry(6, 0x2000u, 0x1000u);

    MK4_BE_AfterRead(6, chunk, 0x100u, 0x2000u, 0u);
    MK4_BE_AfterRead(6, chunk, 0x80u, 0x2000u, 0x100u);

    h = MK4_BE_GetHandle(6);
    assert(h != 0);
    assert(h->kind == (u16)MK4_BE_KIND_AP0);
    assert(h->entry_offset == 0x2000u);
    assert(h->size == 0x1000u);
    assert(h->pos == 0x180u);

    /* A zero-length read must not move the stream position. */
    MK4_BE_AfterRead(6, chunk, 0u, 0x2000u, 0x180u);
    assert(h->pos == 0x180u);
}

int main(void)
{
    test_scalars();
    test_host_roundtrip();
    test_arrays();
    test_handle_state();
    test_name_truncation();
    test_archive_dir();
    test_streaming_state();
    return 0;
}
