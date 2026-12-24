/* Host test for the built-in Game Boy UI places (source/rom_gbui_known.h, rom_gbui_open_known).
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbknown_test.c source/gb_shapescan.c source/rom_gbui.c source/gb_sprite_codec.c -o /tmp/hgbknown && /tmp/hgbknown
 *
 * 1) each stored row equals what a fresh scan of that ROM saves, byte for byte;
 * 2) rom_gbui_open_known gives the scan's result in every field, in at most 30 / 30 / 20 / 21 reads;
 * 3) a changed header byte, a padded file or a changed anchor byte: refused, everything zero;
 * 4) a reader that fails at the first, a middle or the last read: refused, and no read follows;
 * 5) a saved record with another size is not accepted (the accept step the two opens share).
 *
 * ROMs are the developer's own dumps, outside the repo: a missing corpus SKIPS. */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "rom_gbui.h"
#include "rom_gbui_known.h"

#define ROMS PDNA_ROMS "/gb"
#define NROMS 4

static const char* const kNames[NROMS] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
static int g_fail = 0, g_check = 0;
static uint8_t s_scratch[4096];

static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct {
  const uint8_t* data;
  uint32_t size;
  uint32_t reads;
  uint32_t fail_at;   /* 1-based read number that fails; 0 = none */
} Rom;

static bool rom_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Rom* r = (Rom*)ctx;
  r->reads++;
  if (r->fail_at && r->reads == r->fail_at) return false;
  if (off > r->size || len > r->size - off) return false;
  memcpy(dst, r->data + off, len);
  return true;
}

/* The whole file in memory (never written back), or NULL when it is not there. */
static uint8_t* load(const char* name, uint32_t* size) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", ROMS, name);
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  long n = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
  uint8_t* d = (n > 0 && fseek(f, 0, SEEK_SET) == 0) ? malloc((size_t)n) : NULL;
  if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
  fclose(f);
  if (d) *size = (uint32_t)n;
  return d;
}

static int scan(const uint8_t* data, uint32_t size, RomGbUi* gu) {
  Rom r = { data, size, 0, 0 };
  return rom_gbui_open(gu, rom_read, &r, size, s_scratch, sizeof s_scratch);
}

static void rows_are_the_scans(const uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  chk("rows", "one row per corpus ROM", ROM_GBUI_KNOWN_COUNT == NROMS);
  for (int i = 0; i < NROMS && i < (int)ROM_GBUI_KNOWN_COUNT; i++) {
    RomGbUi gu;
    RomGbUiLoc loc;
    chk(kNames[i], "the scan accepts the ROM", scan(data[i], size[i], &gu) == 1);
    rom_gbui_save_loc(&gu, &loc);
    chk(kNames[i], "row == fresh scan, byte for byte", memcmp(&loc, &rom_gbui_known[i], sizeof loc) == 0);
  }
}

static int known(Rom* r, RomGbUi* gu) {
  r->reads = 0;
  return rom_gbui_open_known(gu, rom_read, r, r->size, s_scratch, sizeof s_scratch);
}

static int all_zero(const RomGbUi* gu) {
  static const RomGbUi zero;
  return memcmp(gu, &zero, sizeof zero) == 0;
}

static void known_is_the_scan(const uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  static const uint32_t kMaxReads[NROMS] = { 29 + 1, 29 + 1, 19 + 1, 20 + 1 };
  for (int i = 0; i < NROMS; i++) {
    Rom r = { data[i], size[i], 0, 0 };
    static RomGbUi k, s;
    chk(kNames[i], "known open accepts", known(&r, &k) == 1);
    printf("  %s: known open %u reads\n", kNames[i], (unsigned)r.reads);
    chk(kNames[i], "known open's read count", r.reads <= kMaxReads[i]);
    chk(kNames[i], "scan accepts", rom_gbui_open(&s, rom_read, &r, r.size, s_scratch, sizeof s_scratch) == 1);
    chk(kNames[i], "known == scan in every field", memcmp(&k, &s, sizeof k) == 0);
  }
}

