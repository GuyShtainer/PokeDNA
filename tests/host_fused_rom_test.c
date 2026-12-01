/* Host test for source/fused_rom.c: the cached boot verdict, the gated readers, the
 * recursion trap, the full-CRC image check and the map plan (P451).
 *   cc -std=c11 -Wall -Wextra -DFUSED_ROM_TEST -I source tests/host_fused_rom_test.c \
 *      source/fused_rom.c source/fuse_core.c source/pdna_romver.c -o /tmp/hfr && /tmp/hfr
 *
 * FUSED_ROM_TEST makes the locator record a writable global and the "cartridge" a host
 * buffer, and replaces the rom_open() retail-kind check with a hook (a synthetic ROM cannot
 * pass rom_open). Every fixture is generated here; the title is "PDNA SYNTHETIC".
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fused_rom.h"
#include "pdna_romver.h"

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint32_t g_rng = 0x2468ACEu;
static uint32_t rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static void w32(uint8_t* p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }

#define REC_AT 0x1000u
#define BASE_LEN 0x2345u
static uint8_t* g_img; static uint32_t g_off, g_total;

static int  s_kind_calls, s_rec_present, s_rec_read, s_rec_verdict = -1;
static bool s_kind_ok = true;
static bool kind_hook(RomReadFn read, void* ctx, uint32_t size, RomKind* kind) {
  uint8_t b[4];
  s_kind_calls++;
  /* THE RECURSION CASE: while the check runs, the public gates must all say "not now". */
  s_rec_present = fused_rom_present(0);
  s_rec_read    = fused_rom_read(0, 0, b, 4);
  s_rec_verdict = (int)fused_rom_verdict();
  if (!read(ctx, 0xAC, b, 4)) return false;      /* the hook receives the GAME reader */
  *kind = ROM_EMERALD;
  (void)size;
  return s_kind_ok;
}

static void build(void) {
  FuseLayout L; FuseTrailer t; uint32_t crc, fnv; uint8_t* game; FuseGameHash h;
  if (!fuse_layout(BASE_LEN, FUSE_GAME_BYTES, &L)) { printf("layout failed\n"); exit(2); }
  g_total = L.total; g_off = L.offset;
  g_img = calloc(1, L.total);
  for (uint32_t i = 0; i < BASE_LEN; i++) g_img[i] = (uint8_t)(rnd() >> 9);
  memset(g_img + BASE_LEN, 0xFF, L.pad);
  game = g_img + L.offset;
  for (uint32_t i = 0; i < FUSE_GAME_BYTES; i++) game[i] = (uint8_t)(rnd() >> 7);
  memset(game, 0, 0xC0); memcpy(game + 0xA0, "PDNA SYNTHETIC", 12); memcpy(game + 0xAC, "BPEE", 4);
  game[0xB2] = 0x96; game[0xBC] = 0;
  w32(game + 0x80000, 0x03007FFCu);
  fuse_game_begin(&h, FUSE_GAME_BYTES); fuse_game_feed(&h, game, FUSE_GAME_BYTES); fuse_game_end(&h, &crc, &fnv);
  memcpy(t.code, "BPEE", 4); t.rev = 0; t.rom_size = FUSE_GAME_BYTES; t.game_crc = crc; t.game_fnv = fnv;
  t.base_crc = 0; t.tail_pad = FUSE_TAIL_PAD; t.total = L.total;
  fuse_trailer_pack(&t, g_img + L.trailer_off);
  memset(g_img + L.tail_off, 0xFF, FUSE_TAIL_PAD);
}

static void point(uint32_t off, uint32_t size) {
  g_pdna_fuse.offset = off; g_pdna_fuse.size = size;
  g_fused_rom_test_base = g_img; g_fused_rom_test_min_off = REC_AT + 16;
  g_fused_rom_test_kind = kind_hook;
  s_kind_ok = true; s_kind_calls = 0;
  fused_rom_test_reset();
}
/* flip one byte, evaluate from scratch, flip it back */
static FuseVerdict with_flip(uint32_t at, bool* present) {
  FuseVerdict v;
  g_img[at] ^= 0x5A;
  point(g_off, FUSE_GAME_BYTES);
  v = fused_rom_verdict();
  *present = fused_rom_present(0);
  g_img[at] ^= 0x5A;
  return v;
}

