/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Guy Shtainer
 *
 * b512_find_cli.c -- B512-L5 host tool (not in run_host_tests.py).
 *
 *   b512_find_cli <save> "<YYYY-MM-DD hh:mm>" [--party-only] [--apply T] [--warp GROUP NUM X Y] [--out <save>]
 *   (the date and the time may also be two arguments)
 *
 * Prints the game day, VAR_DAYS, the dice and the first five Mirage Island hit days (t, date, key, owner) for a
 * Ruby / Sapphire / Emerald save at the given host RTC. --apply T edits a COPY: the in-game clock is set to day
 * today+T at 00:05:00 (mirage_clock_target -> gen3_clock_manual), VAR_DAYS is repaired (gen3_daily_day_repair), the
 * touched sectors are re-checksummed and the result is written to --out. --warp places the player with g3warp_apply
 * (continueGameWarp + the SB2 flag) so Continue runs the warp; it may be used with or without --apply. --out needs
 * one of them. The input save is never written.
 *
 *   cc -std=c11 -O1 -Wall -Wextra -I source tools/b512_find_cli.c source/gen3_mirage.c source/gen3_save.c \
 *      source/gen3_mon.c source/gen3_box.c source/gen3_edit.c source/gen3_daycare.c source/gen3_clip.c \
 *      source/data_tables.c source/gen3_warp.c -o tmp/b512-proof-run/b512_find_cli
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_box.h"
#include "gen3_mirage.h"
#include "gen3_warp.h"

#define MAX_KEYS 460 /* 6 party + 420 box + slack */

static uint8_t g_save[G3_SAVE_FILE_SIZE], g_sb1[G3_SAVEBLOCK1_BYTES], g_pc[G3_PC_BYTES], g_bm[MIRAGE_BM_BYTES];
static uint16_t g_key[MAX_KEYS];
static uint8_t g_owner[MAX_KEYS]; /* 0 = party, 1 = box */
static uint8_t g_where[MAX_KEYS]; /* party slot 1..6, or box 1..14 */
static uint8_t g_slot[MAX_KEYS];  /* box slot 1..30 */

static int parse_when(const char* date, const char* tm, int* y, int* mo, int* d, int* h, int* mi) {
  return sscanf(date, "%d-%d-%d", y, mo, d) == 3 && sscanf(tm, "%d:%d", h, mi) == 2 && *mo >= 1 && *mo <= 12 &&
         *d >= 1 && *d <= 31 && *h >= 0 && *h < 24 && *mi >= 0 && *mi < 60;
}

static int collect(PkGame game, int party_only) {
  int n = 0;
  uint32_t cnt_off = 0x234u, party_off = 0x238u; /* RSE; FRLG is out of scope */
  int cnt = g_sb1[cnt_off];
  (void)game;
  if (cnt > 6) cnt = 6;
  for (int i = 0; i < cnt; i++) {
    uint16_t k;
    if (pk_record_key(g_sb1 + party_off + (uint32_t)i * 100u, &k) && n < MAX_KEYS) {
      g_key[n] = k; g_owner[n] = 0; g_where[n] = (uint8_t)(i + 1); g_slot[n] = 0; n++;
    }
  }
  for (int i = 0; !party_only && i < 420; i++) {
    uint16_t k;
    if (pk_record_key(g_pc + 4 + (uint32_t)i * 80u, &k) && n < MAX_KEYS) {
      g_key[n] = k; g_owner[n] = 1; g_where[n] = (uint8_t)(i / 30 + 1); g_slot[n] = (uint8_t)(i % 30 + 1); n++;
    }
  }
  return n;
}

static void owner_text(uint16_t key, int n, char* out, size_t cap) {
  for (int i = 0; i < n; i++) {
    if (g_key[i] != key) continue;
    if (g_owner[i]) snprintf(out, cap, "box %d slot %d", g_where[i], g_slot[i]);
    else snprintf(out, cap, "party slot %d", g_where[i]);
    return;
  }
  snprintf(out, cap, "?");
}

/* Sector sizes of ids 0 and 4 (the checksummed lengths) by game. */
static void sizes(Gen3Version v, uint16_t* sz0, uint16_t* sz4) {
  if (v == G3_VER_RS) { *sz0 = 2192u; *sz4 = 3136u; } else { *sz0 = 3884u; *sz4 = 3848u; }
}

