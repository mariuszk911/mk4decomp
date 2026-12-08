/*
 * ECM video decoder test (make ecm-test).
 *
 * Decodes every one-second group of every .ECM file in the game directory
 * (default game/, or argv[1]) with the portable ECM_DecodeFrame /
 * ECM_DecodeFrame_Huffman, and checks that each one yields a whole MPC block
 * whose block codes are all valid. Three groups are also compared with the
 * output of the original x86 decoder (FNV-1a of the 360516 bytes, taken from
 * MK4.EXE's 0x4b1270 run under unicorn). Without the movie files the test
 * says so and passes.
 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine/ecm.h"

#define MPC_SIZE   360516u
#define EDL_OFFSET 0x2b18u

static unsigned char s_out[MPC_SIZE];

static const struct {
    const char *file;
    unsigned group;
    unsigned fnv;
} k_oracle[] = {
    { "M_MIDWAY.ECM", 0, 0x54aed993u },
    { "M_MIDWAY.ECM", 1, 0x52fe9f25u },
    { "M_INTRO.ECM", 20, 0x13ab2a59u },
};

static unsigned le32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static unsigned fnv1a(const unsigned char *p, unsigned n)
{
    unsigned h = 0x811c9dc5u;

    while (n--)
        h = (h ^ *p++) * 0x01000193u;
    return h;
}

static int ends_with_ecm(const char *name)
{
    size_t n = strlen(name);

    return n > 4 && (strcmp(name + n - 4, ".ECM") == 0 ||
                     strcmp(name + n - 4, ".ecm") == 0);
}

/* Returns the number of failed groups. */
static int test_file(const char *dir, const char *name, int *groups, int *oracle)
{
    char path[1024];
    FILE *f;
    long size;
    unsigned char *d;
    unsigned off = ECM_HEADER_SIZE, g;
    int bad = 0;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "rb");
    if (!f)
        return 1;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = malloc((size_t)size);
    if (!d || fread(d, 1, (size_t)size, f) != (size_t)size || le32(d) != ECM_MAGIC) {
        printf("%s: unreadable\n", name);
        fclose(f);
        free(d);
        return 1;
    }
    fclose(f);

    for (g = 0; g < 900 && le32(d + 8 + g * 4); g++) {
        unsigned gsize = le32(d + 8 + g * 4), i;
        int ok;

        if (off + gsize > (unsigned)size || gsize < EDL_OFFSET + 12u) {
            printf("%s group %u: out of the file\n", name, g);
            bad++;
            break;
        }
        memset(s_out, 0xee, sizeof s_out);
        ok = ECM_DecodeFrame(d + off + EDL_OFFSET, s_out) == (s32)MPC_SIZE &&
             memcmp(s_out, "MPC", 3) == 0;
        for (i = 0; ok && i < 15u * 4800u; i++) {
            unsigned v = s_out[0x204 + i * 2] | s_out[0x205 + i * 2] << 8;

            if (v >= 13500u && v < 65000u)
                ok = 0;
        }
        for (i = 0; ok && i < sizeof k_oracle / sizeof k_oracle[0]; i++)
            if (strcmp(k_oracle[i].file, name) == 0 && k_oracle[i].group == g) {
                ok = fnv1a(s_out, MPC_SIZE) == k_oracle[i].fnv;
                ++*oracle;
            }
        if (!ok) {
            printf("%s group %u: FAIL\n", name, g);
            bad++;
        }
        ++*groups;
        off += gsize;
    }
    free(d);
    return bad;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "game";
    DIR *dp = opendir(dir);
    struct dirent *e;
    int files = 0, groups = 0, oracle = 0, bad = 0;

    if (!dp) {
        printf("test_ecm: no %s/, skipped\n", dir);
        return 0;
    }
    while ((e = readdir(dp)) != NULL)
        if (ends_with_ecm(e->d_name)) {
            bad += test_file(dir, e->d_name, &groups, &oracle);
            files++;
        }
    closedir(dp);
    if (!files) {
        printf("test_ecm: no .ECM files in %s/, skipped\n", dir);
        return 0;
    }
    printf("test_ecm: %d files, %d groups, %d oracle groups, %d failed\n",
           files, groups, oracle, bad);
    if (bad || oracle != (int)(sizeof k_oracle / sizeof k_oracle[0])) {
        puts("test_ecm: FAIL");
        return 1;
    }
    puts("test_ecm: OK");
    return 0;
}
