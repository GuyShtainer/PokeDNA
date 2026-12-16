/* B525 tests 3-5: the Gen-3 status condition through decode, the pure-C write path and the refusals.
 *
 *   cc -std=c11 -O2 -Wall -Wextra -I source -I tests tests/host_status_g3_test.c \
 *      source/status_cond.c source/gen3_save.c source/gen3_edit.c source/gen3_mon.c \
 *      source/data_tables.c source/gen3_daycare.c \
 *      -o /tmp/hstg3 && /tmp/hstg3
 *
 * (gen3_edit.c's learnset/evolution references resolve through the weak fallbacks, as in
 * tests/host_contest_test.c.) Corpus: Sapphire.sav (party idx1 PAR, idx0 HP 0), the Emerald
 * fixture (a clean party for the write), Emerald.sav (one real box record). All read-only. */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#include "status_cond.h"
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_edit.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("  FAIL: %s\n", msg); fails++; } } while (0)

static uint8_t g_save[262144];

static uint32_t load(const char* path, uint8_t* buf, uint32_t cap) {
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  uint32_t n = (uint32_t)fread(buf, 1, cap, f); fclose(f);
  return n;
}

static uint32_t sector_off(const uint8_t* save, int slot, int id) {
  int idx = gen3_find_section(save, slot, id);
  return idx < 0 ? 0xFFFFFFFFu : (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)idx * G3_SECTOR_SIZE;
}

/* ---- test 3 ---- */
static void test3(void) {
  char path[512]; snprintf(path, sizeof path, "%s/Sapphire.sav", PDNA_ROMS);
  uint32_t sz = load(path, g_save, sizeof g_save);
  if (!sz) { printf("skip test 3 (%s not found)\n", path); return; }
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  Gen3SaveInfo info;
  CHECK(gen3_parse(g_save, sz, &info) && gen3_read_saveblock1(g_save, info.slot, sb1), "Sapphire parses");
  PkMon m0, m1; char tg[8];
  for (int i = 0; i < sb1[SB1_OFF_PARTY_COUNT] && i < 6; i++) {          /* the party, for the record */
    PkMon pm; const uint8_t* r = sb1 + SB1_OFF_PARTY + i * 100;
    if (pk_decode_mon(r, true, &pm))
      printf("  Sapphire party idx%d: species %u Lv%u hp %u status 0x%02x\n", i, pm.species, pm.level, (unsigned)(r[0x56] | (r[0x57] << 8)), pm.status);
  }
  CHECK(sb1[SB1_OFF_PARTY_COUNT] >= 2, "Sapphire party has >= 2");
  CHECK(pk_decode_mon(sb1 + SB1_OFF_PARTY, true, &m0) && pk_decode_mon(sb1 + SB1_OFF_PARTY + 100, true, &m1), "decode");
  uint16_t hp0 = (uint16_t)(sb1[SB1_OFF_PARTY + 0x56] | (sb1[SB1_OFF_PARTY + 0x57] << 8));
  uint16_t hp1 = (uint16_t)(sb1[SB1_OFF_PARTY + 100 + 0x56] | (sb1[SB1_OFF_PARTY + 100 + 0x57] << 8));
  CHECK(hp0 == 0, "idx0 has HP 0");
  CHECK(m1.status == 0x40, "idx1 status byte 0x40");
  (void)sc_tag(3, m0.status, hp0, tg, sizeof tg); CHECK(strcmp(tg, "FNT") == 0, "idx0 tag FNT");
  (void)sc_tag(3, m1.status, hp1, tg, sizeof tg); CHECK(strcmp(tg, "PAR") == 0, "idx1 tag PAR");
  /* every box slot: a box record stores none (decoded status 0). Walk sections 5..13 as one stream. */
  int nbox = 0, bad = 0;
  uint8_t pc[G3_SECTOR_DATA_SIZE * 9]; uint32_t have = 0;
  for (int id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    uint32_t o = sector_off(g_save, info.slot, id);
    if (o == 0xFFFFFFFFu) continue;
    memcpy(pc + have, g_save + o, G3_SECTOR_DATA_SIZE); have += G3_SECTOR_DATA_SIZE;
  }
  for (int i = 0; i < 420 && 4 + (i + 1) * 80 <= (int)have; i++) {
    PkMon b;
    if (!pk_decode_mon(pc + 4 + i * 80, false, &b) || b.species == 0) continue;
    nbox++; if (b.status != 0) bad++;
  }
  printf("  test 3: Sapphire idx0 FNT, idx1 PAR; %d box mons, %d with status\n", nbox, bad);
  CHECK(nbox > 0 && bad == 0, "every occupied box slot has status 0");
}

/* ---- test 4 ---- */
static uint8_t g_base[262144], g_work[262144];

/* Party idx0 of `save` -> status `target`, through sc_step + em_set_status + gen3_edit_commit,
 * then the 100 B go back into SaveBlock1 section 1 (the party's section) with its checksum fixed. */
