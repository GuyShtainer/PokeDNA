#ifndef GB_BAG_H
#define GB_BAG_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_fields.h"    /* GbGame, GbField, gbf_off/len/kind                          */
#include "gb_session.h"   /* GbSession, GbsStatus, gbs_read_field/gbs_write_field/finish */

/* gb_bag — pure-C bag / PC-item-store core over the generated field table
 * (BACKLOG #49 P2a, docs/GEN12-PARITY-DESIGN.md §1.2 + §4.1 P2).
 *
 * Shape mirrors gb_trainer.h on purpose: a read that fills a plain struct, and a
 * write that goes through the session's field-write primitive (gbs_write_field /
 * gbs_finish, source/gb_session.h) the way P2b's screen (pdna_gbbag.c, not part of
 * this slice) will call it. Every offset is looked up through gbf_off/gbf_len/
 * gbf_kind — never a literal.
 *
 * LAYOUT (§1.2). Every pocket is `count byte, cap x entry, 0xFF terminator`, entries
 * are (id, qty) pairs EXCEPT Gen-2 Key items, which are single bytes (id only, no
 * quantity). Gen 2's TM/HM pocket is not a list at all: it is a flat 57-byte COUNT
 * ARRAY, index = TM/HM number - 1, no terminator.
 *
 *   Pocket     cap  entry   Red/Blue+Yellow          Gold/Silver     Crystal
 *   Items       20  id+qty  yes (the only pocket)    yes             yes
 *   Key items   25  id      no                        yes             yes
 *   Balls       12  id+qty  no                        yes             yes
 *   TM/HM       57  count   no (TMs are bag items)     yes             yes
 *   PC store    50  id+qty  yes                        yes             yes
 *
 * gbb_field_present(game, pocket) mirrors gbt_field_present's own rule: false means
 * the game has no such pocket at all (Gen 1 asking for KEY/BALLS/TMHM), never that
 * it happens to be empty.
 *
 * VALID ITEM IDS (§1.2). Gen 1 (Red/Blue, Yellow): 0x01..0xFA (0xC4..0xFA are the
 * TM01-50/HM01-05 item ids, legitimately bag/PC contents). Gen 2 (Gold/Silver,
 * Crystal): 0x01..0xBE are real items (NUM_ITEMS = 0xBE); 0xBF..0xF9 are the TM/HM
 * item ids used only by the TM pocket's OWN numbering (the count array above), never
 * a valid id inside an Items/Key/Balls/PC list. 0x00 and 0xFF (the terminator) are
 * never valid ids in either generation.
 *
 * WRITE DISCIPLINE (the P1a discipline gb_trainer.c already established, applied at
 * POCKET granularity here). gbb_write() diffs the CANDIDATE bytes it would write
 * against what is CURRENTLY on disk for that whole pocket (count byte + body) before
 * ever calling gbs_write_field — a pocket whose decoded entries are unchanged writes
 * zero bytes, even if that pocket's stored body still carries stale bytes after its
 * terminator (real Game Boy Pokemon games leave exactly that garbage behind when an
 * item is removed; this core does not manufacture a diff by "cleaning" it). When a
 * pocket DOES change, only the bytes up to and including the new terminator are
 * rewritten; everything past the new terminator is left as whatever the current
 * on-disk pocket already held there — never zero-filled, never synthesised. */

typedef enum {
  GBB_POCKET_ITEMS = 0,   /* every game                                    */
  GBB_POCKET_KEY,         /* Gen 2 only; entries carry id only, qty ignored */
  GBB_POCKET_BALLS,       /* Gen 2 only                                    */
  GBB_POCKET_TMHM,        /* Gen 2 only; NOT a list -- see tmhm_counts[]    */
  GBB_POCKET_PC,          /* every game                                    */
  GBB_POCKET_COUNT
} GbBagPocket;

/* Per-pocket entry cap (the list pockets only; GBB_POCKET_TMHM is fixed at 57). */
#define GBB_CAP_ITEMS 20
#define GBB_CAP_KEY   25
#define GBB_CAP_BALLS 12
#define GBB_CAP_PC    50
#define GBB_CAP_MAX   50   /* the largest of the above -- GbBagList's entries[] size */

#define GBB_TMHM_COUNT 57
#define GBB_QTY_CAP    99   /* "Quantity cap is 99 in both generations", §1.2        */
#define GBB_TMHM_CAP   99   /* "TM/HM counts 0..99", §4.1 P2 item 1                  */
#define GBB_MAX_BODY  101   /* widest pocket body: PC store, 50*2+1 (gbf_len GBF_PC_BODY) */

