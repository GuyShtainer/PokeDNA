/* Host (PC) test for the Emerald Battle Record parser (save sector 31). The Emerald
 * fixture contains a REAL recorded battle (sentinel 9D B3 00 00 at 0x1F000), so this
 * validates sentinel + checksum + field decode against ground truth; the Ruby fixture
 * must scan as "no record". Build + run:
 *   cc -std=c11 -I source tests/host_record_test.c source/gen3_record.c \
 *      source/gen3_frontier.c source/gen3_save.c source/gen3_mon.c \
 *      source/gen3_dex.c source/gen3_flags.c -o /tmp/hr && /tmp/hr
 * (gen3_record now delegates its lane offsets to gen3_frontier — one table in the tree.)
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_record.h"
#include "gen3_save.h"
#include "gen3_mon.h"

static int g_fail = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); g_fail++; } } while (0)

static uint8_t g_buf[G3_SAVE_FILE_SIZE];

static uint32_t load(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { return 0; }
  uint32_t n = (uint32_t)fread(g_buf, 1, sizeof g_buf, f);
  fclose(f);
  return n;
}

/* Built sectors: copy the fixture sector, change fields at struct offsets, redo the byte-sum. */
static uint8_t g_sec[G3_SECTOR_SIZE];
static void put16(uint8_t* sec, uint32_t off, uint16_t v) { sec[4 + off] = (uint8_t)v; sec[5 + off] = (uint8_t)(v >> 8); }
static void put32(uint8_t* sec, uint32_t off, uint32_t v) { put16(sec, off, (uint16_t)v); put16(sec, off + 2, (uint16_t)(v >> 16)); }
static void fixsum(uint8_t* sec) {
  uint32_t s = 0;
  for (uint32_t i = 0; i < 3964; i++) s += sec[4 + i];
  put32(sec, 3964, s);
}

static void put_name(uint8_t* sec, uint32_t off, const char* t) {   /* Gen-3 charset, A=0xBB, EOS 0xFF */
  memset(sec + 4 + off, 0xFF, 8);
  for (int i = 0; t[i] && i < 7; i++) sec[4 + off + i] = (uint8_t)(0xBB + (t[i] - 'A'));
}
/* Opponent line of a built sector (copy of the fixture's, then the fields). */
static void opp_line(const uint8_t* sec, const char* ta, const char* tb, char out[56]) {
  G3RecordInfo x;
  (void)g3_record_scan_sector(sec, &x);
  g3_record_opponent_line(sec, &x, ta, tb, out);
}
static G3OppKind kind_of(uint8_t* sec, uint16_t id) {
  G3RecordInfo x; G3RecordOpp o;
  put16(sec, 1268, id); put32(sec, 1260, 0x0C); fixsum(sec);
  (void)g3_record_scan_sector(sec, &x);
  (void)g3_record_opponent(sec, &x, 0, &o);
  return o.kind;
}

