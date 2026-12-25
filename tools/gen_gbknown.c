/* gen_gbknown -- prints the built-in places of the four ROMs the project is developed against (Red, Yellow, Gold,
 * Crystal). No number is typed by hand.
 *   ui    source/rom_gbui_known.h: the trainer-card / pack art (rom_gbui_open + rom_gbui_save_loc on each file).
 *   join  source/rom_gbjoin_known.h: the map, colour and town code (the joined scan's job table run on each file; of
 *         Gold/Crystal's weak colour patterns and of the group-table bank only the hits the decide picks are kept) and
 *         the file's two totals, made by the app's own gbj_file_sum_ok (rom_gbjoin.c).
 *   learn source/rom_gblearn_known.h: the level-up table's place and bank (rom_gblearn_open on each file) and the
 *         file's order-dependent total (the same gbj_file_sum_ok; a file whose header sum fails gets no row).
 *
 * Run from the repository root (ROM_DIR holds Red.gb Yellow.gb Gold.gbc Crystal.gbc; they are only read):
 *
 *   cc -std=c11 -Wall -Wextra -I source tools/gen_gbknown.c source/rom_gbui.c source/gb_shapescan.c source/gb_sprite_codec.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/rom_gbjoin.c source/rom_gblearn.c source/gb_edit.c source/data_tables.c source/gb_session.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c -o /tmp/gen_gbknown
 *   /tmp/gen_gbknown ROM_DIR > source/rom_gbui_known.h
 *   /tmp/gen_gbknown --join ROM_DIR > source/rom_gbjoin_known.h
 *   /tmp/gen_gbknown --learn ROM_DIR > source/rom_gblearn_known.h
 *
 * tests/host_gbknown_test.c repeats all three on every corpus run and compares each row. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rom_gbjoin.h"
#include "rom_gblearn.h"
#include "rom_gbui.h"

#define GEN_ROMS 4

static uint8_t s_scratch[4096];

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  return fseek(f, (long)off, SEEK_SET) == 0 && fread(dst, 1, len, f) == len;
}

/* Scan one ROM file into `out`. Returns 1, or 0 with the reason on stderr. */
static int scan_file(const char* dir, const char* name, RomGbUiLoc* out) {
  char path[1024];
  if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) return 0;
  FILE* f = fopen(path, "rb");
  if (!f) { fprintf(stderr, "gen_gbknown: cannot open %s\n", path); return 0; }
  long size = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
  RomGbUi gu;
  int ok = size > 0 && rom_gbui_open(&gu, file_read, f, (uint32_t)size, s_scratch, sizeof s_scratch);
  fclose(f);
  if (!ok) { fprintf(stderr, "gen_gbknown: the scan refused %s\n", path); return 0; }
  rom_gbui_save_loc(&gu, out);
  return 1;
}

static void print_words(const char* field, const uint32_t* v, unsigned n) {
  printf("    .%s = {", field);
  for (unsigned i = 0; i < n; i++)
    printf("%s0x%06X%s", (i % 7u == 0u && i) ? "\n        " : " ", (unsigned)v[i], (i + 1u < n) ? "," : "");
  printf(" },\n");
}

/* ---------------------------------------------------------------- join ---- */

typedef struct { uint32_t off[GB_SHAPE_JOBS][128]; GbShapeJob job[GB_SHAPE_JOBS]; uint32_t n; } Scanned;

/* One ROM through the joined scan's job table: town, extras, map -- the order rom_gbjoin.c's opens use. */
static int join_scan(FILE* f, uint32_t size, int gen, Scanned* sc) {
  static RgtHits th; static Rgm1xHits xh; static Rgm1Hits mh1; static Rgm2cHits ch; static Rgm2Hits mh2;
  GbShapeJob* const j = sc->job;
  rgt_jobs((uint8_t)gen, j, &th);
  if (gen == 1) { rgm1x_jobs(j + RGT_JOBS, &xh); rgm1_jobs(j + RGT_JOBS + RGM1X_JOBS, &mh1); sc->n = RGT_JOBS + RGM1X_JOBS + RGM1_JOBS; }
  else          { rgm2c_jobs(j + RGT_JOBS, &ch); rgm2_jobs(j + RGT_JOBS + RGM2C_JOBS, &mh2); sc->n = RGT_JOBS + RGM2C_JOBS + RGM2_JOBS; }
  return gb_shapescan(file_read, f, size, s_scratch, sizeof s_scratch, j, sc->n);
}

