/**
 * Host/m68k tests for the Q12 3x3 matrix seam.
 *
 * The menu rows were projected through a "shifted identity":
 *
 *     0  0x1000      0
 *     0       0 0x1000
 *     0       0 0x1000
 *
 * That is what a little-endian dword-store identity becomes when the same
 * stores run on a big-endian CPU:
 *
 *     store u32 0x00001000  ->  [0x0000, 0x1000]
 *     store u32 0x00000000  ->  [0x0000, 0x0000]
 *     ...
 *
 * These tests pin both the broken layout (so a regression is obvious) and
 * MK4_Q12_MAT3_DIAG, then exercise the two real matrix functions the scene
 * walk uses.
 */
#include <stdio.h>
#include <string.h>

#include "portable/mem_model.h"
#include "portable/q12.h"

extern void Mat3x3VecMul6Bit(int *src, int *dst);
extern void MatrixTransform3x3Q12(short *a, short *dst);

unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

#define ARENA_BYTES 0x400000u
static unsigned char arena[ARENA_BYTES] __attribute__((aligned(8)));

static int failures;

static void check(int cond, const char *what)
{
    if (!cond) {
        printf("FAIL %s\n", what);
        failures++;
    }
}

static unsigned short rd16_be(const unsigned char *p)
{
    return (unsigned short)((p[0] << 8) | p[1]);
}

static unsigned short rd16_le(const unsigned char *p)
{
    return (unsigned short)(p[0] | (p[1] << 8));
}

