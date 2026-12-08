/* WP2.5/WP5.2 host test: ESF header and payload pass through unchanged. */
#include <assert.h>
#include <string.h>

#include "endian_loader.h"

static void build_header(u8 *p, u32 state)
{
    p[0] = 'E';
    p[1] = 'S';
    p[2] = 'F';
    p[3] = 0x06u;
    MK4_WriteLE32(p + 4u, state);
}

static void test_header(void)
{
    u8 hdr[8];
    u8 ref[8];

    /* The portable ESF_Open assembles the state word from LE bytes: the
     * header must come through exactly as it is on disk. */
    build_header(hdr, 0x12345678u);
    memcpy(ref, hdr, sizeof hdr);
    assert(MK4_BE_Esf(hdr, sizeof hdr, 0u) == 1);
    assert(memcmp(hdr, ref, sizeof hdr) == 0);
    assert(MK4_ReadLE32(hdr + 4u) == 0x12345678u);

    build_header(hdr, 0x0fffffffu);
    hdr[2] = 'X';
    memcpy(ref, hdr, sizeof hdr);
    assert(MK4_BE_Esf(hdr, sizeof hdr, 0u) == 0);
    assert(memcmp(hdr, ref, sizeof hdr) == 0);

    build_header(hdr, 1u);
    assert(MK4_BE_Esf(hdr, 7u, 0u) == 0);
    assert(MK4_BE_Esf(hdr, sizeof hdr, 4u) == 0);
}

static void test_payload(void)
{
    u8 pcm[32];
    u8 ref[32];
    unsigned i;

    for (i = 0; i < sizeof pcm; i++)
        pcm[i] = (u8)(0x40u + i);
    memcpy(ref, pcm, sizeof pcm);

    assert(MK4_BE_Esf(pcm, sizeof pcm, 8u) == 1);
    assert(memcmp(pcm, ref, sizeof pcm) == 0);
}

static void test_after_read(void)
{
    u8 buf[40];
    u8 ref[40];

    build_header(buf, 0x0abcdef0u);
    memset(buf + 8u, 0x5a, sizeof buf - 8u);
    memcpy(ref, buf, sizeof buf);

    MK4_BE_Init();
    MK4_BE_NoteOpen(12, "sound.esf");
    MK4_BE_NoteEntry(12, 0u, sizeof buf);
    MK4_BE_AfterRead(12, buf, sizeof buf, 0u, 0u);
    assert(memcmp(buf, ref, sizeof buf) == 0);
}

int main(void)
{
    test_header();
    test_payload();
    test_after_read();
    return 0;
}
