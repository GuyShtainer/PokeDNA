#ifndef ROM_MAPLIST_H
#define ROM_MAPLIST_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_map.h"
#include "rom_script.h"
#include "pdna_maplist.h"   /* MlFilter (a pure header: stdint/stdbool only) */
#include "gen3_flags.h"     /* PkGame (ml_mask_rollback) */
#include "pdna_layout.h"     /* B548f4: ml_people_line reads the dialog words (macros only) */
#include "obj_group.h"      /* OG_* (the People groups, pack bits 5-7) */

/*
 * Whole-game map lists (MAP-LISTS-DESIGN 2.1-2.5, 3). Pure C: <stdint.h>, <stdbool.h>,
 * <string.h>, rom_map.h, rom_script.h, rom_trainer.h and data_tables.h only; no tonc, no FatFs.
 *
 * The scanner walks every map of the user's own ROM once and writes four lists (Items, Hidden
 * items, Trainers, People) into ONE caller-supplied buffer (the borrowed browser buffer on the
 * cart, 19,440 B). The buffer is laid out in 4-aligned parts; ml_layout() gives the offsets.
 * No heap, no statics: everything lives in `buf`.
 */

/* After-battle walk mode for the trainer class (see rom_script_trainer_after). 0 = stop at the
 * first goto_if/call_if. 1 (decided 2026-11-30) = keep walking the straight path AND every taken
 * goto_if/call_if target (up to 8): a trainer whose after-battle script changes persistent story state
 * (flag >= 0x20, a story var, a give) down ANY branch is story. Temp flags 0x00-0x1F reset on map load
 * and do not count. */
#define ML_AFTER_THROUGH_COND 1

/* MlHeader.pad bit 0: rom_trainer_table_ok() verdict, taken once per scan. */
#define ML_HDR_TRAINERS_OK 1u

#define ML_MAGIC 0x314C4D50u        /* 'PML1' little-endian */

enum { ML_LIST_ITEMS = 0, ML_LIST_HIDDEN = 1, ML_LIST_TRAINERS = 2, ML_LIST_PEOPLE = 3, ML_LISTS = 4 };

/* Row classes (stored in 3 bits, all eight used). Trainers: PLAIN/STORY/GATED. People: PLAIN, OBJECT (story
 * object), TEMP (flag < 0x20), RESET (a map load script rewrites it), GIFT (B509: a person whose gift is locked by a
 * flag; daily when ml_is_daily(kind, flag), else one-time; the row's flag is that lock), FIXED (B509: an object with no
 * hide flag, always there; its flag is ML_FIXED_FLAG and A only explains). Items/Hidden: PLAIN. */
enum { ML_C_PLAIN = 0, ML_C_STORY = 1, ML_C_GATED = 2, ML_C_TEMP = 3, ML_C_RESET = 4, ML_C_OBJECT = 5, ML_C_GIFT = 6, ML_C_FIXED = 7,
       ML_CLASSES = 8 };
/* A FIXED row's flag: beyond every save-flag count, so pk_flag_get/set and map_flag_toggle ignore it (B2). */
#define ML_FIXED_FLAG 0xFFFFu

/* 24-byte header at offset 0 of the buffer. */
typedef struct {
  uint32_t magic;       /* ML_MAGIC                                           */
  char     code[4];     /* ROM game code                                      */
  uint32_t rom_size;
  uint8_t  rev, pad;    /* pad: ML_HDR_TRAINERS_OK bit                        */
  uint16_t gen;         /* the caller's generation counter (scan leaves 0)    */
  uint16_t scans;       /* scan count (1 after the first scan)                */
  uint16_t nrows;
  uint32_t used;        /* bytes of the buffer the scan used                  */
} MlHeader;

/* 10-byte row. People rows: id + spare = 24-bit ROM offset of the dialog text (0 = none).
 * Hidden rows: spare = quantity. Trainer rows: flag = 0x500 + id. */
