/* P471 A (2880): g3_cell_writable / g3_cell_class pins.
 *   cc -std=c11 -I source tests/host_badegg_test.c source/gen3_save.c source/gen3_mon.c source/gen3_box.c \
 *      source/gen3_edit.c source/gen3_daycare.c source/gen3_clip.c source/data_tables.c -o /tmp/hbe
 *   /tmp/hbe FireRed.sav Ruby.sav ...   (the save corpus as positional argv, exactly like every other Gen-3 host test:
 *   run_host_tests.py hands it the five saves; a directory argument also works; SKIP lines when a save is absent)
 * Corpus cells are read from a COPY in memory; no save bytes are ever written or committed. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_box.h"
#include "gen3_edit.h"
#include "gen3_clip.h"
#include "data_tables.h"

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

static uint8_t s_save[G3_SAVE_FILE_SIZE];
static uint8_t s_pc[G3_PC_BYTES];
static int s_argc;
static char** s_argv;

static bool load_pc(const char* unused, const char* name) {
  (void)unused;
  char path[512];
  FILE* f = NULL;
  size_t nl = strlen(name);
  for (int a = 1; a < s_argc && !f; a++) {
    size_t al = strlen(s_argv[a]);
    if (al >= nl && strcmp(s_argv[a] + al - nl, name) == 0 && (al == nl || s_argv[a][al - nl - 1] == '/'))
      f = fopen(s_argv[a], "rb");                      /* a save path whose basename matches */
    else {
      snprintf(path, sizeof path, "%s/%s", s_argv[a], name);   /* a corpus directory */
      f = fopen(path, "rb");
    }
  }
  if (!f) return false;
  size_t n = fread(s_save, 1, sizeof s_save, f);
  fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(s_save, (uint32_t)n, &info)) return false;
  gen3_read_pc_storage(s_save, info.slot, s_pc);
  return true;
}

static void synthetic(void) {
  uint8_t z[80]; memset(z, 0, sizeof z);
  CHECK(g3_cell_writable(z), "all-zero is writable");
  CHECK(g3_cell_class(z) == G3C_FREE, "all-zero is FREE");

  uint8_t mon[80];
  gen3_build_mon(SPECIES_SHEDINJA, 20, 0x12345678u, 0x0000BEEFu, "GUY", 3, mon);
  CHECK(!g3_cell_writable(mon), "a valid mon is not writable");
  CHECK(g3_cell_class(mon) == G3C_MON, "a valid mon is MON");

  uint8_t bad[80]; memcpy(bad, mon, 80);
  bad[0x20] ^= 0x5A;                              /* break the checksum */
  CHECK(!g3_cell_writable(bad), "a checksum-broken record is not writable");
  CHECK(g3_cell_class(bad) == G3C_BAD, "a checksum-broken record is BAD");

  uint8_t flag[80]; memcpy(flag, mon, 80);
  flag[0x13] |= 0x01;                             /* plaintext isBadEgg bit */
  CHECK(g3_cell_class(flag) == G3C_BAD, "flags bit0 on a valid record is BAD");

  /* checksum OK, species 0, a nonzero byte: a nickname byte of an otherwise empty record */
  uint8_t dmg[80]; memset(dmg, 0, sizeof dmg);
  dmg[0x08] = 0xBB;
  CHECK(!g3_cell_writable(dmg), "a nickname byte on a zero record is not writable");
  CHECK(g3_cell_class(dmg) == G3C_DMG, "checksum OK + species 0 + data is DMG");
  CHECK(!g3_cell_writable(NULL) && g3_cell_class(NULL) == G3C_FREE, "NULL is refused, not read");
  printf("synthetic cells ok\n");
}

static int count_class(G3CellClass want) {
  int n = 0;
  for (int i = 0; i < 14 * 30; i++)
    if (g3_cell_class(s_pc + 0x0004 + (uint32_t)i * 80) == want) n++;
  return n;
}

static void corpus(const char* dir) {
  if (!load_pc(dir, "FireRed.sav")) { printf("SKIP (FireRed.sav absent)\n"); }
  else {
    const uint8_t* c = s_pc + 0x0004 + ((uint32_t)12 * 30 + 7) * 80;   /* 1-based box 13 slot 8 */
    printf("FR box 13 slot 8 class=%d\n", (int)g3_cell_class(c));
    CHECK(g3_cell_class(c) == G3C_BAD && !g3_cell_writable(c), "FireRed box 13 slot 8 is BAD");
    CHECK(count_class(G3C_BAD) == 1, "FireRed holds exactly one BAD cell");
  }
  if (!load_pc(dir, "Ruby.sav")) { printf("SKIP (Ruby.sav absent)\n"); }
  else {
    const uint8_t* c = s_pc + 0x0004 + ((uint32_t)4 * 30 + 21) * 80;   /* 1-based box 5 slot 22 */
    printf("Ruby box 5 slot 22 class=%d\n", (int)g3_cell_class(c));
    CHECK(g3_cell_class(c) == G3C_DMG && !g3_cell_writable(c), "Ruby box 5 slot 22 is DMG");
    CHECK(count_class(G3C_DMG) == 22 && count_class(G3C_BAD) == 0, "Ruby holds 22 DMG cells and no BAD");
  }
}

int main(int argc, char** argv) {
  const char* dir = "";
  s_argc = argc; s_argv = argv;
  synthetic();
  corpus(dir);
  if (g_fail) { printf("FAIL: %d\n", g_fail); return 1; }
  printf("PASS\n");
  return 0;
}
