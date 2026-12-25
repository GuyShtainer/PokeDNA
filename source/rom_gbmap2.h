#ifndef ROM_GBMAP2_H
#define ROM_GBMAP2_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_shapescan.h"      /* brings gb_sprite_codec.h */
#include "gb_sprite_codec.h"   /* GbReadFn */
#include "rom_gbmap.h"         /* gbmap_block_of() -- reused verbatim, see design §1.8 */

/*
 * Gen-2 (Gold/Silver/Crystal) overworld MAP data, located BY SHAPE in the
 * user's own Game Boy Color cartridge dump -- BACKLOG #91 M1-G2
 * (docs/GB-MAP-DESIGN-G2.md, its "Grilling 2026-09-11" section, and
 * docs/briefs/map-g2-brief.md, which this file implements exactly).
 *
 * Gen 1 and Gen 2 share NO table, NO anchor and NO record shape -- this is a
 * new file, not an extension of rom_gbmap.c. Only the *structure* is
 * mirrored: fileoff(), rd()/rdg() bounds
 * wrappers, the fail_closed() contract.
 *
 * PokeDNA ships NO Nintendo map data -- every table here is a plain read of
 * the user's own ROM file, located structurally, never a hard-coded address.
 * (B569: for four known ROMs rom_gbjoin.c also carries where the anchoring code
 * sits, a checked hint with the scan as fallback; no save write rests on it
 * unless the whole file's sum matched.)
 * Three tables, each found by anchoring on the CODE that consumes it:
 *
 *   MapGroupPointers  GetAnyMapPointer's own opcode shape gives the table's
 *                     ADDRESS (it lives in the home bank, so address ==
 *                     file offset); GetAnyMapField's own shape (which calls
 *                     GetAnyMapPointer -- cross-checked by call target) gives
 *                     the table's BANK. Exactly 1 hit required for each, and
 *                     the two must cross-validate.
 *   Tilesets          LoadMapTileset's own opcode shape gives BOTH the
 *                     address and the bank in one anchor (extra structural
 *                     filter: the FA/11 operands must be WRAM). Exactly 1
 *                     hit required.
 *
 * Table lengths are DERIVED, never compiled in: MapGroupPointers is
 * self-delimiting (entry[0] - table_addr gives the group count, and
 * entry[n_groups] fails the in-window test); Tilesets rows are walked until
 * a row's reserved dw (offset 0x0B) is non-zero or its pointers/banks are
 * implausible.
 *
 * Pure C: no tonc, no FatFs, no GBA headers -- all I/O goes through the
 * caller's GbReadFn, so tests/host_romgbmap2_test.c runs this exact code on
 * the PC against roms/gb/{Gold,Crystal}.gbc.
 */

#define ROM_GBMAP2_SCRATCH_MIN 2048u

typedef struct {
  GbReadFn read;
  void*    ctx;
  uint32_t size;

  uint32_t groups_off;     /* MapGroupPointers, file offset      */
  uint8_t  groups_bank;
  uint16_t n_groups;       /* derived, see rom_gbmap2.c           */

  uint32_t tilesets_off;   /* Tilesets, file offset               */
  uint8_t  n_tilesets;     /* derived                             */

  /* P472-FX3B: the two tables the cross-map writer needs, located by shape in rgm2_open.
   * 0 = not located (rgm2_open still succeeds; the readers below then return false). */
  uint32_t scenes_off;     /* MapScenes: 4-byte rows (group, number, dw wram), $ff ends */
  uint32_t sprmove_off;    /* SpriteMovementData: 6-byte rows, row 0 start            */
  uint8_t  n_sprmove;      /* rows (GetSpriteMovementFunction's own bound)            */

  int ok;
} RomGbMap2;

/* One map, fully resolved (design §2.1/§2.2/§2.3). */
typedef struct {
  uint8_t  group, number;
  uint8_t  tileset_id, environment;
  uint8_t  tod_palette;    /* record byte 0x07 & 0x0F -- MUST be masked;
                             * the high nibble is a phone-service flag */
  uint8_t  border_block;
  uint8_t  height, width;  /* in blocks */
  uint32_t blocks_off;     /* file offset, height*width bytes */
  uint8_t  conn_mask;      /* bit0 E, bit1 W, bit2 S, bit3 N */
  uint8_t  nconn;
  struct { uint8_t group, number, width, len, y, x; } conn[4];   /* N,S,W,E source order */
} GbMap2Map;

