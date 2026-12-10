#ifndef GEN3_MIRAGE_H
#define GEN3_MIRAGE_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_trainer.h"   /* PkGame */

/*
 * MIRAGE ISLAND (Route 130, RSE only).
 *
 * ---- the mechanic ------------------------------------------------------------
 * There is NO "island is present" flag anywhere in the save. Presence is recomputed live every
 * time you step onto Route 130 and every time you talk to the watcher in Pacifidlog, by
 * IsMirageIslandPresent():
 *
 *     u16 rnd = VAR_MIRAGE_RND_H;
 *     for (i = 0; i < 6; i++)
 *         if (party[i].species && (party[i].personality & 0xFFFF) == rnd) return TRUE;
 *
 * So the island appears iff ANY of the six party slots — eggs included, they have a real
 * species and a real personality — has a personality whose low half equals one saved u16.
 *
 * ---- why this is not simply "write the u16" ----------------------------------
 * VAR_MIRAGE_RND is rolled forward once per in-game day by an LCG:
 *
 *     rnd = 1103515245 * rnd + 12345          (mod 2^32, VAR_MIRAGE_RND_H is the TOP half)
 *
 * and the catch-up for every day owed runs in DoTimeBasedEvents(), which is called BEFORE the
 * map's own transition script on every path INCLUDING continuing a saved game. A save that has
 * not been played for N days therefore rewrites this value the instant it is loaded — before
 * Route 130 or the watcher ever asks. Writing the target directly is silently undone, and the
 * failure is indistinguishable from a wrong offset. (MEASURED: Guy's Emerald owes 5 days, his
 * Ruby 68.)
 *
 * The fix is to write the LCG PRE-IMAGE: the value which, after the game applies the N steps it
 * already owes, BECOMES the target. The game's own catch-up does the work, every daily event
 * still processes normally, and nothing else in the save is touched.
 *
 * ---- blast radius ------------------------------------------------------------
 * VAR_MIRAGE_RND_H/L have exactly three consumers in the whole game: Route 130's layout swap
 * (the island itself), the Pacifidlog watcher's dialog, and the choice of ambient cry on
 * Route 130. Nothing else reads them. No Pokemon is touched, no trainer identity is touched.
 *
 * ---- how long it lasts -------------------------------------------------------
 * Until the next in-game day rolls over. MEASURED by brute force over all 65,536 low halves:
 * at most TWO consecutive days are reachable for any real party, and three is impossible — the
 * LCG has no fixed point, because 1103515245 - 1 is even while 12345 is odd.
 *
 * Pure C (no tonc, no GBA headers) so tests/host_* runs it on the PC.
 */

#define MIRAGE_PARTY_SLOTS 6

/* Is Mirage Island visible right now, i.e. does the CURRENT saved value already match a party
 * Pokemon? Note this ignores days owed — it answers "what would the watcher say if the game
 * were already caught up". */
bool mirage_present(const uint8_t* sb1, PkGame game);

/* The saved value's two halves, for display. Returns false on a game with no Mirage Island. */
bool mirage_get(const uint8_t* sb1, PkGame game, uint16_t* hi, uint16_t* lo);

/* The personality low halves of the party, i.e. every value that WOULD make the island appear.
 * Writes up to MIRAGE_PARTY_SLOTS entries and returns how many; slot i of the output
 * corresponds to `out_slot[i]` in the party. Empty slots are skipped. */
int mirage_party_keys(const uint8_t* sb1, uint16_t* out_key, uint8_t* out_slot);

/* Days the save owes: how many times the game will roll the LCG the moment it is loaded.
 * `cur_day` is TODAY in the game's own 1-based day count (gen3_rtc_days(...) + 1, adjusted by
 * the save's localTimeOffset — see gen3_clock.*). Returns 0 when the clock was never set, when
 * nothing is owed, or on a game with no Mirage Island. Never negative: a VAR_DAYS in the future
 * means the game will not roll at all. */
int mirage_days_owed(const uint8_t* sb1, PkGame game, int cur_day);

/* Solve for the value to WRITE so that, after `steps` of the game's own catch-up, the top half
 * equals `target_hi`. `steps` may be 0 (write the target directly). Always succeeds: the LCG is
 * a bijection on 32 bits, so every target has exactly one pre-image per step count. */
