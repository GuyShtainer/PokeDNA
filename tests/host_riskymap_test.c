/* source/gb_riskymap.c -- the risky-map table and the save-state reader (P472 lane X1).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_riskymap_test.c source/gb_riskymap.c source/gb_flags.c source/gb_session.c source/gb_edit.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/data_tables.c source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gb_fields.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_daycare.c source/gb_shapescan.c source/rom_gbmap.c source/rom_gbmap2.c -o /tmp/hriskymap && /tmp/hriskymap
 *
 * (a) The 208 rows of docs/P472-lanes/tr/reachable-maps.tsv are embedded below as expected
 *     numbers (a copy independent of the source table) and every one must equal gbrisky_map;
 *     class counts Red/Yellow 22 SAFE + 14 WARN, Gold 43 + 25, Crystal 41 + 27.
 * (b) With the corpus ROMs: connections walked from every table map stay inside the table,
 *     the connected components equal the table's comp ids, and the table dims equal the ROM
 *     header's. (c) gbrisky_state on the corpus saves = 0, then on copies with each byte set.
 * The save offsets in (c) are independent literals. A missing corpus SKIPS the ROM/save parts.
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "gb_riskymap.h"
#include "gb_fields.h"
#include "rom_gbmap.h"
#include "rom_gbmap2.h"

#define ROMS PDNA_ROMS "/gb"

static int g_fail = 0, g_check = 0, g_rom_ran = 0, g_sav_ran = 0;
#define CHECK(c, msg) do { g_check++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

typedef struct { uint8_t group, number, cls, reason, comp, w, h; } Exp;

static const Exp k_red[36] = {
  {0, 0, 1, 1, 1, 10, 9},
  {0, 1, 1, 1, 1, 20, 18},
  {0, 2, 1, 1, 1, 20, 18},
  {0, 3, 1, 1, 1, 20, 18},
  {0, 4, 0, 0, 1, 10, 9},
  {0, 5, 1, 1, 1, 20, 18},
  {0, 6, 0, 0, 1, 25, 18},
  {0, 7, 0, 0, 1, 20, 18},
  {0, 8, 1, 1, 1, 10, 9},
  {0, 9, 0, 0, 1, 10, 9},
  {0, 10, 0, 0, 1, 20, 18},
  {0, 12, 0, 0, 1, 10, 18},
  {0, 13, 0, 0, 1, 10, 36},
  {0, 14, 0, 0, 1, 35, 9},
  {0, 15, 0, 0, 1, 45, 9},
  {0, 16, 0, 0, 1, 10, 18},
  {0, 17, 0, 0, 1, 10, 18},
  {0, 18, 1, 1, 1, 10, 9},
  {0, 19, 0, 0, 1, 30, 9},
  {0, 20, 0, 0, 1, 30, 9},
  {0, 21, 0, 0, 1, 10, 36},
  {0, 22, 0, 0, 1, 30, 9},
  {0, 23, 1, 1, 1, 10, 54},
  {0, 24, 0, 0, 1, 30, 9},
  {0, 25, 0, 0, 1, 10, 27},
  {0, 26, 0, 0, 1, 30, 9},
  {0, 27, 1, 2, 1, 20, 9},
  {0, 28, 0, 0, 1, 10, 72},
  {0, 29, 1, 2, 1, 25, 9},
  {0, 30, 0, 0, 1, 10, 27},
  {0, 31, 1, 1, 1, 50, 9},
  {0, 32, 0, 0, 1, 10, 45},
  {0, 33, 1, 1, 1, 20, 9},
  {0, 34, 1, 1, 1, 10, 72},
  {0, 35, 1, 1, 1, 10, 18},
  {0, 36, 0, 0, 1, 30, 9},
};
static const Exp k_yellow[36] = {
  {0, 0, 1, 1, 1, 10, 9},
  {0, 1, 1, 1, 1, 20, 18},
  {0, 2, 1, 1, 1, 20, 18},
  {0, 3, 1, 1, 1, 20, 18},
  {0, 4, 0, 0, 1, 10, 9},
  {0, 5, 1, 1, 1, 20, 18},
  {0, 6, 0, 0, 1, 25, 18},
  {0, 7, 0, 0, 1, 20, 18},
  {0, 8, 1, 1, 1, 10, 9},
  {0, 9, 0, 0, 1, 10, 9},
  {0, 10, 0, 0, 1, 20, 18},
  {0, 12, 0, 0, 1, 10, 18},
  {0, 13, 0, 0, 1, 10, 36},
  {0, 14, 0, 0, 1, 35, 9},
  {0, 15, 0, 0, 1, 45, 9},
  {0, 16, 0, 0, 1, 10, 18},
  {0, 17, 0, 0, 1, 10, 18},
  {0, 18, 1, 1, 1, 10, 9},
  {0, 19, 0, 0, 1, 30, 9},
  {0, 20, 0, 0, 1, 30, 9},
  {0, 21, 0, 0, 1, 10, 36},
  {0, 22, 0, 0, 1, 30, 9},
  {0, 23, 1, 1, 1, 10, 54},
  {0, 24, 0, 0, 1, 30, 9},
  {0, 25, 0, 0, 1, 10, 27},
  {0, 26, 0, 0, 1, 30, 9},
  {0, 27, 1, 2, 1, 20, 9},
  {0, 28, 0, 0, 1, 10, 72},
  {0, 29, 1, 2, 1, 25, 9},
  {0, 30, 0, 0, 1, 10, 27},
  {0, 31, 1, 1, 1, 50, 9},
  {0, 32, 0, 0, 1, 10, 45},
  {0, 33, 1, 1, 1, 20, 9},
  {0, 34, 1, 1, 1, 10, 72},
  {0, 35, 1, 1, 1, 10, 18},
  {0, 36, 0, 0, 1, 30, 9},
};
static const Exp k_gold[68] = {
  {1, 12, 0, 0, 1, 20, 9},
  {1, 13, 0, 0, 1, 10, 18},
  {1, 14, 1, 1, 1, 20, 18},
  {2, 5, 0, 0, 1, 30, 9},
  {2, 6, 0, 0, 1, 30, 9},
  {2, 7, 1, 1, 1, 10, 9},
  {4, 9, 0, 0, 1, 20, 18},
  {5, 8, 0, 0, 1, 10, 45},
  {5, 9, 0, 0, 1, 10, 18},
  {5, 10, 0, 0, 1, 20, 18},
  {6, 5, 0, 0, 2, 10, 18},
  {6, 6, 0, 0, 2, 30, 9},
  {6, 7, 0, 0, 2, 10, 18},
  {6, 8, 0, 0, 2, 10, 9},
  {7, 12, 0, 0, 2, 20, 9},
  {7, 13, 0, 0, 2, 30, 9},
  {7, 14, 0, 0, 2, 10, 9},
  {7, 15, 1, 1, 2, 10, 9},
  {7, 16, 1, 1, 2, 30, 9},
  {7, 17, 1, 1, 2, 20, 18},
  {8, 6, 0, 0, 1, 10, 9},
  {8, 7, 1, 1, 1, 20, 9},
  {9, 5, 1, 1, 1, 10, 27},
  {9, 6, 1, 1, 1, 20, 18},
  {10, 1, 1, 1, 1, 10, 45},
  {10, 2, 0, 0, 1, 10, 18},
  {10, 3, 1, 1, 1, 30, 9},
  {10, 4, 0, 0, 1, 10, 9},
  {10, 5, 0, 0, 1, 20, 18},
  {11, 1, 1, 1, 1, 10, 27},
  {11, 2, 1, 1, 1, 20, 18},
  {12, 1, 0, 0, 2, 10, 9},
  {12, 2, 0, 0, 2, 20, 9},
  {12, 3, 1, 1, 2, 20, 18},
  {13, 1, 0, 0, 2, 10, 18},
  {13, 2, 1, 1, 2, 10, 9},
  {14, 1, 0, 0, 2, 30, 9},
  {14, 2, 0, 0, 2, 20, 18},
  {17, 1, 0, 0, 2, 30, 9},
  {17, 2, 0, 0, 2, 10, 18},
  {17, 3, 0, 0, 2, 20, 9},
  {17, 4, 0, 0, 2, 10, 9},
  {17, 5, 1, 1, 2, 20, 18},
  {18, 1, 0, 0, 2, 20, 9},
  {18, 2, 0, 0, 2, 10, 27},
  {18, 3, 0, 0, 2, 10, 9},
  {18, 4, 1, 1, 2, 10, 9},
  {19, 1, 0, 0, 3, 20, 9},
  {19, 2, 0, 0, 3, 20, 18},
  {21, 1, 0, 0, 2, 10, 9},
  {21, 2, 1, 2, 2, 10, 9},
  {21, 3, 1, 2, 2, 10, 45},
  {21, 4, 1, 1, 2, 20, 18},
  {22, 1, 0, 0, 1, 10, 18},
  {22, 2, 0, 0, 1, 25, 27},
  {22, 3, 0, 0, 1, 15, 27},
  {23, 1, 0, 0, 2, 10, 27},
  {23, 2, 0, 0, 2, 20, 9},
  {23, 3, 0, 0, 2, 20, 18},
  {24, 1, 1, 1, 1, 10, 54},
  {24, 2, 1, 1, 1, 40, 9},
  {24, 3, 1, 1, 1, 30, 9},
  {24, 4, 1, 1, 1, 10, 9},
  {25, 1, 1, 1, 2, 10, 9},
  {25, 2, 0, 0, 2, 20, 18},
  {26, 1, 0, 0, 1, 10, 27},
  {26, 2, 0, 0, 1, 20, 9},
  {26, 3, 1, 1, 1, 20, 9},
};
static const Exp k_crystal[68] = {
  {1, 12, 0, 0, 1, 20, 9},
  {1, 13, 0, 0, 1, 10, 18},
  {1, 14, 1, 1, 1, 20, 18},
  {2, 5, 1, 1, 1, 30, 9},
  {2, 6, 0, 0, 1, 30, 9},
  {2, 7, 1, 1, 1, 10, 9},
  {4, 9, 0, 0, 1, 20, 18},
  {5, 8, 0, 0, 1, 10, 45},
  {5, 9, 0, 0, 1, 10, 18},
  {5, 10, 0, 0, 1, 20, 18},
  {6, 5, 0, 0, 2, 10, 18},
  {6, 6, 0, 0, 2, 30, 9},
  {6, 7, 0, 0, 2, 10, 18},
  {6, 8, 0, 0, 2, 10, 9},
  {7, 12, 0, 0, 2, 20, 9},
  {7, 13, 0, 0, 2, 30, 9},
  {7, 14, 0, 0, 2, 10, 9},
  {7, 15, 1, 1, 2, 10, 9},
  {7, 16, 1, 1, 2, 30, 9},
  {7, 17, 1, 1, 2, 20, 18},
  {8, 6, 0, 0, 1, 10, 9},
  {8, 7, 1, 1, 1, 20, 9},
  {9, 5, 1, 1, 1, 10, 27},
  {9, 6, 1, 1, 1, 20, 18},
  {10, 1, 1, 1, 1, 10, 45},
  {10, 2, 0, 0, 1, 10, 18},
  {10, 3, 1, 1, 1, 30, 9},
  {10, 4, 0, 0, 1, 10, 9},
  {10, 5, 0, 0, 1, 20, 18},
  {11, 1, 1, 1, 1, 10, 27},
  {11, 2, 1, 1, 1, 20, 18},
  {12, 1, 0, 0, 2, 10, 9},
  {12, 2, 0, 0, 2, 20, 9},
  {12, 3, 1, 1, 2, 20, 18},
  {13, 1, 0, 0, 2, 10, 18},
  {13, 2, 1, 1, 2, 10, 9},
  {14, 1, 0, 0, 2, 30, 9},
  {14, 2, 0, 0, 2, 20, 18},
  {17, 1, 0, 0, 2, 30, 9},
  {17, 2, 0, 0, 2, 10, 18},
  {17, 3, 0, 0, 2, 20, 9},
  {17, 4, 0, 0, 2, 10, 9},
  {17, 5, 1, 1, 2, 20, 18},
  {18, 1, 0, 0, 2, 20, 9},
  {18, 2, 0, 0, 2, 10, 27},
  {18, 3, 0, 0, 2, 10, 9},
  {18, 4, 1, 1, 2, 10, 9},
  {19, 1, 0, 0, 3, 20, 9},
  {19, 2, 0, 0, 3, 20, 18},
  {21, 1, 0, 0, 2, 10, 9},
  {21, 2, 1, 2, 2, 10, 9},
  {21, 3, 1, 2, 2, 10, 45},
  {21, 4, 1, 1, 2, 20, 18},
  {22, 1, 0, 0, 1, 10, 18},
  {22, 2, 0, 0, 1, 25, 27},
  {22, 3, 1, 1, 1, 15, 27},
  {23, 1, 0, 0, 2, 10, 27},
  {23, 2, 0, 0, 2, 20, 9},
  {23, 3, 0, 0, 2, 20, 18},
  {24, 1, 1, 1, 1, 10, 54},
  {24, 2, 1, 1, 1, 40, 9},
  {24, 3, 1, 1, 1, 30, 9},
  {24, 4, 1, 1, 1, 10, 9},
  {25, 1, 1, 1, 2, 10, 9},
  {25, 2, 0, 0, 2, 20, 18},
  {26, 1, 0, 0, 1, 10, 27},
  {26, 2, 0, 0, 1, 20, 9},
  {26, 3, 1, 1, 1, 20, 9},
};

typedef struct { const char* name; uint8_t game; const Exp* rows; int n; int safe, warn; } GameExp;
#define NR(a) ((int)(sizeof (a) / sizeof (a)[0]))
static const GameExp k_games[4] = {
  { "Red",     GBF_G_RED,     k_red,     NR(k_red),     22, 14 },
  { "Yellow",  GBF_G_YELLOW,  k_yellow,  NR(k_yellow),  22, 14 },
  { "Gold",    GBF_G_GS,      k_gold,    NR(k_gold),    43, 25 },
  { "Crystal", GBF_G_CRYSTAL, k_crystal, NR(k_crystal), 41, 27 },
};

static void test_rows(void) {
  int total = 0;
  for (int gi = 0; gi < 4; gi++) {
    const GameExp* ge = &k_games[gi];
    int safe = 0, warn = 0;
    for (int i = 0; i < ge->n; i++) {
      const Exp* e = &ge->rows[i];
      GbRiskMap m = { 9, 9, 9 };
      bool ok = gbrisky_map(ge->game, e->group, e->number, &m);
      CHECK(ok, "every tsv row is in the table");
      CHECK(ok && m.cls == e->cls && m.reason == e->reason && m.comp == e->comp,
            "class/reason/comp equal the tsv row");
      if (e->cls == GBRISK_WARN) warn++; else safe++;
      total++;
    }
    CHECK(safe == ge->safe && warn == ge->warn, "per-game SAFE/WARN counts");
    printf("  %-8s %d rows: %d SAFE + %d WARN\n", ge->name, ge->n, safe, warn);
  }
  CHECK(total == 208, "208 rows in all");
  GbRiskMap m = { 7, 7, 7 };
  CHECK(!gbrisky_map(GBF_G_RED, 0, 0xE7, &m) && m.cls == 7, "Red's UNUSED_MAP_E7 is not in the table, out untouched");
  CHECK(!gbrisky_map(GBF_G_GS, 255, 255, &m), "unknown Gen-2 map is not in the table");
  CHECK(!gbrisky_map(GBF_G_RED, 1, 0, &m), "Gen 1 rows are group 0 only");
  CHECK(!gbrisky_map(9, 0, 0, &m), "unknown game");
  CHECK(!gbrisky_map(GBF_G_RED, 0, 0, NULL), "NULL out refused");
  /* the four force-bike-road rows are WARN with the bike reason, never a third class */
  GbRiskMap b;
  CHECK(gbrisky_map(GBF_G_RED, 0, 0x1b, &b) && b.cls == GBRISK_WARN && b.reason == GBRISK_R_BIKE_ROAD, "Red Route 16");
  CHECK(gbrisky_map(GBF_G_YELLOW, 0, 0x1d, &b) && b.cls == GBRISK_WARN && b.reason == GBRISK_R_BIKE_ROAD, "Yellow Route 18");
  CHECK(gbrisky_map(GBF_G_GS, 21, 2, &b) && b.cls == GBRISK_WARN && b.reason == GBRISK_R_BIKE_ROAD, "Gold Route 16");
  CHECK(gbrisky_map(GBF_G_CRYSTAL, 21, 3, &b) && b.cls == GBRISK_WARN && b.reason == GBRISK_R_BIKE_ROAD, "Crystal Route 17");
  /* components: Red/Yellow one, Gold/Crystal three; joined agrees with the comp ids */
  for (int gi = 0; gi < 4; gi++) {
    const GameExp* ge = &k_games[gi];
    int maxc = 0;
    for (int i = 0; i < ge->n; i++) if (ge->rows[i].comp > maxc) maxc = ge->rows[i].comp;
    CHECK(maxc == (gi < 2 ? 1 : 3), "component count per game");
    for (int i = 0; i < ge->n; i += 3)
      for (int j = 0; j < ge->n; j += 5) {
        bool want = ge->rows[i].comp == ge->rows[j].comp;
        CHECK(gbrisky_joined(ge->game, ge->rows[i].group, ge->rows[i].number,
                             ge->rows[j].group, ge->rows[j].number) == want, "joined == same comp");
      }
    CHECK(!gbrisky_joined(ge->game, ge->rows[0].group, ge->rows[0].number, 250, 250), "joined needs both known");
  }
}

