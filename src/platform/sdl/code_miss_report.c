/**
 * Post-mortem record for MK4_ResolveCode misses ("unresolved code VA").
 *
 * A miss is a node callback or a popped continuation word that is not a code
 * VA. The line the resolver prints says WHAT value was jumped to, but not
 * WHO ran it, and the interesting runs (an attract fatality twenty minutes in)
 * cannot be repeated on demand. So the first misses of a run are written,
 * unconditionally, to the log AND to mk4_miss.log in the working directory:
 *
 *   - the frame number and a build stamp (module-relative offsets in the
 *     backtrace only mean something against the binary that printed them);
 *   - the controller node that was running (g_baseSel): its callback (+8),
 *     tag (+0x84), work type (+0xe0), stack top (+4) and the words just below
 *     the top, which is where an underflowing pop is reading;
 *   - the last 1024 controller-node VAs the resolver handed out with the node that ran each
 *     and its frame (the last 16 also on the console): the call chain that
 *     led here even when the frames are inlined away;
 *   - a backtrace (module+offset, stable across ASLR).
 *
 * The hit path records (VA, node, frame) into a 1024-entry history that goes
 * to the file with each report.
 */
#ifdef TARGET_SDL
#include <execinfo.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "portable/mem_model.h"
#include "portable/log.h"

#define MK4_MISS_MAX_REPORTS 8

#ifndef MK4_GIT_REV
#define MK4_GIT_REV "unknown"   /* make native-full MK4_GIT_REV=<hash> */
#endif
#define MK4_HIST 1024  /* power of two */
/* g_baseSel*4 while no controller node runs (the per-frame audio/timer
 * callbacks): thousands of entries a frame that bury the node paths. */
#define MK4_NO_NODE 0x7ffcu
static struct { unsigned va, node, frame; } g_hist[MK4_HIST];
static unsigned g_histN;
extern unsigned int g_mk4FrameNo;
extern unsigned int g_mk4ArenaSize;

static int arena_ok(unsigned va) {
    return g_mk4Arena && g_mk4ArenaSize >= 4u && va >= MK4_ORIG_IMAGE_BASE &&
           va - MK4_ORIG_IMAGE_BASE <= g_mk4ArenaSize - 4u;
}

static unsigned rd(unsigned va) {
    return arena_ok(va) ? *(unsigned int *)MK4_PTR(va) : 0xdeadbeefu;
}

/* Every resolved code VA, with the controller node that was running and the
 * frame. Called from the resolver's hit path: keep it tiny. */
void MK4_CodeNote(unsigned va) {
    unsigned node = rd(0x542060u) * 4u, i;

    if (node == MK4_NO_NODE) return;
    i = g_histN++ & (MK4_HIST - 1);
    g_hist[i].va = va;
    g_hist[i].node = node;
    g_hist[i].frame = g_mk4FrameNo;
}

static void emit(FILE *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void emit(FILE *f, const char *fmt, ...) {
    char line[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    MK4_LOG("miss: %s", line);
    if (f) fprintf(f, "%s\n", line);
}

void MK4_CodeMissReport(unsigned va, void *ret) {
    static int reports;
    FILE *f;
    unsigned base, node, top, k, i;
    void *bt[16];
    char **names;
    int n;

    if (reports >= MK4_MISS_MAX_REPORTS) return;
    reports++;
    f = fopen("mk4_miss.log", "a");

    emit(f, "---- unresolved VA 0x%08x  frame %u  rev %s  build %s %s  ret %p", va,
         g_mk4FrameNo, MK4_GIT_REV, __DATE__, __TIME__, ret);

    base = rd(0x542060u);
    node = base * 4u;
    top = rd(node + 4u) * 4u;
    emit(f, "node 0x%x: cb(+8)=0x%08x tag(+0x84)=0x%x wtype(+0xe0)=0x%x "
            "top(+4)=0x%x (base+%d) cb(+0xd8)=0x%08x",
         node, rd(node + 8u), rd(node + 0x84u), rd(node + 0xe0u), top,
         (int)(top - (node + 0x88u)), rd(node + 0xd8u));
    for (k = 1; k <= 4; k++)
        emit(f, "  stack[top-%u]=0x%08x", k * 4u, rd(top - k * 4u));

    emit(f, "last dispatched VAs (oldest first):");
    for (i = 0; i < 16; i++) {
        unsigned e = (g_histN + MK4_HIST - 16 + i) & (MK4_HIST - 1);
        if (g_hist[e].va) emit(f, "  0x%08x", g_hist[e].va);
    }
    /* the full history goes to the file only: frame, controller node, VA */
    if (f) {
        fprintf(f, "history (oldest first, %d entries): frame node va\n", MK4_HIST);
        for (i = 0; i < MK4_HIST; i++) {
            unsigned e = (g_histN + i) & (MK4_HIST - 1);
            if (g_hist[e].va)
                fprintf(f, "  %u %x %06x\n", g_hist[e].frame, g_hist[e].node,
                        g_hist[e].va);
        }
    }

    n = backtrace(bt, 16);
    names = backtrace_symbols(bt, n);
    for (k = 0; names && (int)k < n; k++) emit(f, "  bt %s", names[k]);
    free(names);
    if (f) fclose(f);
}
#endif /* TARGET_SDL */
