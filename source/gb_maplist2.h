#ifndef GB_MAPLIST2_H
#define GB_MAPLIST2_H

#include <stdint.h>
#include <stdbool.h>

#include "obj_group.h"      /* OG_* People groups */
#include "rom_gbmap2.h"
#include "rom_maplist.h"   /* MlRow, MlMap, ML_LIST_*, ML_C_*, ML_MASK_BYTES: Gen 3's own row types, reused as they are */

/*
 * P472-M1 part B: the Gen-2 (Gold/Silver/Crystal) whole-game map lists. Pure C (no tonc, no FatFs): every read
 * goes through rom_gbmap2's GbReadFn, so tests/host_gbmaplist2_test.c runs this exact code on the PC.
 *
 * gbml2_scan walks every group/map of the user's own ROM once and writes Gen 3's MlRow rows (10 B) and MlMap
 * table (3 B) into ONE caller buffer; the lists screens then run Gen 3's ml_filter / ml_state_word / ml_sw_kind
 * on them unchanged. Lists: Items (item balls with their own flag), Hidden items (bg events of the item kind),
 * Trainers (the trainer header's beaten flag), People (object events with a hide flag that are not balls or
 * trainers). Classes: items, hidden, trainers and people are all ML_C_PLAIN (people: the "story flag" warning
 * asks before every switch). Row fields: map = index in the map table; flag = the save flag; id = item / (trainer
 * group << 8 | trainer id) / 0; idx = the object (bg event) index; shared = how many OTHER rows carry the flag.
 *
 * Buffer layout (4-aligned, from gbml2_layout): rows | maps | lrows (u16 x GBML2_LIST_CAP) | idx (u16 x GBML2_LIST_CAP) | mask.
 * No heap, no statics.
 */
#define GBML2_MAX_MAPS  400u    /* Crystal holds 388 */
#define GBML2_FLAGS     2048    /* the Gen-2 event-flag region: 256 B x 8 */
/* B509-L2 (review B1): a row's `flag` is a KEY. 0..2047 = a bit of the event-flag region; 2048..2063 = bit (key - 2048) of the daily
 * region (wDailyFlags1 + wDailyFlags2, 16 bits, GBF_DAILY_FLAGS_G2). The visit's mask, the shared tally, the flip log and the panel's
 * export all run over GBML2_KEYS, never GBML2_FLAGS: a daily key past 2047 would otherwise be silently dropped. */
#define GBML2_DAILY_BASE 2048
#define GBML2_DAILY_BITS 16
/* B514-F: 2064..2095 = bit (key - 2064) of wFruitTreeFlags (GBF_FRUIT_TREES_G2; trees 1..30 use bits 0..29). A fruit key reads "picked"
 * only while the tree bit AND wDailyFlags1 bit 4 are both set (the game's day-reset marker); see gb_mlkeys.h. */
#define GBML2_FRUIT_BASE (GBML2_DAILY_BASE + GBML2_DAILY_BITS)
#define GBML2_FRUIT_BITS 32
#define GBML2_KEYS       (GBML2_FRUIT_BASE + GBML2_FRUIT_BITS)
#define GBML2_LIST_CAP      640u    /* B533 C1: one filtered list (lrows) and the pick index (idx); the biggest list is 404 (Crystal People) */
#define GBML2_PANEL_MIN_CAP 15600u  /* B533 C1: the smallest arena the map panel may lend; host-pinned for Gold and Crystal */
#define GBML2_MIN_ROWS   524u   /* the shared tally borrows lrows+idx (4 B per row) and needs GBML2_KEYS bytes */
/* M3, MEASURED 2026-12-10: Gold's daily region is at save offset 0x27D0 (mGBA: WRAM 0xD968 poked, saved in game, the .sav changed 0x27D0).
 * 1 = a Gold/Silver DAILY row flips like Crystal's; set 0 and it only explains and refuses to flip (see gb_mlkeys.h). */
#define GBML2_GS_DAILY_MEASURED 1
/* B514-F, MEASURED 2026-12-14 (tools/b514f_fruit_measure.py): wFruitTreeFlags is at save offset 0x27D9 (Gold) / 0x27B5 (Crystal): 1 = a fruit
 * key flips; 0 = the fruit rows only explain and refuse to flip. */
#define GBML2_FRUIT_MEASURED 1