typedef struct {
  uint16_t map;         /* index into the map table                           */
  uint16_t flag;
  uint16_t id;          /* item id / trainer id / low 16 bits of the text offset */
  uint8_t  idx;         /* object index (or background-event index)           */
  uint8_t  pack;        /* list (bits 0-1), class (2-4), People group OG_* (5-7; Gen 3 only) */
  uint8_t  shared;      /* other objects that carry this flag/id (saturates)  */
  uint8_t  spare;
} MlRow;

typedef struct { uint8_t group, num, section; } MlMap;       /* 3 bytes */

#define ML_ROW_LIST(r)  ((int)((r)->pack & 3u))
#define ML_ROW_CLASS(r) ((int)(((r)->pack >> 2) & 7u))
#define ML_ROW_GROUP(r) ((int)(((r)->pack >> 5) & 7u))
#define ML_ROW_TEXT(r)  ((uint32_t)(r)->id | ((uint32_t)(r)->spare << 16))

/* Part offsets inside the buffer (every one 4-aligned) and the bytes needed. */
typedef struct {
  uint32_t off_fastseek, off_window, off_touched, off_hidden_pool;
  uint32_t off_overlay;            /* scan overlay: events ptrs, reset bitmap, flag-seen, trainer-seen */
  uint32_t off_events, off_reset, off_fseen, off_tseen;
  uint32_t off_rows, off_maps;
  uint32_t total;
  uint16_t rowcap, nmaps;
} MlLayout;

#define ML_BORROW_BYTES 19440u

/* Fills *out for this ROM and returns the bytes needed (0 for an unknown ROM). */
uint32_t ml_layout(const RomCtx* c, MlLayout* out);

/* Scan counters (the skip counters of §2.1), for the host pins and the log. */
typedef struct {
  uint16_t maps;             /* maps in the table                                    */
  uint16_t dup_maps;         /* events pointer already seen                          */
  uint16_t secret_maps;      /* RSE map section 0x56                                 */
  uint16_t secret_objs;      /* objects in those maps                                */
  uint16_t decor;            /* objects with a decoration-range flag                 */
  uint16_t clones;           /* kind != 0                                            */
  uint16_t ball_noflag;
  uint16_t ball_script0;
  uint16_t dropped_types;    /* RSE battle types 9-12 refs                           */
  uint16_t dropped_ids;      /* trainer ids >= the trainer count                     */
  uint16_t flag_oob;         /* flags >= the save's flag count (dropped)             */
  uint16_t trainer_refs;     /* refs kept, per object and id (before collapsing)     */
  uint16_t raw_refs;         /* refs the walker returned, every object, unfiltered   */
  uint16_t people_objs;      /* raw People objects (one dialog lookup each)          */
  uint16_t people_text;      /* People rows that got a dialog line                   */
  uint16_t daily_objs;       /* flag-0 objects whose first conditional is a daily checkflag (B509) */
  uint16_t story_unknown;    /* after-battle path unreadable (class falls to GATED)  */
  uint16_t story_cond;       /* plain trainers whose after path stopped at a conditional */
  uint16_t shared_rows[ML_LISTS];   /* rows that carry +N                            */
} MlStats;

/* Scans the whole ROM into buf (cap bytes, 4-aligned). Returns the row count, or -1 for
 * "List full" (cap < the layout's total, or the rows overflowed; nothing past `cap` is ever written).
 * Ownership: the scan clears the header, the scan overlay and the script WINDOW only. The fastseek
 * part (the caller arms the ROM handle on it) and the touched mask + hidden pool (staged edits, e.g.
 * "Restore item ball") belong to the BORROWER, who zeroes the fastseek part before arming and the
 * touched mask + pool ONCE when it takes the buffer; a scan never wipes them.
 * progress(done, total, ctx) is called after every map; it may be NULL. */
int ml_scan(const RomCtx* c, uint8_t* buf, uint32_t cap,
            void (*progress)(int done, int total, void* ctx), void* pctx);
