/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Guy Shtainer */
/* b547_fixtures.c -- B547 L2p test fixtures (host only, never in a ROM build): ledger chains and item parcels.
 *
 *   b547_fixtures fill     <tpl.pds> <key-hex16> <outdir> <n>
 *       n NATIVE_HOME / CLAIMED / ABROAD_G3 entries cloned from the template's entry 0. Each original80 is repacked
 *       bc_unpack -> bc_pack with bank_serial 9000+i (bytes 0..7 differ, so gbsc_find_by_key never matches the real
 *       cell); entry 0 origin SILVER, the rest GOLD; rtc_epoch ascends. n > 8 writes a chain: <outdir>/<KEY>.pds (8)
 *       and <outdir>/more/<KEY>.NN.pds (8 each, the last takes the rest).
 *   b547_fixtures fill-g3  <tpl.pds> <key-hex16> <outdir> <n> <species_written>
 *       the same with kind G3_HOME / CLAIMED; original80 stays the template's (only otid16/dv4 vary per entry).
 *   b547_fixtures entry-g3 <tpl.pds> <key-hex16> <outdir> <NN> <orig80.bin>
 *       ONE G3_HOME entry (state NONE, claimed 0) with orig80 from the file, appended to chunk NN (0 = the primary;
 *       the file is created when absent, else extended).
 *   b547_fixtures stale    <tpl.pds> <key-hex16> <outdir> <NN> <rec80.bin>
 *       ONE NATIVE_HOME / CLAIMED / ABROAD_G3 entry appended to chunk NN whose identity fields (species_written, otid16,
 *       nick_written) are decoded from the 80-byte Gen-3 PC record in the file: the file key matches no PC mon, the identity
 *       matches exactly that mon = the "stale key" row the Transfers screen offers RE-KEY on (L2c).
 *   b547_fixtures parcel   <n> <out.pdp>
 *       items.pdp with n valid entries (Potion, ITEMDST_G3BAG), n 0..16.
 * Self-check: every output re-reads through gbsc_count / xr_chunk_parse / ip_parse; one line per file.
 * Build: tools/b547_cap_vsd.py (the chain test's source list + this file; stubs below stand in for pdna_main.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include "gb_sidecar.h"
#include "bank_cell.h"
#include "item_parcel.h"
#include "gen3_to_gb.h"
#include "xfer_rec.h"
#include "xfer_chain.h"
#include "gen3_mon.h"
#include "data_tables.h"

/* stubs the product links from elsewhere (pdna_main.c / rumble) */
bool app_can_edit(void) { return true; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}
void app_xv_cache_invalidate(void) {}

static uint8_t g_in[GBSC_FILE_MAX], g_out[GBSC_FILE_MAX];

static int slurp(const char* path, uint8_t* buf, uint32_t cap, uint32_t* n) {
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  *n = (uint32_t)fread(buf, 1, cap, f);
  fclose(f);
  return 0;
}
static int spit(const char* path, const uint8_t* buf, uint32_t n) {
  FILE* f = fopen(path, "wb");
  if (!f || fwrite(buf, 1, n, f) != n) { perror(path); return -1; }
  fclose(f);
  return 0;
}
static int load_template(const char* path, GbscEntry* e0) {
  uint32_t n = 0;
  if (slurp(path, g_in, sizeof g_in, &n)) { perror(path); return -1; }
  if (gbsc_count(g_in, n) < 1 || !gbsc_get(g_in, n, 0, e0)) { fprintf(stderr, "%s: not a ledger with an entry\n", path); return -1; }
  return 0;
}
static int parse_key(const char* s, uint64_t* k) {
  if (strlen(s) != 16) { fprintf(stderr, "key must be 16 hex digits\n"); return -1; }
  *k = strtoull(s, NULL, 16);
  return 0;
}
/* packed rtc: 2026-01-01 00:00:00 plus i seconds (ascending; GbscEntry.rtc_epoch packing) */
static uint32_t epoch_i(unsigned i) {
  return (26u << 26) | (1u << 22) | (1u << 17) | ((i / 3600u) << 12) | (((i / 60u) % 60u) << 6) | (i % 60u);
}
/* the path of chunk nn under outdir; also makes outdir/more when needed */
static void chunk_path(char* out, size_t cap, const char* dir, uint64_t key, unsigned nn) {
  if (nn == 0) { snprintf(out, cap, "%s/%016llX.pds", dir, (unsigned long long)key); return; }
  char md[512];
  snprintf(md, sizeof md, "%s/more", dir);
  (void)mkdir(md, 0777);
  snprintf(out, cap, "%s/more/%016llX.%02X.pds", dir, (unsigned long long)key, nn);
}
static int verify_file(const char* path, uint64_t key, unsigned nn, int want_count) {
  uint32_t n = 0;
  static uint8_t rb[GBSC_FILE_MAX];
  if (slurp(path, rb, sizeof rb, &n)) return -1;
  int c = gbsc_count(rb, n);
  if (c != want_count || gbsc_file_key(rb, n) != key) { fprintf(stderr, "self-check FAIL %s count %d want %d\n", path, c, want_count); return -1; }
  if (nn > 0) {
    const char* base = strrchr(path, '/'); base = base ? base + 1 : path;
    uint64_t k = 0; unsigned m = 0;
    if (!xr_chunk_parse(base, &k, &m) || k != key || m != nn) { fprintf(stderr, "self-check FAIL %s: chunk name does not parse\n", base); return -1; }
  }
  printf("ok %s  %u B  %d entries%s\n", path, n, c, nn ? " (chunk)" : " (primary)");
  return 0;
}

