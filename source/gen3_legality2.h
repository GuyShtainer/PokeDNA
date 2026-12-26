#ifndef GEN3_LEGALITY2_H
#define GEN3_LEGALITY2_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_mon.h"

/* Legality V2 — the check CATALOGUE (docs/research-legality-v2.md §3).
 *
 * V1 (gen3_legality.h) is a flat "warning / illegal" list. V2 keeps the same cheap
 * fixed-row shape but adds the three things the research doc asked for:
 *
 *   1. a THREE-state verdict per row. SUSPECT exists precisely so PokeDNA never calls
 *      a legitimate Pokemon illegal (OVERNIGHT-DECISIONS.md §2): "no known legit path,
 *      but exemptions exist" is a different statement from "impossible on retail", and
 *      an unsure checker must say unsure.
 *   2. CATEGORIES, so the screen can group rows and show a per-category glyph.
 *   3. HOOKS for the three table-driven check families that ship as separate modules
 *      (encounters, move sources, PID/IV RNG). They are optional: this core compiles,
 *      links and runs correctly with none of them present.
 *
 * This module is PURE C (hard convention 5): <stdint.h>/<string.h>/<stdbool.h> plus
 * data_tables.h. No tonc, no FatFs, no GBA headers — tests/host_legality2_test.c
 * compiles and runs it on the PC.
 *
 * Every check here is table-free: it needs only a decoded PkMon and the tables that
 * already ship (base stats / growth rates / abilities / items). ROM cost: code only,
 * no new data. EWRAM cost: zero — the report is returned by value on the caller's
 * stack (~1.4 KiB, same class as V1's PkLegality).
 */

/* Severity. Ordered: a later value outranks an earlier one. */
enum {
  PK2_INFO    = 0,  /* worth showing, not evidence of tampering (e.g. event flag set) */
  PK2_SUSPECT = 1,  /* no known legitimate path — but an exemption may exist          */
  PK2_INVALID = 2   /* impossible on retail hardware                                  */
};

/* Categories = the UI's section headers. */
enum {
  PK2_CAT_STRUCT = 0,   /* "STRUCTURE" — species/level/EXP/EVs/IVs/item/ability */
  PK2_CAT_MOVES,        /* "MOVES"     — ids, duplicates, PP (+ the moves hook)  */
  PK2_CAT_PID,          /* "PID/RNG"   — the PIDIV hook + PID-derived checks     */
  PK2_CAT_MET,          /* "MET"       — met level/ball/origin (+ encounter hook)*/
  PK2_CAT_EGG,          /* "EGG"       — egg-state coherence                     */
  PK2_CAT_FLAGS,        /* "FLAGS"     — language, names, ribbons, Pokerus       */
  PK2_NCAT
};

/* Overall grade for the banner. */
enum { PK2_LEGAL = 0, PK2_QUESTIONABLE = 1, PK2_ILLEGAL = 2, PK2_CANNOT_TELL = 3 };
/* Compare grades with pk2_grade_rank(), never as raw numbers: CANNOT TELL = 3 keeps the old
 * values stable but ranks between LEGAL and QUESTIONABLE. */

/* Where the Pokemon is known to come from. Rank order: a higher value wins in pk2_set_origin. */
enum {
  PK2_ORG_NONE = 0, PK2_ORG_UNKNOWN = 1, PK2_ORG_WILD = 2, PK2_ORG_MARKED_TRADE = 3,
  PK2_ORG_TRADE = 4, PK2_ORG_HATCHED = 5, PK2_ORG_EGG = 6, PK2_ORG_EVENT_EGG = 7,
  PK2_ORG_EVENT = 8, PK2_ORG_PLACED = 9, PK2_ORG_GC = 10, PK2_ORG_GIFT_FIT = 11
};
#define PK2_ORIGIN_TEXT_LEN 40

/* 39 chars + NUL: the row must fit 240 px in the 5x7 proportional font. 32 rows is
 * double V1's 24 and still leaves headroom for every hook to speak. */
#define PK2_MAX_ROWS  32
#define PK2_TEXT_LEN  40

typedef struct {
  uint8_t cat;                 /* PK2_CAT_*  */
  uint8_t sev;                 /* PK2_INFO / PK2_SUSPECT / PK2_INVALID */
  char    text[PK2_TEXT_LEN];
} Pk2Row;

/* Which optional check families were NOT linked into this build (bitmask). The UI
 * should say so rather than imply those checks passed. */
#define PK2_HOOK_MOVES      0x01
#define PK2_HOOK_ENCOUNTER  0x02
#define PK2_HOOK_PIDIV      0x04
#define PK2_HOOK_EVO        0x08

