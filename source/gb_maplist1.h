#ifndef GB_MAPLIST1_H
#define GB_MAPLIST1_H

#include <stdint.h>
#include <stdbool.h>

#include "rom_gbmap.h"
#include "gb_rel1.h"
#include "obj_group.h"      /* OG_* People groups */
#include "rom_maplist.h"   /* MlRow, MlMap, ML_LIST_*, ML_C_*, ML_MASK_BYTES: Gen 3's own row types, reused as they are */

/*
 * P472-M2-A: the Gen-1 (Red / Blue / Yellow) whole-game map lists. Pure C (no tonc, no FatFs): every read goes
 * through rom_gbmap's GbReadFn, so tests/host_gbmaplist1_test.c runs this exact code on the PC. The twin of
 * gb_maplist2 (Gen 2): gbml1_scan walks every real map of the user's own ROM once and writes Gen 3's MlRow rows
 * (10 B) and MlMap table (3 B) into ONE caller buffer.
 *
 * Lists: Items (an item ball whose toggle entry is its hide flag), Hidden (hidden items and hidden coins), Trainers
 * (the trainer header's own beaten flag, located by rgm1x_trainer_flag; a trainer whose header does not locate
 * keeps a row with flag space GBML1_FS_UNKNOWN and flag 0: the screen shows "?" and never flips it), People (every
 * other object that has a toggle entry, and a trainer's own toggle too: a trainer that appears or disappears with
 * the story is also a person). Classes: all ML_C_PLAIN. Row fields: map = index in the map table (MlMap: group 0,
 * num = the map id); flag = the bit INSIDE its region; id = item id / (trainer class << 8 | trainer set) / 0;
 * idx = the object index (hidden: the entry's index in the map's hidden-event list); shared = how many OTHER rows
 * carry the same (region, flag).
 *
 * THE FLAG REGION rides in MlRow.pack bits 5-7 (ML_ROW_FS): GBML1_FS_EVENT 0 = GBF_EVENT_FLAGS (320 B, a trainer's
 * beaten bit), GBML1_FS_TOGGLE 1 = GBF_TOGGLE_OBJ_FLAGS (the toggle id), GBML1_FS_HIDDEN_ITEM 2 =
 * GBF_HIDDEN_ITEM_FLAGS, GBML1_FS_HIDDEN_COIN 3 = GBF_HIDDEN_COIN_FLAGS, GBML1_FS_UNKNOWN 7 = no flag located.
 *
 * Maps the scan skips: an id whose header does not parse, whose object block breaks the game's own caps, or that
 * points at the header of a lower id (the unused aliases; the warps of the real maps name the lowest id).
 *
 * Buffer layout (4-aligned, from gbml1_layout): rows | maps | lrows (u16 x rowcap) | idx (u16 x rowcap) | mask.
 * No heap, no statics.
 */
#define GBML1_MAX_MAPS   256u    /* map ids are one byte */
#define GBML1_PANEL_MIN_CAP 14700u  /* B533 C1: the smallest arena the Gen-1 map panel may lend; host-pinned for Red and Yellow, compile-pinned in pdna_gbmap.c */
#define GBML1_XMASK_BYTES   395u    /* B548-C: the Gen-1 lists' touched mask (3,160 bits: regions 0-6, badge base 3144 and gym base 3152 added); the panel carves it off the lent arena, so the layout gets MIN_CAP - this - GBML1_REL_BYTES */
/* B548-C: the related-flags scratch the glue carves from the same arena, just below the mask: the entries and the four dialog lines. */
typedef struct { GbRel1 e[GBREL1_CAP]; char line[GBREL1_LINES][GBREL1_LINE_LEN]; } G1lRel;
#define GBML1_REL_BYTES     384u
_Static_assert(sizeof(G1lRel) == GBML1_REL_BYTES, "B548-C: the related-flags scratch is 384 B (64 x 4 + 4 x 32)");
#define GBML1_MIN_ROWS   768u    /* the shared-flag tally borrows lrows+idx: 2 x 768 x 2 B >= GBML1_TALLY */
#define GBML1_FS_EVENT        0u
#define GBML1_FS_TOGGLE       1u
#define GBML1_FS_HIDDEN_ITEM  2u
#define GBML1_FS_HIDDEN_COIN  3u
#define GBML1_FS_STATE        4u   /* B548-B: GBF_G1_MAP_SCRIPTS byte: flag = byte index | value << 8 (a map-script trainer's win = the byte reaching value) */
#define GBML1_FS_BADGE        5u   /* B548-C: never a row's region; the related-flags walk's badge byte (GBREL1_BADGE) */
#define GBML1_FS_GYM          6u   /* B548-C: likewise wBeatGymFlags */
#define GBML1_FS_UNKNOWN      7u
/* B548-C1: a STATE row's byte against its flag (byte index | value << 8): 1 = beaten (byte == value), 0 = not beaten (byte 0),
 * -1 = mid-way (any other byte): the screen shows "?" and refuses the switch. */
