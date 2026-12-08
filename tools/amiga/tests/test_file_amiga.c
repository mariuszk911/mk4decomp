/* WP1.3 host test: the engine's FSYS names are the original Windows asset
 * paths (c:\source\...), so Helper_FOpen must extract the basename and do a
 * case-insensitive lookup. The literal below is that asset-name form, not a
 * host filesystem path; the file itself is created in build/test/host. */

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void MK4_PlatformLog(const char *fmt, ...)
{
    (void)fmt;
}

int Helper_FOpen(const char *path, const char *mode);
int Helper_FRead(void *buf, unsigned size, unsigned count, int fh);
int Helper_FSeek(int fh, int offset, int whence);
void Helper_FClose(void *fp);

static void make_file(const char *name, const char *text)
{
    FILE *f = fopen(name, "wb");

    assert(f != 0);
    assert(fwrite(text, 1, strlen(text), f) == strlen(text));
    fclose(f);
}

int main(void)
{
    char buf[8];
    int fh;

    make_file("build/test/host/FILESYS.DAT", "ABC");
    make_file("build/test/host/UPPER.DAT", "U");
    make_file("build/test/host/lower.dat", "l");
    assert(chdir("build/test/host") == 0);

    fh = Helper_FOpen("C:\\GAME\\FILESYS.DAT", "rb");
    assert(fh > 0);

    memset(buf, 0, sizeof buf);
    assert(Helper_FRead(buf, 1, 3, fh) == 3);
    assert(memcmp(buf, "ABC", 3) == 0);

    assert(Helper_FSeek(fh, 1, SEEK_SET) == 0);
    assert(Helper_FRead(buf, 1, 1, fh) == 1);
    assert(buf[0] == 'B');

    /* Case-insensitive lookup for a case-sensitive filesystem. */
    fh = Helper_FOpen("upper.dat", "rb");
    assert(fh > 0);
    assert(Helper_FRead(buf, 1, 1, fh) == 1);
    assert(buf[0] == 'U');

    /* Lower-case retry: the on-disk name is lower.dat, the request upper. */
    fh = Helper_FOpen("LOWER.DAT", "rb");
    assert(fh > 0);
    assert(Helper_FRead(buf, 1, 1, fh) == 1);
    assert(buf[0] == 'l');

    /* Empty/edge basenames fall back to the archive name. */
    assert(Helper_FOpen("", "rb") > 0);
    assert(Helper_FOpen("C:\\GAME\\", "rb") > 0);
    assert(Helper_FOpen("dir/", "rb") > 0);

    assert(Helper_FOpen("no_such_file.xyz", "rb") == 0);
    assert(Helper_FRead(buf, 1, 1, 0) == 0);
    assert(Helper_FSeek(0, 0, SEEK_SET) == -1);

    /* Exhaust the 15-entry table; the 16th open fails and closes its file. */
    Helper_FClose(0);
    {
        char name[32];
        int opened = 0;
        int i;

        for (i = 0; i < 16; i++) {
            sprintf(name, "slot%02d.dat", i);
            make_file(name, "x");
            if (Helper_FOpen(name, "rb") > 0)
                opened++;
        }
        assert(opened == 15);
    }

    /* Helper_FClose ignores its argument (TestCallZero passes MK4_PTR). */
    Helper_FClose((void *)0xdeadbeef);
    assert(Helper_FRead(buf, 1, 1, 1) == 0);
    return 0;
}
