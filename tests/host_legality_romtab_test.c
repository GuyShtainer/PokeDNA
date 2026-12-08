/* Host test: the three per-game met-place bitmaps in source/gen3_legality2.c (k_mapsec_rs,
 * k_mapsec_e, k_mapsec_frlg) re-derived from the RETAIL ROMs, byte for byte.
 *
 *   cc -std=c11 -I source tests/host_legality_romtab_test.c source/gen3_legality2.c \
 *      source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_edit.c \
 *      source/gen3_daycare.c source/data_tables.c source/ui_font.c -o /tmp/hlrt
 *   /tmp/hlrt /path/to/Emerald.gba ...
 *
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *
 * Derivation (the "facts, not code" the tables are): a caught or hatched mon takes the
 * regionMapSectionId of the map it stands on, so a game's writable set is the set of that
 * byte over every map header in the ROM. The ROM's map table is gMapGroups: consecutive
 * arrays of pointers to map headers (the decomp .sym files, reference only, give the group
 * array addresses and the table's end). The section id is the byte at header offset 0x14.
 * One bit per id 0x00..0xD5, 28 bytes, compared with g3_mapsec_set() for that game.
 *
 * Ruby and Sapphire share one table (k_mapsec_rs), FireRed and LeafGreen another; each ROM
 * present is checked against its own game's table. A ROM or .sym that is absent is skipped;
 * with no ROM at all the whole test prints SKIP and exits 0. A one-bit flip in any table
 * (or any ROM-side difference) prints the byte and goes RED; the in-test self-check proves
 * that every single-bit flip of every table is detected by the comparison used.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "gen3_legality2.h"

#define SETB G3_MAPSEC_SET_BYTES
#define ROM_BASE 0x08000000u
#define HDR_SECTION 0x14u      /* regionMapSectionId within a map header */
#define MAX_GROUPS 128
#define MAX_SYM_LINES 200000

static int g_fail, g_checks, g_ran;
#define CHECK(c, msg) do { g_checks++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

typedef struct { const char* code; int ver; const char* repo; const char* sym; uint8_t game; int maps; const char* label; } RomId;
static const RomId k_roms[] = {
  { "AXVE", 2, "pokeruby",     "pokeruby_rev2",       2, 394, "Ruby rev2" },
  { "AXPE", 1, "pokeruby",     "pokesapphire_rev1",   1, 394, "Sapphire rev1" },
  { "BPEE", 0, "pokeemerald",  "pokeemerald",         3, 518, "Emerald rev0" },
  { "BPRE", 1, "pokefirered",  "pokefirered_rev1",    4, 425, "FireRed rev1" },
  { "BPGE", 0, "pokefirered",  "pokeleafgreen",       5, 425, "LeafGreen rev0" },
};

static uint8_t* slurp(const char* path, long* n) {
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  if (sz <= 0 || sz > 64L * 1024 * 1024) { fclose(f); return NULL; }
  uint8_t* b = (uint8_t*)malloc((size_t)sz);
  if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); b = NULL; }
  fclose(f);
  if (n) *n = sz;
  return b;
}

static uint32_t rd32(const uint8_t* b, long off) {
  return (uint32_t)b[off] | ((uint32_t)b[off + 1] << 8) | ((uint32_t)b[off + 2] << 16) | ((uint32_t)b[off + 3] << 24);
}

/* "<upstream root>/<repo>/symbols/<sym>.sym": cwd's assets/upstream, then $PDNA_UPSTREAM, then the main checkout. */
static FILE* open_sym(const RomId* r) {
  char p[512];
  const char* roots[3] = { "assets/upstream", getenv("PDNA_UPSTREAM"),
                           "/Users/guyshtainer/VSCodeProjects/gba-toolkit/projects/PokeDNA/assets/upstream" };
  for (int i = 0; i < 3; i++) {
    if (!roots[i]) continue;
    snprintf(p, sizeof p, "%s/%s/symbols/%s.sym", roots[i], r->repo, r->sym);
    FILE* f = fopen(p, "r");
    if (f) return f;
  }
  return NULL;
}

static int cmp_u32(const void* a, const void* b) {
  uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
  return x < y ? -1 : x > y;
}

/* gMapGroup_* addresses (sorted) and the gMapGroups address (end of the last group array). */
static int read_groups(FILE* f, uint32_t* grp, uint32_t* end) {
  char line[256];
  int n = 0, lines = 0;
  *end = 0;
  while (fgets(line, sizeof line, f) && ++lines < MAX_SYM_LINES) {
    unsigned a = 0, sz = 0; char kind = 0; char name[200];
    if (sscanf(line, "%x %c %x %199s", &a, &kind, &sz, name) != 4) continue;
    if (strcmp(name, "gMapGroups") == 0) *end = a;
    else if (strncmp(name, "gMapGroup_", 10) == 0 && n < MAX_GROUPS) grp[n++] = a;
  }
  qsort(grp, (size_t)n, sizeof grp[0], cmp_u32);
  return n;
}

