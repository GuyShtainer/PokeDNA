/* B470 -- an empty-party save opens as its own game: the party decides, FRLG's SB2 marker breaks the tie.
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_b470_detect_test.c \
 *      source/gen3_save.c source/gen3_mon.c -o /tmp/hp470-b470 && /tmp/hp470-b470
 *
 * Corpus (Guy's own dumps, outside the repo): a missing corpus SKIPS. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "gen3_save.h"
#include "gen3_mon.h"

#define ROMS "/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms"
#define NG 5
static int g_fail = 0, g_check = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static const char* const NAMES[NG] = {"Emerald", "FireRed", "LeafGreen", "Ruby", "Sapphire"};
enum { EM, FR, LG, RU, SA };
static uint8_t sav[NG][G3_SAVE_FILE_SIZE], img[G3_SAVE_FILE_SIZE];
static uint8_t sb1[G3_SAVEBLOCK1_BYTES], sb2[G3_SECTOR_DATA_SIZE];

static int slurp(const char* name, uint8_t* dst) {
  char p[512]; snprintf(p, sizeof p, "%s/%s.sav", ROMS, name);
  FILE* f = fopen(p, "rb"); if (!f) return 0;
  size_t n = fread(dst, 1, G3_SAVE_FILE_SIZE, f); fclose(f);
  return n == G3_SAVE_FILE_SIZE;
}
static void fixck(uint8_t* sec) { uint16_t c = gen3_checksum(sec, G3_SECTOR_DATA_SIZE); sec[G3_OFF_CHECKSUM] = (uint8_t)c; sec[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8); }
static uint8_t* secp(uint8_t* b, int sl, int p) { return b + (uint32_t)sl * G3_SLOT_BYTES + (uint32_t)p * G3_SECTOR_SIZE; }

/* main's pk_read_party_auto (two 6-mon arrays), kept as the reference for (c). */
static int old_read_at(const uint8_t* s1, uint16_t co, uint16_t po, PkMon out[6], int* goodness) {
  uint8_t count = s1[co]; int good = 0, kept = 0;
  if (count == 0 || count > 6) { *goodness = -1; return 0; }
  for (int i = 0; i < count; i++) {
    PkMon m;
    if (!pk_decode_mon(s1 + po + (uint32_t)i * 100, true, &m)) continue;
    out[kept++] = m;
    if (!m.isBadEgg && m.species >= 1 && m.species <= 411 && m.level >= 1 && m.level <= 100) good++;
  }
  *goodness = good; return kept;
}
static bool old_auto(const uint8_t* s1) {
  PkMon rse[6], frlg[6]; int g_rse = -1, g_frlg = -1;
  (void)old_read_at(s1, 0x0234, 0x0238, rse, &g_rse);
  (void)old_read_at(s1, 0x0034, 0x0038, frlg, &g_frlg);
  return g_frlg > g_rse;
}

/* parse `b`, leave sb1/sb2 filled; returns the slot or -1 */
static int load(const uint8_t* b, Gen3SaveInfo* in) {
  memset(in, 0, sizeof *in);
  if (!(gen3_parse_into(b, G3_SAVE_FILE_SIZE, in, sb1) && in->valid)) return -1;
  int s0 = gen3_find_section(b, in->slot, 0);
  if (s0 < 0) return -1;
  memcpy(sb2, b + (uint32_t)in->slot * G3_SLOT_BYTES + (uint32_t)s0 * G3_SECTOR_SIZE, sizeof sb2);
  return in->slot;
}
static uint8_t* sb1_sec1(int slot) { return secp(img, slot, gen3_find_section(img, slot, 1)); }

