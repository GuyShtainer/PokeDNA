/* B512-L2: gen3_savscan (other-save record reader) against gen3_parse / gen3_read_* on the corpus + derived copies.
 *   cc -std=c11 -I source tests/host_savscan_test.c source/gen3_savscan.c source/gen3_save.c source/gen3_mon.c source/gen3_box.c \
 *      source/gen3_edit.c source/gen3_daycare.c source/gen3_clip.c source/data_tables.c -o /tmp/hss
 *   /tmp/hss Emerald.sav FireRed.sav ...   (the corpus as positional argv; SKIP when none is given)
 * Saves are read into memory; derived copies are built in memory; nothing is written. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_box.h"
#include "gen3_savscan.h"

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

static uint8_t s_orig[G3_SAVE_FILE_SIZE];
static uint8_t s_work[G3_SAVE_FILE_SIZE];
static uint8_t s_pc[G3_PC_BYTES];
static uint8_t s_sb1[G3_SAVEBLOCK1_BYTES + 64];


static void footers(const uint8_t* sav, SsFoot f[2][14]) {
  for (int sl = 0; sl < 2; sl++)
    for (int s = 0; s < 14; s++)
      ss_footer(sav + sl * G3_SLOT_BYTES + s * G3_SECTOR_SIZE + G3_OFF_ID, &f[sl][s]);
}

static const uint8_t* sector_of(const uint8_t* sav, const SsFoot f[2][14], int slot, int id) {
  int ph = ss_phys_of(f[slot], id);
  return ph < 0 ? NULL : sav + slot * G3_SLOT_BYTES + ph * G3_SECTOR_SIZE;
}

/* a: slot pick == gen3_parse */
static int check_slot(const char* nm, const uint8_t* sav) {
  SsFoot f[2][14];
  Gen3SaveInfo info;
  footers(sav, f);
  int want = gen3_parse(sav, G3_SAVE_FILE_SIZE, &info) ? info.slot : -1;
  int got = ss_pick_slot(f);
  printf("  %s: slot ss=%d parse=%d\n", nm, got, want);
  CHECK(got == want, "ss_pick_slot == gen3_parse slot");
  return want;
}

/* b: party */
static void check_party(const char* nm, const uint8_t* sav, int slot) {
  SsFoot f[2][14];
  footers(sav, f);
  const uint8_t* sec1 = sector_of(sav, f, slot, 1);
  const uint8_t* rec[6];
  CHECK(sec1 != NULL, "section 1 present");
  if (!sec1) return;
  CHECK(gen3_read_saveblock1(sav, slot, s_sb1) > 0, "read sb1");
  bool fr_full = pk_party_is_frlg(s_sb1, NULL), fr_sec = pk_party_is_frlg(sec1, NULL);
  CHECK(fr_full == fr_sec, "FRLG verdicts agree");
  uint32_t co = fr_full ? 0x34 : 0x234, po = fr_full ? 0x38 : 0x238;
  int want = (s_sb1[co] == 0 || s_sb1[co] > 6) ? 0 : s_sb1[co];
  int n = ss_party(sec1, rec);
  printf("  %s: party count=%d frlg=%d\n", nm, n, (int)fr_sec);
  CHECK(n == want, "party count matches SB1");
  for (int i = 0; i < n; i++) CHECK(memcmp(rec[i], s_sb1 + po + i * 100, 100) == 0, "party record byte-equal");
}

/* c: PC cursor over ids 5..13 in order */
static void check_pc(const char* nm, const uint8_t* sav, int slot, const uint8_t* expect_pc) {
  SsFoot f[2][14];
  SsPcCursor c;
  footers(sav, f);
  if (!expect_pc) { gen3_read_pc_storage(sav, slot, s_pc); expect_pc = s_pc; }
  ss_pc_begin(&c);
  int total = 0, bad = 0, ord = 0, idx = -1;
  for (int id = 5; id <= 13; id++) {
    const uint8_t* sec = sector_of(sav, f, slot, id);
    if (!sec || !ss_pc_section(&c, id, sec)) { CHECK(0, "feed section"); return; }
    const uint8_t* r;
    while ((r = ss_pc_next(&c, &idx)) != NULL) {
      if (idx != total) ord++;
      if (idx >= 0 && idx < 420 && memcmp(r, expect_pc + 4 + idx * 80, 80) != 0) bad++;
      total++;
    }
  }
  printf("  %s: PC records=%d\n", nm, total);
  CHECK(total == 420, "exactly 420 records");
  CHECK(bad == 0, "every record byte-equal to gen3_read_pc_storage");
  CHECK(ord == 0, "idx 0..419 in order");
  CHECK(ss_pc_next(&c, &idx) == NULL, "NULL after the last record");
}

/* d: every read id passes */
static void check_ok(const char* nm, const uint8_t* sav, int slot) {
  SsFoot f[2][14];
  static const int ids[12] = {1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13};
  int bad = 0;
  footers(sav, f);
  for (int i = 0; i < 12; i++) {
    const uint8_t* sec = sector_of(sav, f, slot, ids[i]);
    if (!sec || !ss_section_ok(sec)) bad++;
  }
  printf("  %s: sections ok, bad=%d\n", nm, bad);
  CHECK(bad == 0, "ids 1-3,5-13 pass ss_section_ok");
  const uint8_t* s0 = sector_of(sav, f, slot, 0);
  const uint8_t* s4 = sector_of(sav, f, slot, 4);
  CHECK(s0 && !ss_section_ok(s0) && s4 && !ss_section_ok(s4), "ids 0 and 4 are never ok");
}

static void check_all(const char* nm, const uint8_t* sav, const uint8_t* expect_pc) {
  int slot = check_slot(nm, sav);
  if (slot < 0) return;
  check_party(nm, sav, slot);
  check_pc(nm, sav, slot, expect_pc);
  check_ok(nm, sav, slot);
}

