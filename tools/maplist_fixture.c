/* maplist_fixture.c -- host fixture builder for P450-S7 (not shipped): retail proof of the map-list switches.
 * Reads a /tmp COPY of an Emerald save, SETS Rick's trainer flag (0x500+615, beaten) and the Route 102 Potion flag
 * (0x3E8, taken), then CLEARS both exactly as the switch does (ml3_flip in pdna_map.c: pk_flag_set toggle +
 * ml_mask_flip) and checks the mask rolls back to the beaten/taken state (ml_mask_rollback on a copy).
 * Warps to Route 102 (group 0, num 17): save 1 at (25,10) next to Rick, save 2 at (11,14) below the Potion ball (11,15).
 * Each output is a full save with valid section checksums.
 * usage: maplist_fixture IN.sav RICK.sav POTION.sav [RICK_BEFORE.sav POTION_BEFORE.sav]
 * The optional BEFORE pair is the same two warps with both flags SET (the 'before' of each shot pair).
 * build: cc -std=c11 -Wall -Wextra -I source tools/maplist_fixture.c source/gen3_save.c source/gen3_flags.c \
 *           source/gen3_warp.c source/gen3_mon.c source/data_tables.c source/rom_maplist.c source/rom_gift.c source/rom_script.c \
 *           source/rom_map.c source/rom_trainer.c source/gen3_items.c -o tmp/maplist_fixture */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "gen3_save.h"
#include "gen3_flags.h"
#include "gen3_warp.h"
#include "rom_maplist.h"

#define RICK_FLAG   (0x500 + 615)
#define POTION_FLAG 0x3E8

static uint8_t g_save[262144], g_out[262144];
static uint8_t g_sb1[G3_SAVEBLOCK1_BYTES], g_sb2[G3_SECTOR_DATA_SIZE];
static uint8_t g_sb1_ref[G3_SAVEBLOCK1_BYTES];

static int flag_byte(PkGame g, const uint8_t* sb1, int flag, int* bit) {
  /* byte value read back through the public getter: reconstruct the 8-bit group around the flag */
  int base = flag & ~7, v = 0;
  for (int i = 0; i < 8; i++) if (pk_flag_get(sb1, g, base + i)) v |= 1 << i;
  *bit = flag & 7;
  return v;
}

static void report(const char* tag, PkGame g, const uint8_t* sb1) {
  int rb, pb;
  int rv = flag_byte(g, sb1, RICK_FLAG, &rb), pv = flag_byte(g, sb1, POTION_FLAG, &pb);
  printf("  %-24s Rick flag %d: group-byte 0x%02X bit%d=%d | Potion flag %d: group-byte 0x%02X bit%d=%d\n", tag,
         RICK_FLAG, rv, rb, pk_flag_get(sb1, g, RICK_FLAG), POTION_FLAG, pv, pb, pk_flag_get(sb1, g, POTION_FLAG));
}

/* the switch: toggle the flag in sb1, then XOR it into the mask (ml3_flip) */
static bool sw(uint8_t* mask, uint8_t* sb1, PkGame g, int flag) {
  pk_flag_set(sb1, g, flag, !pk_flag_get(sb1, g, flag));
  return ml_mask_flip(mask, flag);
}

static int write_one(const char* path, Gen3SaveInfo* info, PkGame game, const G3Warp* w) {
  if (!g3warp_apply(g_sb1, g_sb2, game, w)) { fprintf(stderr, "warp failed\n"); return 1; }
  memcpy(g_out, g_save, sizeof g_out);
  for (int id = 1; id <= 4; id++)
    if (gen3_write_full_section(g_out, info->slot, id, g_sb1 + (uint32_t)(id - 1) * G3_SECTOR_DATA_SIZE) == 0xFFFFFFFFu) { fprintf(stderr, "write sec %d failed\n", id); return 1; }
  if (gen3_write_full_section(g_out, info->slot, 0, g_sb2) == 0xFFFFFFFFu) { fprintf(stderr, "write sec 0 failed\n"); return 1; }
  int fail = -1;
  if (!gen3_verify_full_checksums(g_out, info->slot, &fail)) { fprintf(stderr, "checksum fail sec %d\n", fail); return 1; }
  FILE* f = fopen(path, "wb"); if (!f) { perror("out"); return 1; }
  size_t n = fwrite(g_out, 1, sizeof g_out, f); fclose(f);
  if (n != sizeof g_out) { fprintf(stderr, "short write\n"); return 1; }
  Gen3SaveInfo chk; static uint8_t rb[262144];
  f = fopen(path, "rb"); if (!f) return 1;
  size_t m = fread(rb, 1, sizeof rb, f); fclose(f);
  if (!gen3_parse(rb, (uint32_t)m, &chk)) { fprintf(stderr, "reparse failed\n"); return 1; }
  static uint8_t back[G3_SAVEBLOCK1_BYTES];
  if (!gen3_read_saveblock1(rb, chk.slot, back)) return 1;
  report(path, game, back);
  G3Warp cur; if (g3warp_get_current(back, &cur)) printf("  current map %u/%u pos %d,%d\n", cur.group, cur.num, cur.x, cur.y);
  printf("wrote %s (%zu B), warp %u/%u @%d,%d\n", path, n, w->group, w->num, w->x, w->y);
  return 0;
}

