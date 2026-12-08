/*
 * Fight recorder - a diagnostic, off by default.
 *
 * With record.flag next to the binary, every game frame in which a fight is
 * running (player-1 node index at 0x538158 non-zero) appends one fixed-size
 * record to a RAM buffer: both fighter nodes, their animation entities, the
 * input words and every code VA the pump dispatched during the frame. The
 * buffer is written to rec.bin when it fills, when recnow.flag appears, or
 * at exit. tools/amiga/rec/analyze_rec.py decodes it.
 *
 * Record layout (big-endian host words, arena bytes verbatim):
 *   u32 magic 'MKR7' (0x4d4b5237), u32 frame, u32 p1idx, u32 p2idx,
 *   u8 node1[256], u8 node2[256], u8 ent1[64], u8 ent2[64],
 *   u8 input[32] (VA 0x4d50a0), u32 globals[16] (VA 0x542040..),
 *   u8 camera[128] (VA 0xab4d40),
 *   u32 ndisp, u32 disp[REC_DISP], u32 dispnode[REC_DISP] (g_baseSel),
 *   then for each of REC_WATCH watched VAs (hex list in record.flag):
 *   u32 va, u32 node, u8 node[256], u8 group[256] (node+0x2c record),
 *   u32 mstack_top (VA 0x4d57ac), u32 mstack[8] (top entries, newest first),
 *   then (MKR5) the render camera: u32 node index (VA 0x52ab10), u8
 *   node[128] (+0x18 angles, +0x54/58/5c position: Helper_PreTick 0x4b9770
 *   builds the view from these), u8 view[16] (VA 0xab4d18, the position
 *   the renderer subtracts),
 *   then (MKR6) u32 dispatches in total, u32 nmiss, REC_MISS x {va, g_baseSel,
 *   0x542048, 0x542054, then for the 0x542048 entity: +4 track base, +8
 *   cursor, the words at cursor-2..cursor+1} for unresolved VAs (the anim
 *   staging globals; ChainNodeAdvanceCallback reads events at the cursor).
 *   then (MKR8) u32 ncw, REC_CW x {va, g_baseSel, old vx, new vx, old vz,
 *   new vz}: each change of the render camera's velocity +0x6c/+0x74 (the
 *   integrator 0x407560 adds it to +0x54/+0x5c) seen at a dispatch entry,
 *   charged to the dispatch that ran before it (va 0 = before the first
 *   dispatch of the frame, i.e. the previous frame's tail/render path).
 * From MKR6 the dispatch list skips the per-object render/animation VAs
 * (REC_SKIP: hundreds per frame) and ndisp is the listed count.
 * Misses are recorded too, as va | 0x80000000.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "portable/mem_model.h"
#include "portable/log.h"

#define REC_DISP   192u
#define REC_MISS   8u
#define REC_CW     16u
#define REC_WATCH  2u
#define REC_SIZE   (16u + 256u * 2u + 64u * 2u + 32u + 64u + 128u + 4u + REC_DISP * 8u \
                    + REC_WATCH * (8u + 512u) + 36u \
                    + 4u + 128u + 16u + 8u + REC_MISS * 40u + 4u + REC_CW * 24u)
#define REC_BYTES  (8u * 1024u * 1024u)
#define ARENA_LO   0x00400000u
#define ARENA_HI   0x02300000u

static unsigned char *s_buf;
static unsigned s_used;
static int s_mode;                 /* 0 unknown, 1 off, 2 on */
static unsigned s_disp[REC_DISP];
static unsigned s_ndisp;
static unsigned s_dnode[REC_DISP];
static unsigned s_total, s_nmiss, s_miss[REC_MISS][10];
/* Camera-velocity attribution: last dispatch, camera vx/vz at its entry. */
static unsigned s_ncw, s_cw[REC_CW][6], s_lastva, s_lastsel, s_camx, s_camz;
static unsigned rd32(unsigned va);

