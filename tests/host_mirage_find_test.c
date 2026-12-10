/* B512-L1: Mirage day search core -- mirage_find / mirage_horizon / mirage_clock_target / bitmap /
 * pk_record_key. An independent oracle (its own LCG literal, its own guard loop), pins, corpus pins.
 *   cc -std=c11 -I source tests/host_mirage_find_test.c source/gen3_mirage.c source/gen3_save.c source/gen3_mon.c \
 *      source/gen3_box.c source/gen3_edit.c source/gen3_daycare.c source/gen3_clip.c source/data_tables.c -o /tmp/hmf
 *   /tmp/hmf <Emerald.sav> <FireRed.sav> ...   (the save corpus as positional argv; a missing save prints "skip" for its pins only)
 * Saves are read into memory copies; nothing is ever written. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_box.h"
#include "gen3_edit.h"
#include "gen3_mirage.h"

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

static uint8_t g_bm[MIRAGE_BM_BYTES];
static uint32_t g_rng = 0x2545F491u;
static uint32_t rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static int rr(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }

/* ---- the oracle: does not call gen3_mirage.c ---------------------------------------------- */
typedef struct { int t; int day; uint16_t key; } OHit;
static int oracle(const uint16_t* keys, int nkeys, uint16_t hi, uint16_t lo, int var_days, int clock_set,
                  int today, int horizon, OHit out[5]) {
  uint32_t v = ((uint32_t)hi << 16) | lo;
  int vd = var_days, n = 0;
  uint16_t seen[5];
  for (int t = 0; t <= horizon && n < 5; t++) {
    int T = today + t;
    uint32_t pv = v; int pvd = vd;                       /* PROBE copy */
    if (clock_set && pvd != T && pvd <= T) {
      for (int i = 0; i < T - pvd; i++) pv = 1103515245u * pv + 12345u;
      pvd = T;
    }
    uint16_t top = (uint16_t)(pv >> 16);
    int present = 0;
    for (int k = 0; k < nkeys; k++) if (keys[k] == top) { present = 1; break; }
    if (present) {
      int dup = 0;
      for (int i = 0; i < n; i++) if (seen[i] == top) dup = 1;
      if (!dup) { seen[n] = top; out[n].t = t; out[n].day = T; out[n].key = top; n++; }
    }
    if (rnd() & 1) { v = pv; vd = pvd; }                 /* a "load day": the probe is committed */
  }
  return n;
}

static uint32_t step(uint32_t v) { return 1103515245u * v + 12345u; }

static int find_with(const uint16_t* keys, int nkeys, uint16_t hi, uint16_t lo, int vd, int cs, int today,
                     int horizon, MirageHit out[5]) {
  memset(g_bm, 0, sizeof g_bm);
  for (int i = 0; i < nkeys; i++) mirage_bm_add(g_bm, keys[i]);
  return mirage_find(g_bm, hi, lo, vd, cs != 0, today, horizon, out);
}