static bool set_party0(uint8_t* save, uint32_t sz, uint8_t target) {
  Gen3SaveInfo info; static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  if (!gen3_parse(save, sz, &info) || !gen3_read_saveblock1(save, info.slot, sb1)) return false;
  uint8_t* rec = sb1 + SB1_OFF_PARTY;
  EditMon e; gen3_edit_load(rec, true, &e);
  uint8_t st = em_get_status(&e); int guard = 0;
  while (st != target && guard++ < 14) st = sc_step(3, st, 1);
  CHECK(st == target, "sc_step reaches the target");
  CHECK(em_set_status(&e, st), "em_set_status accepts on a live party mon");
  gen3_edit_commit(&e, rec);
  return gen3_write_full_section(save, info.slot, 1, sb1) != 0xFFFFFFFFu;
}

static void test4(void) {
  char path[512]; snprintf(path, sizeof path, "%s/tests/fixtures/POKEMON_EMER_BPEE00.sav", PDNA_MAIN);
  uint32_t sz = load(path, g_base, sizeof g_base);
  if (!sz) { snprintf(path, sizeof path, "tests/fixtures/POKEMON_EMER_BPEE00.sav"); sz = load(path, g_base, sizeof g_base); }
  if (!sz) { printf("skip test 4 (fixture not found)\n"); return; }
  Gen3SaveInfo info; static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  CHECK(gen3_parse(g_base, sz, &info) && gen3_read_saveblock1(g_base, info.slot, sb1), "fixture parses");
  CHECK(sb1[SB1_OFF_PARTY_COUNT] >= 1, "fixture has a party");
  const uint8_t* rec0 = sb1 + SB1_OFF_PARTY;
  CHECK(rec0[0x50] == 0 && rec0[0x51] == 0 && rec0[0x52] == 0 && rec0[0x53] == 0, "fixture party idx0 starts with status 0");
  CHECK(rec0[0x56] != 0 || rec0[0x57] != 0, "fixture party idx0 is alive");
  uint16_t sum0 = (uint16_t)(rec0[0x1C] | (rec0[0x1D] << 8));
  uint32_t secoff = sector_off(g_base, info.slot, 1);

  /* pass 1: OK -> TOX (0x80) */
  memcpy(g_work, g_base, sz);
  CHECK(set_party0(g_work, sz, 0x80), "TOX write path");
  Gen3SaveInfo i2; static uint8_t sb2[G3_SAVEBLOCK1_BYTES]; PkMon d;
  CHECK(gen3_parse(g_work, sz, &i2) && gen3_read_saveblock1(g_work, i2.slot, sb2), "re-open");
  const uint8_t* r = sb2 + SB1_OFF_PARTY;
  CHECK(r[0x50] == 0x80, "0x50 = 0x80 (TOX)");
  CHECK(r[0x51] == 0 && r[0x52] == 0 && r[0x53] == 0, "0x51-0x53 = 0");
  CHECK((uint16_t)(r[0x1C] | (r[0x1D] << 8)) == sum0, "per-mon sum (+0x1C) unchanged");
  CHECK(pk_decode_mon(r, true, &d) && d.status == 0x80, "re-decoded status TOX");
  int fid = -1; CHECK(gen3_verify_full_checksums(g_work, i2.slot, &fid), "all full checksums valid");
  { uint16_t cs = gen3_checksum(g_work + secoff, G3_SECTOR_DATA_SIZE);
    CHECK(cs == (uint16_t)(g_work[secoff + G3_OFF_CHECKSUM] | (g_work[secoff + G3_OFF_CHECKSUM + 1] << 8)), "section 1 sum = gen3_checksum"); }
  int ndiff = 0, bad = 0;
  uint32_t status_abs = secoff + SB1_OFF_PARTY + 0x50;
  for (uint32_t i = 0; i < sz; i++) if (g_work[i] != g_base[i]) {
    ndiff++;
    if (i != status_abs && i != secoff + G3_OFF_CHECKSUM && i != secoff + G3_OFF_CHECKSUM + 1) bad++;
  }
  printf("  test 4: TOX pass differs in %d bytes, %d outside {0x50, sector sum}\n", ndiff, bad);
  CHECK(bad == 0 && ndiff >= 2, "only 0x50 and the sector sum differ");

  { const char* dump = getenv("B525_TOX_OUT");        /* the retail check (test 6) boots this save */
    if (dump) { FILE* f = fopen(dump, "wb"); if (f) { (void)fwrite(g_work, 1, sz, f); (void)fclose(f); } } }

  /* stale toxic counter (0x0381) must come out identical to the clean TOX save */
  static uint8_t g_stale[262144];
  memcpy(g_stale, g_base, sz);
  { Gen3SaveInfo si; static uint8_t sbs[G3_SAVEBLOCK1_BYTES];
    CHECK(gen3_parse(g_stale, sz, &si) && gen3_read_saveblock1(g_stale, si.slot, sbs), "stale: parse");
    sbs[SB1_OFF_PARTY + 0x50] = 0x81; sbs[SB1_OFF_PARTY + 0x51] = 0x03;
    gen3_write_full_section(g_stale, si.slot, 1, sbs); }
  { Gen3SaveInfo si; static uint8_t sbs[G3_SAVEBLOCK1_BYTES]; EditMon e;
    CHECK(gen3_parse(g_stale, sz, &si) && gen3_read_saveblock1(g_stale, si.slot, sbs), "stale: re-parse");
    gen3_edit_load(sbs + SB1_OFF_PARTY, true, &e);
    CHECK(em_get_status(&e) == 0x81, "stale status read back");
    CHECK(em_set_status(&e, 0x80), "stale: set TOX");
    gen3_edit_commit(&e, sbs + SB1_OFF_PARTY);
    gen3_write_full_section(g_stale, si.slot, 1, sbs); }
  CHECK(memcmp(g_stale, g_work, sz) == 0, "stale 0x0381 -> TOX leaves no stale counter byte (== clean TOX save)");

  /* pass 2: TOX -> ... -> SLP3 (0x03), on top of the TOX save */
  { Gen3SaveInfo si; static uint8_t sbs[G3_SAVEBLOCK1_BYTES]; EditMon e;
    CHECK(gen3_parse(g_work, sz, &si) && gen3_read_saveblock1(g_work, si.slot, sbs), "pass 2: parse");
    gen3_edit_load(sbs + SB1_OFF_PARTY, true, &e);
    uint8_t st = em_get_status(&e); int g = 0;
    while (st != 0x03 && g++ < 14) st = sc_step(3, st, 1);              /* TOX -> BRN -> FRZ -> PAR -> OK -> SLP1.. */
    CHECK(st == 0x03, "cycle reaches SLP3");
    CHECK(em_set_status(&e, st), "set SLP3");
    gen3_edit_commit(&e, sbs + SB1_OFF_PARTY);
    gen3_write_full_section(g_work, si.slot, 1, sbs);
    CHECK(gen3_parse(g_work, sz, &si) && gen3_read_saveblock1(g_work, si.slot, sbs), "pass 2: re-open");
    CHECK(sbs[SB1_OFF_PARTY + 0x50] == 0x03 && sbs[SB1_OFF_PARTY + 0x51] == 0, "0x50 = 0x03, counter bytes 0");
    CHECK(gen3_verify_full_checksums(g_work, si.slot, &fid), "checksums valid after pass 2"); }
}

