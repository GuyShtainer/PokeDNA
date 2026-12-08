/* Host test for source/nav_avail.{c,h} -- BACKLOG #58 (Guy, 2026-09-07): one identical
 * START menu in every game, honest per-row messages when a row is not built yet
 * (COMING SOON) or does not exist in this game/generation (NOT IN GAME).
 *
 *   cc -std=c11 -O2 -Wall -Wextra -I source -I tests tests/host_nav_avail_test.c \
 *      source/nav_avail.c source/xfer_gate.c source/bank_cell.c source/gb_edit.c \
 *      source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c \
 *      source/data_tables.c source/gb_session.c -o /tmp/hnat && /tmp/hnat
 *
 * Covers: every (nv_item, save_kind) pair over the full NV_COUNT x SE_KIND_N grid
 * returns a defined NavAvail state and a non-empty, <=30-char reason (msg_wait's
 * 184px proportional clamp at a 30-char cap); every Gen-3 kind (RS/EM/FRLG) answers
 * NAV_OK for every row EXCEPT NV_GB (BACKLOG #239: gated by xfer_gate.c's
 * xfer_direct_allowed(), see (I) below) -- the VERIFIED result of checking each
 * candidate screen's existing per-game behaviour, spelled out in source/nav_avail.c's
 * own header, not an unchecked default; Settings/Back answer NAV_OK for every kind;
 * the Game Boy table's named cases from the brief (Clock fix's Gen1-vs-Gen2 SPLIT, a
 * COMING_SOON row, a NOT_IN_GAME row); and out-of-range nv_item/save_kind degrade to
 * NAV_OK with a non-empty reason rather than reading off the end of the table. */
#include <stdio.h>
#include <string.h>

#include "nav_avail.h"
#include "pdna_layout.h"
#include "sprite_era.h"

static int checks = 0, fails = 0;
#define CHECK(c, msg) do { checks++; if (!(c)) { printf("  !! FAIL: %s\n", msg); fails++; } } while (0)

/* Every kind this table is ever asked about, GB kinds last (mirrors sprite_era.h's own
 * SE_KIND_N ordering: RS, EM, FRLG, GEN1, GEN2). */
static const int ALL_KINDS[] = { SE_KIND_RS, SE_KIND_EM, SE_KIND_FRLG, SE_KIND_GEN1, SE_KIND_GEN2 };
#define N_KINDS (int)(sizeof ALL_KINDS / sizeof ALL_KINDS[0])

/* ---- (A) every (item, kind) pair: a defined state + a non-empty, <=30-char reason -- */
static void test_every_pair_defined(void) {
  for (int item = 0; item < NV_COUNT; item++) {
    for (int k = 0; k < N_KINDS; k++) {
      NavAvail a = nav_avail(item, ALL_KINDS[k]);
      CHECK(a == NAV_OK || a == NAV_COMING_SOON || a == NAV_NOT_IN_GAME || a == NAV_BANK_ONLY,
            "nav_avail: state is one of the four defined values");
      const char* why = nav_avail_why(item, ALL_KINDS[k]);
      CHECK(why != 0, "nav_avail_why: never NULL");
      if (why) {
        CHECK(why[0] != '\0', "nav_avail_why: never empty");
        CHECK(strlen(why) <= 30, "nav_avail_why: <= 30 chars (msg_wait's proportional clamp)");
      }
    }
  }
  printf("(A) every (item, kind) pair defined, %d items x %d kinds\n", NV_COUNT, N_KINDS);
}

/* ---- (B) every Gen-3 kind answers NAV_OK for every row, EXCEPT NV_GB ----------------
 *
 * VERIFIED, not assumed: source/nav_avail.c's file header cites the exact per-game
 * check inside pdna_pokeblock/pdna_secretbase/pdna_mirage/pdna_clock/
 * pdna_battle_record/pdna_frontier/event_tickets that already makes every one of
 * those honest on its own -- so the "explicit gate list" for a Gen-3 kind was empty
 * until BACKLOG #239 (this is the "on purpose, not silently" update the old comment
 * asked for): NV_GB now depends on xfer_direct_allowed() (source/xfer_gate.c), which
 * this build's PokeDNA-BACKLOG-239 lane always returns false, so it is excepted here. */
