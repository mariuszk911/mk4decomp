/**
 * Amiga endian loader - core (WP2.1).
 *
 * Pure C, host-compilable. No MK4_ARENA / engine dependencies: later WPs call
 * the hook entry points from the engine seams, and this file owns the typed
 * conversions and per-handle streaming state.
 */
#include <string.h>

#include "endian_loader.h"

/* --- scalar reads ------------------------------------------------------- */
u16 MK4_ReadLE16(const void *p)
{
    const u8 *b = (const u8 *)p;

    return (u16)((u16)b[0] | ((u16)b[1] << 8));
}

u32 MK4_ReadLE32(const void *p)
{
    const u8 *b = (const u8 *)p;

    return ((u32)b[0]) | ((u32)b[1] << 8) |
           ((u32)b[2] << 16) | ((u32)b[3] << 24);
}

s16 MK4_ReadLES16(const void *p)
{
    return (s16)MK4_ReadLE16(p);
}

s32 MK4_ReadLES32(const void *p)
{
    return (s32)MK4_ReadLE32(p);
}

u16 MK4_ReadBE16(const void *p)
{
    const u8 *b = (const u8 *)p;

    return (u16)(((u16)b[0] << 8) | (u16)b[1]);
}

u32 MK4_ReadBE32(const void *p)
{
    const u8 *b = (const u8 *)p;

    return (((u32)b[0] << 24) | ((u32)b[1] << 16) |
            ((u32)b[2] << 8) | (u32)b[3]);
}

s16 MK4_ReadBES16(const void *p)
{
    return (s16)MK4_ReadBE16(p);
}

s32 MK4_ReadBES32(const void *p)
{
    return (s32)MK4_ReadBE32(p);
}

/* --- scalar writes ------------------------------------------------------ */
void MK4_WriteLE16(void *p, u16 v)
{
    u8 *b = (u8 *)p;

    b[0] = (u8)(v & 0xffu);
    b[1] = (u8)((v >> 8) & 0xffu);
}

void MK4_WriteLE32(void *p, u32 v)
{
    u8 *b = (u8 *)p;

    b[0] = (u8)(v & 0xffu);
    b[1] = (u8)((v >> 8) & 0xffu);
    b[2] = (u8)((v >> 16) & 0xffu);
    b[3] = (u8)((v >> 24) & 0xffu);
}

void MK4_WriteBE16(void *p, u16 v)
{
    u8 *b = (u8 *)p;

    b[0] = (u8)((v >> 8) & 0xffu);
    b[1] = (u8)(v & 0xffu);
}

void MK4_WriteBE32(void *p, u32 v)
{
    u8 *b = (u8 *)p;

    b[0] = (u8)((v >> 24) & 0xffu);
    b[1] = (u8)((v >> 16) & 0xffu);
    b[2] = (u8)((v >> 8) & 0xffu);
    b[3] = (u8)(v & 0xffu);
}

/* --- host-native -------------------------------------------------------- */
/* The host unit-test runner builds this file a second time with
 * MK4_TEST_FORCE_BE_HOST so the LE->BE conversion is exercised on an LE CI
 * host. The production build never defines it. */
#ifdef MK4_TEST_FORCE_BE_HOST
u16 MK4_ReadHost16(const void *p)
{
    return MK4_ReadBE16(p);
}

u32 MK4_ReadHost32(const void *p)
{
    return MK4_ReadBE32(p);
}

void MK4_WriteHost16(void *p, u16 v)
{
    MK4_WriteBE16(p, v);
}

void MK4_WriteHost32(void *p, u32 v)
{
    MK4_WriteBE32(p, v);
}
#else
u16 MK4_ReadHost16(const void *p)
{
    u16 v;

    memcpy(&v, p, sizeof v);
    return v;
}

u32 MK4_ReadHost32(const void *p)
{
    u32 v;

    memcpy(&v, p, sizeof v);
    return v;
}

void MK4_WriteHost16(void *p, u16 v)
{
    memcpy(p, &v, sizeof v);
}

