/**
 * Amiga file glue (WP1.3).
 *
 * The engine's FSYS layer opens the archive once and then seeks/reads within
 * it. Handles are small indexes into a FILE* table; the archive name may
 * arrive as a Windows path, so only the basename is used and it is looked up
 * in the program directory (set by MK4_PalInit). Case variants are tried
 * because PiStorm/Emu68 filesystems may be case-sensitive.
 *
 * This mirrors src/platform/sdl/engine_fileio.c by design: the SDL backend is
 * the frozen reference and the Amiga adapter differs only in directory policy
 * and log sink. Keep the two in sync when the handle/close model changes.
 *
 * FSYS_fclose only marks its own slot; the shutdown path (TestCallZero)
 * calls Helper_FClose with the archive handle, so this file provides it and
 * the engine's FILE*-based twin is excluded from the Amiga link. TestCallZero
 * passes MK4_PTR(handle) (a wild pointer on Amiga), so the close ignores the
 * argument and closes every open entry in this table.
 */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "types.h"
#include "portable/log.h"

#define MK4_MAX_FILES 16
#define FSYS_STDIO_BUFFER (32u << 10) /* stdio buffer of filesys.dat */

static FILE *s_files[MK4_MAX_FILES];

static const char *basename_of(const char *path)
{
    const char *base = path;
    const char *p;

    for (p = path; *p != 0; p++) {
        if (*p == '\\' || *p == '/' || *p == ':')
            base = p + 1;
    }
    return base;
}

static FILE *open_case_insensitive(const char *name, const char *mode)
{
    char buf[512];
    size_t n;
    size_t i;
    FILE *f;

    n = strlen(name);
    if (n == 0 || n + 1u > sizeof buf)
        return 0;

    memcpy(buf, name, n + 1u);
    f = fopen(buf, mode);
    if (f != 0)
        return f;

    for (i = 0; i < n; i++)
        buf[i] = (char)toupper((unsigned char)buf[i]);
    f = fopen(buf, mode);
    if (f != 0)
        return f;

    for (i = 0; i < n; i++)
        buf[i] = (char)tolower((unsigned char)buf[i]);
    return fopen(buf, mode);
}

int Helper_FOpen(const char *path, const char *mode)
{
    FILE *f;
    int i;

    const char *name;

    (void)mode;
    if (path == 0)
        return 0;

    /* The NON_MATCHING AppInit_PreInstall twin passes hardcoded VAs for
     * "filesys.dat"/"rb"; in this image those VAs are empty/garbage. The
     * archive is the only Helper_FOpen caller, so use the real name/default
     * mode here rather than trusting the engine's path. */
    name = basename_of(path);
    if (*name == 0)
        name = "filesys.dat";

    {
        const char *m = "rb";

        /* The twin passes a garbage mode VA for the archive; accept only a
         * syntactically valid mode. */
        if (mode != 0 && (mode[0] == 'r' || mode[0] == 'w' || mode[0] == 'a') &&
            (mode[1] == 0 || mode[1] == 'b' || mode[1] == '+'))
            m = mode;
        f = open_case_insensitive(name, m);
    }
    if (f == 0) {
        MK4_LOG("Helper_FOpen: cannot open '%s'", name);
        return 0;
    }
    /* The archive is read in small pieces with seeks between them, and every
     * seek refills the whole buffer: 32 KB measured fastest on the PiStorm
     * (fread time 3.06 s default, 0.48 s at 32 KB, 1.27 s at 256 KB). */
    setvbuf(f, 0, _IOFBF, FSYS_STDIO_BUFFER);

    for (i = 1; i < MK4_MAX_FILES; i++) {
        if (s_files[i] == 0) {
            s_files[i] = f;
            return i;
        }
    }

    fclose(f);
    MK4_LOG("Helper_FOpen: handle table full");
    return 0;
}

int Helper_FRead(void *buf, unsigned size, unsigned count, int fh)
{
    if (buf == 0 || fh <= 0 || fh >= MK4_MAX_FILES || s_files[fh] == 0)
        return 0;
    return (int)fread(buf, (size_t)size, (size_t)count, s_files[fh]);
}

int Helper_FSeek(int fh, int offset, int whence)
{
    if (fh <= 0 || fh >= MK4_MAX_FILES || s_files[fh] == 0)
        return -1;
    return fseek(s_files[fh], (long)offset, whence);
}

void Helper_FClose(void *fp)
{
    int i;

    (void)fp;   /* TestCallZero passes MK4_PTR(handle), not a FILE* */
    for (i = 1; i < MK4_MAX_FILES; i++) {
        if (s_files[i] != 0) {
            fclose(s_files[i]);
            s_files[i] = 0;
        }
    }
}
