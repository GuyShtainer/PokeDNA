#ifndef STATICS_H
#define STATICS_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Script-placed Pokemon — the half of "how is this Pokemon obtained" that the wild
 * encounter tables do not describe.
 *
 * ---- why this exists -------------------------------------------------------
 * source/encounters.h answers "can this species be met in the grass/water here, and at
 * what level". The legality encounter hook used to treat that as the WHOLE answer, and
 * on a species the wild table only half-describes it produced a false accusation.
 *
 * The Kecleon are the case that proved it. On Routes 119/120 a Kecleon is an invisible
 * object event; you reveal it with the DEVON SCOPE and the map script starts the battle
 * at a level it fixes itself — `setwildbattle SPECIES_KECLEON, 30`
 * (pokeemerald data/scripts/kecleon.inc:74, data/maps/Route120/scripts.inc:193). The
 * SAME routes also carry an ordinary wild Kecleon row at L25-25
 * (src/data/wild_encounters.json, MAP_ROUTE119/120 land_mons). So a Kecleon caught the
 * only way most players ever catch one is met at L30 in a place whose wild table says
 * 25 — and the hook called it suspect. Three of them were sitting in Guy's Emerald box 1
 * and two more in his Ruby, all caught in normal play.
 *
 * The same shape covers the Regis (L40), Groudon/Kyogre (L70 in Emerald, L45 in R/S),
 * Rayquaza (L70), Sudowoodo (L40), New Mauville's Voltorb (L25), the FRLG birds (L50),
 * Mewtwo (L70), Snorlax (L30) and the Hypno holding Lostelle in Berry Forest (L30) — and
 * its mirror image, the script GIFT: the Johto starters, Beldum, Castform, the fossils,
 * Lapras, Eevee, the Magikarp salesman's Magikarp.
 *
 * ---- what the table stores, and what it deliberately does not --------------
 * (species, level, level_hi, kind, place) per game. `place` is the region-map SECTION of
 * the map whose script reaches the command, i.e. the record's met place. It is found by
 * walking every map's scripts through goto / call (tools/gen_statics.py), so a script
 * shared by several maps (kecleon.inc is reached from four) gives one row per place. A
 * row is never given a place the walk did not reach, except the hand rows the generator
 * names (the Emerald Sudowoodo, which no map script reaches).
 *
 * The table is NOT complete over every route: rows that are neither a script command nor
 * one of the generator's hand rows are absent. Eggs (met level 0) and in-game trades (met
 * location 0xFE) need no entry; the hook exempts them already.
 *
 * ---- what reads which kinds ------------------------------------------------
 * pk_static_any, pk_static_count, pk_static_at_level and the species bitmap read kinds 1
 * and 2 ONLY, and answer exactly what they answered before the other kinds existed.
 * pk_static_any is the availability check's "this game places that species by script":
 * letting event and roamer rows in would flag Mew, Lugia, Ho-Oh, Deoxys and the beasts
 * from every other game, and change the create warning. Kinds 3 to 6 are read only by
 * pk_static_match, pk_static_has_rows and pk_static_list.
 *
 * source/statics.c is GENERATED and git-ignored. `python3 tools/gen_statics.py
 * --from-rom` finds the event-script region in each of the five retail dumps and scans
 * it for the two script opcodes, gated on reproducing the pokeemerald checkout's script
 * sources EXACTLY. Reading the carts rather than a decomp is what makes the table
 * shippable (plain numbers measured from hardware the user owns) and is the only way to
 * get Ruby/Sapphire/FRLG data at all.
 *
 * Pure C — no tonc, no GBA headers, no FatFs. All tables are `const` (ROM, read in
 * place); this module adds zero EWRAM.
 */

/* Which source placed it. A setwildbattle is a battle you can flee or fail, a givemon is
 * handed over; the rest are listed so the table stays auditable. Kinds 3 to 6 never feed
 * pk_static_any / pk_static_count / pk_static_at_level. */
#define PK_STATIC_BATTLE  1   /* setwildbattle: the static/scripted wild battle           */
#define PK_STATIC_GIFT    2   /* givemon:       an NPC hands it over                      */
#define PK_STATIC_PRIZE   3   /* prize, starter, dojo gift (species held in a variable)   */
#define PK_STATIC_EVENT   4   /* event island: Mew, Deoxys, Lugia, Ho-Oh, Latias, Latios  */
#define PK_STATIC_ROAM    5   /* roamer (made by C code)                                  */
#define PK_STATIC_FEEBAS  6   /* Feebas tile (a C-code list)                              */

/* Place ids no game uses: "any Hoenn route" (met place 0x10-0x31) and "any Kanto route"
 * (0x65-0x7D). Only the roamer rows carry them. */
#define PK_PLACE_ANY_HOENN 0xF0
#define PK_PLACE_ANY_KANTO 0xF1

typedef struct {
  uint16_t species;   /* Gen-3 INTERNAL id, 1..411 - same numbering as PkMon.species */
  uint8_t  level;     /* the literal level byte in the script command (low end)      */
  uint8_t  level_hi;  /* equal to level except for a range (Feebas 20 to 25)         */
  uint8_t  kind;      /* PK_STATIC_*                                                 */
  uint8_t  place;     /* region-map section = the record's met place, or PK_PLACE_*  */
} PkStaticEntry;      /* 6 bytes, no padding */