int main(void) {
  for (int g = 0; g < NG; g++)
    if (!slurp(NAMES[g], sav[g])) { printf("SKIP (corpus %s.sav not present under %s)\n", NAMES[g], ROMS); return 0; }

  for (int g = 0; g < NG; g++) {                              /* (c) unmodified: same verdict as main */
    Gen3SaveInfo in; PkMon pm[6]; bool fa = !(g == FR || g == LG);
    CHECK(load(sav[g], &in) >= 0, "%s loads", NAMES[g]);
    bool want = old_auto(sb1), got = pk_party_is_frlg(sb1, sb2);
    (void)pk_read_party_auto(sb1, pm, &fa);
    CHECK(got == want && fa == want && pk_party_is_frlg(sb1, NULL) == want, "(c) %s: new %d / auto %d / NULL %d vs main %d", NAMES[g], got, fa, pk_party_is_frlg(sb1, NULL), want);
    CHECK(want == (g == FR || g == LG), "(c) %s: corpus verdict is %d, expected the game's own", NAMES[g], want);
    printf("  %-9s unmodified: main=%d new=%d\n", NAMES[g], want, got);
  }

  for (int g = FR; g <= LG; g++) {                            /* (a) FRLG, party count forced to 0 */
    Gen3SaveInfo in, t; load(sav[g], &in); int N = in.slot;
    memcpy(img, sav[g], sizeof img);
    uint8_t* b1 = sb1_sec1(N); b1[0x34] = 0; fixck(b1);
    CHECK(load(img, &t) == N, "(a) %s empty reloads", NAMES[g]);
    CHECK(sb1[0x34] == 0 && pk_party_is_frlg(sb1, sb2), "(a) %s empty party + marker => FRLG", NAMES[g]);
    CHECK(gen3_frlg_marker(sb2), "(a) %s marker set", NAMES[g]);
    CHECK(!pk_party_is_frlg(sb1, NULL), "(d) %s empty party, NULL sb2 => not FRLG", NAMES[g]);
    CHECK(gen3_exact_ok_for(img, G3_SAVE_FILE_SIZE, t.slot, pk_party_is_frlg(sb1, sb2), (int)t.version_guess, t.bases_em == t.bases_rs, sb1, sb2),
          "(a) %s empty: exact lock passes with the FRLG sizes", NAMES[g]);
    printf("  %-9s empty party: frlg=%d marker=%d\n", NAMES[g], pk_party_is_frlg(sb1, sb2), gen3_frlg_marker(sb2));
  }

  for (int g = FR; g <= LG; g++) {                            /* (f) FRLG count bad (-1), RSE count 1 over a blank mon (goodness 0): not >0, so the marker decides */
    Gen3SaveInfo in, t; load(sav[g], &in); int N = in.slot;
    memcpy(img, sav[g], sizeof img);
    uint8_t* b1 = sb1_sec1(N); b1[0x34] = 0; b1[0x234] = 1; memset(b1 + 0x238, 0, 100); fixck(b1);
    CHECK(load(img, &t) == N, "(f) %s reloads", NAMES[g]);
    CHECK(pk_party_is_frlg(sb1, sb2) && !pk_party_is_frlg(sb1, NULL), "(f) %s: rse goodness 0 vs frlg -1 falls to the marker", NAMES[g]);
  }

  for (int g = EM; g <= SA; g++) {                            /* (g) RSE, party emptied; FRLG slot holds the save's own first mon flagged bad egg: not sane, so not FRLG */
    if (g == FR || g == LG) continue;
    Gen3SaveInfo in, t; load(sav[g], &in); int N = in.slot;
    memcpy(img, sav[g], sizeof img);
    uint8_t* b1 = sb1_sec1(N);
    uint8_t mon0[100]; memcpy(mon0, b1 + 0x238, sizeof mon0);
    b1[0x234] = 0; b1[0x34] = 1; memcpy(b1 + 0x38, mon0, sizeof mon0);
    b1[0x38 + 0x13] |= 1; fixck(b1);                          /* plaintext flags byte: bad egg; the substruct checksum is unaffected */
    CHECK(load(img, &t) == N, "(g) %s reloads", NAMES[g]);
    CHECK(!pk_party_is_frlg(sb1, sb2), "(g) %s: a bad-egg mon in the FRLG slot does not make the save FRLG", NAMES[g]);
  }

  for (int g = EM; g <= SA; g++) {                            /* (b) RS / Emerald, party emptied, SB1[0x34] = 1..6 */
    if (g == FR || g == LG) continue;
    Gen3SaveInfo in, t; load(sav[g], &in); int N = in.slot;
    int bad = 0;
    for (int k = 1; k <= 6; k++) {
      memcpy(img, sav[g], sizeof img);
      uint8_t* b1 = sb1_sec1(N); b1[0x234] = 0; b1[0x34] = (uint8_t)k; fixck(b1);
      if (load(img, &t) != N) { bad++; continue; }
      if (pk_party_is_frlg(sb1, sb2)) bad++;
      CHECK(!pk_party_is_frlg(sb1, sb2), "(b) %s empty party, SB1[0x34]=%d => not FRLG", NAMES[g], k);
    }
    printf("  %-9s emptied, 0x34 in 1..6: FRLG verdicts %d of 6\n", NAMES[g], bad);
  }

  { uint8_t m[G3_SECTOR_DATA_SIZE]; memset(m, 0, sizeof m);   /* (e) the marker is exactly the word 1 */
    m[0xAC] = 1; CHECK(gen3_frlg_marker(m), "(e) word 1 is the marker");
    m[0xAC] = 1; m[0xAD] = 1; CHECK(!gen3_frlg_marker(m), "(e) 0x00000101 is not the marker");
    memset(m, 0, sizeof m); m[0xAF] = 1; CHECK(!gen3_frlg_marker(m), "(e) 0x01000000 is not the marker");
    memset(m, 0, sizeof m); CHECK(!gen3_frlg_marker(m), "(e) 0 is not the marker");
    CHECK(!gen3_frlg_marker(NULL), "(e) NULL is not the marker"); }

  printf("host_b470_detect: %d checks, %d failed\n", g_check, g_fail);
  return g_fail != 0;
}