static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static int write_partial(int slot, int id, uint16_t size) {
  int s = gen3_find_section(g_save, slot, id);
  if (s < 0) return 0;
  uint8_t* sec = g_save + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
  put16(sec + 0xFF6, gen3_checksum(sec, size));
  return 1;
}

static int apply(const Gen3SaveInfo* info, PkGame game, int t, const G3Warp* warp, int ly, int lmo, int ld, int lh,
                 int lmi, const char* out_path) {
  int rd = gen3_rtc_days(ly, lmo, ld), rs = lh * 3600 + lmi * 60;
  int s0 = gen3_find_section(g_save, info->slot, 0);
  uint16_t sz0, sz4;
  int ymd[6], i;
  uint8_t* sb2;
  if (s0 < 0) return 0;
  sb2 = g_save + (uint32_t)info->slot * G3_SLOT_BYTES + (uint32_t)s0 * G3_SECTOR_SIZE;
  sizes(info->version_guess, &sz0, &sz4);
  if (t >= 0 && !mirage_clock_target(sb2, rd, rs, t, ymd)) { fprintf(stderr, "no clock target for t=%d\n", t); return 0; }
  if (t >= 0 && !gen3_clock_manual(sb2, ly, lmo, ld, lh, lmi, 0, ymd[0], ymd[1], ymd[2], ymd[3], ymd[4], ymd[5])) {
    fprintf(stderr, "clock_manual refused\n");
    return 0;
  }
  if (warp) {
    if (!g3warp_apply(g_sb1, sb2, game, warp)) { fprintf(stderr, "g3warp_apply refused\n"); return 0; }
    printf("warp: continueGameWarp = group %d num %d (%d,%d), SB2 flag set\n", warp->group, warp->num, warp->x, warp->y);
  }
  if (t >= 0) {
    int today = gen3_clock_game_day(sb2, rd, rs);
    int before = gen3_daily_day_get(g_sb1, game);
    int chg = gen3_daily_day_repair(g_sb1, game, today);
    printf("apply t=%d: in-game now %04d-%02d-%02d %02d:%02d:%02d (game day %d); VAR_DAYS %d -> %d (repair %s)\n", t,
           ymd[0], ymd[1], ymd[2], ymd[3], ymd[4], ymd[5], today, before, gen3_daily_day_get(g_sb1, game),
           chg ? "changed" : "no-op");
  }
  for (i = 1; i <= 4; i++) { /* SB1 back into sections 1..4 */
    int s = gen3_find_section(g_save, info->slot, i);
    uint8_t* sec;
    if (s < 0) return 0;
    sec = g_save + (uint32_t)info->slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
    memcpy(sec, g_sb1 + (uint32_t)(i - 1) * G3_SECTOR_DATA_SIZE, G3_SECTOR_DATA_SIZE);
    if (i < 4) put16(sec + 0xFF6, gen3_checksum(sec, G3_SECTOR_DATA_SIZE));
  }
  if (!write_partial(info->slot, 4, sz4) || !write_partial(info->slot, 0, sz0)) return 0;
  {
    int fail = -1;
    if (!gen3_slot_exact_ok(g_save, G3_SAVE_FILE_SIZE, info->slot, sz0, sz4) ||
        !gen3_verify_full_checksums(g_save, info->slot, &fail)) {
      fprintf(stderr, "post-edit checksum verify failed (id %d)\n", fail);
      return 0;
    }
  }
  {
    FILE* f = fopen(out_path, "wb");
    if (!f || fwrite(g_save, 1, G3_SAVE_FILE_SIZE, f) != G3_SAVE_FILE_SIZE) { if (f) fclose(f); return 0; }
    if (fclose(f) != 0) return 0;
  }
  printf("wrote %s (checksums verified)\n", out_path);
  return 1;
}