/* ------------------------------------------------------------- ROM walk --- */
typedef struct { const uint8_t* buf; uint32_t len; } Mem;
static bool rd_mem(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const Mem* m = (const Mem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}

static uint8_t g_rom[2u * 1024u * 1024u];
static uint8_t g_scr[2048];

static uint32_t load_into(const char* file, uint8_t* dst, uint32_t cap) {
  char p[512];
  snprintf(p, sizeof p, "%s/%s", ROMS, file);
  FILE* f = fopen(p, "rb");
  if (!f) return 0;
  uint32_t n = (uint32_t)fread(dst, 1, cap, f);
  fclose(f);
  return n;
}

/* index of (group, number) in the game's expected rows, or -1 */
static int idx_of(const GameExp* ge, uint8_t group, uint8_t number) {
  for (int i = 0; i < ge->n; i++)
    if (ge->rows[i].group == group && ge->rows[i].number == number) return i;
  return -1;
}

static int uf_find(int* p, int x) { for (int i = 0; i < 80 && p[x] != x; i++) x = p[x]; return x; }

/* Gen-specific neighbour lists: returns the number of connections of map i, filling ng/nn. */
typedef struct { const RomGbMap1* g1; const RomGbMap2* g2; } Roms;

static bool neighbours(const Roms* r, const Exp* e, int* nconn, uint8_t ng[4], uint8_t nn[4],
                       uint8_t* w, uint8_t* h) {
  if (r->g1) {
    GbMap1Header hd;
    if (!rgm1_header(r->g1, e->number, &hd)) return false;
    *nconn = hd.nconn; *w = hd.width; *h = hd.height;
    for (int k = 0; k < hd.nconn; k++) { ng[k] = 0; nn[k] = hd.conn[k].map_id; }
    return true;
  }
  GbMap2Map m;
  if (!rgm2_map(r->g2, e->group, e->number, &m)) return false;
  *nconn = m.nconn; *w = m.width; *h = m.height;
  for (int k = 0; k < m.nconn; k++) { ng[k] = m.conn[k].group; nn[k] = m.conn[k].number; }
  return true;
}

static void walk_game(const GameExp* ge, const char* rom) {
  uint32_t len = load_into(rom, g_rom, sizeof g_rom);
  if (!len) { printf("  SKIP %s (not present)\n", rom); return; }
  g_rom_ran++;
  Mem mem = { g_rom, len };
  RomGbMap1 a; RomGbMap2 b; Roms r = { NULL, NULL };
  if (ge->game <= GBF_G_YELLOW) {
    CHECK(rgm1_open(&a, rd_mem, &mem, len, g_scr, sizeof g_scr), "rgm1_open");
    r.g1 = &a;
  } else {
    CHECK(rgm2_open(&b, rd_mem, &mem, len, g_scr, sizeof g_scr), "rgm2_open");
    r.g2 = &b;
  }
  int parent[80];
  for (int i = 0; i < ge->n; i++) parent[i] = i;
  int edges = 0;
  for (int i = 0; i < ge->n; i++) {
    int nc = 0; uint8_t ng[4], nn[4], w = 0, h = 0;
    bool ok = neighbours(&r, &ge->rows[i], &nc, ng, nn, &w, &h);
    CHECK(ok, "the table map parses in the ROM");
    if (!ok) continue;
    CHECK(w == ge->rows[i].w && h == ge->rows[i].h, "table dims (blocks) equal the ROM header");
    for (int k = 0; k < nc; k++) {
      int j = idx_of(ge, ng[k], nn[k]);
      CHECK(j >= 0, "every connection from a table map lands on a table map");
      if (j < 0) continue;
      edges++;
      int ra = uf_find(parent, i), rb = uf_find(parent, j);
      if (ra != rb) parent[ra] = rb;
    }
  }
  /* components of the walk == the table's comp ids (same root <=> same comp) */
  int bad = 0;
  for (int i = 0; i < ge->n; i++)
    for (int j = i + 1; j < ge->n; j++) {
      bool same_walk = uf_find(parent, i) == uf_find(parent, j);
      bool same_tab = ge->rows[i].comp == ge->rows[j].comp;
      if (same_walk != same_tab) bad++;
    }
  CHECK(bad == 0, "walk components agree with the table's comp ids");
  printf("  %-8s ROM walk: %d maps, %d connections, %d component disagreements\n", ge->name, ge->n, edges, bad);
}

/* ------------------------------------------------------------- save state --- */
static uint8_t g_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_scratch[GBS_SCRATCH_BYTES];

/* literal file offsets (independent of the generated table) */
typedef struct { const char* file; int gen; bool crystal; uint32_t surf, status2, spawn; } SavCase;
static const SavCase k_sav[4] = {
  { "Red.sav",     1, false, 0x29AC, 0,      0 },
  { "Yellow.sav",  1, false, 0x29AC, 0,      0 },
  { "Gold.sav",    2, false, 0x24EA, 0x23DA, 0x2043 },
  { "Crystal.sav", 2, true,  0x24EB, 0x23DB, 0x2043 },
};
#define G1_SAFARI_BYTE 0x2A3Cu   /* event-flag base 0x29F3 + 591/8 ; bit 591 & 7 = 7 */

static uint8_t mask_with(const SavCase* c, uint32_t len, uint32_t off, uint8_t val) {
  static uint8_t orig[sizeof g_img];
  memcpy(orig, g_img, len);
  GbSession s;
  uint8_t mask = 0xEE;
  if (gbs_open(&s, g_img, len, g_scratch, sizeof g_scratch) != GBS_OK) { CHECK(0, "session opens"); return 0xEE; }
  uint8_t save = g_img[off];
  g_img[off] = val;                       /* edit the resident image under the open session */
  int st = gbrisky_state(&s, &mask);
  g_img[off] = save;
  CHECK(st == GBS_OK, "gbrisky_state returns GBS_OK");
  CHECK(memcmp(orig, g_img, len) == 0, "the probe leaves the image as it was");
  (void)c;
  return mask;
}

static void test_state(const SavCase* c) {
  uint32_t len = load_into(c->file, g_img, sizeof g_img);
  if (!len) { printf("  SKIP %s (not present)\n", c->file); return; }
  g_sav_ran++;
  GbSession s;
  uint8_t mask = 0xEE;
  CHECK(gbs_open(&s, g_img, len, g_scratch, sizeof g_scratch) == GBS_OK, "session opens");
  CHECK(gbrisky_state(&s, &mask) == GBS_OK && mask == 0, "corpus save: no state bits");
  if (c->gen == 1) {
    CHECK(mask_with(c, len, c->surf, 2) == GBRISK_ST_SURF, "Gen 1 surf (2) = SURF only");
    CHECK(mask_with(c, len, c->surf, 1) == 0, "Gen 1 bike (1) is not surf");
    CHECK(mask_with(c, len, G1_SAFARI_BYTE, (uint8_t)(g_img[G1_SAFARI_BYTE] | 0x80)) == GBRISK_ST_SAFARI,
          "Gen 1 Safari flag (bit 591) = SAFARI only");
  } else {
    CHECK(mask_with(c, len, c->surf, 4) == GBRISK_ST_SURF, "Gen 2 player state 4 = SURF");
    CHECK(mask_with(c, len, c->surf, 8) == GBRISK_ST_SURF, "Gen 2 player state 8 = SURF");
    CHECK(mask_with(c, len, c->surf, 1) == 0, "Gen 2 bike (1) is not surf");
    CHECK(mask_with(c, len, c->spawn, 1) == GBRISK_ST_SPAWN, "spawn 1 = SPAWN");
    CHECK(mask_with(c, len, c->spawn, 2) == GBRISK_ST_SPAWN, "spawn 2 = SPAWN");
    CHECK(mask_with(c, len, c->status2, (uint8_t)(g_img[c->status2] | 4)) == GBRISK_ST_CONTEST, "status2 bit 2 = CONTEST");
    CHECK(mask_with(c, len, c->status2, (uint8_t)(g_img[c->status2] | 2)) == GBRISK_ST_SAFARI, "status2 bit 1 = SAFARI");
    CHECK(mask_with(c, len, c->status2, (uint8_t)(g_img[c->status2] | 1)) == 0, "status2 bit 0 = nothing");
  }
  /* argument discipline */
  CHECK(gbrisky_state(NULL, &mask) == GBS_ERR_ARG && mask == 0, "NULL session refused, mask zeroed");
  CHECK(gbrisky_state(&s, NULL) == GBS_ERR_ARG, "NULL mask refused");
  GbSession closed; memset(&closed, 0, sizeof closed);
  CHECK(gbrisky_state(&closed, &mask) == GBS_ERR_ARG, "closed session refused");
  printf("  -- %s ok\n", c->file);
}

int main(void) {
  printf("riskymap: rows\n");
  test_rows();
  printf("riskymap: ROM walk\n");
  walk_game(&k_games[0], "Red.gb");
  walk_game(&k_games[1], "Yellow.gb");
  walk_game(&k_games[2], "Gold.gbc");
  walk_game(&k_games[3], "Crystal.gbc");
  printf("riskymap: save state\n");
  for (int i = 0; i < 4; i++) test_state(&k_sav[i]);
  printf("riskymap: %d checks, %d failed; ROM walks run %d/4, save cases run %d/4\n",
         g_check, g_fail, g_rom_ran, g_sav_ran);
  if (g_fail) return 1;
  if (g_rom_ran == 0 && g_sav_ran == 0) printf("SKIP (corpus ROMs/saves absent: only the table rows were checked)\n");
  return 0;
}