typedef struct {
  uint8_t id;
  uint8_t qty;   /* always 1 for GBB_POCKET_KEY entries (no stored quantity byte) */
} GbBagEntry;

typedef struct {
  uint8_t     count;                 /* number of occupied entries, <= this pocket's cap */
  GbBagEntry  entries[GBB_CAP_MAX];
} GbBagList;

typedef struct {
  GbBagList pockets[GBB_POCKET_COUNT];        /* GBB_POCKET_TMHM's .count/.entries unused */
  uint8_t   tmhm_counts[GBB_TMHM_COUNT];       /* Gen 2 only; index = TM/HM number - 1     */
} GbBag;

typedef enum {
  GBB_OK = 0,
  GBB_ERR_ARG,          /* NULL / out-of-range slot or TM/HM index                    */
  GBB_ERR_NOT_PRESENT,  /* this game does not have this pocket (gbb_field_present)    */
  GBB_ERR_FULL,         /* the pocket has no free slot and no matching id to merge into*/
  GBB_ERR_BADID,        /* id is 0x00, 0xFF, or past this game's item-id range        */
  GBB_ERR_QTY,          /* quantity outside [1, GBB_QTY_CAP] (or TM/HM count > CAP)   */
  GBB_ERR_WRITE         /* gbb_insert_and_write only: gbb_write failed -- the image may
                           hold SOME of the pocket writes (P470-PASTE 2590/F4)        */
} GbBagOpStatus;

/* Does `game` have `pocket` at all? Mirrors gbf_off(game, field) != 0 for the
 * pocket's count field, so a screen can hide a pocket tab this game lacks (Gen 1
 * asking for KEY/BALLS/TMHM) without repeating the field table's own rule. */
bool gbb_field_present(GbGame game, GbBagPocket pocket);

/* The entry cap for a list pocket (GBB_CAP_ITEMS/KEY/BALLS/PC). 0 for
 * GBB_POCKET_TMHM (not a list) or a pocket this game lacks. */
int gbb_pocket_cap(GbGame game, GbBagPocket pocket);

/* F2 (xfer-items fix pass): True when `pocket` can take one more of `id`: a free
 * slot, OR a matching entry still below GBB_QTY_CAP. gbb_insert() MERGES, so
 * "count < cap" is neither necessary nor sufficient -- a full pocket can still
 * accept a stack, and a pocket with free slots refuses when the matching stack
 * is already at 99. */
bool gbb_has_room_for(GbGame game, const GbBag* bag, GbBagPocket pocket, uint8_t id);

/* Pure accessors onto the pocket <-> field table (gb_bag.c's static k_pocket[]),
 * exposed so tests can assert the table's cap/entry-shape literals against the
 * generated field lengths (gbf_len) without duplicating the table. For
 * GBB_POCKET_TMHM, gbb_body_field returns GBF_TMHM_COUNTS and gbb_count_field
 * returns GBF_FIELD_COUNT (that pocket has no separate count field — TM/HM is
 * a fixed 57-byte array, not a counted list). `pocket` out of range returns
 * GBF_FIELD_COUNT (an invalid/sentinel field) from both. */
GbField gbb_body_field(GbBagPocket pocket);
GbField gbb_count_field(GbBagPocket pocket);

/* Highest valid item id for `game` (0xFA for Red/Blue/Yellow, 0xBE for Gold/
 * Silver/Crystal — §1.2). Applies to every list pocket (Items, Key items, Balls,
 * PC store) alike; this core does not maintain a per-pocket item-category table. */
uint8_t gbb_max_item_id(GbGame game);