/* Gold/Crystal: reduce the weak colour pair (jobs env1 / env2) and the group-table bank anchor to what the decides pick
 * (rgm2c_decide: env2 within 60 bytes of env1, exactly one pair; rgm2_decide: the bank anchor that calls anchor 1). */
static int join_pick(FILE* f, Scanned* sc) {
  GbShapeJob* const e1 = &sc->job[RGT_JOBS + 1u];
  GbShapeJob* const e2 = &sc->job[RGT_JOBS + 2u];
  GbShapeJob* const a1 = &sc->job[RGT_JOBS + RGM2C_JOBS];
  GbShapeJob* const a2 = &sc->job[RGT_JOBS + RGM2C_JOBS + 1u];
  uint32_t pa = 0, pb = 0, pairs = 0, good = 0, kept = 0;
  if (e1->n > e1->cap || e2->n > e2->cap || a2->n > a2->cap || a1->n != 1u) return 0;
  for (uint32_t i = 0; i < e1->n; i++)
    for (uint32_t k = 0; k < e2->n; k++)
      if (e2->off[k] >= e1->off[i] && e2->off[k] - e1->off[i] <= 60u) { pa = e1->off[i]; pb = e2->off[k]; pairs++; }
  for (uint32_t i = 0; i < a2->n; i++) {
    uint8_t w[9];
    if (!file_read(f, a2->off[i], w, sizeof w)) return 0;
    if (((uint32_t)w[7] | ((uint32_t)w[8] << 8)) == a1->off[0]) { good = a2->off[i]; kept++; }
  }
  if (pairs != 1u || kept != 1u) return 0;
  e1->off[0] = pa; e1->n = 1u;
  e2->off[0] = pb; e2->n = 1u;
  a2->off[0] = good; a2->n = 1u;
  return 1;
}

static int join_row(const char* dir, const char* name, int gen, GbjKnownRow* row) {
  char path[1024];
  if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) return 0;
  FILE* f = fopen(path, "rb");
  if (!f) { fprintf(stderr, "gen_gbknown: cannot open %s\n", path); return 0; }
  long size = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
  static Scanned sc;
  uint8_t h[0x50];
  memset(row, 0, sizeof *row);
  int ok = size >= 0x150 && join_scan(f, (uint32_t)size, gen, &sc) && (gen == 1 || join_pick(f, &sc)) &&
           file_read(f, 0x100, h, sizeof h);
  uint32_t at = 0;
  for (uint32_t j = 0; ok && j < sc.n; j++) {
    if (sc.job[j].n > sc.job[j].cap || sc.job[j].n > GBJ_KNOWN_OFFS - at) { ok = 0; break; }
    row->n[j] = (uint8_t)sc.job[j].n;
    for (uint32_t i = 0; i < sc.job[j].n; i++) row->off[at++] = sc.job[j].off[i];
  }
  GbReadGuard q = { file_read, f, 0 };
  ok = ok && gbj_file_sum_ok(&q, (uint32_t)size, s_scratch, sizeof s_scratch, &row->mix);
  fclose(f);
  if (!ok) { fprintf(stderr, "gen_gbknown: no join row for %s\n", path); return 0; }
  uint32_t x = 0x811C9DC5u;   /* FNV-1a, rom_gbjoin.c's visit key */
  for (uint32_t i = 0; i < sizeof h; i++) x = (x ^ h[i]) * 0x01000193u;
  row->hash = x; row->size = (uint32_t)size;
  return 1;
}