int main(void) {
  /* Check required fixtures first */
  const char* emerald_fixture = "tests/fixtures/POKEMON_EMER_BPEE00.sav";
  uint32_t sz = load(emerald_fixture);
  if (!sz) { printf("SKIP (fixture absent: %s)\n", emerald_fixture); return 0; }

  /* ---- Emerald fixture: has a real record ---- */
  CHECK(sz == G3_SAVE_FILE_SIZE, "emerald fixture is 128 KiB");
  G3RecordInfo ri;
  bool present = g3_record_scan(g_buf, sz, &ri);
  CHECK(present && ri.present, "emerald: record present (sentinel)");
  CHECK(ri.checksum_ok, "emerald: struct byte-sum checksum matches");
  CHECK(ri.flags_ok, "emerald: battleFlags plausible");
  CHECK(ri.facility <= 6, "emerald: facility in range");
  CHECK(ri.multiplayer_id < 4, "emerald: multiplayerId in range");
  CHECK(ri.names[ri.multiplayer_id][0] != 0, "emerald: recording player has a name");
  printf("record: %s, %s, seed=%08x, oppA=%u oppB=%u, player=\"%s\" (%s)\n",
         g3_record_facility_name(ri.facility), ri.lvl_mode ? "Open Level" : "Level 50",
         ri.rng_seed, ri.opponent_a, ri.opponent_b,
         ri.names[ri.multiplayer_id], ri.genders[ri.multiplayer_id] ? "F" : "M");
  for (int p = 0; p < 4; p++)
    if (ri.names[p][0] || ri.lane_len[p])
      printf("  player %d: \"%s\" inputs=%d bytes\n", p, ri.names[p], ri.lane_len[p]);

  /* both teams decode with the standard box-mon kernel (first 80 B of each 100-B mon) */
  for (int side = 0; side < 2; side++) {
    const uint8_t* party = g3_record_party(g_buf, side);
    int n = 0;
    for (int i = 0; i < 6; i++) {
      PkMon m;
      if (!pk_decode_mon(party + (uint32_t)i * G3_REC_MON_SIZE, false, &m) || !m.species) continue;
      CHECK(!m.isBadEgg, "record mon decodes with a clean checksum");
      CHECK(m.species >= 1 && m.species <= 411, "record mon species in range");
      uint8_t lvl = party[(uint32_t)i * G3_REC_MON_SIZE + 84];   /* plaintext battle level */
      printf("  %s mon %d: species=%u \"%s\" Lv%u\n",
             side ? "opponent" : "player  ", i, m.species, m.nickname, lvl);
      n++;
    }
    CHECK(n >= 1, "each side has at least one mon");
  }

  /* ---- g3_record_scan_sector: the BACKLOG #32 .rec-browser entry point ----
   * A .rec export is a byte-exact copy of save + G3_REC_SECTOR_OFF (see
   * pdna_main.c's sf_write_verified(path, g_save + G3_REC_SECTOR_OFF, G3_SECTOR_SIZE)
   * call), so a standalone 4 KiB blob starting at that offset must scan IDENTICALLY
   * to g3_record_scan(g_buf, sz, ...) above -- proving g3_record_scan's delegation
   * introduced no drift and that a staged file preview renders the same data the
   * live page does. */
  /* An ISOLATED copy, not a window into the 128 KiB fixture: after the refactor
   * g3_record_scan IS scan_sector on that window, so window-vs-window comparisons are
   * tautologies (review proved it by mutation: a wrong RO_ offset and a 1-byte
   * overread both passed them). The standalone blob makes the memcmp load-bearing --
   * an overread past sec4k[4095] now reads bytes that differ from the save's -- and
   * the ground-truth constants catch offset drift that structure alone cannot. */
  static uint8_t g_blob[G3_SECTOR_SIZE + 64];
  memset(g_blob, 0xA5, sizeof g_blob);               /* poison past the sector */
  memcpy(g_blob, g_buf + G3_REC_SECTOR_OFF, G3_SECTOR_SIZE);
  G3RecordInfo rs;
  bool present2 = g3_record_scan_sector(g_blob, &rs);
  CHECK(present2 == present, "scan_sector: standalone blob, same presence");
  CHECK(memcmp(&rs, &ri, sizeof rs) == 0, "scan_sector: reads ONLY within the 4 KiB sector");
  CHECK(ri.rng_seed == 0x2E463A77u && ri.facility == 4,
        "emerald: seed/facility ground truth (catches RO_ offset drift)");
  CHECK(g3_record_party_sector(g_blob, 0) == g_blob + (G3_REC_STRUCT_OFF - G3_REC_SECTOR_OFF),
        "party_sector: side 0 at the struct base inside the blob");
  CHECK(g3_record_party_sector(g_blob, 1) == g3_record_party_sector(g_blob, 0) + 600,
        "party_sector: side 1 exactly 600 bytes after side 0");
  G3RecordInfo rn;
  CHECK(!g3_record_scan_sector(NULL, &rn), "scan_sector: NULL blob refuses");
  CHECK(!rn.present, "scan_sector: NULL blob leaves *out zeroed");

  /* ---- step 1: a multiplayer id above 3 is refused with a zeroed result ---- */
  {
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    G3RecordInfo x;
    put16(g_sec, 1274, 3); fixsum(g_sec);
    CHECK(g3_record_scan_sector(g_sec, &x) && x.present && x.multiplayer_id == 3, "mpid 3 accepted");
    put16(g_sec, 1274, 4); fixsum(g_sec);
    CHECK(!g3_record_scan_sector(g_sec, &x), "mpid 4 refused");
    CHECK(!x.present && x.rng_seed == 0 && x.battle_flags == 0 && x.names[0][0] == 0, "mpid 4: result zeroed");
    put16(g_sec, 1274, 0xFFFF); fixsum(g_sec);
    CHECK(!g3_record_scan_sector(g_sec, &x) && !x.present && x.rng_seed == 0, "mpid 0xFFFF refused and zeroed");
  }

  /* ---- step 2: teams, opponents ---- */
  {
    static const uint16_t sp[2][3] = { {8, 102, 58}, {316, 170, 363} };
    static const uint16_t it[2][3] = { {196, 140, 136}, {142, 221, 135} };
    static const uint16_t mv[2][3][4] = {
      { {352,44,189,281}, {93,246,73,113}, {172,44,46,97} },
      { {290,185,104,215}, {209,291,109,36}, {345,92,320,178} } };
    for (int side = 0; side < 2; side++) {
      uint8_t sl[6];
      int n = g3_record_team_slots(g_blob, side, sl);
      CHECK(n == 3, "team slots: 3 mons per side");
      for (int k = 0; k < 3 && k < n; k++) {
        PkMon m;
        const uint8_t* mon = g3_record_party_sector(g_blob, side) + (uint32_t)sl[k] * G3_REC_MON_SIZE;
        CHECK(pk_decode_mon(mon, false, &m) && m.species == sp[side][k], "team: species");
        CHECK(m.heldItem == it[side][k], "team: held item");
        CHECK(memcmp(m.moves, mv[side][k], sizeof m.moves) == 0, "team: moves");
        CHECK(mon[84] == 50, "team: level 50");
        CHECK(m.nature == pk_nature(m.personality) && m.nature < 25, "team: nature");
      }
    }
    char ln[56];
    opp_line(g_blob, "LIZBETH", NULL, ln);
    CHECK(strcmp(ln, "Single vs LIZBETH") == 0, "line: named trainer");
    opp_line(g_blob, NULL, NULL, ln);
    CHECK(strcmp(ln, "Single vs Trainer #70") == 0, "line: unnamed trainer");
    opp_line(g_blob, "", NULL, ln);
    CHECK(strcmp(ln, "Single vs Trainer #70") == 0, "line: empty name is unnamed");
    G3RecordInfo ri0; G3RecordOpp o;
    (void)g3_record_scan_sector(g_blob, &ri0);
    CHECK(!g3_record_opponent(g_blob, &ri0, 1, &o), "fixture: no opponent B (bit 15 clear)");

    /* kinds: each edge */
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    CHECK(kind_of(g_sec, 299) == G3_OPP_TRAINER, "kind 299 trainer");
    CHECK(kind_of(g_sec, 300) == G3_OPP_FRIEND, "kind 300 friend");
    CHECK(kind_of(g_sec, 399) == G3_OPP_FRIEND, "kind 399 friend");
    CHECK(kind_of(g_sec, 400) == G3_OPP_APPRENTICE, "kind 400 apprentice");
    CHECK(kind_of(g_sec, 499) == G3_OPP_APPRENTICE, "kind 499 apprentice");
    CHECK(kind_of(g_sec, 500) == G3_OPP_TRAINER, "kind 500 trainer");
    CHECK(kind_of(g_sec, 1021) == G3_OPP_TRAINER, "kind 1021 trainer");
    CHECK(kind_of(g_sec, 1022) == G3_OPP_BRAIN, "kind 1022 brain");
    CHECK(kind_of(g_sec, 1023) == G3_OPP_TRAINER, "kind 1023 trainer");
    CHECK(kind_of(g_sec, 2048) == G3_OPP_LINK && kind_of(g_sec, 3072) == G3_OPP_LINK, "kind 2048/3072 link");

    /* Tower link multi: the game's own words (bits 0,3,6,8,23,25, +2,31 on the master); bit 15 is never set */
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    put32(g_sec, 1260, 0x02800149u); put16(g_sec, 1268, 70); put16(g_sec, 1270, 71);
    fixsum(g_sec);
    opp_line(g_sec, "AAA", "BBB", ln);
    CHECK(strcmp(ln, "Multi vs AAA and BBB") == 0, "tower link multi: trainers");
    put32(g_sec, 1260, 0x8280014Du); fixsum(g_sec);
    opp_line(g_sec, "AAA", "BBB", ln);
    CHECK(strcmp(ln, "Multi vs AAA and BBB") == 0, "tower link multi, master: trainers");
    /* the recorder: index 0 unless bit 25; a local record keeps a stale id */
    { G3RecordInfo s; memset(&s, 0, sizeof s);
      s.battle_flags = 0x00010108u; s.multiplayer_id = 1; CHECK(g3_record_self(&s) == 0, "self: local record ignores a stale id");
      s.battle_flags = 1u << 25;    s.multiplayer_id = 2; CHECK(g3_record_self(&s) == 2, "self: link record uses the id"); }
    CHECK(g3_record_replayable(0x108u, 3) && !g3_record_replayable(0x108u, 4)
          && !g3_record_replayable(0, 0) && !g3_record_replayable(0x10Au, 0), "import check: id, zero flags, bad bit");
    /* a multi battle leaves empty lanes between filled ones */
    { static uint8_t gap[G3_SECTOR_SIZE]; uint8_t sl[6];
      memcpy(gap, g_blob, G3_SECTOR_SIZE); memset(gap + 4 + 100, 0, 100);
      int n = g3_record_team_slots(gap, 0, sl);
      CHECK(n == 2 && sl[0] == 0 && sl[1] == 2, "team slots: an empty lane is skipped, lanes kept"); }
    /* plain link single: opponent = names[mpid ^ 1] */
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    put32(g_sec, 1260, 1u << 25); put16(g_sec, 1274, 2);
    put_name(g_sec, 1200 + 16, "ME"); put_name(g_sec, 1200 + 24, "THEM"); put_name(g_sec, 1200 + 8, "XX");
    fixsum(g_sec);
    opp_line(g_sec, "AAA", "BBB", ln);
    CHECK(strcmp(ln, "Link vs THEM") == 0, "link single: names[mpid^1]");
    /* link multi: battlers[] decides; self = 1 at position 0, partner 3 (pos 2), foes 2 (pos 1) and 0 (pos 3) */
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    put32(g_sec, 1260, (1u << 25) | (1u << 6)); put16(g_sec, 1274, 1);
    g_sec[4 + 1264 + 0] = 3; g_sec[4 + 1264 + 1] = 0; g_sec[4 + 1264 + 2] = 2; g_sec[4 + 1264 + 3] = 1;
    put_name(g_sec, 1200 + 0, "FOEB"); put_name(g_sec, 1200 + 8, "ME"); put_name(g_sec, 1200 + 16, "FOEA"); put_name(g_sec, 1200 + 24, "MATE");
    fixsum(g_sec);
    opp_line(g_sec, NULL, NULL, ln);
    /* self=1 -> battler 0; A = battler 0^1 = 1 -> player 3 ("MATE"); B = 0^3 = 3 -> player 0 ("FOEB") */
    CHECK(strcmp(ln, "Link vs MATE and FOEB") == 0, "link multi: battlers ^1 for A, ^3 for B");
    /* B only with bit 15 (single/double trainers) */
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    put32(g_sec, 1260, 0x0C | (1u << 15)); put16(g_sec, 1270, 71); fixsum(g_sec);
    opp_line(g_sec, "AAA", "BBB", ln);
    CHECK(strcmp(ln, "Single vs AAA and BBB") == 0, "bit 15 gives B");
    /* friends: the one stored name goes to A; to B only if A is no friend; two friends -> second "Friend" */
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    put32(g_sec, 1260, 0x0C | (1u << 15)); put16(g_sec, 1268, 350); put16(g_sec, 1270, 360);
    put_name(g_sec, 1284, "BUDDY"); fixsum(g_sec);
    opp_line(g_sec, NULL, NULL, ln);
    CHECK(strcmp(ln, "Single vs BUDDY and Friend") == 0, "two friends: A names, B plain");
    put16(g_sec, 1268, 70); fixsum(g_sec);
    opp_line(g_sec, "AAA", NULL, ln);
    CHECK(strcmp(ln, "Single vs AAA and BUDDY") == 0, "friend as B takes the name when A is no friend");
    put16(g_sec, 1268, 400); put16(g_sec, 1270, 1022); fixsum(g_sec);
    opp_line(g_sec, NULL, NULL, ln);
    CHECK(strcmp(ln, "Single vs Apprentice and Frontier Brain") == 0, "apprentice and brain words");
    /* doubles / multi words and the widest line */
    memcpy(g_sec, g_blob, G3_SECTOR_SIZE);
    put32(g_sec, 1260, 0x0D); fixsum(g_sec);
    opp_line(g_sec, NULL, NULL, ln);
    CHECK(strncmp(ln, "Double vs ", 10) == 0, "double word");
    put32(g_sec, 1260, 0x4C | (1u << 15)); put16(g_sec, 1268, 299); put16(g_sec, 1270, 298); fixsum(g_sec);
    opp_line(g_sec, NULL, NULL, ln);
    CHECK(strcmp(ln, "Multi vs Trainer #299 and Trainer #298") == 0, "multi word, widest line");
  }

  /* ---- Ruby fixture: must have NO record ---- */
  const char* ruby_fixture = "tests/fixtures/POKEMON_RUBY_AXVE02.sav";
  sz = load(ruby_fixture);
  if (sz) {
    G3RecordInfo rr;
    CHECK(!g3_record_scan(g_buf, sz, &rr), "ruby: no record (RS predate the Frontier)");
  } else {
    printf("SKIP (fixture absent: POKEMON_RUBY_AXVE02.sav)\n");
  }

  /* ---- truncated (64 KiB) save: must refuse before touching 0x1F000 ---- */
  G3RecordInfo rt;
  CHECK(!g3_record_scan(g_buf, 0x10000, &rt), "64 KiB dump: no sector 31, scan refuses");

  if (g_fail) { printf("FAILURES: %d\n", g_fail); return 1; }
  printf("OK: host_record_test (0 failures)\n");
  return 0;
}