typedef struct {
  uint32_t gfx_off;
  uint32_t meta_off;   /* blockset: 16 B/block */
  uint32_t coll_off;   /* collision: 4 B/block, unused by a read-only viewer */
  uint32_t pal_off;    /* PalMap: bare dw, no bank byte (see design §7.2) */
  uint32_t meta_len;   /* blockset size in bytes, derived from Coll-Meta */
} GbMap2Tileset;

/* Locate the 2 tables above (3 code anchors). `scratch`/`scratch_len`
 * (>= ROM_GBMAP2_SCRATCH_MIN) is used only during this call and may be
 * reused for anything else afterward. Returns g->ok; every g-> field is 0
 * on failure (fail-closed, same contract as rgm1_open()). */
bool rgm2_open(RomGbMap2* g, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len);

/* Resolve group/number's Map + MapAttributes + connections. false on any
 * bounds/structural failure (fails closed). */
/* How many maps a group holds: to the next group's list, or for the last group as many plausible maps as follow. */
uint32_t rgm2_group_maps(const RomGbMap2* g, uint8_t group);

bool rgm2_map(const RomGbMap2* g, uint8_t group, uint8_t number, GbMap2Map* out);

/* P472-FX3B: GetMapSceneID. The WRAM scene-variable address of the map (little endian
 * in out[2]), or 0000 when the map has no row (the game then leaves the pointer clear).
 * false only when the table was not located or a read fails. */
bool rgm2_scene_ptr(const RomGbMap2* g, uint8_t group, uint8_t number, uint8_t out[2]);

/* P472-FX3B: the SpriteMovementData row of movement id `mv` (an id past the table counts as
 * row 0, as GetSpriteMovementFunction does): facing, action, flags1, flags2, palette flags,
 * the five bytes CopySpriteMovementData copies. false when the table was not located. */
#define ROM_GBMAP2_SPRMOVE_LEN 5u
bool rgm2_sprite_move(const RomGbMap2* g, uint8_t mv, uint8_t out5[ROM_GBMAP2_SPRMOVE_LEN]);

/* Resolve tileset_id's tileset row. false on any bounds failure. */
bool rgm2_tileset(const RomGbMap2* g, uint8_t tileset_id, GbMap2Tileset* out);

/* P472-T1 (F12): is `block_id` of `ts` walkable for a player standing on its block*2
 * coordinate? Reads collision byte 0 (the NW tile) of the block's 4; the floor and grass
 * families ($00,$10,$14,$18,$1c) are walkable, everything else is not. false (and *out
 * false) when the read fails or block_id is not a block of this tileset. */
bool rgm2_block_walkable(const RomGbMap2* g, const GbMap2Tileset* ts, uint8_t block_id,
                          bool* out);

/*
 * ---------------------------------------------------------------- colour --
 * M1-G2 colour (BACKLOG #91, design doc §7): DAY palettes + roofs, located
 * by shape same as the map tables above. Two anchors:
 *   PalMap consumer   gives the PalMap's own hosting BANK (per-game,
 *                      Gold $02 / Crystal $13, stated nowhere in ROM data --
 *                      must be discovered, never hard-coded). Expect
 *                      EXACTLY 2 hits (two genuine call sites), both
 *                      resolving to the SAME bank -- the "exactly 1 hit"
 *                      rule the map anchors use does NOT apply here.
 *   env/palette idiom  a proximity-gated PAIR of idioms (neither alone is
 *                      unique) recovers EnvironmentColorsPointers (LD HL)
 *                      and TilesetBGPalette (LD DE) together. Exactly 1
 *                      combined hit. RoofPals sits ~60-70 bytes further
 *                      inside the SAME located routine -- no separate
 *                      search, just the second occurrence of the same
 *                      chained x8 idiom within the routine's own window.
 *
 * Fallback discipline: either anchor returning anything other than its
 * expected hit count means "this ROM does not match my model" -- the
 * caller's own job is to fall back to the fixed grey ramp for the WHOLE
 * screen, never to guess an address (rgm2_colour_open() simply returns
 * false, ok=0, every field zeroed, same fail-closed contract as rgm2_open).
 */
