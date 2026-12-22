/* Host test for the generated in-game trade table (source/ingame_trades.c, built by
 * tools/gen_trades.py).
 *   cc -std=c11 -Wall -Wextra -I source tests/host_trades_test.c source/ingame_trades.c -o /tmp/hts
 *   /tmp/hts [ROM folder, or any file inside it]
 *
 * The generator is Python; this is the independent re-derivation in C. It scans each retail
 * dump for runs of 60-byte trade rows with its OWN shape test, then demands that every ROM
 * row is in the shipped table with the same species, IVs and 32-bit OT id, that every shipped
 * row came from some ROM, and that the counts are the plan's: Emerald 4, Ruby 3, Sapphire 3,
 * FireRed 9, LeafGreen 9, 18 distinct rows. A row dropped, invented or changed fails here.
 * SKIP only when the folder holds no .gba file at all. A folder with .gba files but none under
 * the five expected names, or ROMs present with the table not generated: FAIL.
 * ROMs are the user's own dumps and are never part of the repo.
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include <dirent.h>
#include "ingame_trades.h"

static int g_fail = 0, g_check = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); \
  printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

#define ROM_BYTES (16u * 1024u * 1024u)
#define ROWB 60u
#define MAXROWS 16

static uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t u32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* 1..10 string bytes, an 0xFF terminator, then only zero padding up to len. */
static int str_ok(const uint8_t* p, unsigned len) {
  unsigned e = 0;
  while (e < len && p[e] != 0xFF) e++;
  if (e == 0 || e >= len) return 0;
  for (unsigned i = e + 1; i < len; i++) if (p[i]) return 0;
  return 1;
}

static int row_ok(const uint8_t* r) {
  uint16_t sp = u16(r + 12), want = u16(r + 56);
  for (int i = 14; i < 20; i++) if (r[i] > 31) return 0;
  return sp >= 1 && sp <= 411 && want >= 1 && want <= 411 && r[20] <= 1 && r[54] <= 1 &&
         r[58] == 0 && r[59] == 0 && str_ok(r, 11) && str_ok(r + 43, 11);
}

typedef struct { const char* name; const char* code; int rows; } Game;
static const Game k_games[] = {
  {"Emerald", "BPEE", 4}, {"Ruby", "AXVE", 3}, {"Sapphire", "AXPE", 3},
  {"FireRed", "BPRE", 9}, {"LeafGreen", "BPGE", 9},
};

static int g_seen_pid_n = 0;
static uint32_t g_seen_pid[64];

static void note_pid(uint32_t pid) {
  for (int i = 0; i < g_seen_pid_n; i++) if (g_seen_pid[i] == pid) return;
  if (g_seen_pid_n < 64) g_seen_pid[g_seen_pid_n++] = pid;
}

/* returns 1 if the ROM was read */
static int run_rom(const char* dir, const Game* g) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s.gba", dir, g->name);
  FILE* f = fopen(path, "rb");
  if (!f) { printf("  %-9s ROM absent, skipped\n", g->name); return 0; }
  uint8_t* d = (uint8_t*)malloc(ROM_BYTES);
  size_t got = d ? fread(d, 1, ROM_BYTES, f) : 0;
  fclose(f);
  if (got != ROM_BYTES) { free(d); CHECK(0, "%s: short read", g->name); return 0; }
  CHECK(memcmp(d + 0xAC, g->code, 4) == 0, "%s: game code", g->name);

  int hits = 0, hit_rows = 0;
  uint32_t hit_off = 0;
  for (uint32_t off = 0; off + ROWB <= ROM_BYTES; off += 4) {
    uint32_t n = 0;
    while (off + (n + 1) * ROWB <= ROM_BYTES && row_ok(d + off + n * ROWB)) n++;
    if (n >= 2) { hits++; hit_rows = (int)n; hit_off = off; off += n * ROWB - 4; }
  }
  CHECK(hits == 1, "%s: %d shape hits, want exactly 1", g->name, hits);
  CHECK(hit_rows == g->rows, "%s: run of %d rows, want %d", g->name, hit_rows, g->rows);
  printf("  %-9s run at %06X, %d rows\n", g->name, (unsigned)hit_off, hit_rows);

  for (int i = 0; hits == 1 && i < hit_rows && i < MAXROWS; i++) {
    const uint8_t* r = d + hit_off + (uint32_t)i * ROWB;
    uint32_t pid = u32(r + 36);
    const PkTradeRow* t = pk_trade_by_pid(pid);
    CHECK(t != NULL, "%s row %d: PID %08X not in the table", g->name, i, (unsigned)pid);
    if (!t) continue;
    note_pid(pid);
    CHECK(t->species == u16(r + 12), "%s row %d: species %u vs %u", g->name, i, t->species, u16(r + 12));
    CHECK(t->otid == u32(r + 24), "%s row %d: OT id %08X vs %08X", g->name, i, (unsigned)t->otid, (unsigned)u32(r + 24));
    CHECK(memcmp(t->iv, r + 14, 6) == 0, "%s row %d: IVs differ", g->name, i);
  }
  free(d);
  return 1;
}

