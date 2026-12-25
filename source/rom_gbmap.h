#ifndef ROM_GBMAP_H
#define ROM_GBMAP_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_shapescan.h"      /* brings gb_sprite_codec.h */
#include "gb_sprite_codec.h"   /* GbReadFn */

/*
 * Gen-1 (Red/Blue/Yellow) overworld MAP data, located BY SHAPE in the user's
 * own Game Boy cartridge dump -- BACKLOG #91 M1 (docs/GB-MAP-DESIGN.md +
 * its "Grilling 2026-09-10" section, whose 3 corrections this module
 * implements, NOT the design doc's original tables):
 *
 *   1. The Gen-1 map header is NOT a fixed 12 bytes ending in the Object
 *      pointer. It is a 10-byte PARTIAL header (tileset id, height, width,
 *      Blocks ptr, TextPointers ptr, Script ptr, connections bitmask) --
 *      the bitmask is the header's own LAST fixed field -- followed by
 *      popcount(bitmask) 11-byte connection records (N, S, W, E order),
 *      followed LAST by the 2-byte Object pointer (`end_map_header`
 *      appends it AFTER every `connection` line in the source .asm).
 *      A parser that reads the Object pointer at a fixed offset 0x0A
 *      misparses every map with >=1 connection (most outdoor maps).
 *   2. (Gen 2 offsets -- not this module's concern; M1 is Gen 1 only.)
 *   3. (Gen 2 connection width -- not this module's concern.)
 *
 * PokeDNA ships NO Nintendo map data -- every table here is a plain read of
 * the user's own ROM file, located structurally, never a hard-coded address
 * (the same posture rom_map.c/rom_gbui.c already carry). For four known ROMs
 * rom_gbjoin.c also carries the places where that code sits (B569): a checked
 * hint, the scan is the fallback, and no save write rests on such a place
 * unless the whole file's sum matched. Three tables, each
 * found by anchoring on the CODE that consumes it (never a blind data scan):
 *
 *   MapHeaderBanks   SwitchToMapRomBank's own opcode shape:
 *                    `E5 C5 4F 06 00 3E bb CD ll hh 21 lo hi 09`
 *                    (push hl/push bc/ld c,a/ld b,0/ld a,BANK(MapHeaderBanks)/
 *                    call BankswitchHome/ld hl,MapHeaderBanks/add hl,bc) --
 *                    `bb` is the table's own bank, `lo hi` its address; the
 *                    `CD ll hh` (BankswitchHome's call target) is a WILDCARD,
 *                    so this anchor needs no externally-known routine
 *                    address. IDENTICAL shape in Red and Yellow (verified:
 *                    exactly 1 hit in each, landing on the decomp's own
 *                    MapHeaderBanks symbol byte-for-byte).
 *   MapHeaderPointers LoadMapHeader's own `BIT 7,B / RET NZ` (CB 78 C0),
 *                    unique in both ROMs. Red's very next byte is `21 lo hi`
 *                    (LD HL, MapHeaderPointers -- home bank, addr < 0x4000,
 *                    used directly). Yellow's is `CD lo hi` (CALL
 *                    GetMapHeaderPointer, a bank-switched indirection --
 *                    MapHeaderPointers lives in bank 0x3F on Yellow, not
 *                    bank 0): the call target is followed for up to 48
 *                    bytes looking for `LD A,bank / .. / CALL` (`3E bb ..
 *                    CD`) then the first `LD HL,imm16` (`21 lo hi`) after
 *                    it, giving (bank, addr) the same way the direct case
 *                    gives addr alone (bank 0 implied).
 *   Tilesets         LoadTilesetHeader's own `LD E,A / LD HL,Tilesets`
 *                    (5F 21 lo hi), filtered to the ONE candidate (out of
 *                    dozens of raw `5F 21` hits) followed by one-or-more
 *                    `ADD HL,DE` (19) then `LD DE,imm16` (11 lo hi) whose
 *                    operand is a plausible WRAM address (0xC000-0xDFFF,
 *                    wTilesetBank) -- this structural filter is what makes
 *                    the anchor unique, not the raw 2-byte prefix alone.
 *
 * Whichever bank a table's own code anchor is found in tells that code's
 * (and therefore the table's, since nothing bankswitches between the anchor
 * and reading the operand) bank: bank = anchor_file_offset / 0x4000, so the
 * table's own address operand resolves via fileoff(bank, addr) exactly the
 * way rom_gbui.c's own fileoff() does.
 *
 * Once these 3 tables are located, everything else (a map's own header,
 * blockset, tile graphics) is reached by following ALREADY-VALIDATED
 * pointers -- no further code anchors needed, same "no independent locate
 * needed" posture the design's own table lists for the blockset/tile-gfx
 * rows. Gen-1 tile graphics are UNCOMPRESSED (INCBIN of a flat 2bpp blob,
 * gfx/tilesets.asm) -- the design doc's own "VERIFY compression scheme"
 * item is resolved: there is none.
 *
 * Pure C: no tonc, no FatFs, no GBA headers -- all I/O goes through the
 * caller's GbReadFn, so tests/host_romgbmap_test.c runs this exact code on
 * the PC against roms/gb/{Red,Yellow}.gb.
 */

