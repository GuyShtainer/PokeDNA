#ifndef INGAME_TRADES_H
#define INGAME_TRADES_H

#include <stdint.h>
#include <stdbool.h>

/*
 * The in-game trades of the five Gen-3 games: what the Pokemon you receive looks like.
 * Rows are numbers only (no names), read from the user's own cartridge dumps by
 * tools/gen_trades.py into the git-ignored source/ingame_trades.c, found by shape, never by
 * address. A Pokemon met at 0xFE ("traded in game") whose PID, IVs, OT id and line match a
 * row here is the real thing. Equal rows of two games are stored once, so there is no game
 * column: Ruby and Sapphire share all three of theirs, FireRed and LeafGreen share seven of
 * nine. 18 distinct rows in all.
 *
 * `iv` is in ROM order: HP, Attack, Defense, Speed, Sp. Attack, Sp. Defense (the
 * order of the game's own stat enum, not the save's packed-bits order).
 * `otid` is the full 32 bits: trainer id in the low 16, secret id in the high 16. The secret
 * id is 0 in every row but two Emerald ones, so compare all 32 bits.
 *
 * All or nothing: the generator writes rows only when all five ROMs gave their exact
 * table; otherwise the table is empty and pk_trades_have_data() is false. An empty table
 * must never be read as "no such trade".
 *
 * Pure C: no tonc, no GBA headers, no FatFs. Zero EWRAM (const rows, read in place).
 */

typedef struct {
  uint32_t pid;
  uint32_t otid;
  uint16_t species;   /* Gen-3 INTERNAL id, 1..411, same numbering as PkMon.species */
  uint8_t  iv[6];
} PkTradeRow;         /* 16 bytes, no padding */

/* False when source/ingame_trades.c was not generated, or any ROM was missing then. */
bool pk_trades_have_data(void);

/* Number of distinct rows (0 with no data). */
int pk_trades_count(void);

/* The row whose PID is `pid`, or NULL. PIDs are unique across the table (the generator
 * refuses a table where two different rows share one). NULL with no data as well:
 * callers must ask pk_trades_have_data() first. */
const PkTradeRow* pk_trade_by_pid(uint32_t pid);

/* Row `i` (0..count-1) in table order, or NULL. Lets a caller ask "is this species in any
 * trade" without a second table (B560 C2). */
const PkTradeRow* pk_trade_at(int i);

#if defined(__GNUC__) && !defined(PK_TRADES_IMPL)
/* Weak no-data fallbacks so a clone without the generated table still links; the generated
 * file defines PK_TRADES_IMPL and carries the strong ones. Same posture as statics.h. */
__attribute__((weak)) bool pk_trades_have_data(void) { return false; }
__attribute__((weak)) int  pk_trades_count(void) { return 0; }
__attribute__((weak)) const PkTradeRow* pk_trade_by_pid(uint32_t pid) { (void)pid; return 0; }
__attribute__((weak)) const PkTradeRow* pk_trade_at(int i) { (void)i; return 0; }
#endif

#endif /* INGAME_TRADES_H */