static int print_join(const char* dir) {
  static const char* const kNames[GEN_ROMS] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
  GbjKnownRow rows[GEN_ROMS];
  for (int i = 0; i < GEN_ROMS; i++)
    if (!join_row(dir, kNames[i], (i < 2) ? 1 : 2, &rows[i])) return 1;

  printf("/* source/rom_gbjoin.c's built-in places for four known ROMs: where the map, colour and town code sits.\n"
         " *\n"
         " * GENERATED by tools/gen_gbknown.c --join (the command is in its header comment), not typed: the shipped\n"
         " * scanner run on the developer's own dumps. No address here comes from a decompilation, and no table offset is\n"
         " * stored: the same decides as the scan's read every table address out of the code at these places.\n"
         " *\n"
         " * A row is a HINT (gbj1_open_known / gbj2_open_known): header hash and size, every matcher, the decides and the\n"
         " * header's checksum over the whole file and `mix` (its order-dependent total) must all agree, or the\n"
         " * caller scans. No row for Blue or Silver (no dump of either here).\n"
         " */\n"
         "#ifndef ROM_GBJOIN_KNOWN_INCLUDED\n#define ROM_GBJOIN_KNOWN_INCLUDED\n\n"
         "#define ROM_GBJOIN_KNOWN_PER_GEN 2u\n");
  for (int gen = 1; gen <= 2; gen++) {
    printf("\nstatic const GbjKnownRow rom_gbjoin_known%d[ROM_GBJOIN_KNOWN_PER_GEN] = {\n", gen);
    for (int i = (gen - 1) * 2; i < gen * 2; i++) {
      const GbjKnownRow* r = &rows[i];
      printf("  { /* %.*s */\n", (int)(strchr(kNames[i], '.') - kNames[i]), kNames[i]);
      printf("    .hash = 0x%08X, .size = 0x%06X, .mix = 0x%08X,\n    .n = {", (unsigned)r->hash, (unsigned)r->size,
             (unsigned)r->mix);
      for (uint32_t k = 0; k < GB_SHAPE_JOBS; k++) printf(" %u%s", r->n[k], (k + 1u < GB_SHAPE_JOBS) ? "," : " },\n");
      print_words("off", r->off, GBJ_KNOWN_OFFS);
      printf("  },\n");
    }
    printf("};\n");
  }
  printf("\n#endif /* ROM_GBJOIN_KNOWN_INCLUDED */\n");
  return 0;
}

/* --------------------------------------------------------------- learn ---- */

static int learn_row(const char* dir, const char* name, int gen, RomGbLearnKnownRow* row) {
  char path[1024];
  if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) return 0;
  FILE* f = fopen(path, "rb");
  if (!f) { fprintf(stderr, "gen_gbknown: cannot open %s\n", path); return 0; }
  long size = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
  RomGbLearn rl;
  uint8_t h[0x50];
  memset(row, 0, sizeof *row);
  int ok = size >= 0x150 && rom_gblearn_open(&rl, (uint8_t)gen, file_read, f, (uint32_t)size) &&
           file_read(f, 0x100, h, sizeof h);
  GbReadGuard q = { file_read, f, 0 };
  ok = ok && gbj_file_sum_ok(&q, (uint32_t)size, s_scratch, sizeof s_scratch, &row->mix);
  fclose(f);
  if (!ok) { fprintf(stderr, "gen_gbknown: no learn row for %s\n", path); return 0; }
  uint32_t x = 0x811C9DC5u;   /* FNV-1a, RomGbSprite's id_hash */
  for (uint32_t i = 0; i < sizeof h; i++) x = (x ^ h[i]) * 0x01000193u;
  row->hash = x; row->size = (uint32_t)size; row->off = rl.table_off; row->bank = rl.data_bank;
  return 1;
}