typedef struct {
  uint32_t env_ptrs_off;    /* EnvironmentColorsPointers, file offset       */
  uint32_t bg_pal_off;      /* TilesetBGPalette, file offset                */
  uint32_t roof_pals_off;   /* RoofPals, file offset                        */
  uint8_t  palmap_bank;     /* PalMap's own hosting bank (per-game)         */
  int      ok;
} RomGbMap2Colour;

bool rgm2_colour_open(RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                       uint8_t* scratch, uint32_t scratch_len);

/* PalMap's own nibble for a RAW tile id (one nibble per raw id, 2 ids/byte,
 * low nibble for even ids -- design §7.2). `pal_off` is the tileset's own
 * GbMap2Tileset.pal_off (a bare dw; dereferenced in `c`'s own palmap_bank).
 * `c` must have c->ok. */
bool rgm2_colour_nibble(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                         uint32_t pal_off, uint8_t raw_tile_id, uint8_t* out_nibble);

/* review-opus D3: the WHOLE PalMap for ALL 256 raw tile ids -- 128 B (one
 * nibble per id, 2 ids/byte) -- in a single read, so a caller can cache it
 * once at open instead of one SD read per painted cell. `out128` must be
 * >= 128 B. Same bank/offset rule as rgm2_colour_nibble(). */
bool rgm2_colour_palmap(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                         uint32_t pal_off, uint8_t out128[128]);

/* Resolve `palette_index` (0-7, a PalMap nibble already masked with & 0x07)
 * under `environment` (a Map record's own byte 0x02) into 4 RGB15 colours,
 * DAY only (design §7.1/§7.5/§7.8) -- already GBA-native, no conversion
 * (§7.3). Also returns the resolved bg_idx (the TilesetBGPalette row
 * index) so the caller can test it against PAL_BG_ROOF (6) for the roof
 * override. `c` must have c->ok. */
bool rgm2_colour_palette(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                          uint8_t environment, uint8_t palette_index,
                          uint16_t out4[4], uint8_t* out_bg_idx);

/* Roof colours (design §7.4): only when environment is TOWN(1)/ROUTE(2);
 * `group` is the map's own 1-based group id, indexed DIRECTLY (no
 * decrement). `LoadMapPals` (engine/gfx/color.asm) copies TWO RGB15 words (`ld bc, 4`)
 * into palette slot PAL_BG_ROOF (=6) -- out_day[0] becomes that slot's
 * COLOUR 1 and out_day[1] its COLOUR 2. They are the two colours of ONE
 * roof palette, not a morn/day pair: the routine's `cp NITE_F / jr c,
 * .morn_day` picks the entry's FIRST 4 bytes for morn AND day alike (the
 * last 4 are nite+dark). The caller must apply BOTH -- writing one value
 * into both colours was review-opus D2. Both zeroed on failure. */
bool rgm2_colour_roof(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                       uint8_t environment, uint8_t group, uint16_t out_day[2]);

/* ======================================================================
 * P472-X2: a map's EVENTS block (warps, coord events, bg events, object
 * events), read from the attributes' events pointer. GbMap2Map is NOT grown
 * (it sits in the map screen's frame); this is a separate caller-owned
 * struct. Layout walked: 2 header bytes, then count + 5 B warps, count +
 * 8 B coord events, count + 5 B bg events, count + 13 B object events.
 * Caps: every count is one byte in the game (wCurMap*EventCount), so 255
 * for warps/coord/bg; objects 15 (wMap1Object..wMap15Object; slot 0 is the
 * player). A count over its cap, or a list past the end of the ROM, is a
 * false return.
 * ====================================================================== */
#define ROM_GBMAP2_MAX_EVENTS  255u
#define ROM_GBMAP2_MAX_OBJECTS 15u
#define ROM_GBMAP2_WARP_LEN   5u
#define ROM_GBMAP2_COORD_LEN  8u
#define ROM_GBMAP2_BG_LEN     5u
#define ROM_GBMAP2_OBJ_LEN    13u
typedef struct {
  uint32_t events_off;                 /* file offset of the block         */
  uint32_t warps_off, coords_off, bgs_off, objs_off;   /* first element of each list */
  uint16_t obj_ptr;                    /* 0x4000 + (objs_off % 0x4000): wCurMapObjectEventsPointer */
  uint8_t  obj_bank;                   /* objs_off / 0x4000                */
  uint8_t  n_warps, n_coords, n_bgs, n_objs;
} GbMap2Events;

