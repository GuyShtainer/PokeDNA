/* "Where is it from?": the pick list behind the A key on a CANNOT TELL legality screen (B560 A2).
 *
 * Pure C (no tonc, no FatFs): host_origin_pick_test.c runs it on the PC. The words and pick rules
 * are plan section 2.1. A Game Boy Pokemon has its own list and checks (B562, plan section 2: the
 * two _gb functions below, ids from OP_GB_FIRST), read from its native record and its own report.
 *
 * A pick is a suggestion from the user. It NEVER proves anything: the result carries the grade the
 * report already had (always CANNOT TELL), two lines to show, and nothing else. Nothing is saved
 * and nothing in the Pokemon or the report is changed (every input is const). */
#ifndef ORIGIN_PICK_H
#define ORIGIN_PICK_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_mon.h"
#include "gen3_legality2.h"
#include "gb_edit.h"

/* Option ids. Stable: B562 and a later saved pick may store them. 20 and up: Game Boy checker. */
enum {
  OP_NONE = 0,
  OP_COLOSSEUM = 1, OP_XD = 2, OP_OFFICIAL_EVENT = 3, OP_BONUS_DISC = 4, OP_BOX_EGG = 5,
  OP_GB_GAME = 6, OP_INGAME_TRADE = 7, OP_GIFT_BATTLE = 8,
  OP_DONT_KNOW = 9,        /* clears the pick; always the last row of a list */
  OP_GB_FIRST = 20,        /* from here: the Game Boy options (B562) */
  OP_GB_STADIUM = 20, OP_GB_GLITCH = 21, OP_GB_VC = 22
};

#define OP_MAX_LIST 4      /* options of one origin (at most 2) plus "I don't know", with room */
#define OP_SAY_LEN  48     /* "You say: GameCube bonus disc (not proven)" is 41 chars + NUL */

/* The words, exactly as drawn. NULL for an id this list does not own. */
const char* origin_pick_word(uint8_t id);

/* The options to offer for this report, last always OP_DONT_KNOW; returns how many (0 = no list:
 * the verdict is not CANNOT TELL, a check table is missing, or the origin has no list). */
int origin_pick_list(const PkMon* m, const Pk2Report* R, uint8_t out[OP_MAX_LIST]);

/* What a pick shows. grade is the report's grade handed back unchanged. */
typedef struct {
  uint8_t grade;           /* == R->grade, always: a pick never proves or accuses */
  char    say[OP_SAY_LEN]; /* "You say: Colosseum (not proven)" */
  const char* line;        /* the check line, a string literal */
} OriginPick;

/* Run the check of one option. false (and *out zeroed) when `id` is OP_DONT_KNOW or is not in the
 * list origin_pick_list gives for this report. */
bool origin_pick_check(const PkMon* m, const Pk2Report* R, uint8_t id, OriginPick* out);

/* The same two for a Game Boy Pokemon; R is gb_legality_check(e)'s report. A list exists only when
 * the grade is CANNOT TELL: Mew, Celebi, a placed legendary below its lowest level, or one move
 * without a source. check_gb is false (and *out zeroed) like origin_pick_check. */
int  origin_pick_list_gb(const GbEditMon* e, const Pk2Report* R, uint8_t out[OP_MAX_LIST]);
bool origin_pick_check_gb(const GbEditMon* e, const Pk2Report* R, uint8_t id, OriginPick* out);

/* True when the in-game trade table (B560 C1, ingame_trades.h) knows this PID. False when the table
 * is absent from the build or empty: the line then reads "Not a trade PokeDNA knows". */
bool origin_pick_trade_pid_known(uint32_t pid);

/* The text under the banner when the grade is LEGAL or CANNOT TELL: the origin line, "PokeDNA does
 * not know this origin" when there is none, or the missing-table line when a table blocks it. */
const char* origin_sub_text(const Pk2Report* R);

#endif