int main(int argc, char** argv) {
  int ai = 2, ly, lmo, ld, lh, lmi, party_only = 0, apply_t = -1;
  G3Warp warp_v, *warp = NULL;
  const char *out_path = NULL, *in_path;
  char dbuf[64], tbuf[32];
  Gen3SaveInfo info;
  FILE* f;
  size_t got;
  if (argc < 3) { fprintf(stderr, "usage: %s <save> \"YYYY-MM-DD hh:mm\" [--party-only] [--apply T --out <save>]\n", argv[0]); return 2; }
  in_path = argv[1];
  if (sscanf(argv[2], "%63s %31s", dbuf, tbuf) == 2) ai = 3;
  else if (argc > 3) { snprintf(dbuf, sizeof dbuf, "%s", argv[2]); snprintf(tbuf, sizeof tbuf, "%s", argv[3]); ai = 4; }
  else { fprintf(stderr, "need date and time\n"); return 2; }
  if (!parse_when(dbuf, tbuf, &ly, &lmo, &ld, &lh, &lmi)) { fprintf(stderr, "bad date/time\n"); return 2; }
  for (; ai < argc; ai++) {
    if (strcmp(argv[ai], "--party-only") == 0) party_only = 1;
    else if (strcmp(argv[ai], "--apply") == 0 && ai + 1 < argc) apply_t = atoi(argv[++ai]);
    else if (strcmp(argv[ai], "--warp") == 0 && ai + 4 < argc) {
      memset(&warp_v, 0, sizeof warp_v);
      warp_v.group = (uint8_t)atoi(argv[ai + 1]); warp_v.num = (uint8_t)atoi(argv[ai + 2]);
      warp_v.x = (int16_t)atoi(argv[ai + 3]); warp_v.y = (int16_t)atoi(argv[ai + 4]);
      warp = &warp_v; ai += 4;
    }
    else if (strcmp(argv[ai], "--out") == 0 && ai + 1 < argc) out_path = argv[++ai];
    else { fprintf(stderr, "bad option %s\n", argv[ai]); return 2; }
  }
  if ((apply_t >= 0 || warp != NULL) != (out_path != NULL)) { fprintf(stderr, "--out goes with --apply / --warp\n"); return 2; }
  f = fopen(in_path, "rb");
  if (!f) { fprintf(stderr, "cannot open %s\n", in_path); return 1; }
  got = fread(g_save, 1, sizeof g_save, f);
  fclose(f);
  if (!gen3_parse(g_save, (uint32_t)got, &info) || !gen3_read_saveblock1(g_save, info.slot, g_sb1)) {
    fprintf(stderr, "not a Gen-3 save\n"); return 1;
  }
  memset(g_pc, 0, sizeof g_pc);
  (void)gen3_read_pc_storage(g_save, info.slot, g_pc);
  {
    PkGame game = info.version_guess == G3_VER_RS ? PK_RS : PK_EMERALD;
    int s2 = gen3_find_section(g_save, info.slot, 0), rd = gen3_rtc_days(ly, lmo, ld), rs = lh * 3600 + lmi * 60;
    const uint8_t* sb2 = g_save + (uint32_t)info.slot * G3_SLOT_BYTES + (uint32_t)(s2 < 0 ? 0 : s2) * G3_SECTOR_SIZE;
    int today = gen3_clock_game_day(sb2, rd, rs), vd = gen3_daily_day_get(g_sb1, game), hor = mirage_horizon(today - 1);
    uint16_t hi = 0, lo = 0;
    MirageHit hit[MIRAGE_TOP];
    int n, nh, i;
    (void)mirage_get(g_sb1, game, &hi, &lo);
    printf("%s: %s, RTC %04d-%02d-%02d %02d:%02d -> game day %d, VAR_DAYS %d, clock_set %d, dice %04X%04X, horizon %d%s\n",
           in_path, game == PK_RS ? "Ruby/Sapphire" : "Emerald", ly, lmo, ld, lh, lmi, today, vd,
           (int)mirage_clock_on(g_sb1, game), hi, lo, hor, party_only ? " (party only)" : "");
    n = collect(game, party_only);
    memset(g_bm, 0, sizeof g_bm);
    for (i = 0; i < n; i++) (void)mirage_bm_add(g_bm, g_key[i]);
    nh = mirage_find(g_bm, hi, lo, vd, mirage_clock_on(g_sb1, game), today, hor, hit);
    printf("%d donor keys, %d hits:\n", n, nh);
    for (i = 0; i < nh; i++) {
      int y, m, d;
      char ow[40];
      gen3_days_to_date(hit[i].game_day - 1, &y, &m, &d);
      owner_text(hit[i].key, n, ow, sizeof ow);
      printf("  t=%d  %04d-%02d-%02d  key %04X  %s\n", (int)hit[i].t, y, m, d, hit[i].key, ow);
    }
    if (out_path) return apply(&info, game, apply_t, warp, ly, lmo, ld, lh, lmi, out_path) ? 0 : 1;
  }
  return 0;
}
