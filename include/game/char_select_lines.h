/* Character-select text lines: see src/game/char_select_lines.c. */
#ifndef MK4_GAME_CHAR_SELECT_LINES_H
#define MK4_GAME_CHAR_SELECT_LINES_H

/* Drop the text node of the line record `rec` (a VA). */
void CharSelectLineRelease(unsigned int rec);
/* Print one player's prompt ("Select Fighter", "Choose Character",
 * "WAITING" by state 0/1/2) into the shared text buffer 0x543450. */
void CharSelectPrompt(unsigned int state, unsigned int select,
                      unsigned int choose, unsigned int waiting);
/* Build the line's text node, keep its x in the record and hang it off the
 * controller. Returns the node. */
unsigned int CharSelectLineBuild(unsigned int rec, unsigned int text,
                                 unsigned int y);
/* Rebuild `lines` records of `table`; lines 3 and 4 carry the two players'
 * prompts (label VAs: select, choose, waiting). */
void CharSelectRebuildPlayers(unsigned int table, unsigned int lines,
                              const unsigned int p1[3], const unsigned int p2[3]);

#endif
