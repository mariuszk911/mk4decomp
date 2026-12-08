/* WP0.3 host smoke test: the portable seams shared by every NON_MATCHING
 * backend must compile and behave on the host without m68k or SDL. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "types.h"
#include "portable/com.h"
#include "portable/log.h"

static int s_called;

static int probe(void)
{
    s_called = 1;
    return 7;
}

void MK4_PlatformLog(const char *fmt, ...)
{
    char buf[128];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    assert(strstr(buf, "seam") != NULL);
}

int main(void)
{
    MK4ComMethod method = (MK4ComMethod)probe;

    assert(method() == 7);
    assert(s_called == 1);
    assert(sizeof(u32) == 4);

    /* Non-Windows/non-SDL: MK4_LOG goes through the platform hook. */
    MK4_LOG("seam ok");
    return 0;
}