void MK4_WriteHost32(void *p, u32 v)
{
    memcpy(p, &v, sizeof v);
}
#endif

/* --- value swaps -------------------------------------------------------- */
u16 MK4_Swap16(u16 v)
{
    return (u16)((v << 8) | (v >> 8));
}

u32 MK4_Swap32(u32 v)
{
    return (v << 24) | ((v << 8) & 0x00ff0000u) |
           ((v >> 8) & 0x0000ff00u) | (v >> 24);
}

/* --- in-place arrays ---------------------------------------------------- */
void MK4_LE16ArrayToHost(void *p, unsigned count)
{
    u8 *b = (u8 *)p;
    unsigned i;

    for (i = 0; i < count; i++) {
        u16 v = MK4_ReadLE16(b + i * 2u);

        MK4_WriteHost16(b + i * 2u, v);
    }
}

void MK4_LE32ArrayToHost(void *p, unsigned count)
{
    u8 *b = (u8 *)p;
    unsigned i;

    for (i = 0; i < count; i++) {
        u32 v = MK4_ReadLE32(b + i * 4u);

        MK4_WriteHost32(b + i * 4u, v);
    }
}

void MK4_BE16ArrayToHost(void *p, unsigned count)
{
    u8 *b = (u8 *)p;
    unsigned i;

    for (i = 0; i < count; i++) {
        u16 v = MK4_ReadBE16(b + i * 2u);

        MK4_WriteHost16(b + i * 2u, v);
    }
}

void MK4_BE32ArrayToHost(void *p, unsigned count)
{
    u8 *b = (u8 *)p;
    unsigned i;

    for (i = 0; i < count; i++) {
        u32 v = MK4_ReadBE32(b + i * 4u);

        MK4_WriteHost32(b + i * 4u, v);
    }
}

/* --- per-handle state --------------------------------------------------- */
static MK4BeHandle s_handles[MK4_BE_MAX_HANDLES];

void MK4_BE_Init(void)
{
    memset(s_handles, 0, sizeof s_handles);
}

MK4BeHandle *MK4_BE_GetHandle(int fh)
{
    if (fh < 0 || fh >= MK4_BE_MAX_HANDLES)
        return 0;
    return &s_handles[fh];
}

static char mk4_lower(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c + ('a' - 'A'));
    return c;
}

static int mk4_ext_is(const char *ext, const char *want)
{
    while (*want != 0) {
        if (mk4_lower(*ext) != *want)
            return 0;
        ext++;
        want++;
    }
    return *ext == 0;
}

MK4BeKind MK4_BE_KindFromName(const char *path)
{
    const char *ext = 0;
    const char *p;

    if (path == 0)
        return MK4_BE_KIND_UNKNOWN;

    for (p = path; *p != 0; p++) {
        if (*p == '.')
            ext = p + 1;
    }
    if (ext == 0)
        return MK4_BE_KIND_OTHER;

    if (mk4_ext_is(ext, "geo"))
        return MK4_BE_KIND_GEO;
    if (mk4_ext_is(ext, "tga"))
        return MK4_BE_KIND_TEXTURE;
    if (mk4_ext_is(ext, "esf"))
        return MK4_BE_KIND_ESF;
    if (mk4_ext_is(ext, "ap0"))
        return MK4_BE_KIND_AP0;
    if (mk4_ext_is(ext, "ap1"))
        return MK4_BE_KIND_AP1;
    if (mk4_ext_is(ext, "ecm"))
        return MK4_BE_KIND_ECM;
    return MK4_BE_KIND_OTHER;
}

void MK4_BE_NoteOpen(int fh, const char *path)
{
    MK4BeHandle *h = MK4_BE_GetHandle(fh);
    unsigned i;

    if (h == 0)
        return;

    /* FSYS reuses entry-index+1 handles and resets its own position on open;
     * mirror that so streaming never starts at a previous read's EOF. */
    h->entry_offset = 0;
    h->size = 0;
    h->pos = 0;
    h->kind = (u16)MK4_BE_KindFromName(path);
    h->name_len = 0;
    h->name[0] = 0;
    if (path == 0)
        return;

    for (i = 0; i + 1u < MK4_BE_NAME_MAX && path[i] != 0; i++) {
        h->name[i] = path[i];
        h->name_len = (u16)(i + 1u);
    }
    h->name[h->name_len] = 0;
}