/* Same, also filling *st (may be NULL). */
int ml_scan_stats(const RomCtx* c, uint8_t* buf, uint32_t cap, MlStats* st,
                  void (*progress)(int done, int total, void* ctx), void* pctx);

/* Accessors over a scanned buffer. */
const MlHeader* ml_header(const uint8_t* buf);
const MlRow*    ml_rows(const RomCtx* c, const uint8_t* buf, int* n);
const MlMap*    ml_maps(const RomCtx* c, const uint8_t* buf, int* n);
/* The table shape-check verdict the scan stored (false before any scan). Pass it to the two name
 * functions below: false makes ml_row_name print "Trainer N" and ml_search_trainers return -1. */
bool            ml_trainers_ok(const uint8_t* buf);
int             ml_counts(const RomCtx* c, const uint8_t* buf, int list, int cls);

/* The script window the scan shares with the paint (the borrow's window part). */
RomScriptWin*   ml_window(const RomCtx* c, uint8_t* buf);

/* Trainer name search: one streamed pass over the trainer table. Sets bit `id` of `bitmap`
 * ((count+7)/8 bytes, zeroed here) for every trainer whose class + name contains `text`
 * (case-insensitive). Returns the number of matches, or -1 when the table cannot be read or
 * `trainers_ok` (ml_trainers_ok) is false. */
int ml_search_trainers(const RomCtx* c, RomScriptWin* w, const char* text, uint8_t* bitmap, bool trainers_ok);

/* Row label. Items/Hidden: the item name ("COINS" for item 0, " xN" when N > 1); Trainers:
 * "CLASS NAME" ("Trainer N" when `trainers_ok` is false: the table failed its shape check); People: the first line of
 * the first dialog, else "<place> person N" / "<place> story ball". `place` may be NULL.
 * B513-N: `m` is the row's map (NULL = no role lookup). On a retail ROM a People row first names its role (obj_role.h: the
 * gift giver's story name, else the role of its graphics id; invisible objects and story balls skip it). */
bool ml_row_name(const RomCtx* c, RomScriptWin* w, const MlMap* m, const MlRow* r, const char* place, bool trainers_ok, char* dst, int cap);
/* B513-N: the graphics id and invisibility of a People row's object (retail name path); false when the event cannot be read. */
bool ml_row_gfx(const RomCtx* c, const MlMap* m, const MlRow* r, uint8_t* gfx, bool* invisible);

/* ---- the filter (S5b, MAP-LISTS-DESIGN 4 "Filter menu"): MlFilter's four numbers mean, per list ---- */
enum { ML_SHOW_ALL = 0, ML_SHOW_OPEN = 1, ML_SHOW_DONE = 2 };   /* on the ground / ready / shown ; picked up / beaten / hidden */
enum { ML_TYPE_ALL = 0, ML_TYPE_ITEMS = 1, ML_TYPE_BALLS = 2, ML_TYPE_BERRIES = 3, ML_TYPE_TMHM = 4,
       ML_TYPE_KEY = 5, ML_TYPE_OTHER = 6, ML_TYPES = 7 };       /* Items / Hidden: pk_item_pocket; COINS (item 0) = Other */
enum { ML_OPT_ALL = 0, ML_OPT_1 = 1, ML_OPT_2 = 2, ML_OPT_3 = 3 };
/* Trainers opt: 1 plain, 2 story, 3 gated.  People opt: 1 switchable (plain, story object), 2 fixed (temp, reset). */
enum { ML_WHERE_GAME = 0, ML_WHERE_MAP = 1 };

/* MlFilter.kind (pdna_maplist.h): 0 = every group; n >= 1 = only People rows of group OG_* (n - 1). Other lists ignore it. */
enum { ML_KIND_ANY = 0, ML_KIND_PEOPLE = 1, ML_KIND_POKEMON = 2, ML_KIND_TREES = 3, ML_KIND_DOLLS = 4, ML_KIND_OTHER = 5, ML_KINDS = 6 };