/* Fill set[SETB] with every section id any map header carries; return the number of maps. */
static int derive(const uint8_t* rom, long len, const uint32_t* grp, int ng, uint32_t end, uint8_t* set, int* over) {
  int maps = 0;
  memset(set, 0, SETB);
  *over = 0;
  for (int g = 0; g < ng; g++) {
    uint32_t hi = (g + 1 < ng) ? grp[g + 1] : end;
    for (uint32_t a = grp[g]; a + 4 <= hi; a += 4) {
      long off = (long)(a - ROM_BASE);
      if (off < 0 || off + 4 > len) continue;
      uint32_t hp = rd32(rom, off);
      if (hp < ROM_BASE || hp - ROM_BASE + HDR_SECTION >= (uint32_t)len) continue;   /* null / padding */
      uint8_t sec = rom[hp - ROM_BASE + HDR_SECTION];
      maps++;
      if (sec > 0xD5) { (*over)++; continue; }
      set[sec >> 3] |= (uint8_t)(1u << (sec & 7));
    }
  }
  return maps;
}

static int diff_bits(const uint8_t* a, const uint8_t* b) {
  int d = 0;
  for (int i = 0; i < SETB; i++)
    for (int k = 0; k < 8; k++) d += ((a[i] ^ b[i]) >> k) & 1;
  return d;
}

static void check_rom(const char* path) {
  long len = 0;
  uint8_t* rom = slurp(path, &len);
  if (!rom || len < 0xC0) { free(rom); return; }
  const RomId* id = NULL;
  for (size_t i = 0; i < sizeof k_roms / sizeof k_roms[0]; i++)
    if (memcmp(rom + 0xAC, k_roms[i].code, 4) == 0 && rom[0xBC] == k_roms[i].ver) id = &k_roms[i];
  if (!id) { printf("  (skip %s: not one of the five corpus ROM revisions)\n", path); free(rom); return; }
  FILE* sf = open_sym(id);
  if (!sf) { printf("  (skip %s: no %s.sym)\n", id->label, id->sym); free(rom); return; }
  uint32_t grp[MAX_GROUPS], end = 0;
  int ng = read_groups(sf, grp, &end);
  fclose(sf);
  uint8_t want[SETB];
  int over = 0;
  int maps = derive(rom, len, grp, ng, end, want, &over);
  free(rom);
  g_ran++;
  const uint8_t* have = g3_mapsec_set(id->game);
  printf("  %s: %d groups, %d maps -> table %s\n", id->label, ng, maps, have ? "present" : "MISSING");
  CHECK(have != NULL, "g3_mapsec_set returns a table for the game");
  CHECK(ng > 0 && end != 0, "the ROM's map group arrays were located");
  CHECK(maps == id->maps, "the walked map count is the known one (a walk that lost maps is not a derivation)");
  CHECK(over == 0, "no map header carries a section above 0xD5 (MAPSEC_MAX_WRITABLE)");
  if (!have) return;
  int bad = 0;
  for (int i = 0; i < SETB; i++)
    if (have[i] != want[i]) {
      printf("  !! %s byte 0x%02X (ids 0x%02X..0x%02X): source 0x%02X, ROM 0x%02X\n",
             id->label, i, i * 8, i * 8 + 7, have[i], want[i]);
      bad++;
    }
  CHECK(bad == 0, "met-place bitmap equals the ROM's map-header section set, byte for byte");
  CHECK(diff_bits(have, want) == 0, "no bit differs between source table and ROM");
}

/* The comparison must notice any single flipped bit of any table. */
static void flip_selfcheck(void) {
  int caught = 0, total = 0;
  for (uint8_t g = 1; g <= 5; g++) {
    const uint8_t* t = g3_mapsec_set(g);
    CHECK(t != NULL, "every origin game 1..5 has a table");
    if (!t) continue;
    for (int bit = 0; bit < SETB * 8; bit++) {
      uint8_t m[SETB];
      memcpy(m, t, SETB);
      m[bit >> 3] ^= (uint8_t)(1u << (bit & 7));
      total++;
      if (diff_bits(t, m) == 1 && memcmp(t, m, SETB) != 0) caught++;
    }
  }
  CHECK(caught == total && total == 5 * SETB * 8, "every single-bit flip of every table is detected");
  CHECK(g3_mapsec_set(0) == NULL && g3_mapsec_set(6) == NULL && g3_mapsec_set(15) == NULL,
        "no table for origin 0, 6 or Colosseum/XD (15)");
  CHECK(!g3_mapsec_writable(3, 0xD6) && !g3_mapsec_writable(3, 0xFF), "ids above 0xD5 are never writable");
}

int main(int argc, char** argv) {
  if (argc < 2) { printf("SKIP (no ROMs handed in: this test needs the retail .gba corpus)\n"); return 0; }
  for (int i = 1; i < argc; i++) check_rom(argv[i]);
  if (!g_ran) { printf("SKIP (no ROM + .sym pair could be read)\n"); return 0; }
  flip_selfcheck();
  printf("\n%s: %d check(s), %d failure(s), %d ROM(s) derived\n", g_fail ? "FAIL" : "OK", g_checks, g_fail, g_ran);
  return g_fail ? 1 : 0;
}