static void cam_check(void)
{
    unsigned cam = rd32(0x52ab10u) * 4u;
    unsigned x = rd32(cam + 0x6cu), z = rd32(cam + 0x74u);

    if (x != s_camx || z != s_camz) {
        if (s_ncw < REC_CW) {
            s_cw[s_ncw][0] = s_lastva;
            s_cw[s_ncw][1] = s_lastsel;
            s_cw[s_ncw][2] = s_camx;
            s_cw[s_ncw][3] = x;
            s_cw[s_ncw][4] = s_camz;
            s_cw[s_ncw][5] = z;
        }
        s_ncw++;
        s_camx = x;
        s_camz = z;
    }
}
/* Per-object render and animation callbacks: hundreds per frame. */
static const unsigned s_skip[] = {
    0x4ba720u, 0x4bdd50u, 0x407560u, 0x408de0u, 0x4ba1c0u, 0x4bdf40u, 0x4bdb50u
};
static unsigned s_watch[REC_WATCH], s_wnode[REC_WATCH];
/* Hang breadcrumb: frame, last dispatched VA, its node, dispatches this
 * frame. Its host address is logged; read it with the emulator's memory
 * read when the game stops. */
volatile unsigned g_mk4RecLast[4];
/* Hang ring: the last 64 dispatches as {va, g_baseSel}, next slot in
 * g_mk4RecRing[0] (entries from [2]); logged with the breadcrumb. */
volatile unsigned g_mk4RecRing[2 + 128];

/* Called by MK4_ResolveCode for every dispatch; misses arrive as
 * va | 0x80000000. */
void MK4_RecDispatch(unsigned va)
{
    unsigned i, sel;

    if (s_mode != 2)
        return;
    sel = *MK4_VA(unsigned int, 0x542060u);
    cam_check();
    s_lastva = va;
    s_lastsel = sel;
    g_mk4RecLast[1] = va;
    {
        unsigned k = g_mk4RecRing[0] & 63u;

        g_mk4RecRing[2 + k * 2] = va;
        g_mk4RecRing[3 + k * 2] = sel;
        g_mk4RecRing[0] = k + 1u;
    }
    g_mk4RecLast[2] = sel;
    g_mk4RecLast[3] = ++s_total;
    if (va & 0x80000000u) {
        if (s_nmiss < REC_MISS) {
            s_miss[s_nmiss][0] = va;
            s_miss[s_nmiss][1] = sel;
            s_miss[s_nmiss][2] = *MK4_VA(unsigned int, 0x542048u);
            s_miss[s_nmiss][3] = *MK4_VA(unsigned int, 0x542054u);
            {
                unsigned e = s_miss[s_nmiss][2], c, j;

                for (j = 4; j < 10u; j++)
                    s_miss[s_nmiss][j] = 0xeeeeeeeeu;
                if (e * 4u >= ARENA_LO && e * 4u + 12u <= ARENA_HI) {
                    s_miss[s_nmiss][4] = *(unsigned int *)MK4_PTR(e * 4u + 4u);
                    c = s_miss[s_nmiss][5] = *(unsigned int *)MK4_PTR(e * 4u + 8u);
                    for (j = 0; j < 4u; j++) {
                        unsigned a = (c + j - 2u) * 4u;

                        if (a >= ARENA_LO && a + 4u <= ARENA_HI)
                            s_miss[s_nmiss][6 + j] = *(unsigned int *)MK4_PTR(a);
                    }
                }
            }
        }
        s_nmiss++;
    }
    for (i = 0; i < sizeof s_skip / sizeof s_skip[0]; i++)
        if (s_skip[i] == va)
            return;
    if (s_ndisp < REC_DISP) {
        s_disp[s_ndisp] = va;
        s_dnode[s_ndisp] = sel;
    }
    s_ndisp++;
    for (i = 0; i < REC_WATCH; i++)
        if (s_watch[i] == va)
            s_wnode[i] = sel;
}

static void rec_copy(unsigned char *dst, unsigned va, unsigned n)
{
    if (va >= ARENA_LO && va + n <= ARENA_HI)
        memcpy(dst, MK4_PTR(va), n);
    else
        memset(dst, 0xee, n);
}

/* The word at VA va, or 0 when va is outside the arena (the recorder
 * reads state that may be corrupt). */
static unsigned rd32(unsigned va)
{
    if (va >= ARENA_LO && va + 4u <= ARENA_HI)
        return *(unsigned int *)MK4_PTR(va);
    return 0u;
}

static void put32(unsigned char *p, unsigned v)
{
    memcpy(p, &v, 4);
}


void MK4_RecFlush(void)
{
    FILE *f;

    if (s_mode != 2 || s_used == 0)
        return;
    f = fopen("rec.bin", "ab");
    if (f != 0) {
        fwrite(s_buf, 1, s_used, f);
        fclose(f);
    }
    MK4_LOG("rec: wrote %u records", s_used / REC_SIZE);
    s_used = 0;
}

