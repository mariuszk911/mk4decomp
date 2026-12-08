#ifdef NON_MATCHING
/**
 * Character-select screen text lines (portable build only).
 *
 * The select screens (1-on-1 0x4a8970, team 0x4a7f50, CPU battles toggle
 * 0x4a5160) rebuild their text lines from tables of 36-byte records each
 * time something changes. The matching build keeps the original bytes of
 * those three functions; their portable twins are thin and share these
 * steps.
 */
#include "portable/mem_model.h"
#include "game/char_select_lines.h"

extern void MStackPush2ChainLLInsert(void);
extern int  Helper_Sprintf(char *buf, const char *fmt, ...);
extern void GuardedSetupCallTailJmp(unsigned int textVA, unsigned int y);

/* A line record. */
#define REC_SLOT(r)   (*MK4_VA(signed char, (r)))            /* controller slot */
#define REC_TEXT(r)   (*MK4_VA(unsigned int, (r) + 0x04))    /* text VA */
#define REC_X(r)      (*MK4_VA(unsigned int, (r) + 0x08))    /* x, saved back */
#define REC_Y(r)      (*MK4_VA(unsigned int, (r) + 0x0c))
#define REC_COLOR(r)  (*MK4_VA(unsigned int, (r) + 0x10))    /* -> node +0x5c */

#define CUR_NODE      (*MK4_VA(unsigned int, 0x542044u))
#define CONTROLLER    (*MK4_VA(unsigned int, 0x542060u))

static unsigned int line_slot(unsigned int rec)
{
    return CONTROLLER + (int)REC_SLOT(rec);
}

void CharSelectLineRelease(unsigned int rec)
{
    CUR_NODE = *MK4_NODE(unsigned int, line_slot(rec));
    MStackPush2ChainLLInsert();
}

void CharSelectPrompt(unsigned int state, unsigned int select,
                      unsigned int choose, unsigned int waiting)
{
    unsigned int label;

    if (state == 0)
        label = select;
    else if (state == 1)
        label = choose;
    else if (state == 2)
        label = waiting;
    else
        return;
    Helper_Sprintf((char *)MK4_VA(char, 0x543450u),
                   (const char *)MK4_VA(char, label));
}

unsigned int CharSelectLineBuild(unsigned int rec, unsigned int text,
                                 unsigned int y)
{
    *MK4_VA(unsigned int, 0x54206cu) = y;
    CUR_NODE = text;
    GuardedSetupCallTailJmp(text, y);
    MK4_NODE_AT(unsigned int, CUR_NODE, 0x5c) = REC_COLOR(rec);
    REC_X(rec) = MK4_NODE_AT(unsigned int, CUR_NODE, 0x54);
    *MK4_VA(unsigned int, 0x542070u) = (unsigned int)(int)REC_SLOT(rec);
    *MK4_NODE(unsigned int, line_slot(rec)) = CUR_NODE;
    return CUR_NODE;
}

void CharSelectRebuildPlayers(unsigned int table, unsigned int lines,
                              const unsigned int p1[3], const unsigned int p2[3])
{
    unsigned int i;

    for (i = 0; i < lines; i++) {
        unsigned int rec = table + i * 36u;
        unsigned int node;

        CharSelectLineRelease(rec);
        if (i == 3)
            CharSelectPrompt(*MK4_VA(unsigned int, 0x543440u), p1[0], p1[1], p1[2]);
        else if (i == 4)
            CharSelectPrompt(*MK4_VA(unsigned int, 0x5433c4u), p2[0], p2[1], p2[2]);
        node = CharSelectLineBuild(rec, REC_TEXT(rec), REC_Y(rec));
        MK4_NODE_AT(unsigned int, node, 0x54) = REC_X(rec);
        MK4_NODE_AT(unsigned int, node, 0x58) = REC_Y(rec);
    }
}
#endif /* NON_MATCHING */
