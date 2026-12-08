/**
 * Auto-split from misc_matchesG.c
 */
#ifdef NON_MATCHING
/**
 * CopyByteUntilNull (0x004265a0): portable twin.
 *
 * Packs a string kept as one dword per character (the form the screens build
 * it in, e.g. Screen_BestKombatants' ".  OWF" row at 0x535d70) into a plain
 * byte string for the text-object builder:
 *   source      = g_currentNodeIdx (0x542044), a dword index (VA >> 2)
 *   destination = g_xformEntityIdx (0x542048), a dword index; bytes are
 *                 written from its VA on, one per source cell
 * Each cell's character is its low byte. The cell whose dword is 0 is copied
 * too (as the terminating NUL) and ends the copy; the x86 tests the whole
 * dword, not the copied byte.
 *
 * The x86 reads the character with `mov dl, byte [cell]`, which only gives
 * the low byte on a little-endian machine. Here it is taken by value
 * (cell & 0xff), so the result is the same on m68k. Before this twin the
 * Amiga ran the lifted copy, read the high byte (0) of every cell and
 * produced an empty string; the glyph allocator 0x49ce60 then took the whole
 * spare chain for it (count 0 never matches its running count), which drew
 * one row of junk glyphs and left none for the rest of the screen.
 */
#include "portable/mem_model.h"

#define g_currentNodeIdx  (*MK4_VA(unsigned int, 0x542044u))  /* source */
#define g_xformEntityIdx  (*MK4_VA(unsigned int, 0x542048u))  /* destination */

void CopyByteUntilNull(void)
{
    const unsigned int *cell = MK4_NODE(unsigned int, g_currentNodeIdx);
    unsigned char *out = MK4_NODE(unsigned char, g_xformEntityIdx);
    unsigned int ch;

    do {
        ch = *cell++;
        *out++ = (unsigned char)(ch & 0xffu);
    } while (ch != 0);
}

#else
#include "engine/scenegraph.h"
#include "game/tick.h"

extern unsigned int g_baseSel;
extern unsigned int g_currentNodeIdx;

/* @addr 0x004265a0 (41b): copy/set 4-stride
 *   mov     eax, [g_xformEntityIdx]
 *   mov     edx, [g_currentNodeIdx]
 *   lea     ecx, [eax*4 + 0]
 *   lea     eax, [edx*4 + 0]
 * .loop:
 *   mov     dl, [eax]
 *   add     eax, 4
 *   mov     [ecx], dl
 *   inc     ecx
 *   mov     edx, [eax - 4]   ; just to set ZF? actually it's mov edx, [eax+0xfc]
 *   test    edx, edx
 *   jne     .loop
 *   ret
 *
 * Wait actually: 8b 50 fc = mov edx, [eax-4]. Let me re-decode:
 * Body: a1 482054 00 8b15 442054 00 8d0c85 00000000 8d0495 00000000 8a10 83c004 8811 41 8b50fc 85d2 75f1 c3
 * 5+6+7+7+2+3+2+1+3+2+2+1 = 41 ✓
 */
void CopyByteUntilNull(void) {
    __asm {
        mov     eax, dword ptr [g_xformEntityIdx]
        mov     edx, dword ptr [g_currentNodeIdx]
        lea     ecx, [eax*4 + 0]
        lea     eax, [edx*4 + 0]
        mov     dl, byte ptr [eax]
        add     eax, 4
        mov     byte ptr [ecx], dl
        inc     ecx
        mov     edx, dword ptr [eax - 4]
        test    edx, edx
        _emit   75h
        _emit   0f1h
        }
}
#endif /* NON_MATCHING */