static FusedChk run_full(int* steps, int stop_after);
static void t_unfused(void) {
  uint32_t sz = 77; uint8_t b[4];
  point(0, 0);
  CHECK(fused_rom_verdict() == FUSE_NONE);
  CHECK(!fused_rom_present(&sz) && sz == 77);
  CHECK(!fused_rom_read(0, 0, b, 4));
  CHECK(fused_rom_kind() == ROM_NONE);
  CHECK(s_kind_calls == 0);                      /* the kind hook never runs on a zero record */
  CHECK(run_full(0, 0) == FUSED_CHK_NONE);
}

static void t_good(void) {
  uint32_t sz = 0; uint8_t b[16]; char code[5]; uint8_t rev = 9;
  point(g_off, FUSE_GAME_BYTES);
  CHECK(fused_rom_verdict() == FUSE_OK);
  CHECK(fused_rom_present(&sz) && sz == FUSE_GAME_BYTES);
  CHECK(fused_rom_kind() == ROM_EMERALD);
  CHECK(s_kind_calls == 1);
  CHECK(fused_rom_verdict() == FUSE_OK && s_kind_calls == 1);       /* computed ONCE */
  CHECK(fused_rom_read(0, 0xA0, b, 16) && memcmp(b, "PDNA SYNTHETIC", 12) == 0);
  CHECK(fused_rom_read(0, FUSE_GAME_BYTES - 16, b, 16) && !memcmp(b, g_img + g_off + FUSE_GAME_BYTES - 16, 16));
  CHECK(fused_rom_read(0, 5, b, 0));                                 /* empty read at any offset in range */
  CHECK(!fused_rom_read(0, FUSE_GAME_BYTES - 15, b, 16));            /* short read is a failure */
  CHECK(!fused_rom_read(0, FUSE_GAME_BYTES + 1, b, 0));
  CHECK(!fused_rom_read(0, 0, 0, 4));
  CHECK(fused_rom_ident(code, &rev) && !strcmp(code, "BPEE") && rev == 0);
  /* the kind hook got the GAME reader (offset 0 = the game's first byte): reading 0xAC worked */
  CHECK(s_kind_calls == 1);
}

static void t_recursion(void) {
  point(g_off, FUSE_GAME_BYTES);
  s_rec_present = 1; s_rec_read = 1; s_rec_verdict = -1;
  (void)fused_rom_verdict();
  CHECK(s_rec_present == 0);                    /* present() during CHECKING is false */
  CHECK(s_rec_read == 0);                       /* and so is the gated reader */
  CHECK(s_rec_verdict == (int)FUSE_CHECKING);   /* verdict() reports CHECKING, never recurses */
  CHECK(fused_rom_present(0));                  /* and it settles to OK afterwards */
  CHECK(s_kind_calls == 1);
}

static void t_corruptions(void) {
  bool pr; uint32_t trailer = g_off + FUSE_GAME_BYTES; uint8_t b[4];
  CHECK(with_flip(trailer + 2, &pr) == FUSE_BAD_TRAILER && !pr);
  CHECK(with_flip(trailer + 26, &pr) == FUSE_BAD_TRAILER && !pr);
  CHECK(with_flip(g_off + 0xAC, &pr) == FUSE_WRONG_HEADER && !pr);
  CHECK(with_flip(g_off + 0xBC, &pr) == FUSE_WRONG_HEADER && !pr);
  /* the first sampled window starts at the game's byte 0; window 3 sits at size*3/16 */
  CHECK(with_flip(g_off + (FUSE_GAME_BYTES / 16u) * 3u + 100u, &pr) == FUSE_BAD_HASH && !pr);
  /* a byte no window samples: boot cannot see it (the image check does) */
  CHECK(with_flip(g_off + 0x300000u + 0x1234u, &pr) == FUSE_OK && pr);
  /* the kind hook says no: not a retail kind */
  point(g_off, FUSE_GAME_BYTES); s_kind_ok = false; fused_rom_test_reset();
  CHECK(fused_rom_verdict() == FUSE_WRONG_HEADER && !fused_rom_present(0) && fused_rom_kind() == ROM_NONE);
  CHECK(!fused_rom_read(0, 0, b, 4));            /* the gated reader refuses once the verdict is bad */
  /* records */
  point(g_off + 1, FUSE_GAME_BYTES);    CHECK(fused_rom_verdict() == FUSE_BAD_RECORD);
  point(g_off, FUSE_GAME_BYTES - 4);    CHECK(fused_rom_verdict() == FUSE_BAD_RECORD);
  point(g_off, 0);                      CHECK(fused_rom_verdict() == FUSE_BAD_RECORD);   /* size 0 with an offset is NOT "unfused" */
  point(0, FUSE_GAME_BYTES);            CHECK(fused_rom_verdict() == FUSE_BAD_RECORD);
  point(0x10, FUSE_GAME_BYTES);         CHECK(fused_rom_verdict() == FUSE_BAD_RECORD);   /* inside the base */
  point(0xFFFFFF00u, FUSE_GAME_BYTES);  CHECK(fused_rom_verdict() == FUSE_BAD_RECORD);
  CHECK(!fused_rom_present(0));
  /* the cached verdict does not follow later record edits until a reset (one boot, one check) */
  point(g_off, FUSE_GAME_BYTES);
  CHECK(fused_rom_verdict() == FUSE_OK);
  g_pdna_fuse.size = 0; g_pdna_fuse.offset = 0;
  CHECK(fused_rom_verdict() == FUSE_OK);
  point(g_off, FUSE_GAME_BYTES);
}