int gbml1_state_read(uint16_t flag, uint8_t byte);
#define GBML1_FS_SHIFT        5u
#define ML_ROW_FS(r)   ((unsigned)(((r)->pack >> GBML1_FS_SHIFT) & 7u))
/* Flags per region: event 2560 bits, toggles 256, hidden items 112, hidden coins 16 (one counter byte each). */
#define GBML1_TALLY_EVENT   ROM_GBMAP1_EVENT_BITS
#define GBML1_TALLY_TOGGLE  256u
#define GBML1_TALLY (GBML1_TALLY_EVENT + GBML1_TALLY_TOGGLE + ROM_GBMAP1_HIDDEN_ITEMS_MAX + ROM_GBMAP1_HIDDEN_COINS_MAX)

typedef struct {
  MlRow*    rows;
  MlMap*    maps;
  uint16_t* lrows;       /* list position -> row index */
  uint16_t* idx;         /* the lists screen's index buffer */
  uint8_t*  mask;        /* ML_MASK_BYTES: the visit's touched flags */
  uint16_t  rowcap;
  uint16_t  mapcap;
  uint16_t  nrows, nmaps;
  uint16_t  flag_oob;    /* rows dropped: flag outside its region */
  uint8_t   laid;        /* set by gbml1_layout: lrows+idx hold >= GBML1_TALLY bytes, whatever rowcap a caller later lowers */
  uint8_t   gtab;        /* B509: People group table, OG_T_RB / OG_T_YELLOW + 1 (0 = gbml1_set_game not called: every person is OG_PEOPLE) */
  GbMsLoc   ms;          /* B548-B: wCurOpponent / togi / hide predef, located once per scan (ms.ok = 0: map-script trainers stay "?") */
  GbGive1   give;        /* B514-G1: GiveItem / GivePokemon / Predef + the toggle-predef mask; give.item == 0 = not searched yet (located lazily by gbml1_map_extras) */
} GbMl1;

/* Carves `buf` (cap bytes, 4-aligned) into the parts above and zeroes the mask. false = too small (< GBML1_MIN_ROWS rows). */
bool gbml1_layout(GbMl1* L, uint8_t* buf, uint32_t cap);

/* Scans the whole ROM into L. Returns the row count, or -1 when the rows overflowed (nothing past the cap is
 * written), the locators are not up (g->ok, x->ok) or L was not laid out by gbml1_layout. progress(done, total, ctx) runs after every
 * map id (may be NULL). A ROM whose hidden-object tables did not locate still scans: it simply has no Hidden rows and
 * every trainer row is unknown (x->hid_ok = 0). */
int gbml1_scan(const RomGbMap1* g, const RomGbMap1X* x, GbMl1* L, void (*progress)(int done, int total, void* ctx), void* pctx);

