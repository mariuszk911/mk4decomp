/**
 * Amiga backend frontier stubs (TARGET=amiga) - WP0.2 build closure.
 *
 * These are the weak platform symbols the portable engine closure still
 * expects from the host. WP1.2 (timer), WP1.5 (keyboard) and WP1.4 (engine
 * frame driver) replace them with real implementations; each strong
 * definition wins over the weak one here.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include <dos/dos.h>
#include <proto/dos.h>

#include "types.h"

/* Crash-safe log: a Guru never flushes stdio, and a hard reset loses any
 * buffered file data. Keep a dos.library handle and Flush() every line, the
 * way the working reVC/OpenCMR2 ports do. The log lives next to the binary
 * (the platform sets the process directory to the program directory). */
static BPTR s_logHandle;
static int  s_logTried;

static void log_open(void)
{
    static const char *paths[] = {
        "PROGDIR:mk4.log",
        "WORK:mk4.log",
        "T:mk4.log"
    };
    unsigned i;

    s_logTried = 1;
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        s_logHandle = Open((STRPTR)paths[i], MODE_NEWFILE);
        if (s_logHandle != 0)
            return;
    }
}

/* Process exit: release the exclusive MODE_NEWFILE lock on the log so the
 * file can be read or rewritten without a reboot. s_logTried stays set, so
 * a late log line goes to stdout only instead of reopening the file. */
void MK4_AmigaLogClose(void)
{
    if (s_logHandle != 0) {
        Close(s_logHandle);
        s_logHandle = 0;
    }
}

/* MK4_LOG_TIME=1: prefix each line with the seconds since the first one
 * (DOS DateStamp, 1/50 s), to see where a start or a switch spends time. */
static int log_time_prefix(char *buf, int cap)
{
    static int s_on = -1;
    static LONG s_days0, s_t0;
    struct DateStamp ds;
    LONG t;

    if (s_on < 0) {
        const char *v = getenv("MK4_LOG_TIME");

        s_on = v && atoi(v) != 0;
        if (s_on) {
            DateStamp(&ds);
            s_days0 = ds.ds_Days;       /* days since 1978: keep them out */
            s_t0 = ds.ds_Minute * 3000 + ds.ds_Tick;
        }
    }
    if (!s_on)
        return 0;
    DateStamp(&ds);
    t = ((ds.ds_Days - s_days0) * 1440 + ds.ds_Minute) * 3000 + ds.ds_Tick
        - s_t0;
    return snprintf(buf, (size_t)cap, "[%4ld.%02ld] ", (long)(t / 50),
                    (long)(t % 50 * 2));
}

void MK4_PlatformLog(const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    int n, pre;

    pre = log_time_prefix(line, 16);
    if (pre < 0 || pre >= 16)
        pre = 0;
    va_start(ap, fmt);
    n = vsnprintf(line + pre, sizeof line - (size_t)pre, fmt, ap);
    va_end(ap);
    if (n >= 0)
        n += pre;
    if (n < 0)
        n = 0;
    if (n >= (int)sizeof line)
        n = (int)sizeof line - 1;

    if (!s_logTried)
        log_open();
    if (s_logHandle != 0) {
        char nl = '\n';

        Write(s_logHandle, line, (LONG)n);
        Write(s_logHandle, &nl, 1);
        Flush(s_logHandle);
    }

    /* Keep the Shell/console output for interactive runs. */
    fputs(line, stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

/* Called by the generated weak frontier (engine_autostubs.c). Diagnostic,
 * off by default: with stubs.flag next to the binary, the first call of each
 * distinct stub is logged ("stub: <name>"), so a run lists exactly which
 * empty frontier stubs the exercised path reaches. Names are string
 * literals, so the pointer identifies the stub. */
void MK4_StubHit(const char *name)
{
    static int s_mode; /* 0 unknown, 1 off, 2 on */
    static const char *s_seen[1024];
    static unsigned s_count;
    unsigned i;

    if (s_mode == 0) {
        FILE *f = fopen("stubs.flag", "rb");

        s_mode = f ? 2 : 1;
        if (f) {
            extern int g_mk4CodeTrace;

            fclose(f);
            /* Where a debugger can WRITE_MEM 1 to switch dispatch tracing
             * on (the load address differs per run). */
            MK4_PlatformLog("diag: g_mk4CodeTrace at %p", (void *)&g_mk4CodeTrace);
        }
    }
    if (s_mode != 2)
        return;
    for (i = 0; i < s_count; i++)
        if (s_seen[i] == name)
            return;
    if (s_count < sizeof(s_seen) / sizeof(s_seen[0]))
        s_seen[s_count++] = name;
    MK4_PlatformLog("stub: %s", name);
}

/* --- frame stages (WP1.4 / WP3) ----------------------------------------- */
__attribute__((weak)) void BeginFrame(int flag)
{
    (void)flag;
}

__attribute__((weak)) void GameLogicStep(void)
{
}

__attribute__((weak)) void PresentFrame(void)
{
}

__attribute__((weak)) void DrawScene(void)
{
}

/* --- video / engine-frontier hooks (WP3, WP1.6) ------------------------- */
__attribute__((weak)) void MK4_NativeVideoClaimTexSlots(void)
{
}

__attribute__((weak)) void MK4_NativeVideoViewportSize(int *w, int *h)
{
    if (w)
        *w = 640;
    if (h)
        *h = 480;
}

/* --- audio / WinMM (WP5.6) ---------------------------------------------- */
__attribute__((weak)) int mciSendCommandA(unsigned dev, unsigned msg,
                                         unsigned flags, unsigned param)
{
    (void)dev;
    (void)msg;
    (void)flags;
    (void)param;
    return 0;
}

/* --- soft error / boot helpers ------------------------------------------ */
__attribute__((weak)) void ShowErrorMessage(const char *msg)
{
    /* Soft warning: report and continue. The engine has optional-asset
     * diagnostics that must not stop the boot, so this handler does not
     * exit. Truly fatal paths call MK4_PalFatal (platform/pal.h) instead -
     * most importantly Mem_Malloc, whose caller dereferences the null it
     * just failed to find. */
    MK4_PlatformLog("warning: %.160s", msg ? msg : "(unknown)");
}

/* The SDL-tracing twins (render_scene_node.c, char_select_grid.c) spell their
 * diagnostics as SDL_Log and, for the two trace macros, leave the symbol
 * implicit when TARGET_SDL is not defined. The backend supplies the log sink
 * and two inert trace hooks rather than editing engine code. */
void SDL_Log(const char *fmt, ...)
{
    char line[512];
    va_list ap;

    /* Into mk4.log with everything else: the twins' one-shot reports
     * (e.g. an unconverted VM opcode) are otherwise lost on stdout. */
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    MK4_PlatformLog("%s", line);
}

__attribute__((weak)) int GRID_HIT(int i)
{
    (void)i;
    return 0;
}

__attribute__((weak)) int MK4_PATH(int i)
{
    (void)i;
    return 0;
}