/* What ml_filter asks of the caller: a row's save flag. */
typedef struct { bool (*flag)(void* ctx, uint16_t flag); void* ctx; } MlFilterEnv;

/* Writes into out[0..cap) the indices (into `rows`) of every row of `list` that passes `f`, in table order, and
 * returns how many passed (capped at cap). `this_map` = the map-table index of the map the player is on (for
 * Where: this map; -1 = none). No ROM access, no name search (the name search is the op's second pass). */
int ml_filter(const MlRow* rows, int nrows, int list, const MlFilter* f, int this_map,
              const MlFilterEnv* env, uint16_t* out, int cap);

/* How many rows of `list` are in People group kind-1 (kind 0 = every row of the list). Pure. */
int ml_count_kind(const MlRow* rows, int nrows, int list, int kind);

/* Row state word (PDNA_ML_S_*): here/taken, ready/beaten/story gate, shown/hidden/temp/game resets.
 * `flag_set` = the row's save flag is set. */
const char* ml_state_word(int list, int cls, bool flag_set);

/* Case-insensitive substring test (the lists' name search); an empty needle matches. */
bool ml_ci_contains(const char* hay, const char* needle);

/* Bounded copy of a row name into name[ncap] ("!" first when `mark`); never writes past ncap, always terminates. */
void ml_fit_name(char* name, int ncap, const char* nb, bool mark);

/* The see-through panel's text (P450-S5c). The panel is ML_PANEL_COLS 8-px cells wide; every helper writes exactly
 * that many characters plus the NUL (cap must be >= ML_PANEL_COLS + 1, else out is emptied), pads with spaces and
 * cuts with a trailing '~'. Pure: no ROM, no GBA headers. */
#define ML_PANEL_COLS 14
#define ML_PANEL_NAME 12
/* B548f4: lines 2 and 3 of the STORY FLAG (People) dialog. `done` = the row already reads hidden, so the switch shows the person: the
 * old words. Not done = the switch would hide a person a script may still move: say so. Gen 1, 2 and 3 all take `done` from
 * the row's state word (ml_state_word, "hidden" with an optional " +N" tail). */
static inline const char* ml_people_line(bool done, int line) {
  if (line == 2) return done ? PDNA_ML_DLG_PEOPLE_2 : PDNA_ML_DLG_PEOPLE_2H;
  return done ? PDNA_ML_DLG_PEOPLE_3 : PDNA_ML_DLG_PEOPLE_3H;
}
/* true when a state word means "this one is done": taken, beaten or hidden (also with a " +N" tail). */
bool ml_state_marked(const char* state);
/* A list row: the name cut/padded to ML_PANEL_NAME, a space (or `cursor` when non-zero), then '*' when the state is marked, else ' '. */
/* In-place UTF-8 -> ASCII for sys8Font (e-acute -> e, other multi-byte letter -> one '?'); never grows the string. */
void ml_ascii_fold(char* s);
void ml_panel_line(char* out, int cap, const char* name, const char* state, char cursor);
/* Line 0: the map name cut so "name x,y" fills the panel (the coordinates are never cut). */
void ml_panel_head(char* out, int cap, const char* place, int x, int y);
/* Line 1: the list title and "shown/total", the title cut when the numbers are wide. */
void ml_panel_title(char* out, int cap, const char* title, int shown, int total);

/* The list overlay (S5b): once the scan is done, the overlay part of the borrow is free. It holds two u16 arrays of
 * ml_list_cap() entries each (list position -> row, pick_rows_ex's index buffer) from off_events, and the trainer
 * search bitmap at off_tseen (ml_search_trainers' (count+7)/8 bytes fit before off_rows). */
int ml_list_cap(const MlLayout* L);

/* Where a row's event stands on its map: the object's x/y, or the hidden item's bg event x/y. One bracketed ROM read. */
bool ml_row_xy(const RomCtx* c, const MlMap* m, const MlRow* r, int* x, int* y);