#define ROM_GBMAP_SCRATCH_MIN 2048u   /* same generous margin rom_gbui.c keeps */

/* wXCoord/wYCoord -> block coordinate: one coord unit is HALF a block
 * (pokered home/overworld.asm:567 `srl c`; engine/overworld/tilesets.asm:49
 * `wYBlockCoord = wYCoord & 1`) -- ONE halving, not two (m1 review D1: a
 * second /2 put the player marker on the Pokemon Center counter instead of
 * the floor on every map). Exposed as a pure function so
 * tests/host_romgbmap_test.c can assert the conversion directly instead of
 * re-deriving pdna_gbmap.c's own inline arithmetic. */
static inline int gbmap_block_of(uint8_t coord) { return (int)(coord >> 1); }

typedef struct {
  GbReadFn read;
  void*    ctx;
  uint32_t size;

  uint32_t banks_off;      /* MapHeaderBanks: 1 byte per map id (bank)        */
  uint32_t ptrs_off;       /* MapHeaderPointers: 1 dw per map id (address)    */
  uint32_t tilesets_off;   /* Tilesets: 12 B per tileset id                   */

  uint16_t num_maps;       /* MapHeaderBanks/MapHeaderPointers table length
                             * (m1 review D8): 248 (Red/Blue) or 249 (Yellow),
                             * the constants.asm NUM_MAPS both decomps assert
                             * their own table length against
                             * (assets/upstream/poke{red,yellow}/constants/
                             * map_constants.asm, "assert_table_length
                             * NUM_MAPS", REFERENCE ONLY -- a structural table
                             * SIZE, not game data). Set from the SAME direct-
                             * vs-indirect MapHeaderPointers branch that
                             * already distinguishes Red-shape from
                             * Yellow-shape ROMs below, since a map id past
                             * the real table reads adjacent unrelated bytes
                             * that can coincidentally still look like a
                             * plausible (small height/width) header --
                             * confirmed live: Red map id 248 and Yellow map
                             * id 254 both spuriously parsed as "OK" headers
                             * before this bound was added. */
  int ok;                  /* 1 iff all 3 tables above located + validated    */
} RomGbMap1;

/* One map's header, already resolved to file offsets -- §1.1/§1.2 of the
 * design (corrected shape, see this header's own top comment). */
#define ROM_GBMAP1_MAX_CONN 4   /* N, S, W, E -- at most one of each */

typedef struct {
  uint8_t  map_id;
  uint8_t  bank;            /* MapHeaderBanks[map_id]                        */
  uint32_t hdr_off;         /* file offset of the 10-byte partial header     */
  uint8_t  tileset_id;
  uint8_t  height, width;   /* in BLOCKS (4x4-tile units)                    */
  uint32_t blocks_off;      /* file offset of the Blocks array, height*width */
  uint8_t  conn_mask;       /* bit0 E, bit1 W, bit2 S, bit3 N (map_data_constants.asm);
                             * the RECORDS are still written N,S,W,E (source order) */
  uint8_t  nconn;           /* popcount(conn_mask), <= ROM_GBMAP1_MAX_CONN   */
  struct {
    uint8_t  map_id;
    uint8_t  width;         /* the CONNECTED map's own width, in blocks     */
    uint8_t  y, x;          /* seam tile offsets                            */
  } conn[ROM_GBMAP1_MAX_CONN];
  uint32_t obj_off;         /* file offset of the 2-byte Object pointer      */
} GbMap1Header;

