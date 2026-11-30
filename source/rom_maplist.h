#ifndef ROM_MAPLIST_H
#define ROM_MAPLIST_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_map.h"
#include "rom_script.h"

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

/* Row classes (stored in 3 bits). Trainers: PLAIN/STORY/GATED. People: PLAIN, OBJECT (story
 * object), TEMP (flag < 0x20), RESET (a map load script rewrites it). Items/Hidden: PLAIN. */
enum { ML_C_PLAIN = 0, ML_C_STORY = 1, ML_C_GATED = 2, ML_C_TEMP = 3, ML_C_RESET = 4, ML_C_OBJECT = 5, ML_CLASSES = 6 };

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
  uint8_t  pack;        /* list (bits 0-1), class (2-4), flag space (5-7, 0)  */
  uint8_t  shared;      /* other objects that carry this flag/id (saturates)  */
  uint8_t  spare;
} MlRow;

typedef struct { uint8_t group, num, section; } MlMap;       /* 3 bytes */

#define ML_ROW_LIST(r)  ((int)((r)->pack & 3u))
#define ML_ROW_CLASS(r) ((int)(((r)->pack >> 2) & 7u))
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
 * the first dialog, else "<place> person N" / "<place> story ball". `place` may be NULL. */
bool ml_row_name(const RomCtx* c, RomScriptWin* w, const MlRow* r, const char* place, bool trainers_ok, char* dst, int cap);

#endif /* ROM_MAPLIST_H */