void mirage_solve(uint16_t target_hi, uint16_t target_lo, int steps,
                  uint16_t* out_hi, uint16_t* out_lo);

/* Apply the game's forward step `steps` times — the inverse of mirage_solve, for verification.
 * Host tests use it to prove solve() round-trips; the UI uses it to show what tomorrow brings. */
void mirage_advance(uint16_t hi, uint16_t lo, int steps, uint16_t* out_hi, uint16_t* out_lo);

/* ---- B512: day search core (pure C, no statics; the caller owns every buffer) ------------------
 * A key bitmap is 65,536 bits = MIRAGE_BM_BYTES; byte key>>3, bit key&7. */
#define MIRAGE_BM_BYTES 8192u
#define MIRAGE_TOP 5
typedef struct { uint16_t key; uint16_t pad; int32_t t; int32_t game_day; } MirageHit;

/* Set a key's bit. True iff it was newly set. NULL bm -> false. */
bool mirage_bm_add(uint8_t* bm, uint16_t key);
bool mirage_bm_has(const uint8_t* bm, uint16_t key);

/* True iff the game runs its daily catch-up for this save (RSE and the clock-set flag on). */
bool mirage_clock_on(const uint8_t* sb1, PkGame game);

/* The first MIRAGE_TOP distinct keys (of those in `bm`) that make the island appear on day
 * today + t, t = 0..horizon (clamped 0..32767), sorted by t. `var_days` is VAR_DAYS, `today` the
 * game's 1-based day. clock_set false: the dice never move, only t = 0 can hit. Returns the count. */
int mirage_find(const uint8_t* bm, uint16_t hi, uint16_t lo, int var_days, bool clock_set, int today,
                int horizon, MirageHit out[MIRAGE_TOP]);

/* Days from `local_days` (epoch-0 in-game day) to 2079-12-31, clamped 0..32767. */
int mirage_horizon(int local_days);

/* The live-RTC-independent clock target for day today + t: in-game 00:05:00 of that day, as
 * {y, mo, d, h, mi, s}. False if t < 1 or the date passes 2079-12-31. */
bool mirage_clock_target(const uint8_t* sb2, int rtc_days, int rtc_sec, int t, int out_ymdhms[6]);

/* Write the two u16s into SaveBlock1. Caller commits (app_commit_sb1). No-op and false on a
 * game with no Mirage Island. */
bool mirage_set(uint8_t* sb1, PkGame game, uint16_t hi, uint16_t lo);

/* VAR_DAYS: the last in-game day (the game's 1-BASED day count) on which the game ran its
 * once-a-day events (UpdatePerDay: daily flags such as the Berry Master's wife, lottery, Mirage,
 * tides). The game's guard is `VAR_DAYS != today && VAR_DAYS <= today`, so a VAR_DAYS in the
 * FUTURE freezes every daily event until the calendar catches up -- the Clock fix's two
 * SaveBlock2 fields do not touch it (B510, Guy's Emerald 2026-12-08: VAR_DAYS ~2027-10-10).
 * Returns the stored value, or -1 on a game without it (FRLG). */
int  gen3_daily_day_get(const uint8_t* sb1, PkGame game);

/* B512 L4: write VAR_DAYS back (the Mirage day finder's restore of its snapshot). False on FRLG or day outside 0..65535. */
bool gen3_daily_day_set(uint8_t* sb1, PkGame game, int day);

/* If VAR_DAYS is after `today` (1-based game day count of the in-game clock AFTER any clock
 * edit), set it to today - 1 so the next load runs exactly one day of daily events and then
 * resumes normally. A VAR_DAYS at or before today is left alone (the game catches up itself).
 * When the clock-set flag is on it also steps the Mirage dice back one day, so that rollover's
 * UpdateMirageRnd(1) lands on the dice as it is now. Edits sb1 in RAM only; the caller stages/commits. Returns true iff it changed a byte. */
bool gen3_daily_day_repair(uint8_t* sb1, PkGame game, int today);

#endif /* GEN3_MIRAGE_H */