typedef struct {
  uint8_t grade;               /* PK2_LEGAL / PK2_QUESTIONABLE / PK2_ILLEGAL */
  uint8_t n;                   /* rows used                                   */
  uint8_t n_suspect, n_invalid;
  uint8_t cat_n[PK2_NCAT];     /* rows per category (0 = category came out clean) */
  uint8_t cat_worst[PK2_NCAT]; /* worst severity per category                     */
  uint8_t origin;              /* PK2_ORG_*; 0 until something matched            */
  char    origin_text[PK2_ORIGIN_TEXT_LEN]; /* the line the screen shows for it     */
  uint8_t hooks_absent;        /* PK2_HOOK_* bits for families not linked in       */
  uint8_t truncated;           /* rows dropped because the table filled up         */
  /* PIDIV result, filled by the PIDIV hook when it is present and ran.
   * method: 0 = none found, else 1/2/4 = Method 1/2/4, 5 = reversed-order (Unown). */
  uint8_t  pidiv_method;
  uint8_t  pidiv_ran;
  uint32_t pidiv_seed;
  Pk2Row   row[PK2_MAX_ROWS];
} Pk2Report;

/* Facts the core has already computed, handed to every hook so it does not redo the
 * work (and so all modules agree on, e.g., what "hatched" means). */
typedef struct {
  uint8_t  growth;             /* growth-rate id (pk_species_growth)               */
  uint8_t  level;              /* EFFECTIVE level: party plaintext, else from EXP  */
  uint16_t tid, sid;
  uint8_t  language;
  bool     species_ok;         /* a real Gen-3 species (not 0, not an unused slot) */
  bool     is_egg;             /* the record is still an egg                       */
  bool     is_hatched;         /* metLevel == 0 and not an egg => came from an egg */
  bool     is_gc;              /* origin 15 = Colosseum/XD (different rules)       */
  bool     fateful;            /* ribbons bit 31 (event / obedience flag)          */
  bool     pidiv_exempt;       /* egg, hatched or GC: no wild PID/IV correlation
                                * exists to test (doc §2.3, §5 exemptions)         */
} Pk2Facts;

/* Run the catalogue. `flags` is a bitmask; 0 = the fast set used by the box-wide
 * sweep (OVERNIGHT-DECISIONS.md §3: no PIDIV in the sweep — 30 x a 65,536-iteration
 * LCRNG search is a visible stall). */
/* ---- P5: the severity calibration, and the evidence behind it ---------------
 * Run 2026-08-09 over Guy's five cartridge saves: 647 legitimate Pokemon, ZERO INVALID
 * rows, 12 SUSPECT (1.9%). That gate is what decides which checks are allowed to say
 * ILLEGAL, and the answer is deliberately conservative — the rule this project holds
 * itself to is that PokeDNA must never call a legitimate Pokemon illegal.
 *
 *   C2 (a level-up-only move below its learn level)  -> INVALID.
 *     Zero hits on 647 real mons, and it is a genuine impossibility given correct
 *     tables, guarded by five exemptions (bred/egg, fateful, met 0xFD-0xFF,
 *     Colosseum/XD origin, Smeargle). The residual risk is an undocumented event
 *     distribution carrying neither the fateful bit nor met 0xFF; no such mon exists
 *     in the corpus, so that risk is UNMEASURED rather than measured-zero.
 *
 *   E2 (encounter matching)  -> SUSPECT, deliberately NOT promoted.
 *     The gate PROVED it produces false positives, and the cause was structural rather
 *     than a threshold: the hook knew only the wild tables, so it judged Pokemon whose
 *     acquisition those tables do not describe. Guy reported it from hardware — five
 *     Devon-Scope Kecleon (a scripted L30 battle on routes whose wild row says L25-25)
 *     and a Berry Forest Hypno, all caught in normal play.
 *     FIXED 2026-08-11 by source/statics.h: a species with a script placement
 *     (setwildbattle / givemon, extracted from the carts) is one this hook is not
 *     entitled to judge, so it says nothing. Re-measured over the same five saves:
 *     654 Pokemon, 6 of the 8 encounter SUSPECTs gone, ZERO INVALID, and every
 *     genuinely impossible mon still caught.
 *     STILL OUTSTANDING until slice B2 reads them: 2 of the FireRed Dragonite line, a
 *     Game Corner prize met at Celadon. The prize is a givemon whose species is a script
 *     variable, so the plain shape scan could not see it; statics.h now carries it as a
 *     placed row (kind 3, with its place) found by the script walk, and the hook that
 *     uses the place is B2. The promotion to INVALID still needs that, not a severity edit.
 *
 *   B1 (PIDIV)  -> SUSPECT at most, on demand only.
 *     Method 3 is deliberately not searched, so a genuinely wild mon can fail. Every
 *     no-match across the five saves is explained: in-game trades, the two roaming
 *     Latios/Latias, and five plainly injected mons on the LeafGreen editor bench.
 *
 * Promoting E2 or B1 requires the static table first. Do not raise a severity without
 * re-running the gate — tests/host_legality_hooks_test.c prints the distribution. */
#define PK2_RUN_PIDIV  0x01

void pk_check_legality2_ex(const PkMon* m, Pk2Report* out, uint8_t flags);
void pk_check_legality2(const PkMon* m, Pk2Report* out);   /* == _ex(..., 0) */

/* Append a row (bounds-checked, updates the counters/grade). Public because the
 * hooks below report through it. Text is truncated to PK2_TEXT_LEN-1 chars. */