static void oracle_cases(void) {
  static uint16_t keys[1000];
  int bad = 0, with_hits = 0;
  for (int c = 0; c < 2020; c++) {
    int full = c >= 2000;
    int today = rr(1, full ? 20000 : 30000);
    int vd = (rnd() % 5 == 0) ? today + rr(1, 300) : today - rr(0, 3000);
    if (vd < 0) vd = 0;
    int cs = (rnd() % 8) != 0;
    uint16_t hi = (uint16_t)rnd(), lo = (uint16_t)rnd();
    int horizon = full ? 32767 : rr(0, 3000);
    int nk = rr(1, 1000);
    for (int i = 0; i < nk; i++) keys[i] = (uint16_t)rnd();
    if (full) {                                          /* plant keys late: dice at day today+horizon-k */
      uint32_t v = ((uint32_t)hi << 16) | lo;
      int days_now = today > vd ? today - vd : 0;
      for (int i = 0; i < days_now; i++) v = step(v);
      int plant_from = 32767 - 40;
      for (int t = 1; t <= 32767; t++) {
        if (today + t > vd) v = step(v);
        if (t >= plant_from && t % 9 == 0 && nk > 3) keys[rr(0, nk - 1)] = (uint16_t)(v >> 16);
      }
      nk = nk > 3 ? nk : 3;
    }
    OHit o[5]; MirageHit m[5];
    int on = oracle(keys, nk, hi, lo, vd, cs, today, horizon, o);
    int mn = find_with(keys, nk, hi, lo, vd, cs, today, horizon, m);
    int ok = (on == mn);
    for (int i = 0; ok && i < on; i++)
      ok = (o[i].key == m[i].key && o[i].t == m[i].t && o[i].day == m[i].game_day);
    if (!ok) { bad++; if (bad < 4) printf("  case %d: oracle %d hits, find %d\n", c, on, mn); }
    if (on) with_hits++;
  }
  printf("oracle: 2020 cases, %d with hits, %d mismatches\n", with_hits, bad);
  CHECK(bad == 0, "mirage_find equals the independent oracle in every case");
  CHECK(with_hits > 500, "the oracle cases are not vacuous");
}

static uint16_t top_at(uint16_t hi, uint16_t lo, int var_days, int today, int t) {  /* straight-line state */
  uint32_t v = ((uint32_t)hi << 16) | lo;
  int T = today + t, n = T > var_days ? T - var_days : 0;
  for (int i = 0; i < n; i++) v = step(v);
  return (uint16_t)(v >> 16);
}

