/* Host test for source/gb_art_pick.c -- B524-H1: the Game Boy readers read a FUSED ROM first and
 * the SD file second, in the CART (non-delta) build. Built WITHOUT -DPDNA_DELTA on purpose.
 *
 *   cc -std=c11 -Wall -Wextra -DFUSED_GB_TEST -I source tests/host_b524h1_test.c \
 *      source/gb_art_pick.c source/fused_gb.c source/pdna_romver.c -o /tmp/hb524h1 && /tmp/hb524h1
 *
 * A stub fused directory (two ROMs: gen1 "POKEMON RED", gen2 "POKEMON_GLD") and a stub FatFs reader
 * that counts its calls. Cases: fused hit reads the slice and never calls the SD reader; unfused or
 * a missing generation falls to SD; a fused ROM of the same generation with a different title (fused
 * Gold, save registered with Crystal) falls to SD; no fused and no SD is a clean false. Also pins
 * that gb_art_pick.c stays a pure-C core (rule 5). Mutants: tests/host_b524h1_sites_test.py. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "gb_art_pick.h"

static int failed = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); failed = 1; } } while (0)

#define ENTRY_SIZE 52u
#define BUFSZ 0x2000u
#define ROM1_OFF 0x100u
#define ROM2_OFF 0x500u
#define ROM_SZ   0x200u
#define DIR_OFF  0x900u

static void put_entry(uint8_t* e, uint32_t type, const char* name, uint32_t off, uint32_t size) {
  uint32_t crc = 0, pair = FUSED_GB_NO_PAIR;
  memset(e, 0, ENTRY_SIZE);
  memcpy(e + 0, &type, 4);
  strncpy((char*)(e + 4), name, 31);
  memcpy(e + 36, &off, 4);
  memcpy(e + 40, &size, 4);
  memcpy(e + 44, &crc, 4);
  memcpy(e + 48, &pair, 4);
}

static void fix_header_sum(uint8_t* rom) {
  uint8_t x = 0;
  for (unsigned k = 0x134; k <= 0x14C; k++) x = (uint8_t)(x - rom[k] - 1u);
  rom[0x14D] = x;
}

static void make_rom(uint8_t* rom, const char* title11, uint8_t fill) {
  for (unsigned i = 0; i < ROM_SZ; i++) rom[i] = (uint8_t)(i * 7 + fill);
  memset(rom + 0x134, 0, 11);
  memcpy(rom + 0x134, title11, strlen(title11) > 11 ? 11 : strlen(title11));
  fix_header_sum(rom);
}

/* gen1 ROM @ROM1_OFF (always when with1), gen2 ROM @ROM2_OFF (when with2), directory @DIR_OFF. */
static void build(uint8_t* buf, const char* t1, const char* t2, int with1, int with2, uint32_t* dsz) {
  uint32_t count = 0;
  uint8_t* d = buf + DIR_OFF;
  memset(buf, 0xAA, BUFSZ);
  make_rom(buf + ROM1_OFF, t1, 3);
  make_rom(buf + ROM2_OFF, t2, 9);
  memcpy(d, "PDNAGBD2", 8);
  if (with1) put_entry(d + 12 + ENTRY_SIZE * count++, FUSED_GB_ROM_GEN1, "Red.gb", ROM1_OFF, ROM_SZ);
  if (with2) put_entry(d + 12 + ENTRY_SIZE * count++, FUSED_GB_ROM_GEN2, "Gold.gbc", ROM2_OFF, ROM_SZ);
  memcpy(d + 8, &count, 4);
  *dsz = 12 + ENTRY_SIZE * count + 16;
  { uint32_t t = 12 + ENTRY_SIZE * count;
    memcpy(d + t, dsz, 4); memcpy(d + t + 4, "PDNAGBD2", 8); memset(d + t + 12, 0, 4); }
}

static void point(uint8_t* buf, uint32_t size) {
  fused_gb_test_reset();
  g_fused_gb_test_base = buf;
  g_pdna_gbd.offset = DIR_OFF;
  g_pdna_gbd.size = size;
}

/* the stub FatFs reader: a fake SD ROM image, counting calls. */
static uint8_t g_sd_rom[ROM_SZ];
static int g_sd_calls;
static bool sd_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  (void)ctx;
  g_sd_calls++;
  if (off > ROM_SZ || len > ROM_SZ - off) return false;
  memcpy(dst, g_sd_rom + off, len);
  return true;
}

static int includes_pure(const char* path) {
  char line[256];
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  while (fgets(line, sizeof line, f)) {
    if (strncmp(line, "#include", 8) != 0) continue;
    if (!strstr(line, "<string.h>") && !strstr(line, "<stdint.h>") && !strstr(line, "<stdbool.h>") &&
        !strstr(line, "\"gb_art_pick.h\"") && !strstr(line, "\"fused_gb.h\"")) { fclose(f); return 0; }
  }
  fclose(f);
  return 1;
}

static uint8_t H(const char* t) { uint8_t b[11] = {0}; memcpy(b, t, strlen(t) > 11 ? 11 : strlen(t)); return gbas_title_hash(b); }