static void table_facts(int ran) {
  CHECK(sizeof(PkTradeRow) == 16, "row is 16 bytes, got %u", (unsigned)sizeof(PkTradeRow));
  CHECK(pk_trade_by_pid(0xDEADBEEFu) == NULL, "an unknown PID has no row");
  /* B560 C2: row by index, for "is this species in any trade" */
  CHECK(pk_trade_at(-1) == NULL && pk_trade_at(pk_trades_count()) == NULL, "pk_trade_at: out of range is NULL");
  for (int i = 0; i < pk_trades_count(); i++)
    CHECK(pk_trade_at(i) && pk_trade_by_pid(pk_trade_at(i)->pid) == pk_trade_at(i), "pk_trade_at(%d) is a table row", i);
  int sid_nonzero = 0;
  if (ran == 5) {
    CHECK(pk_trades_count() == 18, "18 distinct rows, got %d", pk_trades_count());
    CHECK(g_seen_pid_n == 18, "ROM rows cover %d distinct PIDs, want 18", g_seen_pid_n);
    for (int i = 0; i < g_seen_pid_n; i++) {
      const PkTradeRow* t = pk_trade_by_pid(g_seen_pid[i]);
      if (t && (t->otid >> 16)) sid_nonzero++;
    }
    /* the two Emerald rows with OT id 0x1210C and 0x16559 (plan section 3) */
    CHECK(sid_nonzero == 2, "rows with a secret id: %d, want 2", sid_nonzero);
  }
}

/* The argument is a DIRECTORY of ROMs — but tests/run_host_tests.py hands every test
 * that mentions argv[1] the corpus .sav files instead, and a test whose strongest
 * assertion silently skips because of that is worse than no test. So: if the argument
 * names a readable FILE, use the directory it sits in. The saves and the ROMs live in
 * the same corpus folder, which is exactly why this works. */
static void rom_dir_from(const char* arg, char* out, size_t cap) {
  FILE* f = fopen(arg, "rb");
  const char* slash = strrchr(arg, '/');
  if (f && slash) {
    fclose(f);
    size_t n = (size_t)(slash - arg);
    if (n >= cap) n = cap - 1;
    memcpy(out, arg, n);
    out[n] = 0;
    return;
  }
  if (f) fclose(f);
  snprintf(out, cap, "%s", arg);
}

/* True when the folder holds at least one file ending in .gba, under any name. */
static int has_gba_file(const char* dir) {
  DIR* d = opendir(dir);
  if (!d) return 0;
  int found = 0;
  for (struct dirent* e = readdir(d); e && !found; e = readdir(d)) {
    size_t n = strlen(e->d_name);
    found = n > 4 && strcasecmp(e->d_name + n - 4, ".gba") == 0;
  }
  closedir(d);
  return found;
}

int main(int argc, char** argv) {
  char dirbuf[512];
  const char* dir = PDNA_ROMS;
  if (argc > 1) { rom_dir_from(argv[1], dirbuf, sizeof dirbuf); dir = dirbuf; }
  int ran = 0;
  printf("trades table: %s, %d rows\n", pk_trades_have_data() ? "generated" : "ABSENT",
         pk_trades_count());
  for (unsigned i = 0; i < sizeof k_games / sizeof k_games[0]; i++) ran += run_rom(dir, &k_games[i]);
  if (!ran && !has_gba_file(dir)) { printf("SKIP (no ROMs under %s)\n", dir); return 0; }
  if (!ran) { CHECK(0, ".gba files under %s, but none under the five expected names", dir); return 1; }
  CHECK(pk_trades_have_data(), "ROMs present but source/ingame_trades.c is not generated");
  table_facts(ran);
  printf("trades test: %d checks, %d failure(s)%s\n", g_check, g_fail,
         ran == 5 ? "" : "  [some ROMs skipped]");
  return g_fail ? 1 : 0;
}
