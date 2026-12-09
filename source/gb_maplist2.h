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
 * Buffer layout (4-aligned, from gbml2_layout): rows | maps | lrows (u16 x rowcap) | idx (u16 x rowcap) | mask.
 * No heap, no statics.
 */
#define GBML2_MAX_MAPS  400u    /* Crystal holds 388 */
#define GBML2_FLAGS     2048    /* the Gen-2 event-flag region: 256 B x 8 */

typedef struct {
  MlRow*    rows;
  MlMap*    maps;
  uint16_t* lrows;       /* list position -> row index */
  uint16_t* idx;         /* the lists screen's index buffer */
  uint8_t*  mask;        /* ML_MASK_BYTES: the visit's touched flags */
  uint16_t  rowcap;
  uint16_t  mapcap;
  uint16_t  nrows, nmaps;
  uint16_t  flag_oob;    /* rows dropped: flag >= GBML2_FLAGS */
  uint8_t   gtab;        /* B509: People group table, OG_T_GS / OG_T_CRYSTAL + 1 (0 = gbml2_set_game not called: every person is OG_PEOPLE) */
} GbMl2;

/* Carves `buf` (cap bytes, 4-aligned) into the parts above and zeroes the mask. false = too small (< 512 rows). */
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

/* Rows in `list`. */
int gbml2_count(const GbMl2* L, int list);

/* How many maps the ROM holds (the same walk the scan makes; no events read). 0 when unreadable. */
int gbml2_map_total(const RomGbMap2* g);

#endif /* GB_MAPLIST2_H */