/* One tileset entry, already resolved -- §1.3. */
typedef struct {
  uint8_t  gfx_bank;
  uint32_t block_off;   /* blockset: 16 B per block id (4x4 tile ids)        */
  uint32_t gfx_off;     /* tile graphics: 16 B per tile id, 2bpp planar, raw */
  uint32_t coll_off;    /* map-gen1 review D2: _Coll -- a 0xFF-terminated list
                          * of passable tile ids, pointed to by the tileset
                          * header's own offset 0x05 (home/overworld.asm:
                          * 1259-1276, reference only) */
} GbMap1Tileset;

/* Locate the 3 tables above. `scratch`/`scratch_len` (>= ROM_GBMAP_SCRATCH_MIN)
 * is used only during this call (the full-ROM anchor scan) and may be reused
 * for anything else afterward. Returns g->ok; every g-> field is 0 on failure. */
bool rgm1_open(RomGbMap1* g, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len);

/* Resolve `map_id`'s own header (§1.1/§1.2, corrected layout). false on any
 * bounds/structural failure (fails closed -- never returns a partially-filled
 * `out`). `g` must have g->ok. */
bool rgm1_header(const RomGbMap1* g, uint8_t map_id, GbMap1Header* out);

/* Resolve `tileset_id`'s own tileset header (§1.3). false on any bounds
 * failure. `g` must have g->ok. */
bool rgm1_tileset(const RomGbMap1* g, uint8_t tileset_id, GbMap1Tileset* out);

/* One block's 16 raw tile ids (4x4), block `block_id` of `ts`'s own blockset.
 * `out[16]` in row-major order (row0: 0..3, row1: 4..7, ...). */
bool rgm1_block(const RomGbMap1* g, const GbMap1Tileset* ts, uint8_t block_id,
                uint8_t out16[16]);

/* One tile's raw 2bpp planar bytes (16 B: 8 rows x 2 bytes/row, low+high
 * bitplane, MSB-first per row -- the standard GB tile format), tile `tile_id`
 * of `ts`'s own tile graphics. */
bool rgm1_tile2bpp(const RomGbMap1* g, const GbMap1Tileset* ts, uint8_t tile_id,
                    uint8_t out16[16]);

/* map-gen1 review D2: is `block_id` (of `ts`'s own blockset) walkable? Reads the
 * block's 16 tile ids and checks its own representative tile -- blk[4], the SAME
 * index IsTileWalkable's caller uses (home/overworld.asm, reference only) -- against
 * `ts->coll_off`'s 0xFF-terminated passable-tile-id list, capped at 256 entries
 * (golden rule 2: every loop needs a provable bound). `*out` is only meaningful on a
 * true return; false means the block or the collision list could not be read at all
 * (never trust silence as an answer either way -- the caller warns only when this
 * returns true and `*out` is false, never on a read failure). */
bool rgm1_block_walkable(const RomGbMap1* g, const GbMap1Tileset* ts, uint8_t block_id,
                          bool* out);

/* ======================================================================
 * P472-X2: ROM readers for the cross-map writes (docs/P472-lanes/tr/
 * trace-xmap.md sec. 1). NO existing struct above grows (they sit in the map
 * screens' frames); every new located offset lives in RomGbMap1X, filled by
 * its own rgm1x_open(), and every bulk output goes to a caller buffer.
 * ====================================================================== */

/* A map's full ROM header, verbatim: 10 partial-header bytes (tileset, h, w,
 * blocks ptr, text ptr, script ptr, connection mask) + nconn * 11 connection
 * records + the 2-byte Object pointer = the bytes the save's header cache
 * mirrors. Max 10 + 4*11 + 2. */
#define ROM_GBMAP1_HDR_MAX 56u
bool rgm1_header_raw(const RomGbMap1* g, uint8_t map_id,
                     uint8_t hdr[ROM_GBMAP1_HDR_MAX], int* len);

