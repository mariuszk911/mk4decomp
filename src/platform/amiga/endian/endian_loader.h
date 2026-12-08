/**
 * Amiga endian loader - core helpers and per-handle state (WP2.1).
 *
 * The original assets are little-endian PC files. On m68k "host" is
 * big-endian, so every typed read of original data goes through these
 * helpers. All of them work on unaligned byte pointers; never cast a byte
 * buffer to u16 or u32 pointers.
 *
 * The loader converts chunks to the HOST representation. On m68k that is BE;
 * on the host unit-test build it is LE. Tests therefore assert that reading a
 * converted buffer with the Host reader returns the original integer, which
 * is the endian-independent contract.
 */
#ifndef MK4_AMIGA_ENDIAN_LOADER_H
#define MK4_AMIGA_ENDIAN_LOADER_H

#include "types.h"

/* --- scalar reads/writes (explicit byte order, unaligned-safe) ---------- */
u16 MK4_ReadLE16(const void *p);
u32 MK4_ReadLE32(const void *p);
s16 MK4_ReadLES16(const void *p);
s32 MK4_ReadLES32(const void *p);

u16 MK4_ReadBE16(const void *p);
u32 MK4_ReadBE32(const void *p);
s16 MK4_ReadBES16(const void *p);
s32 MK4_ReadBES32(const void *p);

void MK4_WriteLE16(void *p, u16 v);
void MK4_WriteLE32(void *p, u32 v);
void MK4_WriteBE16(void *p, u16 v);
void MK4_WriteBE32(void *p, u32 v);

/* --- host-native reads/writes (m68k = BE, host test = LE) --------------- */
u16 MK4_ReadHost16(const void *p);
u32 MK4_ReadHost32(const void *p);
void MK4_WriteHost16(void *p, u16 v);
void MK4_WriteHost32(void *p, u32 v);

/* --- value swaps -------------------------------------------------------- */
u16 MK4_Swap16(u16 v);
u32 MK4_Swap32(u32 v);

/* --- in-place array conversion (LE/BE -> host) -------------------------- */
void MK4_LE16ArrayToHost(void *p, unsigned count);
void MK4_LE32ArrayToHost(void *p, unsigned count);
void MK4_BE16ArrayToHost(void *p, unsigned count);
void MK4_BE32ArrayToHost(void *p, unsigned count);

/* --- asset classification ----------------------------------------------- */
typedef enum {
    MK4_BE_KIND_UNKNOWN = 0,
    MK4_BE_KIND_GEO,
    MK4_BE_KIND_TEXTURE,
    MK4_BE_KIND_ESF,
    MK4_BE_KIND_AP0,
    MK4_BE_KIND_AP1,
    MK4_BE_KIND_ECM,
    MK4_BE_KIND_OTHER
} MK4BeKind;

/* FSYS handles are entry-index + 1; the directory has room for 1024. */
#define MK4_BE_MAX_HANDLES 1025
#define MK4_BE_NAME_MAX 64

typedef struct MK4BeHandle {
    u32 entry_offset;               /* archive byte offset of the entry */
    u32 size;                       /* entry size in bytes, 0 if unknown */
    u32 pos;                        /* next byte position inside the file */
    u16 kind;                       /* MK4BeKind */
    u16 name_len;
    char name[MK4_BE_NAME_MAX];     /* normalized path, NUL-terminated */
} MK4BeHandle;

void MK4_BE_Init(void);
MK4BeHandle *MK4_BE_GetHandle(int fh);
MK4BeKind MK4_BE_KindFromName(const char *path);

/* --- hook API (implemented by later WPs, no-ops until then) ------------- */
void MK4_BE_NoteOpen(int fh, const char *path);                    /* WP2.8b */
void MK4_BE_NoteEntry(int fh, u32 entry_offset, u32 size);         /* WP2.8b */
void MK4_BE_AfterRead(int fh, void *buf, u32 bytes,
                      u32 entry_offset, u32 pos);                  /* WP2.8b */
void MK4_BE_ArchiveDir(void *dir, unsigned bytes);                 /* WP2.2a */
int  MK4_BE_Geo(void *buf, unsigned bytes);                        /* WP2.3 */
int  MK4_BE_Font(void *buf, unsigned bytes);                       /* WP3.6 font sheet */
int  MK4_BE_Texture(void *buf, unsigned bytes, unsigned file_pos);  /* WP2.4 */
int  MK4_BE_Esf(void *buf, unsigned bytes, unsigned file_pos);      /* WP2.5 */
int  MK4_BE_AnimAp0(void *buf, unsigned bytes, unsigned file_pos);  /* WP2.6 */
int  MK4_BE_AnimAp1(void *buf, unsigned bytes, unsigned file_pos);  /* WP2.6 */
int  MK4_BE_Arena(void *image, unsigned size);                     /* WP2.7 */

#endif /* MK4_AMIGA_ENDIAN_LOADER_H */
