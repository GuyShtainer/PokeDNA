/* Host test for B561 step 5: Battle Frontier trainer names out of the user's own ROMs.
 * Scans each whole image at 4-byte steps for the 300-row x 52-byte shape (exactly one match in
 * Emerald, at the pinned address; none in the other games), then reads names through the reader.
 * A missing ROM SKIPs. Mutant hooks: -DMUT_ROW48 (row size 48 in the scan), -DMUT_ADDR (pinned + 52).
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -Wall -Wextra -I source tests/host_ftrainer_test.c source/rom_ftrainer.c source/rom_script.c \
 *      source/rom_map.c -o /tmp/hftr && /tmp/hftr <rom.gba>...
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "rom_map.h"
#include "rom_script.h"
#include "rom_ftrainer.h"

#ifdef MUT_ROW48
#define SCAN_ROW 48
#else
#define SCAN_ROW 52
#endif

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

typedef struct { const uint8_t* d; uint32_t n; } Mem;
static bool mem_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const Mem* m = (const Mem*)ctx;
  if (off > m->n || len > m->n - off) return false;
  memcpy(dst, m->d + off, len);
  return true;
}

static uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

static bool row_shape(const uint8_t* r, uint32_t size) {
  if (r[0] > 71 || r[1] || r[2] || r[3]) return false;
  bool term = false;
  for (int k = 4; k < 12; k++) if (r[k] == 0xFF) { term = true; break; }
  uint32_t p = le32(r + 48);
  return term && p >= 0x08000000u && p - 0x08000000u < size;
}

/* All 300 rows of 52 bytes (SCAN_ROW is the mutant's knob) satisfy the shape. */
static bool table_at(const uint8_t* d, uint32_t size, uint32_t off) {
  if ((uint64_t)off + (uint64_t)300 * SCAN_ROW > size) return false;
  for (int i = 0; i < 300; i++) if (!row_shape(d + off + (uint32_t)i * SCAN_ROW, size)) return false;
  return true;
}

static int scan(const uint8_t* d, uint32_t size, uint32_t* first) {
  int hits = 0;
  for (uint32_t off = 0; off + 300u * 48u <= size; off += 4)
    if (table_at(d, size, off)) { if (!hits) *first = 0x08000000u + off; hits++; }
  return hits;
}

static void one_rom(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { printf("SKIP: %s\n", path); return; }
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t* d = (uint8_t*)malloc((size_t)sz);
  if (!d || fread(d, 1, (size_t)sz, f) != (size_t)sz) { printf("SKIP: %s unreadable\n", path); fclose(f); free(d); return; }
  fclose(f);
  Mem m = { d, (uint32_t)sz };
  RomCtx c;
  if (!rom_open(&c, mem_read, &m, m.n)) { printf("SKIP: %s not a pinned retail build\n", path); free(d); return; }
  uint32_t first = 0; int hits = scan(d, m.n, &first);
  uint32_t pin = rom_ftrainers_addr(&c);
#ifdef MUT_ADDR
  if (pin) pin += 52;
#endif
  RomScriptWin w; memset(&w, 0, sizeof w);
  char nm[ROM_FTRAINER_NAME];
  if (c.kind == ROM_EMERALD && c.version == 0) {
    CHECK(hits == 1, "%s: %d matches of the 300-row shape (want exactly 1)", path, hits);
    CHECK(first == pin, "%s: scan found %08x, pinned %08x", path, (unsigned)first, (unsigned)pin);
    CHECK(rom_ftrainer_table_ok(&c), "%s: table_ok false", path);
    static const struct { int id; const char* name; } want[] = { {0,"BRADY"},{1,"CONNER"},{10,"ELISE"},{70,"LIZBETH"},{299,"GRETEL"} };
    for (int i = 0; i < 5; i++) {
      bool ok = rom_ftrainer_name(&c, &w, want[i].id, nm);
      CHECK(ok && strcmp(nm, want[i].name) == 0, "%s: trainer %d is '%s' (want %s)", path, want[i].id, ok ? nm : "?", want[i].name);
    }
    CHECK(!rom_ftrainer_name(&c, &w, 300, nm) && !rom_ftrainer_name(&c, &w, -1, nm), "%s: id out of range accepted", path);
    /* a damaged row must fail the shape check: byte 1 of row 3 set */
    uint8_t save = d[pin - 0x08000000u + 3 * 52 + 1];
    d[pin - 0x08000000u + 3 * 52 + 1] = 5;
    CHECK(!rom_ftrainer_table_ok(&c), "%s: damaged row 3 passes table_ok", path);
    d[pin - 0x08000000u + 3 * 52 + 1] = save;
  } else {
    CHECK(hits == 0, "%s: %d matches in a non-Emerald ROM (want 0)", path, hits);
    CHECK(rom_ftrainers_addr(&c) == 0, "%s: pinned address not 0", path);
    CHECK(!rom_ftrainer_table_ok(&c) && !rom_ftrainer_name(&c, &w, 0, nm), "%s: reader answers on a non-Emerald ROM", path);
  }
  printf("%s: kind %d rev %d scan hits %d first %08x\n", path, (int)c.kind, (int)c.version, hits, (unsigned)first);
  free(d);
}

int main(int argc, char** argv) {
  CHECK(rom_ftrainers_addr(NULL) == 0, "null ctx");
  for (int i = 1; i < argc; i++) one_rom(argv[i]);
  printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "OK", g_ran, g_fail);
  return g_fail ? 1 : 0;
}