/* One tileset row, the first 11 of its 12 ROM bytes = wTilesetBank..wGrassTile:
 * bank, blocks ptr, gfx ptr, collision ptr, 3 talking-over tiles, grass tile. */
#define ROM_GBMAP1_TSROW 11u
bool rgm1_tileset_row(const RomGbMap1* g, uint8_t tileset_id, uint8_t row11[ROM_GBMAP1_TSROW]);

/* Object block (Gen 1 WRAM caps, the game's own tables: 32 warp entries, 16
 * signs, 16 sprite slots; wWarpEntries/wSignCoords/wMapSpriteData sizes). */
#define ROM_GBMAP1_MAX_WARPS   32u
#define ROM_GBMAP1_MAX_SIGNS   16u
#define ROM_GBMAP1_MAX_OBJECTS 16u
#define GBMAP1_OBJ_NPC     0u
#define GBMAP1_OBJ_ITEM    1u   /* text byte bit 7: one extra byte (item id) */
#define GBMAP1_OBJ_TRAINER 2u   /* text byte bit 6: two extra bytes (class, set) */
typedef struct {
  uint8_t border_block;
  uint8_t nwarps, nsigns, nobjs;
  uint8_t warps[ROM_GBMAP1_MAX_WARPS][4];   /* y, x, dest warp, dest map */
  uint8_t signs[ROM_GBMAP1_MAX_SIGNS][3];   /* y, x, text id */
  struct {
    uint8_t kind;      /* GBMAP1_OBJ_* */
    uint8_t rawlen;    /* 6, 7 (item) or 8 (trainer) */
    uint8_t raw[8];    /* the bytes as in ROM: sprite, y, x, move, range/dir, text, extras */
  } obj[ROM_GBMAP1_MAX_OBJECTS];
} GbMap1Objects;
bool rgm1_objects(const RomGbMap1* g, const GbMap1Header* hdr, GbMap1Objects* out);

/* Located tables (see rgm1x_open). */
#define ROM_GBMAP1_WILD_MAX 20u        /* bytes per rate block, read from the loader's own copy length */
#define ROM_GBMAP1_SPSET_LEN 11u
typedef struct {
  GbReadFn read;
  void*    ctx;
  uint32_t size;
  uint32_t song_off;        /* MapSongBanks, 2 B per map: music id, bank          */
  uint32_t wild_ptr_off;    /* WildDataPointers, 1 dw per map                     */
  uint32_t wild_bank;       /* bank the wild data lives in (= the loader's bank)   */
  uint32_t mapsprite_off;   /* MapSpriteSets, 1 B per outdoor map                 */
  uint32_t split_off;       /* SplitMapSpriteSets, 4 B per split set              */
  uint32_t spsets_off;      /* SpriteSets, 11 B per set                           */
  uint32_t toggle_off;      /* ToggleableObjectStates, 3 B per entry              */
  uint16_t num_maps;        /* = RomGbMap1.num_maps                               */
  uint8_t  outdoor_maps;    /* map ids below this have a sprite-set row           */
  uint8_t  wild_len;        /* bytes per rate block (20)                          */
  uint8_t  east_west;       /* the split-table direction byte meaning "use X"     */
  uint8_t  split_route;     /* sprite-set id code of the hand-coded split map     */
  uint8_t  r20[7];          /* hand-coded split map: x<r[0] -> set r[1]; x>=r[2] -> set r[3]; else Y < (x>=r[4] ? r[5] : r[6]) -> set r[3], else set r[1] */
  /* P472-M2-A: the hidden-object tables (rgm1x_hidden) and the trainer headers' event-flag base
   * (rgm1x_trainer_flag). Located by their own pass in rgm1x_open; a miss zeroes hid_ok only,
   * never `ok`: every older reader above keeps working. */
  uint32_t hev_off;         /* hidden-event map list: Red shape = map ids (0xFF end); Yellow shape = 3 B (map, ptr) entries */
  uint32_t hev_ptr_off;     /* Red shape: one dw per list position; 0 = Yellow shape (the pointer rides in the entry) */
  uint32_t hev_bank;        /* bank of the per-map event lists                     */
  uint32_t hitem_off;       /* HiddenItemCoords: 3 B (map, y, x), 0xFF end; entry index = bit in GBF_HIDDEN_ITEM_FLAGS */
  uint32_t hcoin_off;       /* HiddenCoinCoords, same shape; bit in GBF_HIDDEN_COIN_FLAGS */
  uint32_t hitem_fn;        /* file offset of the hidden-item routine (what an item entry's routine field names) */
  uint32_t hcoin_fn;        /* same for the hidden-coin routine (the slot machines share Game Corner coordinates with coin entries) */
  uint16_t wevent;          /* WRAM address of the event-flag array (trainer headers name their flag byte by it) */
  uint8_t  hid_ok;          /* 1 iff the hidden-event tables + wevent located      */
  int      ok;
} RomGbMap1X;