static void pins(void) {
  MirageHit m[5]; uint16_t k[8]; int n;
  uint16_t hi = 0x1234, lo = 0x5678;
  /* future VAR_DAYS: dice frozen through day vd */
  int today = 1000, vd = 1005;
  k[0] = top_at(hi, lo, vd, today, 0);
  n = find_with(k, 1, hi, lo, vd, 1, today, 20, m);
  CHECK(n == 1 && m[0].t == 0 && m[0].key == k[0] && m[0].game_day == today, "future VAR_DAYS: frozen dice hit at t=0, ONE row");
  k[0] = top_at(hi, lo, vd, today, 6);
  n = find_with(k, 1, hi, lo, vd, 1, today, 20, m);
  CHECK(n >= 1 && m[0].t == 6, "future VAR_DAYS: the first roll lands on day vd+1 (t=6)");
  /* clock flag off */
  k[0] = top_at(hi, lo, 0, 0, 0); k[0] = (uint16_t)(hi);
  n = find_with(k, 1, hi, lo, vd, 0, today, 500, m);
  CHECK(n == 1 && m[0].t == 0, "clock off: the unmoved dice hit at t=0 only");
  k[0] = (uint16_t)(step(((uint32_t)hi << 16) | lo) >> 16);
  n = find_with(k, 1, hi, lo, today - 1, 0, today, 500, m);
  CHECK(n == 0, "clock off: tomorrow's roll never happens");
  /* hit on t=0 with clock on */
  vd = today;
  k[0] = hi;
  n = find_with(k, 1, hi, lo, vd, 1, today, 0, m);
  CHECK(n == 1 && m[0].t == 0 && m[0].game_day == today, "hit on t=0 (VAR_DAYS == today, no roll)");
  /* one key hitting twice: search for a top16 repeat */
  {
    int first = -1, second = -1; uint16_t seen_t[4000];
    for (int t = 0; t < 4000 && second < 0; t++) {
      seen_t[t] = top_at(hi, lo, 0, 100, t);
      for (int u = 0; u < t; u++) if (seen_t[u] == seen_t[t]) { first = u; second = t; break; }
    }
    CHECK(second > 0, "pin setup: a repeated top16 exists in 4000 days");
    k[0] = seen_t[first];
    n = find_with(k, 1, hi, lo, 0, 1, 100, second + 5, m);
    CHECK(n == 1 && m[0].t == first, "a key hitting twice yields one row, at its first day");
  }
  /* horizon edge */
  {
    int h = 777; k[0] = top_at(hi, lo, 0, 50, h);
    int earlier = 0;
    for (int t = 0; t < h; t++) if (top_at(hi, lo, 0, 50, t) == k[0]) earlier = 1;
    CHECK(!earlier, "pin setup: edge key not seen earlier");
    n = find_with(k, 1, hi, lo, 0, 1, 50, h, m);
    CHECK(n == 1 && m[0].t == h, "horizon edge: a hit at t == horizon is found");
    n = find_with(k, 1, hi, lo, 0, 1, 50, h - 1, m);
    CHECK(n == 0, "horizon edge: a hit at horizon+1 is not found");
    n = find_with(k, 1, hi, lo, 0, 1, 50, 99999, m);
    CHECK(n == 1 && m[0].t == h, "horizon above 32767 is clamped, not rejected");
    n = find_with(k, 1, hi, lo, 0, 1, 50, -5, m);
    CHECK(n == 0, "negative horizon clamps to 0");
  }
  /* 5-hit cut-off */
  {
    uint16_t a[8]; int distinct = 1;
    for (int t = 1; t <= 8; t++) a[t - 1] = top_at(hi, lo, 0, 50, t);
    for (int i = 0; i < 8; i++) for (int j = 0; j < i; j++) if (a[i] == a[j]) distinct = 0;
    CHECK(distinct, "pin setup: eight distinct tops");
    n = find_with(a, 8, hi, lo, 0, 1, 50, 100, m);
    CHECK(n == MIRAGE_TOP, "5-hit cut-off: exactly MIRAGE_TOP rows");
    int ok = 1; for (int i = 0; i < n; i++) if (m[i].t != i + 1) ok = 0;
    CHECK(ok, "5-hit cut-off: the first five days, in order");
  }
  CHECK(mirage_find(NULL, 1, 2, 0, 1, 5, 5, m) == 0 && mirage_find(g_bm, 1, 2, 0, 1, 5, 5, NULL) == 0, "NULL bm/out -> 0");
  memset(g_bm, 0, sizeof g_bm);
  CHECK(mirage_bm_add(g_bm, 0xFFFF) && !mirage_bm_add(g_bm, 0xFFFF) && mirage_bm_has(g_bm, 0xFFFF) &&
        !mirage_bm_has(g_bm, 0xFFFE) && g_bm[0x1FFF] == 0x80, "bitmap: byte key>>3, bit key&7, newly-set result");
  CHECK(mirage_bm_add(g_bm, 0x0001) && g_bm[0] == 0x02, "bitmap: key 1 is bit 1 of byte 0");
  CHECK(mirage_horizon(gen3_rtc_days(2079, 12, 31)) == 0 && mirage_horizon(gen3_rtc_days(2079, 12, 30)) == 1 &&
        mirage_horizon(gen3_rtc_days(2079, 12, 31) + 9) == 0 && mirage_horizon(-10000) == 32767 &&
        mirage_horizon(gen3_rtc_days(2026, 12, 10)) == gen3_rtc_days(2079, 12, 31) - gen3_rtc_days(2026, 12, 10),
        "mirage_horizon: to 2079-12-31, clamped 0..32767");
  printf("pins ok\n");
}