/* True iff `id` is one of Gen 1's (Red/Blue/Yellow) KEY items -- the ones the
 * real cartridge's own Items-pocket list prints with NO quantity/no "x NN"
 * field (U4 review D1: this shell used to show a quantity on every row,
 * including key items, which is wrong -- the cartridge's ITEMLISTMENU knows a
 * per-item "is key item" bit and skips the qty column for it entirely).
 *
 * BACKLOG #99 (2026-09-10): this is now the FALLBACK ONLY. The ROM's own
 * IsKeyItem_ bit table is located BY SHAPE (source/rom_gbui.c's
 * g1_keyitem_cb/try_g1_keyitems/rom_gbui_g1_key_item -- same posture as
 * every other rom_gbui.c signature: anchor on the CODE that consumes the
 * table, never a public-knowledge id list) and is EXACT for ids 1..120 (the
 * table's own code-bound length, `ld bc,$000F` in IsKeyItem_ itself) --
 * including the unused id block 81..120 this list below never swept. This
 * function is only reached when the shell has no ROM open or didn't locate
 * that table (see source/pdna_gbbag.c's bag_is_key_item()); it stays exactly
 * as it was for that case, and remains the ONLY option ids 121..195 have
 * (out of the located table's own code bound -- see rom_gbui_g1_key_item()'s
 * own comment for why this module never guesses there either).
 *
 * A documented FACTUAL id list, not a table located inside the user's ROM.
 * The ids below are public Pokemon Red/Blue/Yellow item-id facts (the item's
 * real in-game id number and its "cannot be tossed/sold" status are both
 * visible from ordinary play and documented on public wikis), written here
 * from that public knowledge -- never copied from any decomp/ROM data file.
 * HM01-HM05 (0xC4-0xC8) are always key items in both games, and so are the
 * eight badges (21..28); the rest is the id list in gb_bag.c -- KNOWN
 * INCOMPLETE for ids 81..195 by design (this function makes no claim to be
 * exact there; only the located table can be, and only up to id 120).
 * Gen 2 has its own separate Key-items POCKET (GBB_POCKET_KEY) that needs no
 * such classification -- this function is Gen-1 (Red/Blue/Yellow) only. */
bool gbb_is_g1_key_item(uint8_t id);

/* BACKLOG #99 (b99 review P0/P2): the FULL Gen-1 "is this a key item" decision,
 * pure C so it is testable without a GBA build (source/pdna_gbbag.c's
 * bag_is_key_item() is the GBA-only caller -- it just forwards to this).
 *
 * Order matters and mirrors IsKeyItem_'s own control flow (pokered engine/
 * items/item_effects.asm:~2616, read for the branch shape only): HM01-HM05
 * are decided by the game's OWN path BEFORE it ever reaches KeyItemFlags, so
 * that range is checked first and unconditionally, table or no table.
 *   id >= 0xC4 (TM01..HM07's id range): true iff id <= 0xC8 (HM01..HM05).
 *   else, `have_table`: the located KeyItemFlags bit for `id` (bit (id-1)&7
 *     of byte (id-1)>>3 of `bits`, LSB-first -- same shape as rom_gbui.c's
 *     keyitem_bit()/rom_gbui_g1_key_item()); id outside 1..120 is false (the
 *     table's own code-bound length, never a guess).
 *   else (no table): gbb_is_g1_key_item(id), the documented factual list.
 * `bits` is unread when `have_table` is false (may be NULL). */
bool gbb_g1_key_item_compose(bool have_table, const uint8_t bits[15], uint8_t id);

/* Fill `out` from the session's resident image. Every pocket this game lacks (per
 * gbb_field_present) is left zeroed (count 0, no entries) rather than causing a
 * hard failure. A pocket whose stored count exceeds its cap, or whose entries hit
 * the 0xFF terminator before the stored count is reached, is read DEFENSIVELY: at
 * most `cap` entries are decoded and decoding stops at the first 0xFF id even if
 * the stored count claims more — this can never read past the field's own bytes.
 * False only on a malformed session (never opened). */
bool gbb_read(const GbSession* s, GbBag* out);

/* Write `in` back into the session, pocket by pocket, per the write discipline
 * documented above. Calls gbs_finish() once at the end IFF at least one pocket
 * (or the TM/HM count array) actually changed; a bag identical to what gbb_read()
 * would return right now writes nothing and returns GBS_OK. On any non-GBS_OK
 * return the image may already hold SOME of the intended pocket writes -- same
 * contract gb_session.h documents for every other field write: the caller rolls
 * back the whole image from its own pristine copy, this layer does not. */
GbsStatus gbb_write(GbSession* s, const GbBag* in);

/* ---- in-memory model edits (act on `bag`, not the session -- call gbb_write()
 * afterwards to persist) --------------------------------------------------- */