int main(void) {
  static uint8_t buf[BUFSZ];
  uint32_t dsz = 0;
  GbasSrc src;
  uint8_t b[4];

  make_rom(g_sd_rom, "PM_CRYSTAL", 0x55);

  /* the six retail titles hash apart (so a different game never aliases), and never to 0. */
  { const char* t[] = { "POKEMON RED", "POKEMON BLUE", "POKEMON YEL", "POKEMON_GLD", "POKEMON_SLV", "PM_CRYSTAL" };
    int clash = 0;
    for (int i = 0; i < 6; i++) { if (H(t[i]) == 0) clash = 1; for (int j = i + 1; j < 6; j++) if (H(t[i]) == H(t[j])) clash = 1; }
    CHECK(!clash, "the six retail titles hash distinct and nonzero"); }

  /* 1. fused hit: the slice is read, the SD reader never called. */
  build(buf, "POKEMON RED", "POKEMON_GLD", 1, 1, &dsz); point(buf, dsz);
  g_sd_calls = 0; memset(&src, 0, sizeof src);
  CHECK(gbas_choose(&src, 1, 0, sd_read, 0) && src.fused == 1, "fused hit (gen1, no reference): fused chosen");
  CHECK(gbas_read(&src, 0x40, b, 4) && memcmp(b, buf + ROM1_OFF + 0x40, 4) == 0, "fused hit: bytes come from the fused slice");
  CHECK(g_sd_calls == 0, "fused hit: the SD reader is never called");
  CHECK(!gbas_read(&src, ROM_SZ - 2, b, 4), "fused slice read is bounds-checked");
  CHECK(gbas_choose(&src, 2, H("POKEMON_GLD"), sd_read, 0) && src.fused == 1, "fused Gold with a Gold save: fused chosen");
  CHECK(gbas_read(&src, 0x10, b, 4) && memcmp(b, buf + ROM2_OFF + 0x10, 4) == 0 && g_sd_calls == 0, "gen2 fused read, still no SD call");
  printf("  fused first: %s\n", failed ? "FAILED" : "OK");

  /* 2. miss -> SD: nothing fused at all. */
  build(buf, "POKEMON RED", "POKEMON_GLD", 0, 0, &dsz); point(buf, dsz);
  g_sd_calls = 0;
  CHECK(gbas_choose(&src, 1, 0, sd_read, 0) && src.fused == 0, "empty directory: SD chosen");
  CHECK(gbas_read(&src, 0x40, b, 4) && memcmp(b, g_sd_rom + 0x40, 4) == 0 && g_sd_calls == 1, "empty directory: read goes to the SD reader");
  point(buf, 0);                                        /* no locator at all */
  CHECK(gbas_choose(&src, 2, 0, sd_read, 0) && src.fused == 0, "unfused image: SD chosen");

  /* 3. fused present but the entry's generation is missing -> SD for that generation. */
  build(buf, "POKEMON RED", "POKEMON_GLD", 1, 0, &dsz); point(buf, dsz);
  CHECK(gbas_choose(&src, 1, 0, sd_read, 0) && src.fused == 1, "gen1 fused, gen1 asked: fused");
  g_sd_calls = 0;
  CHECK(gbas_choose(&src, 2, 0, sd_read, 0) && src.fused == 0, "fused gen1 only, gen2 asked: SD chosen");
  CHECK(gbas_read(&src, 0x40, b, 4) && g_sd_calls == 1, "missing generation: the SD reader serves it");
  printf("  miss falls to SD: %s\n", failed ? "FAILED" : "OK");

  /* 4. same generation, different title: fused Gold, save registered with Crystal -> SD. */
  build(buf, "POKEMON RED", "POKEMON_GLD", 1, 1, &dsz); point(buf, dsz);
  g_sd_calls = 0;
  CHECK(gbas_choose(&src, 2, H("PM_CRYSTAL"), sd_read, 0) && src.fused == 0, "fused Gold vs Crystal save: SD chosen");
  CHECK(gbas_read(&src, 0x40, b, 4) && memcmp(b, g_sd_rom + 0x40, 4) == 0 && g_sd_calls == 1, "title mismatch: bytes from the SD ROM");
  CHECK(gbas_choose(&src, 1, H("POKEMON BLUE"), sd_read, 0) && src.fused == 0, "fused Red vs Blue save: SD chosen");
  CHECK(!gbas_fused_pick(2, H("PM_CRYSTAL"), &src.slice), "gbas_fused_pick refuses a title mismatch on its own");
  printf("  title mismatch falls to SD: %s\n", failed ? "FAILED" : "OK");

  /* 5. neither source: a clean false and a zeroed source. */
  build(buf, "POKEMON RED", "POKEMON_GLD", 0, 0, &dsz); point(buf, dsz);
  CHECK(!gbas_choose(&src, 1, 0, 0, 0) && src.fused == 0 && src.sd == 0, "no fused, no SD: false");
  CHECK(!gbas_read(&src, 0, b, 4), "a zeroed source reads nothing");
  CHECK(!gbas_choose(&src, 3, 0, sd_read, 0) || src.fused == 0, "gen 3 is never fused");
  CHECK(!gbas_fused_pick(0, 0, &src.slice), "gen 0 is never fused");
  build(buf, "POKEMON RED", "POKEMON_GLD", 1, 1, &dsz); point(buf, dsz);
  GbasSrc ts; gbas_bind_sd(&ts, sd_read, 0);
  CHECK(gbas_src_title_hash(&ts, b) && b[0] == H("PM_CRYSTAL"), "the SD title hash is read through the reader");

  CHECK(includes_pure("source/gb_art_pick.c") == 1 && includes_pure("source/gb_art_pick.h") == 1,
        "gb_art_pick.c/.h stay pure C (no tonc/FatFs/flashcartio include)");
  printf(failed ? "host_b524h1_test: FAILED\n" : "host_b524h1_test: ALL OK\n");
  return failed;
}
