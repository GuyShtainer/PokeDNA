/* Host test for the pure-C fused-image format core (P451, source/fuse_core.c).
 *   cc -std=c11 -Wall -Wextra -I source tests/host_fuse_core_test.c source/fuse_core.c \
 *      source/pdna_romver.c -o /tmp/hfc && /tmp/hfc
 *
 * Pins: layout math, the locator record bytes, the trailer round trip and self-CRC, the
 * canonical hash rule (each IRQ word and word 0, an unaligned lookalike must NOT collapse),
 * streaming == one-shot == read-through, and fuse_validate's verdict for each corruption.
 * Every fixture is generated here from a PRNG; the title is "PDNA SYNTHETIC".
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fuse_core.h"
#include "pdna_romver.h"

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint32_t g_rng = 0x1234567u;
static uint32_t rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static void fill(uint8_t* p, uint32_t n) { for (uint32_t i = 0; i < n; i++) p[i] = (uint8_t)(rnd() >> 11); }
static void w32(uint8_t* p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }
static uint32_t r32(const uint8_t* p) { return p[0]|(p[1]<<8)|(p[2]<<16)|((uint32_t)p[3]<<24); }

static uint32_t crc_plain(const uint8_t* p, uint32_t n) {
  uint32_t t[16]; pdna_rv_crc32_table(t); return pdna_rv_crc32(t, p, n);
}
/* independent derivation of the canonical game CRC / FNV: canonicalise a COPY, then hash plainly */
static void canon_copy(uint8_t* dst, const uint8_t* src, uint32_t n) {
  memcpy(dst, src, n);
  for (uint32_t i = 0; i + 4 <= n; i += 4) {
    uint32_t v = r32(dst + i);
    if (v == 0x03007FFCu || v == 0x03FFFFFCu) w32(dst + i, 0x03007FF4u);
  }
  w32(dst, 0);
}
static uint32_t fnv_ref(const uint8_t* canon, uint32_t size) {
  uint32_t h = 0x811c9dc5u;
  for (uint32_t w = 0; w < 16; w++) {
    uint32_t a = (uint32_t)(((uint64_t)size * w) / 16);
    if (a + 4096u > size) a = size - 4096u;
    a &= ~3u;
    for (uint32_t i = 0; i < 4096; i++) { h ^= canon[a + i]; h *= 0x01000193u; }
  }
  return h;
}

static bool mem_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const struct { const uint8_t* p; uint32_t n; }* m = ctx;
  if (off > m->n || len > m->n - off) return false;
  memcpy(dst, m->p + off, len);
  return true;
}
typedef struct { const uint8_t* p; uint32_t n; } Mem;

static void game_hash_stream(const uint8_t* g, uint32_t n, uint32_t chunk, uint32_t* crc, uint32_t* fnv) {
  FuseGameHash h; uint32_t pos = 0;
  fuse_game_begin(&h, n);
  while (pos < n) { uint32_t k = n - pos < chunk ? n - pos : chunk; CHECK(fuse_game_feed(&h, g + pos, k)); pos += k; }
  CHECK(fuse_game_end(&h, crc, fnv));
}

static void t_basics(void) {
  FuseCrc c; uint8_t rec[16];
  fuse_crc_begin(&c); fuse_crc_feed(&c, "123456789", 9);
  CHECK(fuse_crc_end(&c) == 0xCBF43926u);
  fuse_rec_pack(rec, 0x0010F600u, 0x01000000u);
  CHECK(memcmp(rec, "PDNAFUSE", 8) == 0 && r32(rec + 8) == 0x0010F600u && r32(rec + 12) == 0x01000000u);
}