static int cmd_fill(int g3, int argc, char** argv) {
  if (argc != (g3 ? 7 : 6)) { fprintf(stderr, "usage: fill%s <tpl.pds> <key> <outdir> <n>%s\n", g3 ? "-g3" : "", g3 ? " <species_written>" : ""); return 2; }
  uint64_t key; GbscEntry base;
  if (parse_key(argv[3], &key) || load_template(argv[2], &base)) return 1;
  int n = atoi(argv[5]);
  if (n < 1 || n > 2048) { fprintf(stderr, "n must be 1..2048\n"); return 2; }
  unsigned species = g3 ? (unsigned)atoi(argv[6]) : 0;
  (void)mkdir(argv[4], 0777);
  int total_chunks = (n + 7) / 8;
  for (int nn = 0; nn < total_chunks; nn++) {
    uint32_t len = (uint32_t)gbsc_init(g_out, key);
    int cnt = 0;
    for (int i = nn * 8; i < n && i < nn * 8 + 8; i++) {
      GbscEntry e = base;
      if (g3) {
        e.kind = XR_KIND_G3_HOME; e.state = XR_STATE_CLAIMED; e.claimed = 1; e.direction = XR_DIR_ABROAD_GB;
        e.species_written = (uint16_t)species;
        e.otid16 = (uint16_t)(base.otid16 + i); e.dv4[0] = (uint8_t)(base.dv4[0] + i);
      } else {
        GbEditMon mon; BcMeta meta;
        if (!bc_unpack(base.original80, &mon, &meta)) {
          /* the app's own ledger from a Gen-3 -> Game Boy drop holds a Gen-3 record, not a native cell: synthesise a minimal
           * Gen-2 box mon from the entry's own fields (species, otid16, names, DVs) and pack THAT (bank_serial varies below) */
          memset(&mon, 0, sizeof mon); memset(&meta, 0, sizeof meta);
          mon.gen = GB_GEN2; mon.rec_len = 32; mon.is_party = false; mon.list_species = (uint8_t)base.species_written;
          mon.rec[0] = (uint8_t)base.species_written;
          mon.rec[6] = (uint8_t)(base.otid16 >> 8); mon.rec[7] = (uint8_t)base.otid16;
          memcpy(mon.rec + 21, base.dv4, 2);
          memcpy(mon.otname, base.otname_written, GB_NAME_BYTES); memcpy(mon.nick, base.nick_written, GB_NAME_BYTES);
        }
        if (bc_pack(&mon, meta.flags, i == 0 ? BC_ORIGIN_SILVER : BC_ORIGIN_GOLD, meta.rtc_epoch, 9000u + (uint32_t)i, e.original80) < 0) {
          fprintf(stderr, "bc_pack failed\n"); return 1;
        }
        if (memcmp(e.original80, base.original80, 8) == 0) { fprintf(stderr, "repack left bytes 0..7 unchanged\n"); return 1; }
        e.kind = XR_KIND_NATIVE_HOME; e.state = XR_STATE_CLAIMED; e.direction = XR_DIR_ABROAD_G3; e.claimed = 1;
      }
      e.rtc_epoch = epoch_i((unsigned)i);
      if (gbsc_add(g_out, &len, sizeof g_out, &e) < 0) { fprintf(stderr, "gbsc_add failed at %d\n", i); return 1; }
      cnt++;
    }
    char path[600];
    chunk_path(path, sizeof path, argv[4], key, (unsigned)nn);
    if (spit(path, g_out, len) || verify_file(path, key, (unsigned)nn, cnt)) return 1;
  }
  return 0;
}

