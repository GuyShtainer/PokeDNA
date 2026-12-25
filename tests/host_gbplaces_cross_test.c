/* B571: the cross-map builders (gb1xwarp_build, gb2xwarp_build) fed by a saved record of found places give the bytes they
 * give when fed by the plain search, on the four ROMs with no built-in row, for every map at 12 tiles.
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gbplaces_cross_test.c \
 *      source/rom_gbplaces.c source/gb1_warp.c source/gb2_warp.c source/gb_riskymap.c source/gb_flags_rw.c source/gb_flags.c \
 *      source/gb_shapescan.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/rom_gblearn.c source/gb_session.c \
 *      source/gb_fields.c source/status_cond.c source/gb_editor.c source/gb_edit.c source/gen1_save.c source/gen1_write.c \
 *      source/gen2_save.c source/gen2_write.c source/data_tables.c source/gb_sprite_codec.c source/rom_gbsprite.c \
 *      source/rom_gbbase.c source/gb_new_mon.c source/gb_trainer.c source/gb_bag.c source/gb_daycare.c source/gb_clock.c \
 *      source/gb_fly.c source/gb_boxnames.c source/gb_hof.c source/gb_dex.c source/item_map_g2g3.c source/item_map_g1g2.c \
 *      source/gb_item_names.c source/gen3_to_gb.c source/gb_moves_legal.c source/gb_sidecar.c source/bank_cell.c \
 *      source/gen3_mon.c source/gen3_box.c source/evolutions.c source/gen3_save.c source/gen3_edit.c source/gen3_daycare.c \
 *      -o /tmp/hgbplx && /tmp/hgbplx
 *
 * ROMs are the developer's own dumps, outside the repo: a missing corpus SKIPS (tests/gbcorpus.h). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gbcorpus.h"
#include "rom_gbjoin.h"
#include "rom_gbplaces.h"
#include "rom_gbjoin_known.h"   /* for its guard: the rows are emptied below */
#define rom_gbjoin_known1 no_rows1
#define rom_gbjoin_known2 no_rows2
static const GbjKnownRow no_rows1[ROM_GBJOIN_KNOWN_PER_GEN], no_rows2[ROM_GBJOIN_KNOWN_PER_GEN];
#include "rom_gbjoin.c"
#include "gb1_warp.h"
#include "gb2_warp.h"
#include "gb_fields.h"

#define NROMS 4
static const char* const kNames[NROMS] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
static int g_fail = 0, g_check = 0;
static _Alignas(4) uint8_t s_scratch[8192];
static _Alignas(4) uint8_t s_proof[GBJ_PROOF_BYTES];
static GbPlaces s_file;

static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct { const uint8_t* data; uint32_t size; } Rom;

static bool rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const Rom* r = (const Rom*)ctx;
  if (off > r->size || len > r->size - off) return false;
  memcpy(dst, r->data + off, len);
  return true;
}

static uint8_t* load(const char* name, uint32_t* size) {
  char path[1100];
  snprintf(path, sizeof path, "%s/%s", gb_corpus(), name);
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  long n = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
  uint8_t* d = (n > 0 && fseek(f, 0, SEEK_SET) == 0) ? malloc((size_t)n) : NULL;
  if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
  fclose(f);
  if (d) *size = (uint32_t)n;
  return d;
}

static void report(const char* who, long ok, long same, long different) {
  printf("  %s: %ld builds accepted, %ld same, %ld different\n", who, ok, same, different);
  chk(who, "builds were accepted", ok > 1000);
  chk(who, "the saved record's build is the search's", different == 0);
}

static void cross1(const char* who, Rom* r) {
  static Gbj1Visit v;
  static uint8_t old[0x200];
  RomGbMap1 g, g0; RomGbMap1X x, x0; RomGbTown t;
  GbplHow first, second;
  long same = 0, different = 0, ok = 0;
  memset(&v, 0, sizeof v);
  (void)gbj1_visit_fill(&v, false, rd, r, r->size, s_scratch, sizeof s_scratch, &s_file, s_proof, true, &first);
  memset(&v, 0, sizeof v);
  (void)gbj1_visit_fill(&v, false, rd, r, r->size, s_scratch, sizeof s_scratch, &s_file, s_proof, true, &second);
  chk(who, "searched, then from the record", first == GBPL_PUT && second == GBPL_USED);
  chk(who, "open", gbj1_visit_open(&v, false, &g, &x, 0, rd, r, r->size, s_scratch, sizeof s_scratch) &&
                   gbj1_open(&g0, &x0, &t, rd, r, r->size, s_scratch, sizeof s_scratch, NULL, NULL));
  for (int m = 0; m < 256; m++)
    for (int s = 0; s < 12; s++) {
      Gb1XBuild a, b;
      memset(&a, 0, sizeof a);
      memset(&b, 0, sizeof b);
      const int r1 = gb1xwarp_build(&g, &x, m, s, s / 2, old, 1, &a), r2 = gb1xwarp_build(&g0, &x0, m, s, s / 2, old, 1, &b);
      ok += r1 == 0;
      if (r1 == r2 && !memcmp(&a, &b, sizeof a)) same++; else different++;
    }
  report(who, ok, same, different);
}

static void cross2(const char* who, Rom* r, uint8_t game) {
  static Gbj2Visit v;
  RomGbMap2 g, g0; RomGbMap2Colour c; RomGbTown t;
  GbplHow first, second;
  long same = 0, different = 0, ok = 0;
  memset(&v, 0, sizeof v);
  (void)gbj2_visit_fill(&v, false, rd, r, r->size, s_scratch, sizeof s_scratch, &s_file, s_proof, true, &first);
  memset(&v, 0, sizeof v);
  (void)gbj2_visit_fill(&v, false, rd, r, r->size, s_scratch, sizeof s_scratch, &s_file, s_proof, true, &second);
  chk(who, "searched, then from the record", first == GBPL_PUT && second == GBPL_USED);
  chk(who, "open", gbj2_visit_open(&v, false, &g, 0, 0, rd, r, r->size, s_scratch, sizeof s_scratch) &&
                   gbj2_open(&g0, &c, &t, rd, r, r->size, s_scratch, sizeof s_scratch, NULL, NULL));
  for (int q = 0; q < 30; q++)
    for (int m = 0; m < 128; m++)
      for (int s = 0; s < 12; s++) {
        Gb2XBuild a, b;
        memset(&a, 0, sizeof a);
        memset(&b, 0, sizeof b);
        const int r1 = gb2xwarp_build(&g, game, q, m, s, s / 2, &a), r2 = gb2xwarp_build(&g0, game, q, m, s, s / 2, &b);
        ok += r1 == 0;
        if (r1 == r2 && !memcmp(&a, &b, sizeof a)) same++; else different++;
      }
  report(who, ok, same, different);
}

int main(void) {
  uint8_t* data[NROMS];
  uint32_t size[NROMS];
  for (int i = 0; i < NROMS; i++) {
    data[i] = load(kNames[i], &size[i]);
    if (!data[i]) return gb_corpus_missing(kNames[i]);
  }
  for (int i = 0; i < NROMS; i++) {
    data[i][0x14E] ^= 1u;   /* a hack of this ROM */
    Rom r = { data[i], size[i] };
    memset(&s_file, 0, sizeof s_file);
    if (i < 2) cross1(kNames[i], &r);
    else cross2(kNames[i], &r, i == 3 ? GBF_G_CRYSTAL : GBF_G_GS);
    free(data[i]);
  }
  printf("host_gbplaces_cross: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}