/* ---- pk_record_key ------------------------------------------------------------------------ */
static const uint8_t k_pos[24] = {0,0,0,0,0,0,1,1,2,3,2,3,1,1,2,3,2,3,1,1,2,3,2,3};  /* growth slot, own copy */
static void build_rec(uint8_t r[80], uint32_t pers, uint32_t otid, uint16_t species, int egg_flag, int egg_iv) {
  memset(r, 0, 80);
  uint8_t dec[48]; memset(dec, 0, sizeof dec);
  int g = k_pos[pers % 24];
  dec[g * 12] = (uint8_t)species; dec[g * 12 + 1] = (uint8_t)(species >> 8);
  /* misc slot: the one position not used by growth/attacks/EVs; every order puts misc at 6-(g+a+e) -- find it by exclusion */
  static const uint8_t full[24][3] = {
    {0,1,2},{0,1,3},{0,2,1},{0,3,1},{0,2,3},{0,3,2},{1,0,2},{1,0,3},{2,0,1},{3,0,1},{2,0,3},{3,0,2},
    {1,2,0},{1,3,0},{2,1,0},{3,1,0},{2,3,0},{3,2,0},{1,2,3},{1,3,2},{2,1,3},{3,1,2},{2,3,1},{3,2,1}};
  int ms = 6 - (full[pers % 24][0] + full[pers % 24][1] + full[pers % 24][2]);
  if (egg_iv) dec[ms * 12 + 7] |= 0x40;                  /* IV word bit 30 */
  uint16_t sum = 0;
  for (int h = 0; h < 24; h++) sum = (uint16_t)(sum + (dec[h * 2] | (dec[h * 2 + 1] << 8)));
  for (int i = 0; i < 4; i++) { r[i] = (uint8_t)(pers >> (8 * i)); r[4 + i] = (uint8_t)(otid >> (8 * i)); }
  r[0x1C] = (uint8_t)sum; r[0x1D] = (uint8_t)(sum >> 8);
  if (egg_flag) r[0x13] |= 0x04;
  uint32_t key = pers ^ otid;
  for (int w = 0; w < 12; w++) {
    uint32_t x = (uint32_t)(dec[w*4] | (dec[w*4+1] << 8) | (dec[w*4+2] << 16) | ((uint32_t)dec[w*4+3] << 24)) ^ key;
    for (int i = 0; i < 4; i++) r[0x20 + w * 4 + i] = (uint8_t)(x >> (8 * i));
  }
}

static void rec_key_synthetic(void) {
  uint8_t r[80]; uint16_t key = 0;
  for (uint32_t pers = 0x11112222u; pers < 0x11112222u + 48; pers++) {     /* all 24 substruct orders, twice */
    build_rec(r, pers, 0xA5A5C3C3u, 25, 0, 0);
    key = 0;
    if (!(pk_record_key(r, &key) && key == (uint16_t)(pers & 0xFFFF))) { CHECK(0, "valid mon in every substruct order"); break; }
  }
  build_rec(r, 0xDEADBEEFu, 0x01020304u, 25, 1, 1);
  CHECK(pk_record_key(r, &key) && key == 0xBEEF, "egg (flag 0x04 and IV bit 30) with a species is a donor");
  build_rec(r, 0xDEADBEEFu, 0x01020304u, 0, 1, 1);
  CHECK(!pk_record_key(r, &key), "species-0 egg is rejected");
  build_rec(r, 0xDEADBEEFu, 0x01020304u, 25, 0, 0); r[0x1C] ^= 1;
  CHECK(!pk_record_key(r, &key), "bad checksum is rejected");
  build_rec(r, 0xDEADBEEFu, 0x01020304u, 25, 0, 0); r[0x13] |= 1;
  CHECK(!pk_record_key(r, &key), "plaintext bad-egg flag 0x01 is rejected (on purpose)");
  memset(r, 0, 80);
  CHECK(!pk_record_key(r, &key), "all-zero record is rejected");
  CHECK(!pk_record_key(NULL, &key) && !pk_record_key(r, NULL), "NULL arguments are refused");
  printf("pk_record_key synthetic ok\n");
}

/* ---- clock_target (D2) -------------------------------------------------------------------- */
static void put16(uint8_t* p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)((unsigned)v >> 8); }