static void test_gen3_kinds_all_ok(void) {
  const int g3[] = { SE_KIND_RS, SE_KIND_EM, SE_KIND_FRLG };
  for (int k = 0; k < 3; k++)
    for (int item = 0; item < NV_COUNT; item++) {
      if (item == NV_GB) continue;   /* BACKLOG #239 -- checked separately below (I) */
      CHECK(nav_avail(item, g3[k]) == NAV_OK,
            "Gen-3 kind (RS/EM/FRLG): every row but NV_GB is NAV_OK (see nav_avail.c's header)");
    }
  printf("(B) RS/EM/FRLG: every row but NV_GB is NAV_OK\n");
}

/* ---- (I) BACKLOG #239 review fix: NV_GB says NAV_BANK_ONLY on every Gen-3 kind too,
 * same wording the Game Boy table already uses for the row -- a Gen-3 save's own nav
 * menu must not offer "mount a second save while I stay resident" any more than a raw
 * Game Boy save's own menu does. NAV_COMING_SOON would lie (this row WAS wired and was
 * deliberately removed) and "Open the Bank instead." named an EMPTY Bank (nothing was
 * ever deposited, since the GB save was never opened) -- NAV_BANK_ONLY + "Deposit it to
 * the Bank first." replaces both. Mutation-provable: source/xfer_gate.c's
 * xfer_direct_allowed() is the ONE line this depends on -- flip it to `return true;` in
 * a scratch copy and every assertion below flips too (demonstrated by hand, not
 * compiled here: this test links the REAL xfer_gate.c, so a flipped source is a
 * flipped binary, not a mutation this file can stage in-process -- see the delivery
 * report for the hand run). */
static void test_gen3_nv_gb_gated(void) {
  const int g3[] = { SE_KIND_RS, SE_KIND_EM, SE_KIND_FRLG };
  for (int k = 0; k < 3; k++) {
    CHECK(nav_avail(NV_GB, g3[k]) == NAV_BANK_ONLY,
          "BACKLOG #239: NV_GB is NAV_BANK_ONLY on every Gen-3 kind while xfer_direct_allowed() is false");
    CHECK(strcmp(nav_avail_why(NV_GB, g3[k]), "Deposit it to the Bank first.") == 0,
          "BACKLOG #239: NV_GB's Gen-3 reason matches the Game Boy table's own wording for the row");
  }
  /* Same predicate, same answer, on the Game Boy kinds -- unchanged behaviour,
   * pinned so a future refactor of gb_col()'s early-return can't silently diverge
   * the two paths that now both say NAV_BANK_ONLY for the same reason. */
  CHECK(nav_avail(NV_GB, SE_KIND_GEN1) == NAV_BANK_ONLY, "BACKLOG #239: GB kind still NAV_BANK_ONLY too");
  CHECK(nav_avail(NV_GB, SE_KIND_GEN2) == NAV_BANK_ONLY, "BACKLOG #239: GB kind still NAV_BANK_ONLY too");
  printf("(I) BACKLOG #239: NV_GB is NAV_BANK_ONLY / \"Deposit it to the Bank first.\" on all 5 kinds\n");
}

/* ---- (C) Settings / Back: NAV_OK everywhere, every kind ------------------------------ */
static void test_settings_back_ok_everywhere(void) {
  for (int k = 0; k < N_KINDS; k++) {
    CHECK(nav_avail(NV_SETTINGS, ALL_KINDS[k]) == NAV_OK, "Settings: NAV_OK for every kind");
    CHECK(nav_avail(NV_BACK, ALL_KINDS[k]) == NAV_OK, "Back: NAV_OK for every kind");
  }
  printf("(C) Settings/Back: NAV_OK across all %d kinds\n", N_KINDS);
}

/* ---- (D) Trainer: OK on a Game Boy save too (gb_info_page already serves it) -------- */
static void test_trainer_ok_on_gb(void) {
  CHECK(nav_avail(NV_TRAINER, SE_KIND_GEN1) == NAV_OK, "Trainer: NAV_OK on a Gen 1 save");
  CHECK(nav_avail(NV_TRAINER, SE_KIND_GEN2) == NAV_OK, "Trainer: NAV_OK on a Gen 2 save");
  printf("(D) Trainer: NAV_OK on both Game Boy kinds\n");
}