bool rgm1x_open(RomGbMap1X* x, const RomGbMap1* g, uint8_t* scratch, uint32_t scratch_len);

/* MapSongBanks row of `map_id`. */
bool rgm1x_song(const RomGbMap1X* x, uint8_t map_id, uint8_t* music, uint8_t* bank);

/* The wild bytes the loader copies: the grass rate, its 20 bytes ONLY when
 * the rate is non-zero, then the water rate and its 20 bytes likewise. A
 * block whose rate is 0 has n == 0 and its bytes stay zero (not a padded copy). */
typedef struct {
  uint8_t grass_rate, water_rate;
  uint8_t grass_n, water_n;                  /* 0 or ROM_GBMAP1_WILD_MAX */
  uint8_t grass[ROM_GBMAP1_WILD_MAX];
  uint8_t water[ROM_GBMAP1_WILD_MAX];
} GbMap1Wild;
bool rgm1x_wild(const RomGbMap1X* x, uint8_t map_id, GbMap1Wild* out);

/* The 11-byte sprite set the game loads for an OUTDOOR map (map id below
 * outdoor_maps), choosing a split set by the player's step coordinates
 * (wXCoord, wYCoord): east/west splits compare X with the dividing line,
 * north/south compare Y; coordinate < line -> the first set, else the second.
 * false for indoor maps or an unreadable row. */
bool rgm1x_sprite_set(const RomGbMap1X* x, uint8_t map_id, uint8_t xc, uint8_t yc,
                      uint8_t out11[ROM_GBMAP1_SPSET_LEN], uint8_t* set_id);

/* Toggleable-object entries of one map: object index (in the map's object
 * list) and the global toggle id (= the entry's index in the whole table).
 * Fills out[] up to `cap` and returns the true count in *n (false if more
 * than cap, or the table is unreadable). */
typedef struct { uint8_t obj; uint8_t toggle_id; uint8_t init; } GbMap1Toggle;   /* init = 1 when the entry's initial state is ON ($15), 0 for OFF */
bool rgm1x_toggles(const RomGbMap1X* x, uint8_t map_id, GbMap1Toggle* out, uint8_t cap, uint8_t* n);

/* Hidden objects of one map (P472-M2-A). The map's hidden-event list holds 6-byte entries (y, x,
 * argument, routine bank, routine address); the ones whose routine is the hidden-item routine are
 * hidden items (argument = item id), and the ones whose routine is the hidden-coin routine are
 * hidden coins (item = 0). An entry whose routine is neither (a slot machine) is skipped, and so is
 * a hidden entry whose (map, y, x) is not in its coordinate table. `bit` = the entry's index in the matching
 * coordinate table = the bit in GBF_HIDDEN_ITEM_FLAGS (region 2) / GBF_HIDDEN_COIN_FLAGS (region 3).
 * y/x are player step coordinates (a block = coordinate >> 1); idx = the entry's index in the
 * map's own hidden-event list. Fills out[] up to
 * `cap`, true count in *n; false if more than cap, or the tables are unlocated/unreadable. A map
 * with no hidden-event list is true with *n = 0. */
#define GBMAP1_HREG_ITEM 2u
#define GBMAP1_HREG_COIN 3u
#define ROM_GBMAP1_HIDDEN_ITEMS_MAX 112u   /* hidden-item coordinate entries the 14-byte flag region can hold: 14 B * 8 */
#define ROM_GBMAP1_HIDDEN_COINS_MAX 16u    /* the 2-byte coin flag region: 2 B * 8 */
typedef struct { uint8_t item, y, x, region, bit, idx; } GbMap1Hidden;
bool rgm1x_hidden(const RomGbMap1X* x, uint8_t map_id, GbMap1Hidden* out, uint8_t cap, uint8_t* n);