/*
 * Math self-test, logged once to mk4.log when record.flag exists. Checks the
 * host (libm/libgcc) behaviours the fixed-point twins rely on against
 * constants worked out by hand, and dumps the runtime-built sin table, the
 * two FPU constants the original reads as doubles, and one rotation matrix.
 * "mathtest BAD" lines mean the host arithmetic differs from the x86.
 */
static void math_chk(const char *what, long long got, long long want)
{
    MK4_LOG("mathtest %s %s: got %lld want %lld", got == want ? "ok" : "BAD",
            what, got, want);
}

static void math_chk_d(const char *what, double got, double want)
{
    MK4_LOG("mathtest %s %s: got %.17g want %.17g",
            fabs(got - want) < 1e-12 ? "ok" : "BAD", what, got, want);
}

static void math_selftest(void)
{
    volatile double one = 1.0, two = 2.0, zero = 0.0, neg = -2.7, big = 3e9;
    volatile int a = -12345, b = 6789, n3 = 3, sh = 12;
    volatile long long n5 = -5;
    volatile unsigned int u = 0x18000u;
    const int *tab = (const int *)MK4_VA(int, 0x007b01a0u);
    double inv, scale;
    short ang[3], mat[9];
    int i;

    math_chk_d("cos(1)", cos(one), 0.54030230586813977);
    math_chk_d("sin(1)", sin(one), 0.8414709848078965);
    math_chk_d("sqrt(2)", sqrt(two), 1.4142135623730951);
    math_chk_d("builtin_sqrt(2)", __builtin_sqrt(two), 1.4142135623730951);
    math_chk_d("cos(0)", cos(zero), 1.0);
    math_chk("(int)(cos(0)*2^28+.5)", (int)(cos(zero) * 268435456.0 + 0.5),
             268435456);
    math_chk("(long long)(-2.7)", (long long)neg, -2);
    math_chk("(unsigned)(long long)3e9", (unsigned)(long long)big, 3000000000u);
    math_chk("((ll)-5<<16)/3", (n5 << 16) / n3, -109226);
    math_chk("(-12345*6789)>>12", (a * b) >> sh, -20462);
    math_chk("(short)0x18000", (short)u, -32768);
    math_chk("(int)(-5)>>1", (-5 + (int)zero) >> 1, -3);
    math_chk("sizeof double", sizeof(double), 8);

    memcpy(&inv, MK4_VA(double, 0x4d27b0u), 8);
    memcpy(&scale, MK4_VA(double, 0x4d27b8u), 8);
    MK4_LOG("mathtest fp consts 0x4d27b0=%.17g 0x4d27b8=%.17g", inv, scale);
    for (i = 0; i < 6; i++) {
        static const unsigned idx[6] = { 0, 1, 0x400, 0x800, 0xc00, 0xfff };
        double a2 = (double)idx[i] * 6.283185307179586 / 4096.0;

        MK4_LOG("mathtest sintab[0x%x]=%d want %d %s", idx[i], tab[idx[i]],
                (int)(cos(a2) * 268435456.0 + 0.5),
                tab[idx[i]] == (int)(cos(a2) * 268435456.0 + 0.5) ? "ok" : "BAD");
    }
    {
        extern void BuildRotMatrix_OrderA(short *angles, short *mat3x3);

        ang[0] = 0x100; ang[1] = 0x200; ang[2] = 0x300;
        BuildRotMatrix_OrderA(ang, mat);
        MK4_LOG("mathtest rotA(0x100,0x200,0x300)= %d %d %d %d %d %d %d %d %d",
                mat[0], mat[1], mat[2], mat[3], mat[4], mat[5], mat[6], mat[7],
                mat[8]);
    }
}

static void rec_exit(void)
{
    MK4_RecFlush();
}

