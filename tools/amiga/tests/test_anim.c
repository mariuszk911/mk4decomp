/* WP2.6 host test: AP0 directory/header and AP1 dword conversion. */
#include <assert.h>
#include <string.h>

#include "endian_loader.h"

#define AP0_SIZE 0x20cu

static void put_le16(u8 *p, unsigned off, u16 v)
{
    MK4_WriteLE16(p + off, v);
}

static void build_ap0(u8 *p)
{
    unsigned i;

    memset(p, 0, AP0_SIZE);
    for (i = 0; i < 0x100u; i++)
        put_le16(p, i * 2u, (u16)(0x1000u + i));
    put_le16(p, 0x200u, 1u);
    put_le16(p, 0x202u, 0x40u);
    put_le16(p, 0x204u, 2u);
    put_le16(p, 0x206u, 0x80u);
    put_le16(p, 0x208u, 0xffffu);
    put_le16(p, 0x20au, 0u);
}

static void check_ap0(const u8 *p)
{
    unsigned i;

    for (i = 0; i < 0x100u; i++)
        assert(MK4_ReadBE16(p + i * 2u) == (u16)(0x1000u + i));
    assert(MK4_ReadBE16(p + 0x200u) == 1u);
    assert(MK4_ReadBE16(p + 0x202u) == 0x40u);
    assert(MK4_ReadBE16(p + 0x204u) == 2u);
    assert(MK4_ReadBE16(p + 0x206u) == 0x80u);
    assert(MK4_ReadBE16(p + 0x208u) == 0xffffu);
}

static void test_ap0(void)
{
    u8 buf[AP0_SIZE];
    unsigned i;

    build_ap0(buf);
    assert(MK4_BE_AnimAp0(buf, AP0_SIZE, 0u) == 1);
    check_ap0(buf);

    build_ap0(buf);
    put_le16(buf, 0x208u, 3u);      /* no terminator */
    assert(MK4_BE_AnimAp0(buf, AP0_SIZE, 0u) == 0);
    /* Fail closed: zeroed nibble table + an immediate 0xffff terminator. */
    for (i = 0; i < 0x200u; i++)
        assert(buf[i] == 0u);
    assert(MK4_ReadBE16(buf + 0x200u) == 0xffffu);

    build_ap0(buf);
    assert(MK4_BE_AnimAp0(buf, 0x200u, 0u) == 0);
    assert(MK4_BE_AnimAp0(buf, AP0_SIZE, 1u) == 0);
}

static void test_ap1(void)
{
    u8 buf[64];
    u8 ref64[64];
    u8 tail[18];
    u8 ref[18];
    unsigned i;

    for (i = 0; i < 16u; i++)
        MK4_WriteLE32(buf + i * 4u, 0x11223344u + i * 0x01010101u);
    assert(MK4_BE_AnimAp1(buf, sizeof buf, 0u) == 1);
    for (i = 0; i < 16u; i++)
        assert(MK4_ReadBE32(buf + i * 4u) ==
               0x11223344u + i * 0x01010101u);

    for (i = 0; i < 16u; i++)
        MK4_WriteLE32(buf + i * 4u, (u32)i);
    memcpy(ref64, buf, sizeof buf);
    assert(MK4_BE_AnimAp1(buf, sizeof buf, 2u) == 0);
    assert(memcmp(buf, ref64, sizeof buf) == 0);

    memset(tail, 0x5a, sizeof tail);
    for (i = 0; i < 4u; i++)
        MK4_WriteLE32(tail + i * 4u, 0x100u + i);
    memcpy(ref, tail, sizeof tail);
    assert(MK4_BE_AnimAp1(tail, sizeof tail, 0u) == 1);
    for (i = 0; i < 4u; i++)
        assert(MK4_ReadBE32(tail + i * 4u) == 0x100u + i);
    assert(tail[16] == ref[16] && tail[17] == ref[17]);
}

static void test_after_read(void)
{
    u8 buf[AP0_SIZE];
    unsigned i;

    MK4_BE_Init();
    MK4_BE_NoteOpen(14, "anim.AP0");
    MK4_BE_NoteEntry(14, 0u, AP0_SIZE);
    build_ap0(buf);
    MK4_BE_AfterRead(14, buf, AP0_SIZE, 0u, 0u);
    check_ap0(buf);

    MK4_BE_Init();
    MK4_BE_NoteOpen(15, "anim.AP1");
    MK4_BE_NoteEntry(15, 0u, 64u);
    for (i = 0; i < 16u; i++)
        MK4_WriteLE32(buf + i * 4u, 0x2000u + i);
    MK4_BE_AfterRead(15, buf, 64u, 0u, 0u);
    for (i = 0; i < 16u; i++)
        assert(MK4_ReadBE32(buf + i * 4u) == 0x2000u + i);
}

int main(void)
{
    test_ap0();
    test_ap1();
    test_after_read();
    return 0;
}