static void other_roms_get_no_row(const uint8_t* red, uint32_t size) {
  uint8_t* d = calloc(2u * size, 1);
  if (!d) { chk("Red", "memory", 0); return; }
  memcpy(d, red, size);
  Rom r = { d, size, 0, 0 };
  RomGbUi gu;
  d[0x134] ^= 0x01u;                           /* a title letter; the header checksum is kept right */
  d[0x14D] = (uint8_t)(d[0x14D] + ((red[0x134] & 1u) ? 1 : -1));
  chk("Red", "changed header: the scan still accepts it", scan(d, size, &gu) == 1);
  chk("Red", "changed header: no row", known(&r, &gu) == 0 && all_zero(&gu));
  memcpy(d, red, size);
  r.size = 2u * size;
  chk("Red", "padded to 2 MB: no row", known(&r, &gu) == 0 && all_zero(&gu));
  free(d);
}

static void a_changed_anchor_is_refused(const char* who, const uint8_t* rom, uint32_t size, const RomGbUiLoc* row) {
  uint8_t* d = malloc(size);
  if (!d) { chk(who, "memory", 0); return; }
  memcpy(d, rom, size);
  int broke = 0;
  for (uint32_t a = 0; a < ROM_GBUI_ANCH_COUNT; a++) {
    if (!row->anchor[a]) continue;
    Rom r = { d, size, 0, 0 };
    RomGbUi gu;
    d[row->anchor[a]] ^= 0xFFu;
    char what[64];
    snprintf(what, sizeof what, "anchor %u changed: refused, all zero", (unsigned)a);
    chk(who, what, known(&r, &gu) == 0 && all_zero(&gu));
    d[row->anchor[a]] ^= 0xFFu;
    broke++;
  }
  chk(who, "anchors were tried", broke >= 4);
  free(d);
}

static void a_failed_read_is_refused(const uint8_t* red, uint32_t size) {
  Rom r = { red, size, 0, 0 };
  RomGbUi gu;
  chk("Red", "known open accepts", known(&r, &gu) == 1);
  uint32_t n = r.reads;
  const uint32_t at[3] = { 1u, n / 2u, n };
  for (int i = 0; i < 3; i++) {
    r.fail_at = at[i];
    char what[64];
    snprintf(what, sizeof what, "read %u of %u fails: refused, all zero", (unsigned)at[i], (unsigned)n);
    chk("Red", what, known(&r, &gu) == 0 && all_zero(&gu));
    snprintf(what, sizeof what, "no read after read %u", (unsigned)at[i]);
    chk("Red", what, r.reads == at[i]);
  }
}

/* The size compare of the shared accept step, reached through a saved record: a ROM cannot reach it, because the
 * header's size code already ties the size to the hash. A refused record costs a full scan. */
static void a_record_of_another_size_is_scanned(const uint8_t* red, uint32_t size) {
  Rom r = { red, size, 0, 0 };
  RomGbUi gu;
  RomGbUiLoc loc = rom_gbui_known[0];
  loc.size = size * 2u;
  chk("Red", "open_loc still opens", rom_gbui_open_loc(&gu, rom_read, &r, size, s_scratch, sizeof s_scratch, &loc) == 1);
  chk("Red", "a record of another size was scanned over", r.reads > 100u);
}

int main(void) {
  const uint8_t* data[NROMS];
  uint32_t size[NROMS];
  for (int i = 0; i < NROMS; i++) {
    data[i] = load(kNames[i], &size[i]);
    if (!data[i]) { printf("SKIP (no %s/%s)\n", ROMS, kNames[i]); return 0; }
  }
  rows_are_the_scans(data, size);
  known_is_the_scan(data, size);
  other_roms_get_no_row(data[0], size[0]);
  a_changed_anchor_is_refused("Red", data[0], size[0], &rom_gbui_known[0]);
  a_changed_anchor_is_refused("Gold", data[2], size[2], &rom_gbui_known[2]);
  a_failed_read_is_refused(data[0], size[0]);
  a_record_of_another_size_is_scanned(data[0], size[0]);
  for (int i = 0; i < NROMS; i++) free((void*)data[i]);
  printf("host_gbknown: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}