static int cmd_entry_g3(int stale, int argc, char** argv) {
  if (argc != 7) { fprintf(stderr, "usage: %s <tpl.pds> <key> <outdir> <NN> <%s>\n", stale ? "stale" : "entry-g3", stale ? "rec80.bin" : "orig80.bin"); return 2; }
  uint64_t key; GbscEntry e;
  if (parse_key(argv[3], &key) || load_template(argv[2], &e)) return 1;
  unsigned nn = (unsigned)strtoul(argv[5], NULL, 16);
  if (nn > 255) { fprintf(stderr, "NN must be 00..FF\n"); return 2; }
  uint8_t o80[80]; uint32_t got = 0;
  if (slurp(argv[6], o80, sizeof o80, &got) || got != 80) { fprintf(stderr, "%s: need exactly 80 bytes\n", argv[6]); return 1; }
  (void)mkdir(argv[4], 0777);
  char path[600];
  chunk_path(path, sizeof path, argv[4], key, nn);
  uint32_t len = 0;
  static uint8_t cur[GBSC_FILE_MAX];
  if (slurp(path, cur, sizeof cur, &len) == 0 && gbsc_count(cur, len) >= 0 && gbsc_file_key(cur, len) == key) memcpy(g_out, cur, len);
  else len = (uint32_t)gbsc_init(g_out, key);
  if (stale) {
    PkMon m;
    if (!pk_decode_mon(o80, false, &m)) { fprintf(stderr, "%s: not a decodable Gen-3 box record\n", argv[6]); return 1; }
    e.species_written = (uint16_t)pk_national_no(m.species);
    e.otid16 = (uint16_t)(m.otId & 0xFFFFu);
    memcpy(e.nick_written, o80 + 0x08, 10);
    e.kind = XR_KIND_NATIVE_HOME; e.state = XR_STATE_CLAIMED; e.claimed = 1; e.direction = XR_DIR_ABROAD_G3;
  } else {
    memcpy(e.original80, o80, 80);
    e.kind = XR_KIND_G3_HOME; e.state = XR_STATE_NONE; e.claimed = 0; e.direction = XR_DIR_ABROAD_GB;
  }
  if (gbsc_add(g_out, &len, sizeof g_out, &e) < 0) { fprintf(stderr, "gbsc_add failed (file full?)\n"); return 1; }
  int cnt = gbsc_count(g_out, len);
  if (spit(path, g_out, len) || verify_file(path, key, nn, cnt)) return 1;
  return 0;
}

static int cmd_parcel(int argc, char** argv) {
  if (argc != 4) { fprintf(stderr, "usage: parcel <n> <out.pdp>\n"); return 2; }
  int n = atoi(argv[2]);
  if (n < 0 || n > IP_MAX) { fprintf(stderr, "n must be 0..%d\n", IP_MAX); return 2; }
  ItemParcel p; memset(&p, 0, sizeof p);
  for (int i = 0; i < n; i++) {
    IpEntry e = { 13, ITEMDST_G3BAG, 0, 0x60000000u + (uint32_t)i };   /* 13 = Potion, a common Gen-3 item */
    if (!ip_entry_ok(&e) || !ip_append(&p, &e)) { fprintf(stderr, "ip_append failed at %d\n", i); return 1; }
  }
  uint8_t img[IP_FILE_MAX];
  uint32_t len = ip_serialize(&p, img);
  if (len == 0 || spit(argv[3], img, len)) return 1;
  ItemParcel q; uint8_t rb[IP_FILE_MAX + 8]; uint32_t rn = 0;
  if (slurp(argv[3], rb, sizeof rb, &rn) || !ip_parse(rb, rn, &q) || q.count != n) { fprintf(stderr, "self-check FAIL %s\n", argv[3]); return 1; }
  printf("ok %s  %u B  %d parcel entries\n", argv[3], rn, q.count);
  return 0;
}

int main(int argc, char** argv) {
  if (argc >= 2 && strcmp(argv[1], "fill") == 0) return cmd_fill(0, argc, argv);
  if (argc >= 2 && strcmp(argv[1], "fill-g3") == 0) return cmd_fill(1, argc, argv);
  if (argc >= 2 && strcmp(argv[1], "entry-g3") == 0) return cmd_entry_g3(0, argc, argv);
  if (argc >= 2 && strcmp(argv[1], "stale") == 0) return cmd_entry_g3(1, argc, argv);
  if (argc >= 2 && strcmp(argv[1], "parcel") == 0) return cmd_parcel(argc, argv);
  fprintf(stderr, "usage: %s {fill|fill-g3|entry-g3|stale|parcel} ...\n", argv[0]);
  return 2;
}
