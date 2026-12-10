#ifndef ROM_GIFT_H
#define ROM_GIFT_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_map.h"
#include "rom_script.h"

/*
 * B509-L4: Gen-3 one-time gifts, read live out of the user's own ROM. Pure C: <stdint.h>, <stdbool.h>, rom_map.h, rom_script.h,
 * and rom_maplist.h's ml_is_daily / ML_SW_* (no tonc, no FatFs).
 *
 * A one-time gift is a person whose script, on one path, (1) checks a flag F (checkflag), (2) hands something over (additem,
 * givemon, giveegg, or callstd 0/1 = the giveitem macro) and (3) sets that same flag F afterwards. Clearing F in the save makes
 * the person give again. The walk reads no flag value: it only reports the shape of the script. Whether a re-give is safe is the
 * class (rom_gift_class), asked on demand, again at the flip.
 */

/* RomGift.kind */
#define RG_GIVE_ITEM 1      /* additem / giveitem (the item id is in .item, 0 = it could not be resolved)       */
#define RG_GIVE_MON  2      /* givemon / giveegg (.item = the species)                                            */

/* RomGift.taint bits: what else the same path does (any of them makes the class NO_GIFT) */
#define RG_T_FLAG   1       /* a permanent flag (>= 0x20) other than F is written (including the giver's own hide flag) */
#define RG_T_VAR    2       /* a story var (outside 0x8000-0x80FF) is written                                             */
#define RG_T_OPEN   4       /* the path ran past the command budget or an unreadable opcode after the give                 */
#define RG_T_MULTI  8       /* a second give on the same path                                                              */

typedef struct { uint16_t flag, item; uint8_t kind, taint; } RomGift;

#define ROM_GIFT_MAX 4      /* gifts one script reports */

/* Walks `script` (the entry path, goto/call/return, up to 4 taken goto_if/call_if targets, 128 commands a path) and writes every
 * (F, give) pair it finds into out[0..max), at most one per flag F. Returns the count. Reads no flag value. */
int rom_gift_find(const RomCtx* c, RomScriptWin* w, uint32_t script, RomGift* out, int max);

/* True iff `flag` may be the lock of a one-time gift row: a permanent flag (>= 0x20), inside the touched mask, not daily,
 * not the giver's own hide flag (`hide`, 0 = none). */
bool rom_gift_flag_ok(RomKind kind, uint16_t flag, uint16_t hide);

/* What A does on a one-time gift row (rom_maplist.h ML_SW_*): ML_SW_GIFT_ONCE (a plain item, ball, TM, berry, decoration),
 * ML_SW_GIFT_MON (givemon / giveegg), or ML_SW_NO_GIFT (explain only): a key item, an HM, an item id that cannot be resolved,
 * a path that also writes a var or another permanent flag, an unusable flag, or no gift with this flag in the script.
 * *why (may be NULL) = the RomGift.taint bits, 0x10 key, 0x20 HM, 0x40 unresolved item, 0x80 bad flag / not found. */
#define RG_W_KEY    0x10
#define RG_W_HM     0x20
#define RG_W_ITEM   0x40
#define RG_W_NONE   0x80
int rom_gift_class(const RomCtx* c, RomScriptWin* w, uint32_t script, uint16_t hide, uint16_t flag, uint8_t* why);

/* The same for a row: reads object `idx` of the map (group, num), then classifies its script for `flag`. Any unreadable part
 * gives ML_SW_NO_GIFT. */
int rom_gift_row_kind(const RomCtx* c, RomScriptWin* w, uint8_t group, uint8_t num, int idx, uint16_t flag);

#endif /* ROM_GIFT_H */