/* ---- P450-S6: the touched mask (MAP-LISTS-DESIGN 5). One bit per save flag in the borrow's touched part (300 B, 2,400
 * flags). A set bit means "this flag differs from the visit's start (or from the last stage)": a switch XORs it, so a
 * switch and its undo cancel and a net-zero visit leaves an all-zero mask. Pure C, host-tested. ---- */
#define ML_MASK_BYTES 300u
#define ML_MASK_BITS  2400
/* XORs bit `flag`; false (nothing touched) when flag is outside 0..ML_MASK_BITS-1. */
bool ml_mask_flip(uint8_t* mask, int flag);
/* true when any bit is set. */
bool ml_mask_any(const uint8_t* mask);
/* Puts every flag whose bit is set back (flips it in `sb1`); returns how many it flipped. Does not clear the mask. */
int  ml_mask_rollback(const uint8_t* mask, uint8_t* sb1, PkGame game);
/* Zeroes the mask. */
void ml_mask_clear(uint8_t* mask);

/* What A on a row does (MAP-LISTS-DESIGN 2.2 table): switch freely, switch behind a warning (which one), or explain why not.
 * B509 renumbering: the kinds below ML_SW_EXPLAIN_FROM do something (A flips the row's flag); the kinds from it up only
 * explain. GIFT_DAILY resets today's lock; GIFT_ONCE / GIFT_MON (L4, one-time gifts) are CAUTION kinds. */
enum { ML_SW_FREE = 0, ML_SW_WARN_PEOPLE = 1, ML_SW_WARN_OBJECT = 2, ML_SW_WARN_TRAINER_READY = 3, ML_SW_WARN_TRAINER_BEATEN = 4,
       ML_SW_GIFT_DAILY = 5, ML_SW_GIFT_ONCE = 6, ML_SW_GIFT_MON = 7,
       ML_SW_EXPLAIN_FROM = 8,
       ML_SW_NO_TEMP = 8, ML_SW_NO_RESET = 9, ML_SW_NO_GATE = 10, ML_SW_FIXED = 11, ML_SW_NO_GIFT = 12 };
/* `flag_set` = the row's flag is set now (beaten): a story trainer's warning depends on the direction. Unknown class: refuse.
 * A GIFT row answers GIFT_DAILY (L1 builds daily rows only; the one-time kinds come from L4's rom_gift_class); FIXED answers
 * ML_SW_FIXED (explain only). */
int ml_sw_kind(int list, int cls, bool flag_set);

/* ---- B509: daily gifts and this map's extras ---- */
/* true iff `flag` is in the game's daily-flag range (the ClearDailyFlags range): Emerald 0x920-0x95F, Ruby/Sapphire 0x8C0-0x8FF;
 * FireRed/LeafGreen have none. */
bool ml_is_daily(RomKind kind, unsigned flag);

/* The People group table that fits a ROM kind (OG_T_*), -1 for an unknown kind. */
int ml_group_table(RomKind kind);

/* "This map" extras: every object of map-table index `map_index` that has NO hide flag and is neither an item ball nor a trainer,
 * as one People row each, written into the row TAIL of the scanned buffer (rows[nrows ..], cap ML_EXTRAS_MAX or what is left of the
 * borrow's row capacity). An object whose script's first conditional is a daily checkflag gives the GIFT row (flag = that daily flag, the
 * same map/idx as the whole-game row, so a caller drops a row it already has by (map, idx)); every other object a FIXED row (flag
 * ML_FIXED_FLAG, class FIXED). Returns how many rows were written; *more (may be NULL) = how many were left out for want of room.
 * The rows are rebuilt on every call (the previous extras are overwritten); the header's nrows is untouched. */
#define ML_EXTRAS_MAX 64
int ml_map_extras(const RomCtx* c, uint8_t* buf, int map_index, int* more);

#endif /* ROM_MAPLIST_H */