static void clock_cases(void) {
  int bad = 0, borrow = 0, done = 0;
  uint8_t sb2[0x100], c2[0x100];
  for (int c = 0; c < 2000; c++) {
    int rtc_days = rr(7000, 25000);
    int rtc_sec = (c % 7 == 0) ? rr(0, 299) : (c % 11 == 0) ? 86399 : rr(0, 86399);
    int off_days = (c % 5 == 0) ? rr(-200, 0) : rr(0, 6000);
    int oh = rr(0, 23), om = rr(0, 59), os = rr(0, 59);
    int off_sec = oh * 3600 + om * 60 + os;
    if (off_sec > rtc_sec) borrow++;
    memset(sb2, 0, sizeof sb2);
    put16(sb2 + SB2_OFF_LOCAL_TIME_OFFSET, off_days);
    sb2[SB2_OFF_LOCAL_TIME_OFFSET + 2] = (uint8_t)oh; sb2[SB2_OFF_LOCAL_TIME_OFFSET + 3] = (uint8_t)om;
    sb2[SB2_OFF_LOCAL_TIME_OFFSET + 4] = (uint8_t)os;
    int today = gen3_clock_game_day(sb2, rtc_days, rtc_sec);
    int t = rr(1, 1500);
    int ymd[6];
    if (!mirage_clock_target(sb2, rtc_days, rtc_sec, t, ymd)) { bad++; continue; }
    int ly, lmo, ld; gen3_days_to_date(rtc_days, &ly, &lmo, &ld);
    memcpy(c2, sb2, sizeof c2);
    int ok = gen3_clock_manual(c2, ly, lmo, ld, rtc_sec / 3600, (rtc_sec % 3600) / 60, rtc_sec % 60,
                               ymd[0], ymd[1], ymd[2], ymd[3], ymd[4], ymd[5]);
    ok = ok && gen3_clock_game_day(c2, rtc_days, rtc_sec) == today + t;
    int noff = ((int8_t)c2[SB2_OFF_LOCAL_TIME_OFFSET + 2]) * 3600 + ((int8_t)c2[SB2_OFF_LOCAL_TIME_OFFSET + 3]) * 60 +
               (int8_t)c2[SB2_OFF_LOCAL_TIME_OFFSET + 4];
    int tod = ((rtc_sec - noff) % 86400 + 86400) % 86400;
    ok = ok && tod == 300;
    if (!ok) { bad++; if (bad < 4) printf("  clock case %d: rtc %d/%d off %d %d:%d:%d t=%d\n", c, rtc_days, rtc_sec, off_days, oh, om, os, t); }
    done++;
  }
  printf("clock_target: %d cases (%d with a seconds borrow), %d failures\n", done, borrow, bad);
  CHECK(bad == 0, "clock_target -> clock_manual lands on day today+t at 00:05:00");
  CHECK(borrow > 200, "clock cases include a negative-borrow offset");
  /* limits */
  memset(sb2, 0, sizeof sb2);
  int ymd[6], rd = gen3_rtc_days(2079, 12, 30);
  CHECK(mirage_clock_target(sb2, rd, 100, 1, ymd) && ymd[0] == 2079 && ymd[1] == 12 && ymd[2] == 31 && ymd[3] == 0 && ymd[4] == 5 && ymd[5] == 0,
        "target on the last allowed day, 00:05:00");
  CHECK(!mirage_clock_target(sb2, rd, 100, 2, ymd) && !mirage_clock_target(sb2, rd, 100, 0, ymd), "t < 1 and past 2079-12-31 refuse");
  /* VAR_DAYS ahead of T: after the repair the game's one roll lands on the planted dice */
  {
    uint8_t sb1[G3_SAVEBLOCK1_BYTES]; int rdays = gen3_rtc_days(2026, 12, 10), bad2 = 0;
    for (int c = 0; c < 200; c++) {
      memset(sb2, 0, sizeof sb2);
      int t = rr(1, 400), T, y, mo, d;
      int tm[6];
      mirage_clock_target(sb2, rdays, 43200, t, tm);
      gen3_days_to_date(rdays, &y, &mo, &d);
      memcpy(c2, sb2, sizeof c2);
      gen3_clock_manual(c2, y, mo, d, 12, 0, 0, tm[0], tm[1], tm[2], tm[3], tm[4], tm[5]);
      T = gen3_clock_game_day(c2, rdays, 43200);
      memset(sb1, 0, sizeof sb1);
      int cf = 0x895; sb1[0x1270 + cf / 8] |= (uint8_t)(1u << (cf & 7));
      put16(sb1 + 0x141C, T + rr(1, 900));
      uint16_t hi = (uint16_t)rnd(), lo = (uint16_t)rnd();
      mirage_set(sb1, PK_EMERALD, hi, lo);
      gen3_daily_day_repair(sb1, PK_EMERALD, T);
      uint16_t h2, l2; mirage_get(sb1, PK_EMERALD, &h2, &l2);
      int vd = gen3_daily_day_get(sb1, PK_EMERALD);
      uint32_t v = ((uint32_t)h2 << 16) | l2;
      for (int i = 0; i < T - vd; i++) v = step(v);        /* the game's load-day roll */
      if ((uint16_t)(v >> 16) != hi) bad2++;
    }
    CHECK(bad2 == 0, "repair + load-day roll lands the planted key's dice (200 cases)");
  }
}