void MK4_RecFrame(unsigned frame)
{
    unsigned char *r;
    unsigned p1, p2, n1, n2, i;

    if (s_mode == 0) {
        FILE *f = fopen("record.flag", "rb");

        s_mode = 1;
        if (f != 0) {
            unsigned i;

            for (i = 0; i < REC_WATCH; i++)
                if (fscanf(f, "%x", &s_watch[i]) != 1)
                    s_watch[i] = 0;
            fclose(f);
            remove("rec.bin");
            s_buf = malloc(REC_BYTES);
            if (s_buf != 0) {
                s_mode = 2;
                atexit(rec_exit);
                math_selftest();
                MK4_LOG("rec: recording, %u bytes per frame, last at %p, ring at %p",
                        REC_SIZE, (void *)g_mk4RecLast, (void *)g_mk4RecRing);
            }
        }
    }
    if (s_mode != 2)
        return;
    g_mk4RecLast[0] = frame;
    cam_check();                   /* charge the frame tail to the last VA */

    p1 = *MK4_VA(unsigned int, 0x538158u);
    p2 = *MK4_VA(unsigned int, 0x53815cu);
    if (p1 != 0) {
        if (s_used + REC_SIZE > REC_BYTES)
            MK4_RecFlush();
        r = s_buf + s_used;
        put32(r, 0x4d4b5238u);
        put32(r + 4, frame);
        put32(r + 8, p1);
        put32(r + 12, p2);
        r += 16;
        rec_copy(r, p1 * 4u, 256u);
        rec_copy(r + 256, p2 * 4u, 256u);
        r += 512;
        n1 = rd32(p1 * 4u + 0x28u);
        n2 = p2 ? rd32(p2 * 4u + 0x28u) : 0u;
        rec_copy(r, n1 * 4u, 64u);
        rec_copy(r + 64, n2 * 4u, 64u);
        r += 128;
        rec_copy(r, 0x4d50a0u, 32u);
        r += 32;
        rec_copy(r, 0x542040u, 64u);
        r += 64;
        rec_copy(r, 0xab4d40u, 128u);
        r += 128;
        put32(r, s_ndisp < REC_DISP ? s_ndisp : REC_DISP);
        r += 4;
        for (i = 0; i < REC_DISP; i++)
            put32(r + i * 4u, i < s_ndisp ? s_disp[i] : 0u);
        r += REC_DISP * 4u;
        for (i = 0; i < REC_DISP; i++)
            put32(r + i * 4u, i < s_ndisp ? s_dnode[i] : 0u);
        r += REC_DISP * 4u;
        for (i = 0; i < REC_WATCH; i++) {
            unsigned nd = s_wnode[i];
            unsigned grp = nd ? rd32(nd * 4u + 0x2cu) : 0u;

            put32(r, s_watch[i]);
            put32(r + 4, nd);
            rec_copy(r + 8, nd * 4u, 256u);
            rec_copy(r + 264, grp * 4u, 256u);
            r += 520u;
        }
        {
            unsigned top = *MK4_VA(unsigned int, 0x4d57acu);

            put32(r, top);
            for (i = 0; i < 8u; i++) {
                unsigned slot = top - i;
                unsigned v = 0xeeeeeeeeu;

                if (slot * 4u >= ARENA_LO && slot * 4u < ARENA_HI)
                    v = *(unsigned int *)MK4_PTR(slot * 4u);
                put32(r + 4u + i * 4u, v);
            }
            r += 36u;
        }
        {
            unsigned cam = *MK4_VA(unsigned int, 0x52ab10u);

            put32(r, cam);
            rec_copy(r + 4, cam * 4u, 128u);
            rec_copy(r + 132, 0xab4d18u, 16u);
            r += 148u;
        }
        put32(r, s_total);
        put32(r + 4, s_nmiss);
        r += 8;
        for (i = 0; i < REC_MISS; i++) {
            unsigned j;

            for (j = 0; j < 10u; j++)
                put32(r + j * 4u, i < s_nmiss ? s_miss[i][j] : 0u);
            r += 40u;
        }
        put32(r, s_ncw);
        r += 4;
        for (i = 0; i < REC_CW; i++) {
            unsigned j;

            for (j = 0; j < 6u; j++)
                put32(r + j * 4u, i < s_ncw ? s_cw[i][j] : 0u);
            r += 24u;
        }
        s_used += REC_SIZE;
        /* Flush every 64 records so a hang still leaves the data. */
        if (s_used % (64u * REC_SIZE) == 0u)
            MK4_RecFlush();
    }
    s_ndisp = 0;
    s_total = 0;
    s_nmiss = 0;
    s_lastva = 0;
    s_lastsel = 0;
    s_ncw = 0;

    if ((frame & 63u) == 0u) {
        FILE *f = fopen("recnow.flag", "rb");

        if (f != 0) {
            fclose(f);
            remove("recnow.flag");
            MK4_RecFlush();
        }
    }
}