void MK4_BE_NoteEntry(int fh, u32 entry_offset, u32 size)
{
    MK4BeHandle *h = MK4_BE_GetHandle(fh);

    if (h == 0)
        return;
    h->entry_offset = entry_offset;
    h->size = size;
}

static int name_is_font(const char *n)
{
    static const char want[] = "mk4font_.geo";
    const char *base = n;
    const char *p;
    unsigned i = 0;

    if (n == 0)
        return 0;
    for (p = n; *p != 0; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    while (base[i] != 0 && want[i] != 0) {
        char c = base[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        if (c != want[i])
            return 0;
        i++;
    }
    return base[i] == 0 && want[i] == 0;
}

void MK4_BE_AfterRead(int fh, void *buf, u32 bytes,
                      u32 entry_offset, u32 pos)
{
    MK4BeHandle *h = MK4_BE_GetHandle(fh);

    (void)buf;
    if (h == 0)
        return;

    h->entry_offset = entry_offset;
    h->pos = pos + bytes;

    /* GEO is loaded whole by FSYS_fload (pos 0, one read). Convert before the
     * loader walks it. A partial read leaves the buffer untouched and the
     * caller must not treat it as converted. */
    if (h->kind == (u16)MK4_BE_KIND_GEO && pos == 0u &&
        (h->size == 0u || bytes >= h->size)) {
        unsigned n = (h->size != 0u) ? h->size : bytes;

        /* On failure the buffer is still LE; zero it so the engine cannot
         * chase byte-swapped offsets. The GEO loader then sees an empty asset
         * instead of an out-of-bounds one. */
        if (!(name_is_font(h->name) ? MK4_BE_Font(buf, n)
                                    : MK4_BE_Geo(buf, n)))
            memset(buf, 0, n);
    } else if (h->kind == (u16)MK4_BE_KIND_TEXTURE) {
        /* menu.tga is read one 512-byte row at a time at file_pos >= 0x12;
         * a whole-file read goes through the header-aware path. */
        (void)MK4_BE_Texture(buf, bytes, pos);
    } else if (h->kind == (u16)MK4_BE_KIND_ESF) {
        /* Only the 8-byte header carries a typed value; PCM/ADPCM payload
         * bytes are left untouched. */
        (void)MK4_BE_Esf(buf, bytes, pos);
    } else if (h->kind == (u16)MK4_BE_KIND_AP0) {
        (void)MK4_BE_AnimAp0(buf, bytes, pos);
    } else if (h->kind == (u16)MK4_BE_KIND_AP1) {
        (void)MK4_BE_AnimAp1(buf, bytes, pos);
    }
    /* MK4_BE_KIND_ECM is intentionally unconverted for now; the ECM loader
     * is not on the portable boot path (see STATUS). */
}

/* --- asset-specific hooks: filled in by WP2.2a / WP2.7 ------------------ */
#define MK4_BE_DIR_RECORD 12u

void MK4_BE_ArchiveDir(void *dir, unsigned bytes)
{
    u8 *p = (u8 *)dir;
    unsigned n = bytes / MK4_BE_DIR_RECORD;

    if (p == 0)
        return;
    unsigned i;

    /* The directory is {u32 hash, u32 offset, u32 size} per record, LE on
     * disk. Convert up to the zero terminator; records past it are zeroed by
     * AppInit_PreInstall before the read and never consulted. */
    for (i = 0; i < n; i++) {
        u8 *e = p + i * MK4_BE_DIR_RECORD;
        u32 hash = MK4_ReadLE32(e);

        if (hash == 0u)
            break;

        MK4_WriteHost32(e, hash);
        MK4_WriteHost32(e + 4u, MK4_ReadLE32(e + 4u));
        MK4_WriteHost32(e + 8u, MK4_ReadLE32(e + 8u));
    }
}

