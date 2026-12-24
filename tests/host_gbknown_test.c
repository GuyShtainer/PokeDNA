/* Host test for the built-in Game Boy UI places (source/rom_gbui_known.h, rom_gbui_open_known).
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbknown_test.c source/gb_shapescan.c source/rom_gbui.c source/gb_sprite_codec.c -o /tmp/hgbknown && /tmp/hgbknown
 *
 * 1) each stored row equals what a fresh scan of that ROM saves, byte for byte.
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
} Rom;

static bool rom_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Rom* r = (Rom*)ctx;
  r->reads++;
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
  Rom r = { data, size, 0 };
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

int main(void) {
  const uint8_t* data[NROMS];
  uint32_t size[NROMS];
  for (int i = 0; i < NROMS; i++) {
    data[i] = load(kNames[i], &size[i]);
    if (!data[i]) { printf("SKIP (no %s/%s)\n", ROMS, kNames[i]); return 0; }
  }
  rows_are_the_scans(data, size);
  for (int i = 0; i < NROMS; i++) free((void*)data[i]);
  printf("host_gbknown: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}
