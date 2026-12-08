/**
 * Amiga fault diagnostics hook (WP1.7).
 *
 * The SDL backend installs a POSIX SIGSEGV handler behind MK4_CRASH_TRACE.
 * AmigaOS has no equivalent portable signal; CPU exceptions go through the
 * exec guru and a vector-level trap handler has to save/restore the full
 * 68k context. Until that hardening work lands, this hook is deliberately
 * inert and reports the limitation when tracing is requested, so a crash is
 * not mistaken for an installed handler that failed to fire.
 */
#include <stdio.h>
#include <stdlib.h>

#include "portable/log.h"

void MK4_NativeInstallFaultHandler(void)
{
    static int reported;
    const char *trace;

    if (reported)
        return;
    reported = 1;

    trace = getenv("MK4_CRASH_TRACE");
    if (trace != 0 && *trace != 0)
        MK4_LOG("fault tracing: exec guru only (no vector hook yet)");
}
