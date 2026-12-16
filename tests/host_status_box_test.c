/* B525 test 16: the Game Boy box/party status cache (Gb12Mount.status via pdna_gen12_status_of).
 *
 *   cc -std=c11 -I source -I tests -DPDNA_GEN12_HOST tests/host_status_box_test.c \
 *      source/gen1_save.c source/gen2_save.c source/gen12_convert.c source/pdna_gen12.c source/gb12_render.c \
 *      source/gen3_mon.c source/gen3_edit.c source/gen3_daycare.c source/gen3_save.c source/gen3_box.c \
 *      source/data_tables.c -o /tmp/hstbox && /tmp/hstbox
 *
 * Corpus (read-only): roms/gb/Red.sav (box 2 idx1 stored FRZ 0x20), roms/gb/Gold.sav (a box slot has no status;
 * a party slot reads the party status byte, patched in the read callback AFTER the mount so the checksums hold).
 * Skips (exit 0) when a save is absent. */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#include "gen1_save.h"
#include "gen2_save.h"
#include "pdna_gen12.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("  FAIL: %s\n", msg); fails++; } } while (0)

static uint8_t g_img[65536];
typedef struct { const uint8_t* img; uint32_t len; bool patch_on; uint32_t patch_off; uint8_t patch_val; } Mem;
static bool mem_read(void* ctx, uint32_t off, void* buf, uint32_t len) {
  Mem* f = (Mem*)ctx;
  if (!f || off > f->len || len > f->len - off) return false;
  memcpy(buf, f->img + off, len);
  if (f->patch_on && f->patch_off >= off && f->patch_off < off + len) ((uint8_t*)buf)[f->patch_off - off] = f->patch_val;
  return true;
}
static uint32_t load(const char* name, uint8_t* buf, uint32_t cap) {
  char path[512]; snprintf(path, sizeof path, "%s/gb/%s", PDNA_ROMS, name);
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  uint32_t n = (uint32_t)fread(buf, 1, cap, f); fclose(f);
  return n;
}
static uint8_t recs[GB12_RECS_BYTES], stage[GB12_STAGE_BYTES];

static void test_red(void) {
  uint32_t n = load("Red.sav", g_img, sizeof g_img);
  if (!n) { printf("skip Red (roms/gb/Red.sav not found)\n"); return; }
  Mem f = { g_img, n, false, 0, 0 };
  Gb12Mount m; const char* why = 0;
  CHECK(pdna_gen12_mount(&m, mem_read, &f, n, recs, stage, 3, &why), "Red mounts");
  BoxSource s = pdna_gen12_source(&m);
  uint8_t* r = s.records(1);   /* "box 2" in the UI = index 1 */
  CHECK(r != 0, "Red box 2 (index 1) pages in");
  if (!r) return;
  printf("  Red box 2 idx1 status_of = 0x%02x (want 0x20)\n", pdna_gen12_status_of(r + 80));
  CHECK(pdna_gen12_status_of(r + 80) == 0x20, "Red box 2 idx1 = FRZ 0x20");
  CHECK(pdna_gen12_status_of(r + 3) == 0, "a misaligned pointer reads 0");
  CHECK(pdna_gen12_status_of(0) == 0, "NULL reads 0");
  CHECK(pdna_gen12_status_of(g_img) == 0, "a foreign pointer reads 0");
}

static void test_gold(void) {
  uint32_t n = load("Gold.sav", g_img, sizeof g_img);
  if (!n) { printf("skip Gold (roms/gb/Gold.sav not found)\n"); return; }
  Mem f = { g_img, n, false, 0, 0 };
  Gb12Mount m; const char* why = 0;
  CHECK(pdna_gen12_mount(&m, mem_read, &f, n, recs, stage, 3, &why), "Gold mounts");
  G2Save sv; G2Offsets o;
  CHECK(g2_detect(g_img, n, &sv) && g2_offsets(sv.version, &o), "Gold detects + offsets");
  BoxSource s = pdna_gen12_source(&m);
  for (int b = 0; b < m.party_box; b++) {                       /* a box slot has no status in Gen 2 */
    uint8_t* r = s.records(b);
    for (int i = 0; r && i < 20; i++) CHECK(pdna_gen12_status_of(r + 80 * i) == 0, "Gold box slot status 0");
  }
  /* party slot 0: list = count(1) + species(7) + 6 * 48-byte entries; status at +0x20 of the entry */
  f.patch_on = true; f.patch_off = o.party_list + 1u + (G2_PARTY_CAPACITY + 1u) + 0x20u; f.patch_val = 0x48;
  m.loaded = -1; m.staged = -1;                                  /* force a re-page from the patched read */
  uint8_t* pr = s.records(m.party_box);
  CHECK(pr != 0, "Gold party pages in");
  if (pr) {
    printf("  Gold party idx0 status_of = 0x%02x (want 0x48)\n", pdna_gen12_status_of(pr));
    CHECK(pdna_gen12_status_of(pr) == 0x48, "Gold party slot 0 reads the party status byte");
  }
}

int main(void) {
  test_red(); test_gold();
  printf("%s\n", fails ? "FAILED" : "all ok");
  return fails ? 1 : 0;
}