/* ---- test 5 ---- */
static void test5(void) {
  char path[512]; snprintf(path, sizeof path, "%s/Sapphire.sav", PDNA_ROMS);
  uint32_t sz = load(path, g_save, sizeof g_save);
  if (!sz) { printf("skip test 5 (Sapphire not found)\n"); return; }
  Gen3SaveInfo info; static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  CHECK(gen3_parse(g_save, sz, &info) && gen3_read_saveblock1(g_save, info.slot, sb1), "Sapphire parses");
  uint8_t rec[100], out[100]; memcpy(rec, sb1 + SB1_OFF_PARTY, 100);          /* idx0: HP 0 */
  EditMon e; gen3_edit_load(rec, true, &e);
  CHECK(!em_set_status(&e, 0x08), "fainted party mon: em_set_status refuses");
  gen3_edit_commit(&e, out); CHECK(memcmp(rec, out, 100) == 0, "fainted: 100 B identical");
  /* one Emerald box record */
  snprintf(path, sizeof path, "%s/Emerald.sav", PDNA_ROMS);
  sz = load(path, g_save, sizeof g_save);
  if (!sz) { printf("skip test 5 box half (Emerald not found)\n"); return; }
  CHECK(gen3_parse(g_save, sz, &info), "Emerald parses");
  uint32_t o = sector_off(g_save, info.slot, G3_SID_PKMN_STORAGE_START);
  uint8_t brec[80], bout[100]; bool found = false;
  for (int i = 0; i < 30 && !found; i++) {
    PkMon b; const uint8_t* p = g_save + o + 4 + i * 80;
    if (pk_decode_mon(p, false, &b) && b.species != 0 && !b.isEgg) { memcpy(brec, p, 80); found = true; }
  }
  CHECK(found, "Emerald box 1 has a mon");
  if (found) {
    EditMon be; gen3_edit_load(brec, false, &be);
    CHECK(!em_set_status(&be, 0x08), "box record: em_set_status refuses");
    CHECK(em_get_status(&be) == 0, "box record reads status 0");
    gen3_edit_commit(&be, bout); CHECK(memcmp(brec, bout, 80) == 0, "box: 80 B identical");
  }
  /* a LIVE party mon accepts (the refusals above are not a stuck setter) */
  gen3_edit_load(sb1 + SB1_OFF_PARTY + 100, true, &e);
  CHECK(em_set_status(&e, 0x08) && em_get_status(&e) == 0x08, "live party mon accepts PSN");
}

int main(void) {
  test3(); test4(); test5();
  printf("%s (%d failed)\n", fails ? "FAIL" : "ok", fails);
  return fails ? 1 : 0;
}