static void derived(const char* name, const uint8_t* orig) {
  char nm[96];
  SsFoot f[2][14];
  Gen3SaveInfo info;
  if (!gen3_parse(orig, G3_SAVE_FILE_SIZE, &info)) return;
  int slot = info.slot;
  gen3_read_pc_storage(orig, slot, s_pc);
  static uint8_t pc_keep[G3_PC_BYTES];
  memcpy(pc_keep, s_pc, sizeof pc_keep);

  /* swapped halves: same records, other physical slot */
  memcpy(s_work, orig + G3_SLOT_BYTES, G3_SLOT_BYTES);
  memcpy(s_work + G3_SLOT_BYTES, orig, G3_SLOT_BYTES);
  snprintf(nm, sizeof nm, "%s swapped", name);
  int sl2 = check_slot(nm, s_work);
  CHECK(sl2 == 1 - slot || !info.slot_valid[1 - slot], "swap moved the chosen slot");
  if (sl2 >= 0) { check_party(nm, s_work, sl2); check_pc(nm, s_work, sl2, pc_keep); check_ok(nm, s_work, sl2); }

  /* equal counters: slot 0 wins a tie */
  memcpy(s_work, orig, G3_SAVE_FILE_SIZE);
  memcpy(s_work + (1 - slot) * G3_SLOT_BYTES, orig + slot * G3_SLOT_BYTES, G3_SLOT_BYTES);
  snprintf(nm, sizeof nm, "%s tie", name);
  CHECK(check_slot(nm, s_work) == 0, "a counter tie picks slot 0");

  /* newer slot with one doubled id (incoherent) */
  memcpy(s_work, orig, G3_SAVE_FILE_SIZE);
  {
    uint8_t* sec = s_work + slot * G3_SLOT_BYTES + 13 * G3_SECTOR_SIZE;
    sec[G3_OFF_ID] = (uint8_t)((sec[G3_OFF_ID] == 12) ? 11 : 12);
    sec[G3_OFF_ID + 1] = 0;
    snprintf(nm, sizeof nm, "%s doubled-id", name);
    int s = check_slot(nm, s_work);
    printf("  %s: chosen %d (orig %d)\n", nm, s, slot);
    CHECK(s == 1 - slot, "the incoherent newer slot loses to the intact older one");
  }

  /* newer slot fully unsigned */
  memcpy(s_work, orig, G3_SAVE_FILE_SIZE);
  for (int s = 0; s < 14; s++)
    memset(s_work + slot * G3_SLOT_BYTES + s * G3_SECTOR_SIZE + G3_OFF_SIGNATURE, 0, 4);
  snprintf(nm, sizeof nm, "%s unsigned", name);
  int su = check_slot(nm, s_work);
  CHECK(su != slot, "unsigned newer slot is not chosen");

  /* torn: one data byte of section 7 flipped, checksum left */
  memcpy(s_work, orig, G3_SAVE_FILE_SIZE);
  footers(s_work, f);
  {
    int ph = ss_phys_of(f[slot], 7);
    uint8_t* sec = s_work + slot * G3_SLOT_BYTES + ph * G3_SECTOR_SIZE;
    CHECK(ss_section_ok(sec), "section 7 ok before the tear");
    sec[1234] ^= 0x01;
    CHECK(!ss_section_ok(sec), "torn section 7 is not ok");
    sec[1234] ^= 0x01;
    sec[G3_OFF_SIGNATURE] ^= 0x01;
    CHECK(!ss_section_ok(sec), "bad signature is not ok");
  }

  /* section 13: a nonzero byte past 2000 does not matter */
  memcpy(s_work, orig, G3_SAVE_FILE_SIZE);
  {
    const uint8_t* c13 = sector_of(s_work, f, slot, 13);
    uint8_t* s13 = s_work + (c13 - s_work);
    CHECK(ss_section_ok(s13), "section 13 ok");
    s13[2500] = 0x5A;
    CHECK(ss_section_ok(s13), "section 13 ok with a nonzero byte at 2500");
    s13[1000] ^= 0x01;
    CHECK(!ss_section_ok(s13), "section 13 torn inside 2000 is not ok");
  }

  /* out-of-order feed */
  {
    SsPcCursor c;
    const uint8_t* s5 = sector_of(orig, f, slot, 5);
    const uint8_t* s6 = sector_of(orig, f, slot, 6);
    const uint8_t* s7 = sector_of(orig, f, slot, 7);
    ss_pc_begin(&c);
    CHECK(!ss_pc_section(&c, 6, s6), "6 before 5 refused");
    CHECK(ss_pc_section(&c, 5, s5), "5 accepted");
    CHECK(!ss_pc_section(&c, 7, s7), "7 after 5 refused");
    CHECK(ss_pc_section(&c, 6, s6), "6 accepted after 5");
  }
}

int main(int argc, char** argv) {
  int ran = 0;
  for (int a = 1; a < argc; a++) {
    FILE* f = fopen(argv[a], "rb");
    if (!f) { printf("SKIP %s\n", argv[a]); continue; }
    size_t n = fread(s_orig, 1, sizeof s_orig, f);
    fclose(f);
    if (n != sizeof s_orig) { printf("SKIP %s (size %zu)\n", argv[a], n); continue; }
    const char* base = strrchr(argv[a], '/');
    base = base ? base + 1 : argv[a];
    printf("%s\n", base);
    check_all(base, s_orig, NULL);
    derived(base, s_orig);
    ran++;
  }
  if (!ran) printf("SKIP (no corpus saves)\n");
  if (g_fail) { printf("FAIL: %d\n", g_fail); return 1; }
  printf("PASS\n");
  return 0;
}