/* ---- (E) Clock fix: the one row whose STATE (not just its wording) differs between
 * Gen 1 (no RTC ever existed) and Gen 2 (Gold/Silver/Crystal have one -- BACKLOG
 * #86/#108 wired pdna_gbclock.c up over it, gb_nav_from_start's own NV_CLOCK/
 * SE_KIND_GEN2 branch). ---------------------------------------------------------- */
static void test_clock_fix_splits_gen1_gen2(void) {
  CHECK(nav_avail(NV_CLOCK, SE_KIND_GEN1) == NAV_NOT_IN_GAME, "Clock fix: Gen 1 has no RTC at all");
  CHECK(nav_avail(NV_CLOCK, SE_KIND_GEN2) == NAV_OK, "Clock fix: Gen 2's own Clock screen is wired (BACKLOG #86/#108)");
  const char* w1 = nav_avail_why(NV_CLOCK, SE_KIND_GEN1);
  const char* w2 = nav_avail_why(NV_CLOCK, SE_KIND_GEN2);
  CHECK(strcmp(w1, w2) != 0, "Clock fix: Gen 1 and Gen 2 reasons are worded differently");
  printf("(E) Clock fix: NOT_IN_GAME on Gen 1, OK on Gen 2\n");
}

/* ---- (F) a representative COMING_SOON row and a representative NOT_IN_GAME row,
 * both Game Boy kinds, matching the brief's own worked examples verbatim. ------------ */
static void test_representative_rows(void) {
  /* U4 (BACKLOG #67): Red/Yellow's own Item bag is wired -- Gen 1 is NAV_OK.
   * U5: Gold/Silver/Crystal's own Pack (design sec 1.4) is wired too -- Gen 2
   * is NAV_OK now as well. */
  CHECK(nav_avail(NV_BAG, SE_KIND_GEN1) == NAV_OK, "Bag: wired up on Gen 1 (U4, BACKLOG #67)");
  CHECK(nav_avail(NV_BAG, SE_KIND_GEN2) == NAV_OK, "Pack: wired up on Gen 2 too (U5, BACKLOG #67)");
  CHECK(nav_avail(NV_POKEBLOCK, SE_KIND_GEN1) == NAV_NOT_IN_GAME, "Blocks: Gen 1 never had Pokeblocks");
  CHECK(nav_avail(NV_POKEBLOCK, SE_KIND_GEN2) == NAV_NOT_IN_GAME, "Blocks: Gen 2 never had Pokeblocks");
  /* Per-gen wording, not one shared string copy-pasted across both kinds. */
  CHECK(strcmp(nav_avail_why(NV_POKEBLOCK, SE_KIND_GEN1), nav_avail_why(NV_POKEBLOCK, SE_KIND_GEN2)) != 0,
        "Blocks: Gen 1 and Gen 2 reasons name their own generation");
  CHECK(nav_avail(NV_GB, SE_KIND_GEN1) == NAV_BANK_ONLY, "GB import row on a Gen 1 save: deposit-first procedure");
  /* BACKLOG #120 S2 / #239 review fix: the Bank is now reachable from a GB session,
   * so the GB-import row's why-text points at the correct, deposit-first procedure
   * instead of promising a still-missing feature OR naming an empty Bank. */
  CHECK(strcmp(nav_avail_why(NV_GB, SE_KIND_GEN1), "Deposit it to the Bank first.") == 0,
        "GB import row: why-text now points at the deposit-first procedure (BACKLOG #120 S2 / #239)");
  /* BACKLOG #90: gb_fly.h's bitfield core + pdna_gbfly.c's screen are wired for
   * both generations now -- Fly moves from "coming soon" to genuinely OK. */
  CHECK(nav_avail(NV_FLY, SE_KIND_GEN1) == NAV_OK, "Fly: wired up on Gen 1 (BACKLOG #90)");
  CHECK(nav_avail(NV_FLY, SE_KIND_GEN2) == NAV_OK, "Fly: wired up on Gen 2 too (BACKLOG #90)");
  /* BACKLOG #91 M1/M1-G2: Map is wired on both generations now -- Gen 1's
   * (M1) and Gen 2's (M1-G2) own read-only current-map views. */
  CHECK(nav_avail(NV_MAP, SE_KIND_GEN1) == NAV_OK, "Map: wired up on Gen 1 (M1, BACKLOG #91)");
  CHECK(nav_avail(NV_MAP, SE_KIND_GEN2) == NAV_OK, "Map: wired up on Gen 2 too (M1-G2, BACKLOG #91)");
  printf("(F) representative COMING_SOON / NOT_IN_GAME rows match the brief\n");
}