/* A trainer object's own beaten flag. `text_id` = the object's text byte & 0x3F (1-based). The
 * object's text script (word text_id-1 of the map's text-pointer table) loads its trainer header
 * (12 B: flag bit, sight range, flag-byte WRAM address, text pointers) with `ld hl,imm16`; the
 * header is accepted only when its shape holds (flag byte inside the event array). *flag =
 * the event-flag number (byte*8 + bit, below ROM_GBMAP1_EVENT_BITS). False = the header does not
 * locate (gym leaders and other hand-written scripts): the caller shows "?" and never flips it. */
#define ROM_GBMAP1_EVENT_BITS 2560u        /* GBF_EVENT_FLAGS_BASE: 320 B */
bool rgm1x_trainer_flag(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t text_id, uint16_t* flag);

/* B533-A / B548-A: a SCRIPT trainer (gym leader, Giovanni, a few others) whose text is `08, [prefix], ld a,[ev]; bit b,a` rather
 * than a header load. The prefix is `call nn` or `ld hl,nn; res b,[hl]`; after a `bit`, the chain goes on only across `jr nz` /
 * `jp nz` (more candidate bits). Accepted only when these byte shapes agree (rom_gbmap.c):
 *  - the engage prologue (`ld hl,nn; set 6/7,[hl]` pair) lies within 90 B of the text, or within 32 B of one of up to 3 in-bank
 *    `jp` targets met by an instruction walk of the text's first 64 B (each target in [0x4000, 0x8000 - 39); an illegal opcode ends
 *    the walk);
 *  - the map script (header +7, same bank), read only up to min(text-table address - script address, 0x200) bytes (the table
 *    must lie above the script and below 0x8000, else refused), writes a tested bit with `ld hl,ev; set b,[hl]` or
 *    `ld a,[ev]; or m; ld [ev],a`; exactly ONE candidate bit may be confirmed;
 *  - or (a gift) no candidate is written, the text sets its own tested bit and the script literally sets exactly one other bit
 *    of that byte: that bit is the flag.
 * *flag = the event bit; *story = 1 when the script writes more state after the confirming write (a badge, an item, a call;
 * a safety gate: it selects the READY/BEATEN warning), 0 when it only sets it. *at (may be NULL) = the script-relative offset of the
 * confirming write. False = fail closed ("?"). */
bool rgm1x_script_trainer(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t text_id, uint16_t* flag, uint8_t* story, uint16_t* at);

/* The located routines: GiveItem, GivePokemon, Predef (bank-0 addresses, 0xFFFF = none) and `toggles` = a bit per predef id
 * 0x10..0x1F whose body only flips an object-toggle flag outside the event array (0 = none). */
typedef struct { uint16_t item, mon, predef, toggles; uint16_t togi; uint16_t show; uint8_t hide; } GbGive1;   /* B548-B: togi = the toggle-id WRAM byte, hide = the hide predef id (0 = none); B548-D: show = bit i = predef id 0x10 + i is a SHOW body (`ld b,0`) */
/* B514-G1: the gift routines. rgm1x_give_locate scans bank 0 (file offsets 0..0x3FFF, = GB addresses) in `len`-byte
 * chunks of `scratch` (len >= 30; the caller lends it, nothing is kept) for the GiveItem, GivePokemon and Predef shapes; a shape must hit
 * exactly once, else that address = 0xFFFF (none: no rows of that kind), and derives `toggles` from the predef table. false = unreadable / bad arguments. */
bool rgm1x_give_locate(const RomGbMap1X* x, uint8_t* scratch, uint32_t len, GbGive1* out);