static void t_layout(void) {
  static const uint32_t bs[] = { 0, 1, 255, 256, 257, 947892, 947968, 3000001 };
  FuseLayout L;
  for (unsigned i = 0; i < sizeof bs / sizeof bs[0]; i++) {
    CHECK(fuse_layout(bs[i], 0x01000000u, &L));
    CHECK(L.pad < 256 && (L.offset & 255) == 0 && L.offset == bs[i] + L.pad);
    CHECK(L.trailer_off == L.offset + 0x01000000u && L.tail_off == L.trailer_off + 64);
    CHECK(L.total == L.tail_off + 16384u && L.total < 0x01400000u);
  }
  CHECK(fuse_layout(947892, 0x01000000u, &L) && L.offset == 947968u && L.pad == 76u);
  CHECK(!fuse_layout(0x01400000u - 0x01000000u - 64 - 16384 + 1, 0x01000000u, &L));   /* one byte over  */
  CHECK(fuse_layout(0x00400000u - 64 - 16384 - 256, 0x01000000u, &L) && L.total < 0x01400000u);   /* the largest base that fits */
  CHECK(!fuse_layout(0x00400000u, 0x01000000u, &L));                                   /* exactly 20 MiB: refused */
  CHECK(!fuse_layout(0, 0x1FFFCu, &L));                                                /* below FUSE_MIN_GAME */
  CHECK(!fuse_layout(0, 0x20001u, &L));                                                /* ragged */
  CHECK(!fuse_layout(0, 0x01000000u, 0));
}

static void t_trailer(void) {
  FuseTrailer t, u; uint8_t b[64], m[64]; char nm[FUSE_NAME_BYTES];
  memcpy(t.code, "BPEE", 4); t.rev = 1; t.rom_size = 0x01000000u; t.game_crc = 0xAABBCCDDu;
  t.game_fnv = 0x11223344u; t.base_crc = 0x55667788u; t.tail_pad = 16384; t.total = 0x01108040u;
  fuse_trailer_pack(&t, b);
  CHECK(memcmp(b, "PDNAFTR1", 8) == 0 && memcmp(b, "PDNAFUSE", 8) != 0);
  CHECK(b[8] == 1 && b[9] == 0 && b[10] == 64 && b[11] == 0 && memcmp(b + 12, "BPEE", 4) == 0 && b[16] == 1);
  CHECK(r32(b + 20) == t.rom_size && r32(b + 24) == t.game_crc && r32(b + 28) == t.game_fnv);
  CHECK(r32(b + 32) == t.base_crc && r32(b + 36) == 16384 && r32(b + 40) == t.total);
  CHECK(r32(b + 60) == crc_plain(b, 60) && fuse_trailer_name_crc(b) == r32(b + 60));
  CHECK(fuse_trailer_unpack(b, &u) && !memcmp(u.code, "BPEE", 4) && u.rev == 1 &&
        u.rom_size == t.rom_size && u.game_crc == t.game_crc && u.game_fnv == t.game_fnv &&
        u.base_crc == t.base_crc && u.tail_pad == t.tail_pad && u.total == t.total);
  for (int i = 0; i < 64; i++) {                 /* every byte is covered by magic/fmt/len/CRC/zero checks */
    memcpy(m, b, 64); m[i] ^= 0x01;
    CHECK(!fuse_trailer_unpack(m, &u));
  }
  /* a forged trailer whose reserved bytes are non-zero but whose self-CRC is valid is refused too */
  memcpy(m, b, 64); m[50] = 7; w32(m + 60, crc_plain(m, 60)); CHECK(!fuse_trailer_unpack(m, &u));
  memcpy(m, b, 64); m[18] = 7; w32(m + 60, crc_plain(m, 60)); CHECK(!fuse_trailer_unpack(m, &u));
  CHECK(fuse_name("BPEE", 0, 0x1A2B3C4Du, nm, sizeof nm) && strcmp(nm, "PokeDNA-BPEE-r0-1A2B3C4D.gba") == 0);
  CHECK(fuse_name("AXVE", 1, 0x0000000Au, nm, sizeof nm) && strcmp(nm, "PokeDNA-AXVE-r1-0000000A.gba") == 0);
  CHECK(fuse_name("BPRE", 255, 0xFFFFFFFFu, nm, sizeof nm) && strcmp(nm, "PokeDNA-BPRE-r255-FFFFFFFF.gba") == 0);
  CHECK(fuse_name("BPGE", 42, 1, nm, sizeof nm) && strcmp(nm, "PokeDNA-BPGE-r42-00000001.gba") == 0);
  CHECK(!fuse_name("bpee", 0, 1, nm, sizeof nm) && !fuse_name("BP/E", 0, 1, nm, sizeof nm) && !fuse_name("BPEE", 0, 1, nm, 25));
}