/* ---- corpus ------------------------------------------------------------------------------- */
static int s_argc; static char** s_argv;
static uint8_t s_save[G3_SAVE_FILE_SIZE], s_sb1[G3_SAVEBLOCK1_BYTES], s_pc[G3_PC_BYTES];

static FILE* open_named(const char* name) {
  size_t nl = strlen(name);
  for (int a = 1; a < s_argc; a++) {
    size_t al = strlen(s_argv[a]);
    if (al >= nl && strcmp(s_argv[a] + al - nl, name) == 0 && (al == nl || s_argv[a][al - nl - 1] == '/'))
      return fopen(s_argv[a], "rb");
    char path[512]; snprintf(path, sizeof path, "%s/%s", s_argv[a], name);
    FILE* f = fopen(path, "rb"); if (f) return f;
  }
  return NULL;
}

static int load_corpus(const char* name, Gen3SaveInfo* info) {
  FILE* f = open_named(name);
  if (!f) return 0;
  size_t n = fread(s_save, 1, sizeof s_save, f); fclose(f);
  if (!gen3_parse(s_save, (uint32_t)n, info)) return 0;
  if (!gen3_read_saveblock1(s_save, info->slot, s_sb1)) return 0;
  memset(s_pc, 0, sizeof s_pc);
  gen3_read_pc_storage(s_save, info->slot, s_pc);
  return 1;
}

static int collect(int frlg, int with_pc, uint16_t* keys, int cap) {
  int n = 0;
  uint32_t cnt_off = frlg ? 0x34u : 0x234u, party_off = frlg ? 0x38u : 0x238u;
  int cnt = s_sb1[cnt_off]; if (cnt > 6) cnt = 6;
  for (int i = 0; i < cnt && n < cap; i++) {
    uint16_t k;
    if (pk_record_key(s_sb1 + party_off + (uint32_t)i * 100, &k)) keys[n++] = k;
  }
  if (with_pc)
    for (int i = 0; i < 420 && n < cap; i++) {
      uint16_t k;
      if (pk_record_key(s_pc + 4 + (uint32_t)i * 80, &k)) keys[n++] = k;
    }
  return n;
}

static void list_print(const char* label, const MirageHit* m, int n, const int* want, int nwant) {
  printf("  %-22s t = [", label);
  for (int i = 0; i < n; i++) printf("%s%d", i ? ", " : "", (int)m[i].t);
  printf("]\n");
  int ok = (n == nwant);
  for (int i = 0; ok && i < n; i++) ok = (m[i].t == want[i]);
  if (!ok) {
    printf("  !! expected [");
    for (int i = 0; i < nwant; i++) printf("%s%d", i ? ", " : "", want[i]);
    printf("]\n");
  }
  CHECK(ok, label);
}