/* B514-G1 (S2): a text script that is a clean one-time gift. flag = the event bit tested and set (below ROM_GBMAP1_EVENT_BITS),
 * kind = GBGIFT1_ITEM / GBGIFT1_MON, item = the b register at the call (item id / species), qty = c (count / level).
 * `text_id` = an object's text id (1-based, rgm1_object_text); gv = rgm1x_give_locate's result.
 * The walker reads one <= 96 B window of the script and returns false for anything it cannot explain (dirty or unfinished).
 * Yellow's `text_asm; ld b,bank; ld hl,body; call Bankswitch; jp TextScriptEnd` hop is followed once (gw_tramp); its bank and hl
 * checks fail closed through rdx bounds as well, so they are not mutant-pinned. */
#define GBGIFT1_ITEM 0u
#define GBGIFT1_MON  1u
typedef struct { uint16_t flag; uint8_t kind; uint8_t item; uint8_t qty; uint8_t toggles; } GbGift1;   /* toggles = the object hide/show predefs the walk ran */
bool rgm1x_gift(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t text_id, const GbGive1* gv, GbGift1* out);

/* One object's text id (its text byte & 0x3F), read from the map's object list without a GbMap1Objects. */
bool rgm1_object_text(const RomGbMap1* g, const GbMap1Header* hdr, uint8_t i, uint8_t* text_id);

/* Seam transform shared by Gen 1 and Gen 2 (trace sec. 2), in STEP
 * coordinates. dir: N/S set Y = conn_y and X += conn_x; W/E set X = conn_x
 * and Y += conn_y (all 8-bit wrap). false when the landing is outside the
 * target map (0..2*w-1, 0..2*h-1) or dir is invalid. */
#define GBMAP_SEAM_N 0u
#define GBMAP_SEAM_S 1u
#define GBMAP_SEAM_W 2u
#define GBMAP_SEAM_E 3u
bool gbmap_seam_land(uint8_t dir, uint8_t cy, uint8_t cx, uint8_t src_x, uint8_t src_y,
                     uint8_t tgt_w_blocks, uint8_t tgt_h_blocks,
                     uint8_t* out_x, uint8_t* out_y);


/* ---- B548-B: a map-script trainer's beaten mark (rules G / S / T) ---------------------------------------------------------- */
/* Some trainers fight from the MAP SCRIPT, a state machine (`ld hl,SP; ld a,[cs]; call CallFunctionInTable` or the same behind
 * `ld hl,hdr; ld de,SP; ld a,[cs]; call ExecuteCurMapScriptInTable`, cs = the map's script-state byte). One state entry starts the
 * battle (the engage prologue, or a store to wCurOpponent); later entries record the win. The trainer's own object toggle hidden
 * by the chain from a battle entry links the trainer to that entry (exactly one linked entry, else refused). The win is
 *  G: the first event set in the chain after the battle entry (EVENT bit),
 *  S: no event set and the chain ends at a bare-`ret` entry: the script-state byte reaching that entry's index,
 *  T: neither, the own toggle starts ON, the engage prologue is near the text, and the script hides the own toggle literally:
 *     the toggle hidden. */
typedef struct { uint16_t copp, togi, predef, show; uint8_t hide, ok, ntog; } GbMsLoc;   /* wCurOpponent, toggle-id byte, Predef, show-predef mask, hide predef id; ok = all located; B548-D: ntog = the toggle table's entry count (its FF entry's index) */
/* Locates wCurOpponent over the whole ROM (the `ld a,v; ld [nn],a` target nearest the engage prologue, top count > 2x the
 * runner-up) and takes togi / hide / predef from `gv`. scratch = 64 bytes the caller lends. ok = 0 when any is missing. */
bool rgm1x_ms_locate(const RomGbMap1X* x, uint8_t* scratch, const GbGive1* gv, GbMsLoc* out);

#define GBMS1_G 1u
#define GBMS1_S 2u
#define GBMS1_T 3u
#define GBMS1_HOPS 8u
typedef struct {
  uint8_t  kind;                 /* GBMS1_G / _S / _T */
  uint8_t  story;                /* always 1: a map-script win is a story fight */
  uint16_t flag;                 /* G: event bit; S: state-byte index | value << 8; T: toggle id */
  uint8_t  entry;                /* G/S: the linked battle entry's index */
  uint8_t  nhops;                /* G/S: hops[0] = entry, then the states the chain walks */
  uint8_t  hops[GBMS1_HOPS];
} GbMs1;
/* obj = the trainer's 0-based object index, text_id = its text byte & 0x3F. false = refused ("?"). */
bool rgm1x_mapscript_trainer(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t obj, uint8_t text_id, const GbMsLoc* loc, GbMs1* out);