int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "usage: %s IN.sav RICK.sav POTION.sav\n", argv[0]); return 2; }
  FILE* f = fopen(argv[1], "rb"); if (!f) { perror("in"); return 1; }
  size_t sz = fread(g_save, 1, sizeof g_save, f); fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(g_save, (uint32_t)sz, &info) || info.version_guess != G3_VER_EMERALD) { fprintf(stderr, "not an Emerald save\n"); return 1; }
  PkGame game = PK_EMERALD;
  if (!gen3_read_saveblock1(g_save, info.slot, g_sb1)) { fprintf(stderr, "sb1 read failed\n"); return 1; }
  int s0 = gen3_find_section(g_save, info.slot, 0);
  if (s0 < 0) { fprintf(stderr, "no section 0\n"); return 1; }
  memcpy(g_sb2, g_save + (uint32_t)info.slot * G3_SLOT_BYTES + (uint32_t)s0 * G3_SECTOR_SIZE, G3_SECTOR_DATA_SIZE);
  report("original", game, g_sb1);
  pk_flag_set(g_sb1, game, RICK_FLAG, true);
  pk_flag_set(g_sb1, game, POTION_FLAG, true);
  report("set (beaten / taken)", game, g_sb1);
  memcpy(g_sb1_ref, g_sb1, sizeof g_sb1);
  G3Warp w1 = { .group = 0, .num = 17, .x = 25, .y = 10, .centre = false };
  G3Warp w2 = { .group = 0, .num = 17, .x = 11, .y = 14, .centre = false };
  if (argc >= 6) {
    if (write_one(argv[4], &info, game, &w1) || write_one(argv[5], &info, game, &w2)) return 1;
    memcpy(g_sb1, g_sb1_ref, sizeof g_sb1);
  }
  uint8_t mask[ML_MASK_BYTES]; memset(mask, 0, sizeof mask);
  if (!sw(mask, g_sb1, game, RICK_FLAG) || !sw(mask, g_sb1, game, POTION_FLAG)) { fprintf(stderr, "switch failed\n"); return 1; }
  report("after switch (cleared)", game, g_sb1);
  if (!ml_mask_any(mask) || pk_flag_get(g_sb1, game, RICK_FLAG) || pk_flag_get(g_sb1, game, POTION_FLAG)) { fprintf(stderr, "switch did not clear\n"); return 1; }
  /* rollback on a copy must restore the beaten/taken state (the cancel path) */
  static uint8_t copy[G3_SAVEBLOCK1_BYTES];
  memcpy(copy, g_sb1, sizeof copy);
  int undone = ml_mask_rollback(mask, copy, game);
  printf("  rollback on a copy flipped %d flags; Rick=%d Potion=%d (expect 2,1,1)\n", undone, pk_flag_get(copy, game, RICK_FLAG), pk_flag_get(copy, game, POTION_FLAG));
  if (undone != 2 || !pk_flag_get(copy, game, RICK_FLAG) || !pk_flag_get(copy, game, POTION_FLAG)) { fprintf(stderr, "rollback mismatch\n"); return 1; }
  if (write_one(argv[2], &info, game, &w1)) return 1;
  if (write_one(argv[3], &info, game, &w2)) return 1;
  return 0;
}