/* One mass-outbreak row (the game's own table: five per Hoenn ROM, Ruby and Sapphire
 * equal and stored once). A Pokemon met in an outbreak has these moves at this level. */
typedef struct {
  uint16_t species;
  uint16_t moves[4];  /* zero-filled at the end */
  uint8_t  level;
  uint8_t  place;
} PkOutbreak;         /* 12 bytes */

/* Tri-state, for the same reason encounters.h has one: "no table is linked in" and
 * "this species genuinely has no script placement" must never collapse into one answer.
 * The first must produce no verdict; only the second is evidence. */
#define PK_STATIC_NO_DATA (-1)
#define PK_STATIC_NO      0
#define PK_STATIC_YES     1

/* `game` is the record's own origin/metGame byte: 1 Sapphire, 2 Ruby, 3 Emerald,
 * 4 FireRed, 5 LeafGreen — the numbering of PkEncGame in encounters.h. Taken as a plain
 * uint8_t so this module stays independent of that header. */

/* False when source/statics.c was not generated. The encounter hook refuses to speak at
 * all in that case: without this half of the picture it cannot tell a Devon-Scope
 * Kecleon from a forged one, and guessing is how the false accusation came back. */
bool pk_static_have_data(void);

/* Distinct (species, level, kind) of kinds 1 and 2 in one game's table (0 if that ROM was
 * missing when the table was generated). The place column does not change it. */
int pk_static_count(uint8_t game);

/* Does `species` have ANY kind 1 or 2 script placement in `game`? This is the question the legality
 * hook actually asks. */
int pk_static_any(uint8_t game, uint16_t species);

/* Is there a kind 1 or 2 placement of `species` at exactly `level`? Place-blind, as it
 * always was; pk_static_match is the place-aware question. */
int pk_static_at_level(uint8_t game, uint16_t species, uint8_t level);

/* Every row of one species (all kinds), as a contiguous slice sorted by (species, level,
 * kind, place). Returns the row count; *out is set only when that is > 0. */
int pk_static_list(uint8_t game, uint16_t species, const PkStaticEntry** out);

/* Does `species` have ANY row (every kind) in `game`? YES / NO, or NO_DATA with no table.
 * Not the same question as pk_static_any, which reads kinds 1 and 2 only. */
int pk_static_has_rows(uint8_t game, uint16_t species);

/* The kind of a row with this species, a level inside [level, level_hi] and this met
 * place (a PK_PLACE_ANY_* row matches every place in its range); the lowest kind wins
 * when several match. 0 when no row matches, PK_STATIC_NO_DATA with no table. */
int pk_static_match(uint8_t game, uint16_t species, uint8_t level, uint8_t place);

/* The outbreak row for this species, level and place, or NULL. Not per game: record mixing
 * copies outbreaks between players, so a Ruby outbreak can sit in an Emerald save. */
const PkOutbreak* pk_outbreak_match(uint16_t species, uint8_t level, uint8_t place);
int pk_outbreak_count(void);   /* rows in the table (0 when no Hoenn ROM was available) */

#if defined(__GNUC__) && !defined(PK_STATICS_IMPL)
/*
 * Weak no-data fallbacks, so a clone with no generated table still links and behaves
 * sanely — the same posture as source/encounters.h and source/art_fallbacks.c. The
 * generated statics.c defines PK_STATICS_IMPL before including this header, so it never
 * collides with its own strong definitions; every other translation unit carries a weak
 * copy that the linker discards the moment the real table exists.
 *
 * Every fallback answers "I do not know", never "no" — a missing table must not be able
 * to manufacture a legality complaint, and must not be able to silence one either
 * (pk2_encounter_data_ok requires this table, so an absent one disarms the hook and the
 * UI reports it as absent instead of showing a clean bill of health).
 */
__attribute__((weak)) bool pk_static_have_data(void) { return false; }
__attribute__((weak)) int  pk_static_count(uint8_t game) { (void)game; return 0; }
__attribute__((weak)) int  pk_static_any(uint8_t game, uint16_t species) {
  (void)game; (void)species; return PK_STATIC_NO_DATA;
}
__attribute__((weak)) int  pk_static_at_level(uint8_t game, uint16_t species, uint8_t level) {
  (void)game; (void)species; (void)level; return PK_STATIC_NO_DATA;
}
__attribute__((weak)) int  pk_static_list(uint8_t game, uint16_t species,
                                          const PkStaticEntry** out) {
  (void)game; (void)species; (void)out; return 0;
}
__attribute__((weak)) int  pk_static_has_rows(uint8_t game, uint16_t species) {
  (void)game; (void)species; return PK_STATIC_NO_DATA;
}
__attribute__((weak)) int  pk_static_match(uint8_t game, uint16_t species, uint8_t level,
                                           uint8_t place) {
  (void)game; (void)species; (void)level; (void)place; return PK_STATIC_NO_DATA;
}
__attribute__((weak)) const PkOutbreak* pk_outbreak_match(uint16_t species, uint8_t level,
                                                          uint8_t place) {
  (void)species; (void)level; (void)place; return 0;
}
__attribute__((weak)) int  pk_outbreak_count(void) { return 0; }
#endif

#endif /* STATICS_H */