bool rgm2_events(const RomGbMap2* g, uint8_t group, uint8_t number, GbMap2Events* out);
/* Raw bytes of object event / bg event `i` (< its count). Warps and coord events
 * are addressed by warps_off / coords_off and their counts. */
bool rgm2_object_event(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t out13[ROM_GBMAP2_OBJ_LEN]);
bool rgm2_bg_event(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t out5[ROM_GBMAP2_BG_LEN]);


/* P472-M1 part B: the three save-flag readers behind the map lists. Byte layouts (numbers only, from the
 * decomp's object_event / bg_event / trainer / hiddenitem macros): an object event is 13 B -- byte 7's LOW
 * nibble is its type (0 script, 1 item ball, 2 trainer), bytes 9-10 the script pointer (little endian, in the
 * events' own bank), bytes 11-12 the object's event flag (0xFFFF = always shown); a bg event is 5 B -- byte 2
 * is its function (7 = hidden item), bytes 3-4 its script pointer; a hidden item's data is 3 B (flag lo, flag
 * hi, item) and a trainer header starts with its beaten flag (dw), then group and id. Every read is bounds
 * checked; false = not that kind, no flag, or unreadable (outputs zeroed). */
#define ROM_GBMAP2_TYPE_BALL    1u
#define ROM_GBMAP2_TYPE_TRAINER 2u
#define ROM_GBMAP2_BG_ITEM      7u
#define ROM_GBMAP2_NOFLAG       0xFFFFu
/* Object `i` is an item ball with its own flag: its item (script data byte 0) and the flag that hides it. */
bool rgm2_itemball(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t* item, uint16_t* flag);
/* Object `i` is a trainer: its beaten flag (the first dw of the trainer header its script pointer names). A trainer-typed
 * object whose script pointer is below 0x4000 (a home-bank routine, e.g. the Burned Tower rival) has no header: false. */
bool rgm2_trainer_flag(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint16_t* flag);
/* Same, also the trainer's group and id (header bytes 2 and 3). */
bool rgm2_trainer(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint16_t* flag, uint8_t* tgroup, uint8_t* tid);
/* Bg event `i` is a hidden item: its item and its found-it flag (read through the script pointer). */
bool rgm2_hidden_item(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t* item, uint16_t* flag);
/* Object `i`'s own event flag and type (any object; flag 0xFFFF when it always shows). */
bool rgm2_object_flag(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint16_t* flag, uint8_t* type);

/* ======================================================================
 * B509-L2: the engine-flag table and the daily gate walk (Gold/Silver/Crystal).
 *
 * `checkflag <index>` tests an ENGINE flag: the index names a 3-byte row (dw WRAM address, db mask) of the game's EngineFlags
 * table. The daily flags are the rows whose address is wDailyFlags1 / wDailyFlags1 + 1 (16 bits, cleared by the daily reset).
 * Neither the table nor wDailyFlags1 is compiled in: ONE windowed ROM pass finds (1) the reset code `ret nc; xor a; ld hl,
 * <wDailyFlags1>; ld [hli],a` (D0 AF 21 lo hi 22: the address) and (2) EngineFlagAction's `ld hl,<EngineFlags>; add hl,de x3;
 * ld e,[hl]; inc hl; ld d,[hl]; inc hl; ld c,[hl]` (21 lo hi 19 19 19 5E 23 56 23 4E: the table, in the code's own bank). Each must
 * hit EXACTLY once, and the table must hold wDailyFlags1's eight rows (address, masks 01..80 in order). Any miss -> ok = 0 (no
 * daily rows; the scan itself carries on).
 * ====================================================================== */
typedef struct {
  uint32_t tab_off;      /* file offset of EngineFlags */
  uint16_t daily_addr;   /* wDailyFlags1 (WRAM) */
  uint16_t n_rows;       /* rows of the table that look like engine flags (WRAM address, one-bit mask) */
  uint8_t  ok;
} GbEngineFlags;

/* Locates both (see above). `scratch` (>= ROM_GBMAP2_SCRATCH_MIN) is used only during the call. */
bool rgm2_engine_open(const RomGbMap2* g, uint8_t* scratch, uint32_t scratch_len, GbEngineFlags* e);