typedef struct {
  MlRow*    rows;
  MlMap*    maps;
  uint16_t* lrows;       /* list position -> row index */
  uint16_t* idx;         /* the lists screen's index buffer */
  uint8_t*  mask;        /* ML_MASK_BYTES: the visit's touched flags */
  uint16_t  rowcap;
  uint16_t  lcap;        /* B533 C1: capacity of lrows and idx (GBML2_LIST_CAP) */
  uint16_t  mapcap;
  uint16_t  nrows, nmaps;
  uint16_t  flag_oob;    /* rows dropped: flag >= GBML2_FLAGS */
  GbEngineFlags eng;     /* B509-L2: the engine-flag table + wDailyFlags1 (eng.ok = 0: no DAILY rows) */
  bool      crystal;     /* B509-L2: set by gbml2_set_game (faceplayer's opcode differs) */
  uint8_t   gtab;        /* B509: People group table, OG_T_GS / OG_T_CRYSTAL + 1 (0 = gbml2_set_game not called: every person is OG_PEOPLE) */
} GbMl2;

/* Carves `buf` (cap bytes, 4-aligned) into the parts above and zeroes the mask. false = too small (< GBML2_MIN_ROWS rows). */
bool gbml2_layout(GbMl2* L, uint8_t* buf, uint32_t cap);

/* B509: picks the People group table (Gold/Silver and Crystal number their sprites differently). Call after gbml2_layout, before
 * gbml2_scan. Every People row then carries its group (OG_*) in MlRow.spare; the other lists keep spare 0. */
void gbml2_set_game(GbMl2* L, bool crystal);

/* B509: the People group (OG_*) of a row: its spare byte. */
#define GBML2_ROW_GROUP(r) ((int)(r)->spare)

/* B509: rows of `list` in People group kind-1 (kind 0 = every row of the list; the MlFilter.kind numbering). Scanned rows only. */
int gbml2_count_kind(const GbMl2* L, int list, int kind);

/* Scans the whole ROM into L. Returns the row count, or -1 when the rows or the map table overflowed (nothing past
 * the caps is written) or the group table cannot be read. progress(done, total, ctx) runs after every map (may be NULL). */
int gbml2_scan(const RomGbMap2* g, GbMl2* L, void (*progress)(int done, int total, void* ctx), void* pctx);

/* B509-L2: "this map" extras (the Gen-2 twin of ml_map_extras): every object of map-table index `map_index` with NO hide flag, that is
 * neither an item ball nor a trainer and is not a daily-gated one (those are whole-game GIFT rows already), as one People row
 * each -- flag ML_FIXED_FLAG, class FIXED, spare = its group -- written into the row TAIL rows[nrows ..] (header nrows untouched;
 * rebuilt on every call). At most ML_EXTRAS_MAX, or what is left of the row capacity; *more (may be NULL) = how many were left out.
 * B509-L5: an object whose script gives a one-time gift (rgm2_gift_walk: checkevent F -> give -> setevent F) gets a GIFT row on the
 * event key F instead -- in place of its FIXED row, or (an object with a hide flag, which already has its scanned row) as a second row.
 * Returns the number written. */
int gbml2_map_extras(const RomGbMap2* g, GbMl2* L, int map_index, int* more);

/* B509-L5: the class table of a one-time gift: GIFT_ONCE (an item, amber CAUTION), GIFT_MON (a Pokemon or egg, red CAUTION, two
 * confirms) or NO_GIFT (explain only: a path that writes more than F, an unresolved item, a KEY-pocket item, an HM). Pure. */
int gbml2_gift_class(const GbGift* gf, bool crystal);

/* B509-L5: what A does on a GIFT row of this list. A daily key (>= GBML2_FLAGS) answers GIFT_DAILY. A one-time key walks the object's
 * script AGAIN (nothing is stored per row) and must find the row's own flag, then gbml2_gift_class; anything else is NO_GIFT. The flip
 * calls this too, so a switch never runs on a stale answer. Rows of other classes: NO_GIFT. */
int gbml2_row_kind(const RomGbMap2* g, const GbMl2* L, const MlRow* r);

/* B509-L2: the visit mask's set keys (< GBML2_KEYS, daily ones included) into out[0..cap); returns how many are set (> cap: the
 * caller commits at once instead). */
int gbml2_mask_export(const uint8_t* mask, uint16_t* out, int cap);

/* Rows in `list`. */
int gbml2_count(const GbMl2* L, int list);

/* How many maps the ROM holds (the same walk the scan makes; no events read). 0 when unreadable. */
int gbml2_map_total(const RomGbMap2* g);

#endif /* GB_MAPLIST2_H */