/* B509: picks the People group table (Yellow's sprite ids differ from Red/Blue's). Call after gbml1_layout, before gbml1_scan.
 * Every People row then carries its group (OG_*) in MlRow.spare; the other lists keep spare 0. A Gen-1 row's pack bits 5-7 stay
 * the flag region (ML_ROW_FS), so the group NEVER rides there. */
void gbml1_set_game(GbMl1* L, bool yellow);

/* B509-L2: Yellow's ROM has the 249-id map table (Red/Blue 248: rom_gbmap.h num_maps), the one structural tell the located tables give. */
bool gbml1_is_yellow(const RomGbMap1* g);

/* B509: the People group (OG_*) of a row: its spare byte (0 = OG_PEOPLE for any row that is not a People row). */
#define GBML1_ROW_GROUP(r) ((int)(r)->spare)

/* B509: rows of `list` in People group kind-1 (kind 0 = every row of the list; the MlFilter.kind numbering). Counts the
 * scanned rows only, never the this-map extras. */
int gbml1_count_kind(const GbMl1* L, int list, int kind);

/* B509-L2: "this map" extras (the Gen-1 twin of ml_map_extras): every object of map-table index `map_index` with NO toggle entry that is
 * neither a trainer nor a real item ball, as one People row each -- region GBML1_FS_UNKNOWN, flag 0, class FIXED, spare = its group --
 * written into the row TAIL rows[nrows ..] (header nrows untouched; rebuilt on every call). At most ML_EXTRAS_MAX or what is left of
 * the row capacity; *more (may be NULL) = how many were left out. Returns the number written. */
int gbml1_map_extras(const RomGbMap1* g, const RomGbMap1X* x, GbMl1* L, int map_index, int* more);

/* B514-G2: gift rows. A no-toggle non-trainer non-ball object whose script walks as a clean one-time gift (rgm1x_gift) becomes a GIFT
 * row (region GBML1_FS_EVENT, flag = the giver's EVENT_GOT_* bit) instead of the FIXED one. gbml1_gift_class: the ML_SW_* kind of a walk
 * (mon -> GIFT_MON; HM / key item / unresolved / toggle predefs run -> NO_GIFT; else GIFT_ONCE). gbml1_row_kind re-walks the row's
 * object and returns the kind (NO_GIFT unless the walk is clean and its flag equals the row's); GIFT class rows only. */
int gbml1_gift_class(const GbGift1* gf);
int gbml1_row_kind(const RomGbMap1* g, const RomGbMap1X* x, const GbMl1* L, const MlRow* r);

/* B548-C: the related flags of a Gen-1 STORY trainer row (Trainers list, event region, class STORY): what its win also writes.
 * Any other row, or a trainer the walk finds nothing for, or whose confirming write shares another STORY trainer's flag (the
 * Cinnabar quiz): *sum all 0 and true. false = refused (see rgm1x_related). buf >= 80 B (the caller's window), out >= cap entries. */
/* B548f2-F2: recompute *sum over the first n entries of e (the ones gbrel1_keep left), same rules as the walk; gift / item are kept. */
void gbml1_rel_resum(const GbMl1* L, const MlRow* r, const GbRel1* e, uint8_t n, GbRel1Sum* sum);
bool gbml1_row_related(const RomGbMap1* g, const RomGbMap1X* x, const GbMl1* L, const MlRow* r, uint8_t* buf, GbRel1* out, uint8_t cap, GbRel1Sum* sum);
/* B548-C: true for the one row Guy Q4 names: Oak's Lab rival (map number 40, event flag 35, EVENT_BATTLED_RIVAL_IN_OAKS_LAB):
 * it goes on win or lose, so the flag means "battled". NULL-safe (false). */
bool gbml1_row_battled(const GbMl1* L, const MlRow* r);

/* Rows in `list`. */
int gbml1_count(const GbMl1* L, int list);

/* Rows in `list` whose flag region is unknown (trainers). */
int gbml1_count_unknown(const GbMl1* L, int list);

#endif /* GB_MAPLIST1_H */