static void t_canon(void) {
  enum { N = 0x40000 };
  uint8_t *g = malloc(N), *cn = malloc(N), *g2 = malloc(N);
  uint32_t crc, fnv, crc2, fnv2, ref;
  fill(g, N);
  w32(g, 0xEA00002Eu);
  w32(g + 0x100, 0x03007FFCu); w32(g + 0x2004, 0x03FFFFFCu); w32(g + 0x3FFF8, 0x03007FFCu);
  w32(g + 0x1004, 0x03007FF4u);                                  /* already canonical */
  canon_copy(cn, g, N);
  ref = crc_plain(cn, N);
  game_hash_stream(g, N, 4096, &crc, &fnv);
  CHECK(crc == ref);                                              /* independent derivation   */
  CHECK(fnv == fnv_ref(cn, N));
  { uint32_t chunks[] = { 4, 12, 4096, 16384, N }; for (int i = 0; i < 5; i++) { game_hash_stream(g, N, chunks[i], &crc2, &fnv2); CHECK(crc2 == crc && fnv2 == fnv); } }
  { Mem m = { g, N }; uint32_t scratch[256], f3, c3;
    CHECK(fuse_game_fnv_read(mem_read, &m, N, &f3) && f3 == fnv);
    CHECK(fuse_game_crc_read(mem_read, &m, N, scratch, sizeof scratch, &c3) && c3 == crc); }
  /* each IRQ spelling collapses to one value, and so does any word 0 */
  memcpy(g2, g, N); w32(g2 + 0x100, 0x03FFFFFCu); w32(g2 + 0x2004, 0x03007FFCu); w32(g2 + 0x3FFF8, 0x03007FF4u);
  w32(g2, 0x12345678u);
  game_hash_stream(g2, N, 8192, &crc2, &fnv2);
  CHECK(crc2 == crc && fnv2 == fnv);
  /* a word that merely resembles one must change the hash */
  memcpy(g2, g, N); w32(g2 + 0x100, 0x03007FF8u);
  game_hash_stream(g2, N, 8192, &crc2, &fnv2); CHECK(crc2 != crc);
  /* an UNALIGNED IRQ word is not a word: it must not collapse */
  memcpy(g2, g, N); memset(g2 + 0x5000, 0, 8); w32(g2 + 0x5001, 0x03007FFCu);
  game_hash_stream(g2, N, 8192, &crc2, &fnv2);
  { uint8_t* g3 = malloc(N); memcpy(g3, g2, N); w32(g3 + 0x5001, 0x03007FF4u);
    game_hash_stream(g3, N, 8192, &crc, &fnv); CHECK(crc != crc2); free(g3); }
  /* a sampled-window byte flip moves the FNV; a flip outside every window only moves the CRC */
  game_hash_stream(g, N, 8192, &crc, &fnv);
  memcpy(g2, g, N); g2[0x8000 + 5] ^= 1;                          /* window 2 = N*2/16 = 0x8000 */
  game_hash_stream(g2, N, 8192, &crc2, &fnv2); CHECK(crc2 != crc && fnv2 != fnv);
  memcpy(g2, g, N); g2[0x1800] ^= 1;                              /* between windows 0 and 1 */
  game_hash_stream(g2, N, 8192, &crc2, &fnv2); CHECK(crc2 != crc && fnv2 == fnv);
  { FuseGameHash h; fuse_game_begin(&h, N); CHECK(!fuse_game_feed(&h, g, 6)); CHECK(!fuse_game_end(&h, &crc, &fnv)); }
  free(g); free(cn); free(g2);
}

