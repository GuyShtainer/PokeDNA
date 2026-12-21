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
#define ML_TWIN_MAX 64                       /* B520: rows numbered per list (twin ords); above this every ord is 0 */

enum { MLF_C_WHITE = 0, MLF_C_GREEN, MLF_C_AMBER, MLF_C_RED, MLF_C_CYAN, MLF_C_GREY, MLF_COLORS };

/* The text cut to `w` glyphs: longer text keeps w-1 glyphs and a '.'; shorter text is copied; out is NUL-terminated within cap. */
void mlf_cut(char* out, int cap, const char* s, int w);
/* "< PEOPLE 4/8 >" (tab is 1-based); always <= MLF_COLS glyphs. */
void mlf_tabline(char* out, int cap, const char* name, int tab, int ntabs);
/* "THIS MAP 5 here" or "WHOLE GAME 1219". */
void mlf_head(char* out, int cap, bool this_map, int n);
/* The row: cell 0 blank (the view draws the dot or the cursor there), cells 1..9 the name cut and padded, cell 10 blank, cells 11..15
 * the five-letter state word padded. Exactly MLF_COLS glyphs. */
void mlf_row(char* out, int cap, const char* name, const char* word, int ord, int off);
/* B520: twin numbering and the sliding name. FNV-1a over name, 0x1F, place. */
uint32_t mlf_name_hash(const char* name, const char* place);
/* One 4-bit ord per row in nib (two rows per byte, low nibble first): 0 unique, 1..15 the place among equal hashes in list order
 * (saturating at 15). All zero when n > ML_TWIN_MAX or n > 2 * nibcap. */
void mlf_twin_ords(const uint32_t* h, int n, uint8_t* nib, int nibcap);
int mlf_twin_get(const uint8_t* nib, int k);
/* The window offset of a name of `len` glyphs in `field` cells at frame t: 0 when it fits, else ping-pong 0..len-field, a pause at each
 * end, one glyph per `step` frames; period 2*pause + 2*span*step. */
int mlf_slide_off(int len, int field, uint32_t t, int pause, int step);
/* The name cells: " N" suffix when ord > 0 (always the last cells), the name part gets field - strlen(suffix) cells. off < 0: static cut
 * with '.'; off >= 0: the window name[off..]. Returns the cells written (NUL-terminated within cap). */
int mlf_name_cells(char* out, int cap, const char* name, int ord, int field, int off);
/* The state word of a row as the panel shows it: `state` is the list's long word (PDNA_ML_S_*), `swkind` the row's ML_SW_* kind
 * (ml_sw_kind), -1 when unknown. Returns a word of at most 5 glyphs; *col gets its colour code. */
const char* mlf_state(int list, int swkind, const char* state, int* col);
/* The four detail lines under the rows and the colour of the last one (the amber "A=..." line). `can_edit` false: every A word reads
 * "A=read-only" on a row that would switch; explain-only rows keep "A=explain". `tree` (B513-R): a GIFT_DAILY row that is a Gen-2 fruit tree reads Fruit tree / picked today | has fruit. */
void mlf_detail(char out[4][MLF_LINE], int list, int swkind, const char* state, bool can_edit, bool tree, bool battled);

#endif