/* ---- B548-C: the flags a Gen-1 story trainer's win also writes (the related-flags offer) ---------------------------------- */
/* fs = GBREL1_*; on = the value the win writes (1 = a set / OR, 0 = a res: the game's own win clears it); bit = the flag number inside that region (EV: event bit; BADGE / GYM: 0..7). */
typedef struct { uint8_t fs; uint8_t on; uint16_t bit; } GbRel1;
#define GBREL1_CAP   64u
#define GBREL1_EV    0u
#define GBREL1_TOG   1u
#define GBREL1_BADGE 5u
#define GBREL1_GYM   6u
/* share = the OTHER event bits the confirming instruction itself writes (an OR store's other bits; 0 for a literal set);
 * gift = a `ld bc,item<<8|1; call` give was seen (item = its id); never an entry (the TM is not added or removed). */
typedef struct { uint16_t share[7]; uint8_t nshare; uint8_t gift; uint8_t item; } GbRel1Info;
/* Walks the map script from the confirming instruction `at` (rgm1x_script_trainer's *at, script-relative) and lists every
 * saved flag the same win writes, own excluded, plus (B548-F1) the object toggles it writes literally ({TOG, on, id}; needs loc->ok, else
 * refused; any other Predef call refuses). buf = the caller's window (>= 80 B). false = refused (an unknown address is
 * written or cleared, an unreadable window, more than cap entries); true with *n = 0 when nothing else is written. */
bool rgm1x_related(const RomGbMap1X* x, const GbMap1Header* hdr, const GbMsLoc* loc, uint16_t at, uint16_t own, uint8_t* buf,
                   GbRel1* out, uint8_t cap, uint8_t* n, GbRel1Info* info);

/* ---- B548-D: the object toggles a map-script trainer's win writes ----------------------------------------------------------- */
/* The toggles the win's chain hides (on = 1) and shows (on = 0): every state entry the chain walks (rgm1x_mapscript_trainer's hop
 * list), read in collect mode: literal `ld a,t; ld [togi],a; ld a,hide|show; call Predef` and the `ld hl,L; ld a,[hl+]; cp FF`
 * hide / show loops (FF-terminated list, the walk resumes at the loop exit), one call level (Yellow: through Bankswitch). The
 * row's own toggle is in the list. Entries {GBREL1_TOG, on, toggle id}, deduplicated. *n = 0 and true for a trainer the header
 * rules own (a flag in the trainer header, or a script trainer), a rule-T trainer, or one that is not a map-script trainer.
 * false = refused (unreadable; a list with no FF in 64 B; a toggle id >= loc->ntog; one toggle both hidden and shown; more than cap). */
bool rgm1x_ms_related(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t obj, uint8_t text_id, const GbMsLoc* loc,
                      GbRel1* out, uint8_t cap, uint8_t* n);

/* ---- B568: the open in two halves, so one gb_shapescan pass can serve several modules (rom_gbjoin.c) ----------------
 * jobs() fills the job records and points them at `h`; decide() reads the hits after the pass. */
#define RGM1_JOBS  3u
#define RGM1X_JOBS 10u
typedef struct { uint32_t banks[2], hdr[2], ts[2]; } Rgm1Hits;
typedef struct { uint32_t one[8][2]; uint32_t cnt[9]; uint32_t hid[5]; } Rgm1xHits;
extern const GbShapeRule rgm1_rules[RGM1_JOBS];
extern const GbShapeRule rgm1x_rules[RGM1X_JOBS];
void rgm1_jobs(GbShapeJob* jobs, Rgm1Hits* h);
void rgm1x_jobs(GbShapeJob* jobs, Rgm1xHits* h);
bool rgm1_decide(RomGbMap1* g, const GbShapeJob* jobs);   /* g->read / ctx / size set by the caller, the rest zero */
bool rgm1x_decide(RomGbMap1X* x, const RomGbMap1* g, const GbShapeJob* jobs);   /* x reads through g's reader */

#endif /* ROM_GBMAP_H */