/* drive the stepwise check to its end; *steps counts the 64 KiB steps */
static FusedChk run_full(int* steps, int stop_after) {
  FusedChkState st; FusedChk r = fused_rom_check_begin(&st); int n = 0;
  while (r == FUSED_CHK_RUNNING) {
    r = fused_rom_check_step(&st); n++;
    if (stop_after && n == stop_after && r == FUSED_CHK_RUNNING) break;
  }
  if (steps) *steps = n;
  return r;
}

static void t_full_check(void) {
  bool pr; uint32_t at = g_off + 0x300000u + 0x1234u; int steps = 0;
  point(g_off, FUSE_GAME_BYTES);
  CHECK(run_full(&steps, 0) == FUSED_CHK_OK);
  CHECK(steps == (int)(FUSE_GAME_BYTES / 65536u));      /* one step per 64 KiB */
  CHECK(run_full(&steps, 3) == FUSED_CHK_RUNNING && steps == 3);   /* the caller can stop it */
  /* a byte boot cannot see: verdict OK, the full check catches it */
  g_img[at] ^= 1;
  point(g_off, FUSE_GAME_BYTES);
  CHECK(fused_rom_verdict() == FUSE_OK);
  CHECK(run_full(0, 0) == FUSED_CHK_MISMATCH);
  g_img[at] ^= 1;
  /* a sampled byte: boot says BAD_HASH and the check still reports on the file */
  CHECK(with_flip(g_off + 100u, &pr) == FUSE_BAD_HASH);
  g_img[g_off + 100u] ^= 0x5A; point(g_off, FUSE_GAME_BYTES);
  CHECK(fused_rom_verdict() == FUSE_BAD_HASH && run_full(0, 0) == FUSED_CHK_MISMATCH);
  g_img[g_off + 100u] ^= 0x5A;
  /* a bad trailer: nothing to compare against */
  g_img[g_off + FUSE_GAME_BYTES + 2] ^= 1; point(g_off, FUSE_GAME_BYTES);
  CHECK(run_full(0, 0) == FUSED_CHK_NONE);
  g_img[g_off + FUSE_GAME_BYTES + 2] ^= 1;
  /* a bad record: nothing */
  point(g_off + 1, FUSE_GAME_BYTES); CHECK(run_full(0, 0) == FUSED_CHK_NONE);
  point(g_off, FUSE_GAME_BYTES);
}

static void t_map_plan(void) {
  /* unvalidated or unfused: the SD loop, exactly as an artless image */
  CHECK(fused_map_plan(false, false, false) == FUSED_MAP_SD);
  CHECK(fused_map_plan(false, true,  true)  == FUSED_MAP_SD);
  CHECK(fused_map_plan(true, true, false)   == FUSED_MAP_USE);
  CHECK(fused_map_plan(true, true, true)    == FUSED_MAP_USE);
  /* the fused game is not this save's game: fall through to the SD ROM when one is registered */
  CHECK(fused_map_plan(true, false, true)   == FUSED_MAP_SD);
  /* ...and WRONG GAME only when there is no SD path to fall back to */
  CHECK(fused_map_plan(true, false, false)  == FUSED_MAP_WRONG);
}

int main(void) {
  build();
  t_unfused();
  t_good();
  t_recursion();
  t_corruptions();
  t_full_check();
  t_map_plan();
  free(g_img);
  printf("host_fused_rom: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
