/* fuse_probe: a tiny driver over source/fuse_core.c for the Python identity tests
 * (tests/host_fuse_rom_test.py builds it at test time):
 *   cc -std=c11 -Wall -Wextra -I source tests/fuse_probe.c source/fuse_core.c source/pdna_romver.c -o fuse_probe
 *   fuse_probe build <base.gba> <game.gba> <out.gba>    -> writes the fused file the C core defines
 *   fuse_probe info  <fused.gba> [game_bytes]           -> verdict + hashes, one line
 * Reads whole files into memory; a host tool, never part of the cart build.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fuse_core.h"

static uint8_t* slurp(const char* path, uint32_t* n) {
  FILE* f = fopen(path, "rb"); uint8_t* b; long len;
  if (!f) return 0;
  fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
  b = malloc((size_t)len + 1);
  if (!b || fread(b, 1, (size_t)len, f) != (size_t)len) { fclose(f); return 0; }
  fclose(f); *n = (uint32_t)len; return b;
}
static long find_rec(const uint8_t* b, uint32_t n) {
  long hit = -1; uint32_t i;
  for (i = 0; i + 16 <= n; i++) if (memcmp(b + i, "PDNAFUSE", 8) == 0) { if (hit >= 0) return -2; hit = (long)i; }
  return hit;
}
typedef struct { const uint8_t* p; uint32_t n; } Mem;
static bool mread(void* c, uint32_t off, void* dst, uint32_t len) {
  const Mem* m = c; if (off > m->n || len > m->n - off) return false; memcpy(dst, m->p + off, len); return true;
}
static bool kind_yes(RomReadFn r, void* c, uint32_t n) { (void)r; (void)c; (void)n; return true; }

static int do_build(const char* bp, const char* gp, const char* op) {
  uint32_t bn, gn; uint8_t *base = slurp(bp, &bn), *game = slurp(gp, &gn), *out, trailer[64];
  FuseLayout L; FuseTrailer t; FuseGameHash h; FuseCrc c; long rec; uint32_t pos = 0, crc, fnv; FILE* f;
  if (!base || !game) return 2;
  rec = find_rec(base, bn);
  if (rec < 0 || (rec & 3)) return 3;
  memset(base + rec + 8, 0, 8);
  if (!fuse_layout(bn, gn, &L)) return 4;
  out = malloc(L.total); if (!out) return 2;
  memcpy(out, base, bn); memset(out + bn, 0xFF, L.pad); memcpy(out + L.offset, game, gn);
  fuse_crc_begin(&c); fuse_crc_feed(&c, out, L.offset);
  fuse_game_begin(&h, gn);
  while (pos < gn) { uint32_t k = gn - pos < 16384 ? gn - pos : 16384; if (!fuse_game_feed(&h, game + pos, k)) return 5; pos += k; }
  if (!fuse_game_end(&h, &crc, &fnv)) return 5;
  memcpy(t.code, game + 0xAC, 4); t.rev = game[0xBC]; t.rom_size = gn; t.game_crc = crc; t.game_fnv = fnv;
  t.base_crc = fuse_crc_end(&c); t.tail_pad = FUSE_TAIL_PAD; t.total = L.total;
  fuse_trailer_pack(&t, trailer);
  memcpy(out + L.trailer_off, trailer, 64); memset(out + L.tail_off, 0xFF, FUSE_TAIL_PAD);
  fuse_rec_pack(out + rec, L.offset, gn);
  f = fopen(op, "wb"); if (!f || fwrite(out, 1, L.total, f) != L.total) return 6; fclose(f);
  return 0;
}

static int do_info(const char* fp, uint32_t game_bytes) {
  uint32_t n; uint8_t* b = slurp(fp, &n); long rec; FuseRec r; Mem m; FuseVerdict v; uint32_t crc = 0, fnv = 0, scratch[1024];
  FuseTrailer t; char name[FUSE_NAME_BYTES] = "-";
  if (!b) return 2;
  rec = find_rec(b, n); if (rec < 0) return 3;
  r.offset = (uint32_t)b[rec + 8] | ((uint32_t)b[rec + 9] << 8) | ((uint32_t)b[rec + 10] << 16) | ((uint32_t)b[rec + 11] << 24);
  r.size = (uint32_t)b[rec + 12] | ((uint32_t)b[rec + 13] << 8) | ((uint32_t)b[rec + 14] << 16) | ((uint32_t)b[rec + 15] << 24);
  m.p = b; m.n = n;
  v = (game_bytes == FUSE_GAME_BYTES) ? fuse_validate(mread, &m, (uint32_t)rec + 16, &r, kind_yes) : FUSE_OK;
  if (r.size && r.offset + (uint64_t)r.size + 64 <= n && fuse_trailer_unpack(b + r.offset + r.size, &t)) {
    Mem g; g.p = b + r.offset; g.n = r.size;
    if (!fuse_game_crc_read(mread, &g, r.size, scratch, sizeof scratch, &crc)) return 7;
    if (!fuse_game_fnv_read(mread, &g, r.size, &fnv)) return 7;
    if (!fuse_name(t.code, fuse_trailer_name_crc(b + r.offset + r.size), name, sizeof name)) return 7;
    printf("verdict=%s crc=%08X fnv=%08X trailer_crc=%08X trailer_fnv=%08X base_crc=%08X name=%s\n", fuse_verdict_name(v),
           crc, fnv, t.game_crc, t.game_fnv, t.base_crc, name);
  } else printf("verdict=%s\n", fuse_verdict_name(v));
  return 0;
}

int main(int argc, char** argv) {
  if (argc >= 5 && !strcmp(argv[1], "build")) return do_build(argv[2], argv[3], argv[4]);
  if (argc >= 3 && !strcmp(argv[1], "info")) return do_info(argv[2], argc > 3 ? (uint32_t)strtoul(argv[3], 0, 0) : FUSE_GAME_BYTES);
  fprintf(stderr, "usage: fuse_probe build base game out | info fused [game_bytes]\n");
  return 1;
}