/* ---- a whole fused file, built independently of the C under test ------------------------ */
#define REC_AT 0x1000u
static uint8_t* build_fused(uint32_t B, const char code[4], uint8_t rev, uint32_t* total_out,
                            uint32_t* O_out, uint32_t* name_out) {
  FuseLayout L; uint8_t *f, *game; FuseTrailer t; uint32_t crc, fnv;
  CHECK(fuse_layout(B, FUSE_GAME_BYTES, &L));
  f = calloc(1, L.total);
  fill(f, B);
  memset(f + B, 0xFF, L.pad);
  memcpy(f + REC_AT, "PDNAFUSE", 8); memset(f + REC_AT + 8, 0, 8);   /* clean base: record zero */
  game = f + L.offset;
  fill(game, FUSE_GAME_BYTES);
  memset(game, 0, 0xC0); memcpy(game + 0xA0, "PDNA SYNTHETIC", 12); memcpy(game + 0xAC, code, 4);
  game[0xB2] = 0x96; game[0xBC] = rev; w32(game, 0xEA00002Eu);
  w32(game + 0x80000, 0x03007FFCu);
  w32(game + 0x400000 + 64, 0x03007FFCu);                          /* inside sampled window 4 */
  { FuseGameHash h; fuse_game_begin(&h, FUSE_GAME_BYTES); CHECK(fuse_game_feed(&h, game, FUSE_GAME_BYTES)); CHECK(fuse_game_end(&h, &crc, &fnv)); }
  memcpy(t.code, code, 4); t.rev = rev; t.rom_size = FUSE_GAME_BYTES; t.game_crc = crc; t.game_fnv = fnv;
  t.base_crc = crc_plain(f, L.offset);                              /* record still zero here */
  t.tail_pad = FUSE_TAIL_PAD; t.total = L.total;
  fuse_trailer_pack(&t, f + L.trailer_off);
  memset(f + L.tail_off, 0xFF, FUSE_TAIL_PAD);
  fuse_rec_pack(f + REC_AT, L.offset, FUSE_GAME_BYTES);
  *total_out = L.total; *O_out = L.offset; *name_out = fuse_trailer_name_crc(f + L.trailer_off);
  return f;
}

static bool kind_yes(RomReadFn r, void* c, uint32_t n) { (void)r; (void)c; (void)n; return true; }
static bool kind_no(RomReadFn r, void* c, uint32_t n)  { (void)r; (void)c; (void)n; return false; }
static FuseVerdict run(const uint8_t* f, uint32_t total, uint32_t O, uint32_t size, FuseKindFn k) {
  Mem m = { f, total }; FuseRec rec; rec.offset = O; rec.size = size;
  return fuse_validate(mem_read, &m, REC_AT + 16, &rec, k);
}
static void put_trailer_fixed(uint8_t* f, uint32_t trailer_off, const FuseTrailer* t) { fuse_trailer_pack(t, f + trailer_off); }

