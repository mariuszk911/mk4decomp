/* difftest harness: runs ONE lifted function (renamed L_<name>) on a host
 * arena, with every callee replaced by a logging stub, and reports what the
 * function did: callee events, final memory vs the pristine base.
 *
 * Driven over stdin/stdout by difftest.py. One trial per line:
 *   T <name> <nargs> <args..> <nret> <rets..> <ndict> (<addr> <byte>)..
 * Reply: "E <callee> <args..>" per call, "R <ret>", "W <addr> <byte>" per
 * byte that differs from the base, then "END".
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "portable/mem_model.h"

#define MARGIN   0x400000u               /* VA 0 .. 0x3fffff */
#define SPAN     33169408u               /* arena span from VA 0x400000 */
#define TOTAL    (MARGIN + SPAN + 0x400000u)
#define RO_LO    0x401000u               /* real code + rdata */
#define RO_HI    0x4d5000u
#define PAGE     4096u

unsigned char *g_mk4Arena;
static unsigned char *mem, *base;

unsigned mk_ind(int slot);
#include "funcs.inc"                     /* table: name, fn, nargs */

static unsigned g_rets[256], g_nret, g_ncall;
static unsigned g_ind_va[256];
static int g_nind;
static char *g_evbuf;
static size_t g_evlen;

static void ev(const char *fmt, ...)
{
    extern int vsnprintf(char *, size_t, const char *, __builtin_va_list);
    __builtin_va_list ap;
    int n;

    __builtin_va_start(ap, fmt);
    n = vsnprintf(g_evbuf + g_evlen, (1u << 20) - g_evlen, fmt, ap);
    __builtin_va_end(ap);
    if (n > 0 && g_evlen + n < (1u << 20) - 1)
        g_evlen += n;
}

unsigned mk_call(const char *name, int n, unsigned a0, unsigned a1,
                 unsigned a2, unsigned a3, unsigned a4, unsigned a5)
{
    unsigned a[6] = { a0, a1, a2, a3, a4, a5 };
    int i;

    ev("E %s", name);
    for (i = 0; i < n && i < 6; i++)
        ev(" %x", a[i]);
    ev("\n");
    return g_ncall < g_nret ? g_rets[g_ncall++] : (g_ncall++, 0u);
}

unsigned mk_ind(int slot)
{
    ev("E VA:%08x\n", g_ind_va[slot]);
    return g_ncall < g_nret ? g_rets[g_ncall++] : (g_ncall++, 0u);
}

void *MK4_ResolveCode(unsigned va)
{
    int i;

    for (i = 0; i < g_nind; i++)
        if (g_ind_va[i] == va)
            return (void *)g_tramps[i];
    if (g_nind >= 256)
        return (void *)g_tramps[0];
    g_ind_va[g_nind] = va;
    return (void *)g_tramps[g_nind++];
}

static void on_alarm(int sig)
{
    (void)sig;
    write(1, "TIMEOUT\nEND\n", 12);
    _exit(0);
}

static void write_base(const char *arena_bin)
{
    FILE *f = fopen(arena_bin, "rb");

    if (!f) { perror(arena_bin); exit(2); }
    memset(mem, 0xA5, TOTAL);
    /* only the code and rdata are real; everything else is poison so a read
     * the x86 side never made shows up as a difference */
    if (fseek(f, (long)(RO_LO - 0x400000u), SEEK_SET) != 0) exit(2);
    if (fread(mem + MARGIN + (RO_LO - 0x400000u), 1, RO_HI - RO_LO, f) == 0)
        exit(2);
    fclose(f);
    /* the scratch stack (arena frames of lifted functions that hand out the
     * address of a local) starts empty, as in the at-rest arena */
    memset(mem + MARGIN + (MK4_SCRATCH_TOP_VA - 0x400000u), 0, 4);
    memcpy(base, mem, TOTAL);
}

int main(int argc, char **argv)
{
    char *line = malloc(16u << 20);
    unsigned page;

    if (argc < 2) return 2;
    mem = malloc(TOTAL);
    base = malloc(TOTAL);
    g_evbuf = malloc(1u << 20);
    g_mk4Arena = mem + MARGIN;
    write_base(argv[1]);
    signal(SIGALRM, on_alarm);
    puts("READY");
    fflush(stdout);

    while (fgets(line, 16 << 20, stdin)) {
        char *p = line, *e;
        char name[128];
        unsigned args[16], nargs, ndict, i, ret = 0;
        int fi = -1;

        if (*p != 'T') continue;
        p += 2;
        e = strchr(p, ' ');
        memcpy(name, p, e - p); name[e - p] = 0; p = e + 1;
        nargs = strtoul(p, &p, 10);
        for (i = 0; i < nargs; i++) args[i] = strtoul(p, &p, 16);
        g_nret = strtoul(p, &p, 10);
        for (i = 0; i < g_nret; i++) g_rets[i] = strtoul(p, &p, 16);
        ndict = strtoul(p, &p, 10);
        for (i = 0; i < ndict; i++) {
            unsigned a = strtoul(p, &p, 16), v = strtoul(p, &p, 16);
            if (a < TOTAL) mem[a] = (unsigned char)v;
        }
        for (i = 0; i < NFUNCS; i++)
            if (!strcmp(g_funcs[i].name, name)) fi = (int)i;
        g_evlen = 0; g_ncall = 0; g_nind = 0;
        if (fi < 0) { puts("NOFUNC\nEND"); fflush(stdout); continue; }
        alarm(3);
        ret = call_func(fi, args);
        alarm(0);
        fwrite(g_evbuf, 1, g_evlen, stdout);
        printf("R %x\n", ret);
        for (page = 0; page < TOTAL; page += PAGE) {
            if (!memcmp(mem + page, base + page, PAGE)) continue;
            for (i = 0; i < PAGE; i++)
                if (mem[page + i] != base[page + i]) {
                    printf("W %x %x\n", page + i, mem[page + i]);
                    mem[page + i] = base[page + i];
                }
        }
        puts("END");
        fflush(stdout);
    }
    return 0;
}