/* ---- (G) every one of the 19 PDNA_NAV_ITEMS rows is covered by the GB table -------- */
static void test_every_row_covered(void) {
  /* A row this table forgot would fall back to the -1/"not found" path inside
   * nav_avail.c's gb_col() and answer NAV_OK -- indistinguishable from a genuinely
   * built row by return value alone, so cross-check against the brief's own 19-item
   * classification instead: every row is EITHER coming-soon-or-ok (never refused as
   * NOT_IN_GAME) except the six Hoenn/Frontier-shaped features and half of Clock fix. */
  /* BACKLOG #89: NV_BATTLEREC moved OUT of this bucket into ok_both below -- the
   * "Records" row now hosts the Hall of Fame on a Game Boy save (both generations
   * record one), unlike every other row still in this list. */
  static const int not_in_game_gen1[] = {
    NV_CLOCK, NV_MIRAGE, NV_SECRET, NV_POKEBLOCK, NV_EVENTS, NV_FRONTIER,
    NV_CONTEST   /* BACKLOG #60: RSE-only, same shape as the other 6 */
  };
  for (int i = 0; i < (int)(sizeof not_in_game_gen1 / sizeof not_in_game_gen1[0]); i++)
    CHECK(nav_avail(not_in_game_gen1[i], SE_KIND_GEN1) == NAV_NOT_IN_GAME,
          "Gen 1: every Hoenn/Frontier-shaped row (+Clock/Contest) is NOT_IN_GAME");

  /* U5: NV_BAG is now NAV_OK on BOTH kinds (Gen 1's own Item bag, U4; Gen 2's
   * own Pack, U5) -- checked separately below, alongside the OK-on-both rows.
   * BACKLOG #90/#91 (M1 + M1-G2): NV_FLY and NV_MAP moved out of this bucket
   * into ok_both -- both generations' own read-only current-map views are wired
   * now, so Map no longer splits per-gen the way NV_CLOCK does.
   * BACKLOG #87: NV_DEX moved OUT too -- gb_dex.c + pdna_gbdex.c wire the
   * shared Pokedex screen on both kinds, checked in ok_both below. */
  /* BACKLOG #239 review fix: NV_GB moved OUT of this bucket -- the GB_TABLE row
   * itself is now NAV_BANK_ONLY on both Game Boy kinds too (checked in (I) above),
   * not NAV_COMING_SOON, since the row was wired and deliberately removed rather
   * than never built. */
  static const int coming_soon_both[] = {
    /* NV_PARTY moved to ok_both (P472 L1 AU1-03); NV_FLY (#90), NV_DATA (#88), NV_BATTLEREC (#89), NV_DEX (#87),
     * NV_MAP (#91 M1-G2) and NV_BANK (#120 S2) moved too */
    NV_XFER   /* BACKLOG #150 S150-11: the TRANSFERS screen only reads a Gen-3 PC
              * (app_gen3_pc_live()), which a raw Game Boy session never has --
              * same "open it from the other side" shape as NV_GB above */
  };
  for (int i = 0; i < (int)(sizeof coming_soon_both / sizeof coming_soon_both[0]); i++) {
    CHECK(nav_avail(coming_soon_both[i], SE_KIND_GEN1) == NAV_COMING_SOON,
          "Gen 1: every not-yet-wired row is COMING_SOON");
    CHECK(nav_avail(coming_soon_both[i], SE_KIND_GEN2) == NAV_COMING_SOON,
          "Gen 2: every not-yet-wired row is COMING_SOON");
  }
  CHECK(nav_avail(NV_GB, SE_KIND_GEN1) == NAV_BANK_ONLY, "Gen 1: NV_GB is NAV_BANK_ONLY (#239), not COMING_SOON");
  CHECK(nav_avail(NV_GB, SE_KIND_GEN2) == NAV_BANK_ONLY, "Gen 2: NV_GB is NAV_BANK_ONLY (#239), not COMING_SOON");

  /* BACKLOG #85: NV_DAYCARE moved from coming-soon to OK-both -- gb_daycare.c's core
   * is wired up on both Gen 1 (one slot, level-up only) and Gen 2 (two slots +
   * compatibility + egg). BACKLOG #90: NV_FLY joins the same bucket -- wired for
   * both generations too. BACKLOG #88: NV_DATA (Flags & counters, pdna_gbflags.c)
   * joins it as well; BACKLOG #89: NV_BATTLEREC hosts the Hall of Fame; BACKLOG #87:
   * NV_DEX -- the shared pdna_dex_screen (species-capped) is wired on both kinds via
   * pdna_gbdex.c. BACKLOG #91 (M1 + M1-G2): NV_MAP joins it too -- both generations'
   * own read-only current-map views are wired now. BACKLOG #120 S2: NV_BANK joins too --
   * the Bank is now reachable from a GB session (UP past the tabs). */
  static const int ok_both[] = { NV_TRAINER, NV_SETTINGS, NV_BACK, NV_BAG, NV_DAYCARE, NV_FLY, NV_DATA,
                                 NV_BATTLEREC /* BACKLOG #89: the Hall of Fame */, NV_DEX /* BACKLOG #87 */,
                                 NV_MAP /* BACKLOG #91 M1-G2 */, NV_BANK /* BACKLOG #120 S2 */,
                                 NV_HISTORY /* #234 s4: the journal runs over a Game Boy save too */,
                                 NV_PARTY /* P472 L1 AU1-03: opens the grid on the party pseudo-box, as Gen 3 opens its party */ };
  for (int i = 0; i < (int)(sizeof ok_both / sizeof ok_both[0]); i++) {
    CHECK(nav_avail(ok_both[i], SE_KIND_GEN1) == NAV_OK, "Gen 1: Trainer/Settings/Back/Bag/Daycare/Fly/Data/Records/Dex/Map/Bank are NAV_OK");
    CHECK(nav_avail(ok_both[i], SE_KIND_GEN2) == NAV_OK, "Gen 2: Trainer/Settings/Back/Pack/Daycare/Fly/Data/Records/Dex/Map/Bank are NAV_OK");
  }
  /* Explicit BACKLOG #120 S2 pair, per the brief -- redundant with the loop above
   * but names the row directly rather than only via the shared array. */
  CHECK(nav_avail(NV_BANK, SE_KIND_GEN1) == NAV_OK, "Bank: reachable from a GB session (BACKLOG #120 S2)");
  CHECK(nav_avail(NV_BANK, SE_KIND_GEN2) == NAV_OK, "Bank: reachable from a GB session (BACKLOG #120 S2)");
  CHECK(nav_avail(NV_PARTY, SE_KIND_GEN1) == NAV_OK, "Party: NAV_OK on Gen 1 (P472 L1 AU1-03, was COMING_SOON)");
  CHECK(nav_avail(NV_PARTY, SE_KIND_GEN2) == NAV_OK, "Party: NAV_OK on Gen 2 (P472 L1 AU1-03, was COMING_SOON)");

  /* 7 NOT_IN_GAME (gen1-list, Clock counted once, + BACKLOG #60's NV_CONTEST --
   * BACKLOG #89 dropped this from 8 to 7 when NV_BATTLEREC moved to ok_both) + the
   * COMING_SOON-both and OK-both arrays' own sizes, derived instead of hand-tallied
   * so a row silently added to PDNA_NAV_ITEMS without a matching GB_TABLE entry
   * cannot hide behind a stale literal count. NV_MAP is now inside ok_both
   * (BACKLOG #91 M1-G2), so there is no more separate per-gen "split" row to add. */
  const int n_coming = (int)(sizeof coming_soon_both / sizeof coming_soon_both[0]);
  const int n_ok = (int)(sizeof ok_both / sizeof ok_both[0]);
  /* BACKLOG #239 review fix: NV_GB is its own bucket now (NAV_BANK_ONLY, +1),
   * distinct from both COMING_SOON-both and OK-both -- accounted for explicitly
   * rather than folded into either derived count. */
  const int n_bank_only = 1;   /* NV_GB */
  CHECK(7 + n_coming + n_ok + n_bank_only == NV_COUNT,
        "row classification accounts for all PDNA_NAV_ITEMS (7 NOT_IN_GAME + COMING_SOON-both + OK-both + BANK_ONLY)");
  printf("(G) every PDNA_NAV_ITEMS row is classified (7 NOT_IN_GAME + %d COMING_SOON-both + "
        "%d OK-both + %d BANK_ONLY == %d)\n", n_coming, n_ok, n_bank_only, NV_COUNT);

  /* Gen 2 differs from Gen 1 in EXACTLY one remaining cell: Clock (Gen 1's
   * NOT_IN_GAME to Gen 2's own NAV_OK, test (E) above) -- Map is now symmetric on
   * both generations (BACKLOG #91 M1-G2), so Gen 2's own count is 6 NOT_IN_GAME +
   * the same derived COMING_SOON-both and OK-both sizes + Clock == NV_COUNT too.
   * D6 review (b86): don't just narrate it -- actually check the Gen-2 cells for
   * the other 6 not_in_game_gen1 rows. */
  for (int i = 0; i < (int)(sizeof not_in_game_gen1 / sizeof not_in_game_gen1[0]); i++) {
    if (not_in_game_gen1[i] == NV_CLOCK) continue;   /* Gen 2's one differing NOT_IN_GAME cell, test (E) */
    CHECK(nav_avail(not_in_game_gen1[i], SE_KIND_GEN2) == NAV_NOT_IN_GAME,
          "Gen 2: every Hoenn/Frontier-shaped row except Clock stays NOT_IN_GAME");
  }
  CHECK(6 + n_coming + n_ok + n_bank_only + 1 == NV_COUNT,
        "Gen 2's row classification (6 NOT_IN_GAME + COMING_SOON-both + OK-both + BANK_ONLY + Clock) accounts for all rows too");
}