static void t_validate(void) {
  uint32_t total, O, name; uint8_t* f = build_fused(947892, "BPEE", 0, &total, &O, &name);
  FuseTrailer t; uint8_t* tr = f + O + FUSE_GAME_BYTES; uint8_t* game = f + O; uint8_t keep;
  CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_OK);
  CHECK(run(f, total, 0, 0, kind_yes) == FUSE_NONE);                      /* unfused: silent */
  /* the record */
  CHECK(run(f, total, O + 4, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_RECORD);        /* unaligned */
  CHECK(run(f, total, O, FUSE_GAME_BYTES - 4, kind_yes) == FUSE_BAD_RECORD);        /* size */
  CHECK(run(f, total, 0, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_RECORD);            /* offset 0, size set */
  CHECK(run(f, total, 0x400, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_RECORD);        /* below the record end */
  CHECK(run(f, total, 0x00400000u, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_RECORD);  /* ends past 20 MiB */
  CHECK(run(f, total, O, 0, kind_yes) == FUSE_BAD_RECORD);
  /* the trailer, byte by byte over the whole 64 */
  for (int i = 0; i < 64; i++) { keep = tr[i]; tr[i] ^= 0x10; CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_TRAILER); tr[i] = keep; }
  /* a self-consistent trailer that disagrees with the record is still bad */
  CHECK(fuse_trailer_unpack(tr, &t));
  { FuseTrailer u = t; u.total += 256; put_trailer_fixed(f, O + FUSE_GAME_BYTES, &u);
    CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_TRAILER);
    u = t; u.tail_pad = 8192; put_trailer_fixed(f, O + FUSE_GAME_BYTES, &u);
    CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_TRAILER);
    u = t; u.rom_size = 0x00800000u; put_trailer_fixed(f, O + FUSE_GAME_BYTES, &u);
    CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_TRAILER);
    put_trailer_fixed(f, O + FUSE_GAME_BYTES, &t); }
  CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_OK);
  /* the header: code, revision, and "not a retail kind" */
  keep = game[0xAC]; game[0xAC] ^= 1; CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_WRONG_HEADER); game[0xAC] = keep;
  keep = game[0xBC]; game[0xBC] ^= 1; CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_WRONG_HEADER); game[0xBC] = keep;
  CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_no) == FUSE_WRONG_HEADER);
  CHECK(run(f, total, O, FUSE_GAME_BYTES, 0) == FUSE_WRONG_HEADER);
  /* the sampled windows: all 16 detect a flip, anything between them does not (documented) */
  for (uint32_t w = 0; w < 16; w++) {
    uint32_t a = (uint32_t)(((uint64_t)FUSE_GAME_BYTES * w) / 16) & ~3u;
    for (uint32_t d = 0; d < 2; d++) {
      uint32_t at = a + (d ? 4095u : 8u);
      if (at < 0xC0) at = 0xC4;                                           /* keep the header out of this check */
      keep = game[at]; game[at] ^= 0x40;
      CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_HASH);
      game[at] = keep;
    }
  }
  keep = game[0x300000 + 0x1234]; game[0x300000 + 0x1234] ^= 1;
  CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_OK);          /* unsampled byte: boot check is sampled */
  game[0x300000 + 0x1234] = keep;
  /* canonical tolerance: what the kernel does must still pass */
  { uint8_t sv[8]; memcpy(sv, game, 4);
    w32(game, 0xE7FFFFFFu);                                                /* word 0 rewritten */
    CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_OK);
    memcpy(game, sv, 4); }
  { uint8_t* site = game + 0x400000 + 64; uint32_t sv = r32(site);   /* stored hash was made over an IRQ word here */
    CHECK(sv == 0x03007FFCu);
    w32(site, 0x03FFFFFCu); CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_OK);
    w32(site, 0x03007FF4u); CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_OK);
    w32(site, 0x03007FF8u); CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_BAD_HASH);   /* a lookalike is not canonical */
    w32(site, sv); }
  /* the base is never compared (the kernel lowers a stack literal in it) */
  f[0x1B4] ^= 0xFF; CHECK(run(f, total, O, FUSE_GAME_BYTES, kind_yes) == FUSE_OK); f[0x1B4] ^= 0xFF;
  /* a read that fails */
  { Mem m = { f, O }; FuseRec rec = { O, FUSE_GAME_BYTES };
    CHECK(fuse_validate(mem_read, &m, REC_AT + 16, &rec, kind_yes) == FUSE_BAD_TRAILER); }
  CHECK(strcmp(fuse_verdict_name(FUSE_BAD_HASH), "BAD_HASH") == 0 && strcmp(fuse_verdict_name(FUSE_OK), "OK") == 0);
  free(f);
}

static void t_clean_vs_fused_base(void) {
  /* a clean base and an already-fused base give the same base CRC: the record is zeroed
   * over [0,O), so the CRC does not depend on what the record said. */
  uint32_t total, O, name; uint8_t* f = build_fused(947892, "BPRE", 1, &total, &O, &name);
  uint8_t* z = malloc(O); uint32_t c_fused, c_clean;
  FuseTrailer t; CHECK(fuse_trailer_unpack(f + O + FUSE_GAME_BYTES, &t));
  CHECK(r32(f + REC_AT + 8) == O && r32(f + REC_AT + 12) == FUSE_GAME_BYTES);       /* the fused record is set */
  memcpy(z, f, O); memset(z + REC_AT + 8, 0, 8);
  { static const uint8_t want[16] = { 'P','D','N','A','F','U','S','E', 0,0,0,0,0,0,0,0 };
    CHECK(memcmp(z + REC_AT, want, 16) == 0); }                                      /* "record zeroed" = magic kept, offset+size 0 */
  c_fused = crc_plain(z, O);
  memset(z + REC_AT + 8, 0, 8); c_clean = crc_plain(z, O);
  CHECK(c_fused == c_clean && c_clean == t.base_crc);
  { uint8_t* b2 = malloc(O); memcpy(b2, f, O); memset(b2 + REC_AT + 8, 0, 8); b2[O - 1] ^= 1;
    CHECK(crc_plain(b2, O) != t.base_crc); free(b2); }
  free(z); free(f);
}

int main(void) {
  t_basics(); t_layout(); t_trailer(); t_canon(); t_validate(); t_clean_vs_fused_base();
  printf("host_fuse_core: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