static int print_learn(const char* dir) {
  static const char* const kNames[GEN_ROMS] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
  RomGbLearnKnownRow rows[GEN_ROMS];
  for (int i = 0; i < GEN_ROMS; i++)
    if (!learn_row(dir, kNames[i], (i < 2) ? 1 : 2, &rows[i])) return 1;

  printf("/* source/rom_gblearn_known.c's built-in places of the level-up table for four known ROMs.\n"
         " *\n"
         " * GENERATED by tools/gen_gbknown.c --learn (the command is in its header comment), not typed: each row is what\n"
         " * the shipped search (rom_gblearn_open) gave for one of the developer's own dumps. No address here comes from\n"
         " * a decompilation.\n"
         " *\n"
         " * A row is a HINT (rom_gblearn_open_known): header hash and size, the table's parse bar at that place, the\n"
         " * header's checksum over the whole file and `mix` (its order-dependent total) must all agree, or the caller\n"
         " * searches. No row for Blue or Silver (no dump of either here).\n"
         " */\n"
         "#ifndef ROM_GBLEARN_KNOWN_INCLUDED\n#define ROM_GBLEARN_KNOWN_INCLUDED\n\n"
         "#define ROM_GBLEARN_KNOWN_COUNT %du\n\n"
         "static const RomGbLearnKnownRow rom_gblearn_known[ROM_GBLEARN_KNOWN_COUNT] = {\n", GEN_ROMS);
  for (int i = 0; i < GEN_ROMS; i++) {
    const RomGbLearnKnownRow* r = &rows[i];
    printf("  { /* %.*s */\n", (int)(strchr(kNames[i], '.') - kNames[i]), kNames[i]);
    printf("    .hash = 0x%08X, .size = 0x%06X, .off = 0x%06X, .mix = 0x%08X, .bank = 0x%02X },\n",
           (unsigned)r->hash, (unsigned)r->size, (unsigned)r->off, (unsigned)r->mix, r->bank);
  }
  printf("};\n\n#endif /* ROM_GBLEARN_KNOWN_INCLUDED */\n");
  return 0;
}

int main(int argc, char** argv) {
  static const char* const kNames[GEN_ROMS] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
  if (argc == 3 && strcmp(argv[1], "--join") == 0) return print_join(argv[2]);
  if (argc == 3 && strcmp(argv[1], "--learn") == 0) return print_learn(argv[2]);
  if (argc != 2) { fprintf(stderr, "usage: gen_gbknown [--join | --learn] ROM_DIR\n"); return 2; }
  RomGbUiLoc rows[GEN_ROMS];
  for (int i = 0; i < GEN_ROMS; i++)
    if (!scan_file(argv[1], kNames[i], &rows[i])) return 1;

  printf("/* source/rom_gbui.c's built-in places for four known ROMs.\n"
         " *\n"
         " * GENERATED by tools/gen_gbknown.c (the command is in its header comment), not typed: each row is what\n"
         " * rom_gbui_open() + rom_gbui_save_loc() gave for one of the developer's own dumps. No address here comes from\n"
         " * a decompilation.\n"
         " *\n"
         " * A row is used only when the header hash AND the size match, and then only if every check a saved .loc file\n"
         " * gets passes on the ROM in hand (rom_gbui_open_known). A row is a HINT, never a source of truth: on any miss\n"
         " * the caller scans. There is no row for Blue or Silver (no dump of either exists here): they, other revisions,\n"
         " * other languages and hacks with another header are scanned.\n"
         " */\n"
         "#ifndef ROM_GBUI_KNOWN_INCLUDED\n#define ROM_GBUI_KNOWN_INCLUDED\n\n"
         "#define ROM_GBUI_KNOWN_COUNT %du\n\n"
         "static const RomGbUiLoc rom_gbui_known[ROM_GBUI_KNOWN_COUNT] = {\n", GEN_ROMS);
  for (int i = 0; i < GEN_ROMS; i++) {
    const RomGbUiLoc* r = &rows[i];
    printf("  { /* %.*s */\n", (int)(strchr(kNames[i], '.') - kNames[i]), kNames[i]);
    printf("    .id_hash = 0x%08X, .size = 0x%06X, .gen = %u,\n", (unsigned)r->id_hash, (unsigned)r->size, r->gen);
    print_words("off", r->off, ROM_GBUI_OFF_COUNT);
    print_words("anchor", r->anchor, ROM_GBUI_ANCH_COUNT);
    printf("    .check = 0x%08X },\n", (unsigned)r->check);
  }
  printf("};\n\n#endif /* ROM_GBUI_KNOWN_INCLUDED */\n");
  return 0;
}
