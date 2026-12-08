/**
 * getenv() over AmigaDOS variables.
 *
 * libnix's getenv does not see variables set with SetEnv (ENV:) or Set, so
 * every MK4_* switch the shared code reads with getenv (MK4_RENDERER, the
 * MK4_GLES_* renderer knobs, MK4_CRASH_TRACE) was silently unset on the
 * Amiga. This definition takes precedence over the C library's and asks DOS
 * instead: a Shell-local variable first, then the global one in ENV:.
 *
 * Each name is looked up once per run and cached, misses included: some
 * callers ask on every call (engine_crtheap.c on every allocation), and a
 * DOS GetVar there would be an ENV: file lookup each time. A variable set
 * while the game runs is therefore not seen. Returned strings stay valid for
 * the whole run.
 */
#include <dos/dos.h>
#include <dos/var.h>
#include <proto/dos.h>

#include <stdlib.h>
#include <string.h>

#define ENV_VALUE_MAX 128

typedef struct env_entry {
    struct env_entry *next;
    char *value;                /* NULL: not set */
    char name[1];               /* allocated to fit */
} env_entry;

static env_entry *s_env;

char *getenv(const char *name)
{
    char buf[ENV_VALUE_MAX];
    env_entry *e;
    size_t len;
    LONG n;

    if (name == 0 || *name == 0)
        return 0;
    for (e = s_env; e != 0; e = e->next)
        if (strcmp(e->name, name) == 0)
            return e->value;

    len = strlen(name);
    e = (env_entry *)malloc(sizeof *e + len);
    if (e == 0)
        return 0;
    memcpy(e->name, name, len + 1);
    e->value = 0;

    n = GetVar((STRPTR)name, (STRPTR)buf, ENV_VALUE_MAX, GVF_BINARY_VAR);
    if (n >= 0) {
        /* some dos.library versions report the full length on truncation */
        if (n > ENV_VALUE_MAX - 1)
            n = ENV_VALUE_MAX - 1;
        buf[n] = 0;
        /* ENV: files written by editors often end in a newline */
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
            buf[--n] = 0;
        e->value = (char *)malloc((size_t)n + 1);
        if (e->value != 0)
            memcpy(e->value, buf, (size_t)n + 1);
    }
    e->next = s_env;
    s_env = e;
    return e->value;
}