static void corpus_one(const char* name, PkGame game, const int* pw, int npw, const int* pcw, int npcw) {
  Gen3SaveInfo info;
  if (!load_corpus(name, &info)) { printf("  skip %s pins (save not given)\n", name); return; }
  int s2 = gen3_find_section(s_save, info.slot, 0);
  const uint8_t* sb2 = s_save + (uint32_t)info.slot * G3_SLOT_BYTES + (uint32_t)s2 * G3_SECTOR_SIZE;
  int rd = gen3_rtc_days(2026, 12, 10), rs = 43200;
  int today = gen3_clock_game_day(sb2, rd, rs);
  int vd = gen3_daily_day_get(s_sb1, game);
  uint16_t hi, lo; mirage_get(s_sb1, game, &hi, &lo);
  int hor = mirage_horizon(today - 1);
  bool cs = mirage_clock_on(s_sb1, game);
  printf("%s: today=%d VAR_DAYS=%d clock_set=%d horizon=%d dice=%04X%04X\n", name, today, vd, (int)cs, hor, hi, lo);
  static uint16_t keys[500]; MirageHit m[5]; int n;
  n = collect(0, 0, keys, 500);
  memset(g_bm, 0, sizeof g_bm); for (int i = 0; i < n; i++) mirage_bm_add(g_bm, keys[i]);
  int nh = mirage_find(g_bm, hi, lo, vd, cs, today, hor, m);
  { char lb[64]; snprintf(lb, sizeof lb, "%s party", name); list_print(lb, m, nh, pw, npw); }
  if (pcw) {
    n = collect(0, 1, keys, 500);
    memset(g_bm, 0, sizeof g_bm); for (int i = 0; i < n; i++) mirage_bm_add(g_bm, keys[i]);
    nh = mirage_find(g_bm, hi, lo, vd, cs, today, hor, m);
    char lb[64]; snprintf(lb, sizeof lb, "%s party+PC", name); list_print(lb, m, nh, pcw, npcw);
  }
}

static void corpus_verdicts(const char* name, int frlg) {
  Gen3SaveInfo info;
  if (!load_corpus(name, &info)) { printf("  skip %s record verdicts (save not given)\n", name); return; }
  int total = 0, bad = 0;
  uint32_t cnt_off = frlg ? 0x34u : 0x234u, party_off = frlg ? 0x38u : 0x238u;
  for (int i = 0; i < 6 + 420; i++) {
    const uint8_t* r;
    if (i < 6) { if (i >= s_sb1[cnt_off]) continue; r = s_sb1 + party_off + (uint32_t)i * 100; }
    else r = s_pc + 4 + (uint32_t)(i - 6) * 80;
    PkMon mon; uint16_t k;
    bool dec = pk_decode_mon(r, false, &mon);
    bool want = dec && !mon.isBadEgg && mon.species != 0;
    bool got = pk_record_key(r, &k);
    total++;
    if (got != want) bad++;
    else if (got && k != (uint16_t)(mon.personality & 0xFFFF)) bad++;
  }
  printf("  %s: %d records, %d verdict mismatches\n", name, total, bad);
  CHECK(bad == 0, "pk_record_key verdict == pk_decode_mon && !isBadEgg && species != 0");
}

int main(int argc, char** argv) {
  s_argc = argc; s_argv = argv;
  oracle_cases();
  pins();
  rec_key_synthetic();
  clock_cases();
  static const int em_p[] = {81, 5815, 12500, 16624}, em_pc[] = {81, 93, 139, 425, 1285};
  static const int ru_p[] = {12438}, ru_pc[] = {73, 219, 265, 385, 405};
  static const int sa_p[] = {8611};
  corpus_one("Emerald.sav", PK_EMERALD, em_p, 4, em_pc, 5);
  corpus_one("Ruby.sav", PK_RS, ru_p, 1, ru_pc, 5);
  corpus_one("Sapphire.sav", PK_RS, sa_p, 1, NULL, 0);
  corpus_verdicts("Emerald.sav", 0); corpus_verdicts("Ruby.sav", 0); corpus_verdicts("Sapphire.sav", 0);
  corpus_verdicts("FireRed.sav", 1); corpus_verdicts("LeafGreen.sav", 1);
  printf("%s (%d failures)\n", g_fail ? "FAILED" : "all ok", g_fail);
  return g_fail ? 1 : 0;
}
