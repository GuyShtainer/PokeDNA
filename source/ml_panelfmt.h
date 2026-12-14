#ifndef ML_PANELFMT_H
#define ML_PANELFMT_H
/*
 * ml_panelfmt: the A2 see-through panel's text (B509-L3). Pure C (stdint/stdbool/string/stdio-free): the panel is 16 eight-pixel
 * cells wide, every helper writes at most PDNA_A2_COLS glyphs plus the NUL and never reads or writes past its buffer. The colours are
 * codes (MLF_C_*); the view maps them to RGB (Gen 3: a palette bank and an ink; the Game Boy bitmap: tte_set_ink).
 */
#include <stdint.h>
#include <stdbool.h>

#define MLF_COLS   16
#define MLF_LINE   (MLF_COLS + 1)

enum { MLF_C_WHITE = 0, MLF_C_GREEN, MLF_C_AMBER, MLF_C_RED, MLF_C_CYAN, MLF_C_GREY, MLF_COLORS };

/* The text cut to `w` glyphs: longer text keeps w-1 glyphs and a '.'; shorter text is copied; out is NUL-terminated within cap. */
void mlf_cut(char* out, int cap, const char* s, int w);
/* "< PEOPLE 4/8 >" (tab is 1-based); always <= MLF_COLS glyphs. */
void mlf_tabline(char* out, int cap, const char* name, int tab, int ntabs);
/* "THIS MAP 5 here" or "WHOLE GAME 1219". */
void mlf_head(char* out, int cap, bool this_map, int n);
/* The row: cell 0 blank (the view draws the dot or the cursor there), cells 1..9 the name cut and padded, cell 10 blank, cells 11..15
 * the five-letter state word padded. Exactly MLF_COLS glyphs. */
void mlf_row(char* out, int cap, const char* name, const char* word);
/* The state word of a row as the panel shows it: `state` is the list's long word (PDNA_ML_S_*), `swkind` the row's ML_SW_* kind
 * (ml_sw_kind), -1 when unknown. Returns a word of at most 5 glyphs; *col gets its colour code. */
const char* mlf_state(int list, int swkind, const char* state, int* col);
/* The four detail lines under the rows and the colour of the last one (the amber "A=..." line). `can_edit` false: every A word reads
 * "A=read-only" on a row that would switch; explain-only rows keep "A=explain". `tree` (B513-R): a GIFT_DAILY row that is a Gen-2 fruit tree reads Fruit tree / picked today | has fruit. */
void mlf_detail(char out[4][MLF_LINE], int list, int swkind, const char* state, bool can_edit, bool tree);

#endif