static void wr32_le(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void wr32_be(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static void wr16_le(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void wr16_be(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static void init_arena(void)
{
    memset(arena, 0, sizeof(arena));
    g_mk4Arena = arena;
    g_mk4ArenaSize = ARENA_BYTES;
}

static short *mat_at(unsigned va)
{
    return (short *)MK4_VA(short, va);
}

static int *vec_at(unsigned va)
{
    return (int *)MK4_VA(int, va);
}

/* The scene walk writes four dwords and then the ninth entry as a WORD
 * (RenderSceneGraphIterate / InitOrAllZeroLoopback). */
static void store_dword_identity_bytewise(unsigned char *dst, int big_endian)
{
    static const unsigned int words[4] = { 0x1000u, 0u, 0x1000u, 0u };
    int i;

    memset(dst, 0, 18);
    for (i = 0; i < 4; i++) {
        if (big_endian)
            wr32_be(dst + i * 4, words[i]);
        else
            wr32_le(dst + i * 4, words[i]);
    }
    if (big_endian)
        wr16_be(dst + 16, 0x1000u);
    else
        wr16_le(dst + 16, 0x1000u);
}

static void test_identity_layout(void)
{
    unsigned char le[20], be[20];
    short m[9];
    int i;

    store_dword_identity_bytewise(le, 0);
    store_dword_identity_bytewise(be, 1);

    /* The PC (little-endian) dword stores are a proper identity when read as
     * little-endian shorts: 0x1000, 0, 0, 0, 0x1000, ... */
    check(rd16_le(le + 0) == 0x1000, "LE dword identity word 0");
    check(rd16_le(le + 2) == 0,      "LE dword identity word 1");
    check(rd16_le(le + 8) == 0x1000, "LE dword identity word 4");
    check(rd16_le(le + 16) == 0x1000, "LE dword identity word 8");

    /* The same stores on big-endian m68k interleave the words.  This is the
     * exact matrix that broke the menu. */
    check(rd16_be(be + 0) == 0,      "BE dword identity word 0 is 0");
    check(rd16_be(be + 2) == 0x1000, "BE dword identity word 1 is 0x1000");
    check(rd16_be(be + 4) == 0,      "BE dword identity word 2 is 0");
    check(rd16_be(be + 6) == 0,      "BE dword identity word 3 is 0");
    check(rd16_be(be + 8) == 0,      "BE dword identity word 4 is 0");
    check(rd16_be(be + 10) == 0x1000, "BE dword identity word 5 is 0x1000");
    check(rd16_be(be + 12) == 0,     "BE dword identity word 6 is 0");
    check(rd16_be(be + 14) == 0,     "BE dword identity word 7 is 0");
    check(rd16_be(be + 16) == 0x1000, "BE dword identity word 8 is 0x1000");

    MK4_Q12_MAT3_DIAG(m, 0x1000);
    for (i = 0; i < 9; i++)
        check(m[i] == ((i % 4) == 0 ? 0x1000 : 0),
              "MK4_Q12_MAT3_DIAG identity");

    MK4_Q12_MAT3_DIAG(m, 0xf000);
    check(m[0] == (short)0xf000 && m[4] == (short)0xf000 &&
          m[8] == (short)0xf000, "MK4_Q12_MAT3_DIAG scale");
}

static void test_mat3x3_vec_mul(void)
{
    short *m;
    int *src;
    int *dst;

    init_arena();
    m = mat_at(0x7af990u);
    src = vec_at(0x401000u);
    dst = vec_at(0x402000u);

    /* The function evaluates (M * (v >> 6)) >> 6, so a Q12 identity returns
     * v with its low six bits cleared. Use multiples of 64. */
    MK4_Q12_MAT3_DIAG(m, 0x1000);
    src[0] = 0x100 << 6;
    src[1] = 0x200 << 6;
    src[2] = 0x300 << 6;
    dst[0] = dst[1] = dst[2] = 0;
    Mat3x3VecMul6Bit(src, dst);
    check(dst[0] == (0x100 << 6) && dst[1] == (0x200 << 6) &&
          dst[2] == (0x300 << 6), "Mat3x3VecMul6Bit identity");

    /* 90 degrees about Z in Q12: x' = -y, y' = x, z' = z. */
    m[0] = 0;     m[1] = -0x1000; m[2] = 0;
    m[3] = 0x1000; m[4] = 0;      m[5] = 0;
    m[6] = 0;     m[7] = 0;       m[8] = 0x1000;
    Mat3x3VecMul6Bit(src, dst);
    check(dst[0] == -(0x200 << 6) && dst[1] == (0x100 << 6) &&
          dst[2] == (0x300 << 6), "Mat3x3VecMul6Bit rotation");

    /* The broken menu matrix maps local x to camera y, i.e. two independent
     * input axes collapse onto one output axis. */
    MK4_Q12_MAT3_DIAG(m, 0x1000);
    m[0] = 0; m[1] = 0x1000; m[2] = 0;
    m[3] = 0; m[4] = 0;      m[5] = 0x1000;
    m[6] = 0; m[7] = 0;      m[8] = 0x1000;
    src[0] = 0x100 << 6;
    src[1] = 0x200 << 6;
    src[2] = 0x300 << 6;
    Mat3x3VecMul6Bit(src, dst);
    check(dst[0] == (0x200 << 6), "shifted matrix x' = y");
    src[0] = 0x900 << 6;                 /* local x no longer matters */
    Mat3x3VecMul6Bit(src, dst);
    check(dst[0] == (0x200 << 6), "shifted matrix ignores local x");
}

static void test_matrix_transform(void)
{
    short *m;
    short *a;
    short *dst;

    init_arena();
    m = mat_at(0x7af990u);
    a = mat_at(0x403000u);
    dst = mat_at(0x404000u);

    MK4_Q12_MAT3_DIAG(m, 0x1000);
    MK4_Q12_MAT3_DIAG(a, 0x1000);
    MatrixTransform3x3Q12(a, dst);
    check(dst[0] == 0x1000 && dst[1] == 0 && dst[2] == 0 &&
          dst[3] == 0 && dst[4] == 0x1000 && dst[5] == 0 &&
          dst[6] == 0 && dst[7] == 0 && dst[8] == 0x1000,
          "MatrixTransform3x3Q12 identity");

    /* 90 degrees about Z times identity must remain that rotation. */
    m[0] = 0;      m[1] = -0x1000; m[2] = 0;
    m[3] = 0x1000; m[4] = 0;       m[5] = 0;
    m[6] = 0;      m[7] = 0;       m[8] = 0x1000;
    MK4_Q12_MAT3_DIAG(a, 0x1000);
    MatrixTransform3x3Q12(a, dst);
    check(dst[0] == 0 && dst[1] == -0x1000 && dst[2] == 0 &&
          dst[3] == 0x1000 && dst[4] == 0 && dst[5] == 0 &&
          dst[6] == 0 && dst[7] == 0 && dst[8] == 0x1000,
          "MatrixTransform3x3Q12 rotation");
}

int main(void)
{
    test_identity_layout();
    test_mat3x3_vec_mul();
    test_matrix_transform();

    if (failures) {
        printf("test_q12_matrix: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_q12_matrix OK\n");
    return 0;
}