/* The daily bit (0..15: wDailyFlags1 bit 0..7, wDailyFlags2 bit 0..7) the engine flag `index` stands for; -1 when the index is not a
 * daily flag (or out of the table). */
int rgm2_engine_daily_bit(const RomGbMap2* g, const GbEngineFlags* e, uint16_t index);

/* Object `i` is a script object whose script, after any `faceplayer` / `opentext` / `closetext` / `writetext`, tests an engine
 * flag with `checkflag` and branches on it at once (`iftrue` / `iffalse`) -- and that flag is a daily one: *bit = its daily bit
 * (0..15). Only the FIRST conditional counts (a daily test further down a script is not looked for). `crystal` picks faceplayer's
 * opcode (Gold/Silver 0x6A, Crystal 0x6B). false = no such gate (or unreadable). */
bool rgm2_daily_gate(const RomGbMap2* g, const GbEngineFlags* e, const GbMap2Events* ev, uint8_t i, bool crystal, uint8_t* bit);
/* B514-F: object i's script is `fruittree N` (opcode 0x9A Gold/Silver, 0x9B Crystal; N 1..RGM2_FRUIT_TREES): *n = N. Else false, *n = 0. */
#define RGM2_FRUIT_TREES 30u
bool rgm2_fruit_tree(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, bool crystal, uint8_t* n);

/* ======================================================================
 * B509-L5: the one-time gift walk (Gold/Silver/Crystal).
 *
 * A giver's script tests an event flag (`checkevent F`), and on the side where F is CLEAR it gives something (`giveitem`,
 * `verbosegiveitem`, `givepoke`, `givepokemail`, `giveegg`) and sets F (`setevent F`). The walk follows every path from the object's
 * script (branches and `sjump`s, a fixed op budget, no recursion) and reports the first path that gave something and set a flag it had
 * seen clear. Anything on that path the walk cannot account for -- another flag set, a scene or variable write, a call or special, a
 * second give, an unknown opcode, the budget running out -- marks it `dirty`: the row is still listed, but A only explains it.
 * ====================================================================== */
enum { RGM2_GIFT_ITEM = 1, RGM2_GIFT_MON = 2, RGM2_GIFT_EGG = 3 };
typedef struct {
  uint16_t flag;    /* the event flag F (a key < 2048) */
  uint8_t  kind;    /* RGM2_GIFT_*; 0 = no gift */
  uint8_t  item;    /* the item id for an item gift; 0 when it cannot be resolved (verbosegiveitemvar) */
  uint8_t  dirty;   /* the path writes something besides F, or the walk lost it */
} GbGift;

/* Object `i` is a script object whose script gives a one-time gift. false = none (out zeroed). `crystal` picks the opcode numbering. */
bool rgm2_gift_walk(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, bool crystal, GbGift* out);

/* B533-B: object `i` is a script trainer (loadtrainer -> startbattle -> setevent F). *flag = F, tg and ti = the trainer pair, *story = 1 when the
 * script writes more state after F. false = refused (zeroed). */
bool rgm2_script_trainer(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, bool crystal, uint16_t* flag, uint8_t* tg, uint8_t* ti, uint8_t* story);

/* ---- B568: the open in two halves, so one gb_shapescan pass can serve several modules (rom_gbjoin.c) ----------------
 * jobs() fills the job records and points them at `h`; decide() reads the hits after the pass. */
#define RGM2_JOBS  6u
#define RGM2C_JOBS 3u
typedef struct { uint32_t a1[2], a2[8], a3[2], scene[2], spr_copy[2], spr_fn[2]; } Rgm2Hits;
typedef struct { uint32_t palmap[4], env1[128], env2[32]; } Rgm2cHits;
extern const GbShapeRule rgm2_rules[RGM2_JOBS];
extern const GbShapeRule rgm2c_rules[RGM2C_JOBS];
void rgm2_jobs(GbShapeJob* jobs, Rgm2Hits* h);
void rgm2c_jobs(GbShapeJob* jobs, Rgm2cHits* h);
bool rgm2_decide(RomGbMap2* g, const GbShapeJob* jobs);   /* g->read / ctx / size set by the caller, the rest zero */
bool rgm2c_decide(RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size, const GbShapeJob* jobs);

#endif /* ROM_GBMAP2_H */