void pk2_add(Pk2Report* R, uint8_t cat, uint8_t sev, const char* text);

/* Record the origin. Writes when org >= R->origin (a later call of the same rank may replace
 * the text); a lower rank is ignored. Text is truncated to PK2_ORIGIN_TEXT_LEN-1 chars. */
void pk2_set_origin(Pk2Report* R, uint8_t org, const char* text);
/* 0 LEGAL, 1 CANNOT TELL, 2 QUESTIONABLE, 3 ILLEGAL: the order a sweep sorts by. */
uint8_t pk2_grade_rank(uint8_t grade);
/* The banner grade of a finished report. n_invalid -> ILLEGAL; n_suspect -> QUESTIONABLE; a
 * missing moves/encounter/evolution table, or an origin of NONE, UNKNOWN, MARKED_TRADE, EVENT_EGG,
 * EVENT or GC -> CANNOT TELL; else LEGAL (LEGAL needs positive evidence). */
uint8_t pk2_grade_of(const Pk2Report* R);
/* True when the whole evolution family of `species` is egg group Undiscovered (it cannot breed);
 * false when it can, or when the tables cannot say. */
bool pk2_cannot_breed(uint16_t species);

/* Display helpers (pure, no allocation) — UI and tests share them. */
const char* pk2_grade_name(uint8_t grade);   /* "LEGAL" / "CANNOT TELL" / "QUESTIONABLE" / "ILLEGAL" */
const char* pk2_cat_name(uint8_t cat);       /* "STRUCTURE" / "MOVES" / ...          */
const char* pk2_sev_name(uint8_t sev);       /* "info" / "suspect" / "INVALID"       */

/* ---- HOOKS: the table-driven check families -------------------------------
 * Each is defined WEAK in gen3_legality2.c as a no-op that records its own absence
 * in R->hooks_absent. A module that provides the real check simply defines the same
 * symbol strongly (no registration call, no RAM, no init order) and the linker
 * prefers it — the established pattern in source/art_fallbacks.c.
 *
 * Contract for an implementor:
 *   - report findings with pk2_add(R, <your category>, <sev>, "text");
 *   - do NOT clear or re-grade the report; pk_check_legality2_ex finalises it;
 *   - `f` is already filled: honour f->is_egg / f->is_gc / f->pidiv_exempt instead of
 *     re-deriving them, so exemptions stay consistent across modules;
 *   - stay pure C and allocate nothing (this runs on a 32 KiB IWRAM stack);
 *   - a check with no known-clean calibration ships as PK2_SUSPECT, never
 *     PK2_INVALID (OVERNIGHT-DECISIONS.md §2).
 *
 * pk2_hook_pidiv additionally owns R->pidiv_method / R->pidiv_seed and must set
 * R->pidiv_ran = 1. It is called ONLY when PK2_RUN_PIDIV is passed. */
void pk2_hook_moves(const PkMon* m, const Pk2Facts* f, Pk2Report* R);
void pk2_hook_encounter(const PkMon* m, const Pk2Facts* f, Pk2Report* R);
void pk2_hook_pidiv(const PkMon* m, const Pk2Facts* f, Pk2Report* R);
/* pk2_hook_evolution answers the one question the catalogue could not: is this
 * Pokemon standing below the level its own evolution stage requires? It runs on
 * source/evolutions.h (git-ignored generated table), which is why it is a hook and
 * not a core check — a build without the table must go SILENT, not clean. */
void pk2_hook_evolution(const PkMon* m, const Pk2Facts* f, Pk2Report* R);
/* pk2_hook_avail (source/gen3_legality_avail.c): E7 a mon that claims to be hatched
 * but whose whole evolution family is egg group Undiscovered, and E8 a legendary-class
 * species the origin game never hands out. Both PK2_SUSPECT, both silent without data. */
void pk2_hook_avail(const PkMon* m, const Pk2Facts* f, Pk2Report* R);
/* pk2_hook_gift (source/gift_check.c): a listed event or Colosseum/XD Pokemon. Returns true when it
 * wrote the PID row itself. */
bool pk2_hook_gift(const PkMon* m, const Pk2Facts* f, uint8_t flags, Pk2Report* R);

/* True when E8 would flag a caught, non-fateful mon of internal species `sp` whose origin game is
 * `game` (1..5): the species is in an all-Undiscovered family with table evidence somewhere, and
 * this game's tables prove it is absent. False whenever the tables cannot prove it. */
bool pk2_avail_missing(uint16_t sp, uint8_t game);

/* Which MAPSEC ids an origin game (metGame 1..5) can write as a met location: one bit per id
 * 0x00..0xD5, 28 bytes, or NULL for any other origin. g3_mapsec_writable() is the bit lookup
 * (false for an unknown game or an id above 0xD5). Shared by the E6 check and the place picker. */
#define G3_MAPSEC_SET_BYTES 28
const uint8_t* g3_mapsec_set(uint8_t metgame);
bool g3_mapsec_writable(uint8_t metgame, uint8_t loc);

#endif /* GEN3_LEGALITY2_H */