/* Insert `id` with quantity `qty` into `pocket`. If `id` already occupies a slot
 * in a quantity-bearing pocket, the quantities are ADDED and clamped to
 * GBB_QTY_CAP. NOTE: the real games instead open a SECOND slot for the
 * overflow (pokered engine/items/inventory.asm, pokecrystal
 * engine/items/items.asm — read for the format fact only); this core
 * deliberately does not, so a merge that would exceed GBB_QTY_CAP SATURATES
 * the existing stack at the cap and reports GBB_ERR_QTY instead of silently
 * discarding the remainder. GBB_POCKET_KEY entries carry no quantity: `qty`
 * must be 1 (any other value is GBB_ERR_QTY) and a duplicate id is refused
 * outright (GBB_ERR_ARG) rather than silently merged, since a key item is a
 * unique flag, not a stack.
 *   GBB_ERR_NOT_PRESENT  `game` lacks `pocket` (or pocket == GBB_POCKET_TMHM --
 *                        use gbb_tmhm_set for that one, it is not a list).
 *   GBB_ERR_BADID        id == 0x00, id == 0xFF, or id > gbb_max_item_id(game).
 *   GBB_ERR_QTY          qty outside [1, GBB_QTY_CAP], a Key-items qty != 1,
 *                        or the merge saturated at GBB_QTY_CAP (the stack was
 *                        set to the cap).
 *   GBB_ERR_FULL         the pocket already holds gbb_pocket_cap() entries and
 *                        `id` is not already present to merge into. */
GbBagOpStatus gbb_insert(GbGame game, GbBag* bag, GbBagPocket pocket,
                          uint8_t id, uint8_t qty);

/* BACKLOG #249 cases B/C: gbb_read() + gbb_insert() + gbb_write() against an ALREADY
 * OPEN session, in one call -- the convenience a caller that only wants "put this
 * item in this pocket right now" needs (source/pdna_gen12.c's gb_paste_write, the
 * ONLY place a Gen-3 record's held item is placed into a live Game Boy bag). Same
 * partial-write contract as every other session write here: on any non-GBB_OK return
 * the caller rolls back the whole image from its own pristine copy, this function
 * does not. GBB_ERR_ARG for a NULL/unopened session or a failed gbb_read (nothing
 * touched); GBB_ERR_FULL/BADID/NOT_PRESENT/QTY come from gbb_insert before any session
 * write (the image is UNTOUCHED); GBB_ERR_WRITE when gbb_write itself failed (the image
 * may be partly written -- the caller must roll the whole image back). */
GbBagOpStatus gbb_insert_and_write(GbSession* s, GbBagPocket pocket, uint8_t id, uint8_t qty);

/* P470 B477: take ONE `id` out of `pocket` of the open session (quantity - 1, or remove the slot at
 * quantity 1), gbb_read + edit + gbb_write in one call, same partial-write contract as
 * gbb_insert_and_write. `*had` is set false when `id` is not in `pocket` (GBB_OK, nothing written),
 * true when one was taken. GBB_ERR_ARG for a NULL/unopened session / failed read / NULL had (nothing
 * touched); GBB_ERR_WRITE when gbb_write failed (the caller rolls the whole image back). Never searches
 * any other pocket. */
GbBagOpStatus gbb_take_one_and_write(GbSession* s, GbBagPocket pocket, uint8_t id, bool* had);

/* Remove the occupied slot at `slot` (0-based, < list->count) from `pocket`,
 * compacting the remaining entries down and decrementing count. */
GbBagOpStatus gbb_remove(GbGame game, GbBag* bag, GbBagPocket pocket, int slot);

/* Set the quantity of the occupied slot at `slot` in a quantity-bearing pocket.
 * GBB_ERR_ARG if `pocket` is GBB_POCKET_KEY (no quantity to set) or GBB_POCKET_TMHM. */
GbBagOpStatus gbb_set_qty(GbGame game, GbBag* bag, GbBagPocket pocket,
                           int slot, uint8_t qty);

/* Get/set one TM/HM's count (`tmhm_index` 0-based, 0..GBB_TMHM_COUNT-1 = TM01..
 * HM07 in the decomp's own numbering). GBB_POCKET_TMHM is a flat count array, not
 * a list, so it has no insert/remove/slot notion -- every index always "exists"
 * once the game has the pocket at all. */
bool gbb_tmhm_get(const GbBag* bag, int tmhm_index, uint8_t* count_out);
GbBagOpStatus gbb_tmhm_set(GbGame game, GbBag* bag, int tmhm_index, uint8_t count);