/* ---- (H) defensive: out-of-range nv_item / save_kind never misbehaves -------------- */
static void test_out_of_range(void) {
  CHECK(nav_avail(-1, SE_KIND_GEN1) == NAV_OK, "negative nv_item: degrades to NAV_OK");
  CHECK(nav_avail(NV_COUNT, SE_KIND_GEN1) == NAV_OK, "nv_item == NV_COUNT: degrades to NAV_OK");
  CHECK(nav_avail(NV_COUNT + 99, SE_KIND_GEN2) == NAV_OK, "wildly out-of-range nv_item: NAV_OK");
  CHECK(nav_avail(NV_PARTY, 99) == NAV_OK, "out-of-range save_kind: treated like a Gen-3 kind (NAV_OK)");
  CHECK(nav_avail(NV_PARTY, -1) == NAV_OK, "negative save_kind: treated like a Gen-3 kind (NAV_OK)");
  const char* w = nav_avail_why(-1, -1);
  CHECK(w != 0 && w[0] != '\0', "out-of-range pair: nav_avail_why still non-empty");
  printf("(H) out-of-range nv_item/save_kind: NAV_OK, non-empty reason, no crash\n");
}

int main(void) {
  test_every_pair_defined();
  test_gen3_kinds_all_ok();
  test_gen3_nv_gb_gated();
  test_settings_back_ok_everywhere();
  test_trainer_ok_on_gb();
  test_clock_fix_splits_gen1_gen2();
  test_representative_rows();
  test_every_row_covered();
  test_out_of_range();

  printf("\n%d checks, %d FAILED\n", checks, fails);
  return fails ? 1 : 0;
}