/* BACKLOG #195: which pocket `id` structurally belongs to, in THIS game.
 * Ground truth (numbers only, re-derived from the decomp's own ITEM TABLE --
 * never its code): assets/upstream/pokecrystal/data/items/attributes.asm's
 * per-entry pocket column (BALL / KEY_ITEM / TM_HM / ITEM), entries 1..0xBE
 * (NUM_ITEMS) for the real-item block and 0xBF..0xF9 for the TM/HM block
 * (identical shape to gb_item_names.c's own gb2_tmhm_label ranges, two holes
 * at 0xC3/0xDC -- both cross-derivations agree). Review D2 CORRECTION
 * (2026-09-22): pokegold's own copy of the same file is NOT identical --
 * checked directly (both files parsed the same way), it differs at exactly
 * the four ids gb_item_names.c's own comment already flagged as "Crystal-
 * only": 0x46/0x73/0x74/0x81 (CLEAR_BELL/GS_BALL/BLUE_CARD/EGG_TICKET) are
 * KEY_ITEM in pokecrystal's table but pocket ITEM (an unused ITEM_46/73/74/
 * 81 placeholder) in pokegold's -- on Gold/Silver these four ids are NOT
 * valid items at all (is_valid_id()'s own comment has the derivation), not
 * merely unnamed ones, so gbb_pocket_of(GBF_G_GS, ...) answers
 * GBB_POCKET_COUNT for them while gbb_pocket_of(GBF_G_CRYSTAL, ...) answers
 * GBB_POCKET_KEY -- the ONE place this function's answer depends on which
 * Gen-2 game, not just which generation.
 *   Gen 2 (Gold/Silver, Crystal): BALLS = {0x01,0x02,0x04,0x05,0x9D,0x9F,0xA0,
 *     0xA1,0xA4,0xA5,0xA6,0xB1} (12 ids, matches GBB_CAP_BALLS); KEY = {0x07,
 *     0x36,0x37,0x3A,0x3B,0x3D,0x42,0x43,0x44,0x45,0x47,0x7F,0x80,0x82,0x85,
 *     0x86,0xAF,0xB2} on Gold/Silver (18 ids -- 0x46/0x73/0x74/0x81 removed)
 *     or that same set PLUS 0x46,0x73,0x74,0x81 on Crystal (22 ids); TM/HM =
 *     the 0xBF-0xF9 block (see gbb_tmhm_index_of); every other valid id
 *     (1..0xBE, not a Ball/Key id, and on Gold/Silver not one of the four
 *     Crystal-only ids either) = ITEMS.
 *   Gen 1 (Red/Blue, Yellow): the real cartridge has only ONE bag pocket
 *     (Items) plus the PC store -- Balls and "key" items are ordinary Items-
 *     pocket entries there (gb_bag.h's own pocket table, "Gen 1: no" for
 *     Key items/Balls/TM-HM-as-a-pocket). This function therefore only
 *     splits Gen 1 into ITEMS vs TM/HM (0xC4..0xFA, gb_item_names.c's own
 *     gb1_tmhm_label range -- no holes) for the PICKER's category filter
 *     (BACKLOG #195 F1); it never returns GBB_POCKET_KEY/BALLS for a Gen-1
 *     game, and gbb_insert() itself has no Gen-1 routing notion either.
 * Returns GBB_POCKET_COUNT (the enum's own "none" sentinel, gbb_body_field's
 * idiom) for id 0x00/0xFF or any id past this game's real range -- never a
 * default/best-guess pocket for an invalid id. */
GbBagPocket gbb_pocket_of(GbGame game, uint8_t id);

/* BACKLOG #195: Gen-2's TM/HM COUNT-ARRAY index (0..GBB_TMHM_COUNT-1, TM01..
 * HM07) for a real TM/HM ITEM id (0xBF..0xF9), independently re-derived from
 * the same attributes.asm pocket-column pass gbb_pocket_of's header comment
 * cites (both this function's ranges and gb_item_names.c's gb2_tmhm_label's
 * ranges were derived from that file and agree). -1 for a non-TM/HM id, one
 * of the two holes (0xC3 ITEM_C3, 0xDC ITEM_DC -- real but unused ids, never
 * a valid TM/HM), or any `game` that is not Gold/Silver/Crystal (Gen 1 has
 * no TM/HM count array at all -- its TM ids are ordinary Items-pocket
 * entries, gb_bag.h's own pocket table). */
int gbb_tmhm_index_of(GbGame game, uint8_t id);

#endif /* GB_BAG_H */
