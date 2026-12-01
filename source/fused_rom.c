/*
 * Fused-ROM reader. See fused_rom.h for why this exists and what it deliberately does not
 * prove. Deliberately dependency-free: no tonc, no FatFs -- a bounds-checked memcpy out of
 * the cartridge window, plus the boot verdict from fuse_core.c.
 *
 * Nothing here trusts the locator record by itself. fused_rom_present() is true only when
 * fuse_validate() said FUSE_OK (record sane, trailer self-CRC good, header code/revision
 * match the trailer, a retail kind, the 16 sampled hash windows match), so a hand-edited,
 * truncated or wrong-game image falls back to the SD path exactly like an unfused one.
 */
#include <string.h>
#include "fused_rom.h"

#define CART_BASE 0x08000000u

#ifdef FUSED_ROM_TEST
#define FR_EWRAM_BSS                       /* a host test has no EWRAM budget */
PdnaFuseRec g_pdna_fuse = { { 'P', 'D', 'N', 'A', 'F', 'U', 'S', 'E' }, 0u, 0u };
const uint8_t* g_fused_rom_test_base;
uint32_t g_fused_rom_test_min_off = FUSE_REC_BYTES;
bool (*g_fused_rom_test_kind)(RomReadFn read, void* ctx, uint32_t size, RomKind* kind);
#else
#define FR_EWRAM_BSS __attribute__((section(".sbss")))   /* sys.h's EWRAM_BSS, spelled out so this core stays free of sys.h */
/* `used` survives --gc-sections (gba.specs turns it on), which would otherwise drop a
 * record nothing in the program references at link time. `aligned(4)` because the fuse
 * tool requires the magic to be 4-byte aligned so it can patch the two u32s in place. */
const volatile PdnaFuseRec __attribute__((used, aligned(4))) g_pdna_fuse = {
  { 'P', 'D', 'N', 'A', 'F', 'U', 'S', 'E' }, 0u, 0u
};
#endif

/* Zero-init is "not computed yet", so the verdict is stored plus one. */
static FR_EWRAM_BSS uint8_t s_state;
static FR_EWRAM_BSS uint8_t s_kind;      /* RomKind of the fused game, valid when FUSE_OK */

static const uint8_t* cart_ptr(uint32_t off) {
#ifdef FUSED_ROM_TEST
  return g_fused_rom_test_base + off;
#else
  return (const uint8_t*)(uintptr_t)(CART_BASE + off);
#endif
}

static FuseRec rec_now(void) {
  FuseRec r;
  r.offset = g_pdna_fuse.offset;
  r.size   = g_pdna_fuse.size;
  return r;
}

/* The private raw reader fuse_validate() runs on: file offsets, bounded by the 20 MiB the
 * format allows (the FPGA registers overlay the window above it), and NEVER gated by the
 * verdict -- it is the thing that produces the verdict. */
static bool raw_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  (void)ctx;
  if (!dst || off > FUSE_LIMIT || len > FUSE_LIMIT - off) return false;
  if (len) memcpy(dst, cart_ptr(off), len);
  return true;
}

static uint32_t min_off(void) {
#ifdef FUSED_ROM_TEST
  return g_fused_rom_test_min_off;
#else
  /* The lowest legal game offset is the end of the locator record itself. */
  return (uint32_t)(uintptr_t)&g_pdna_fuse - CART_BASE + FUSE_REC_BYTES;
#endif
}

static bool kind_check(RomReadFn read, void* ctx, uint32_t size) {
  RomKind k = ROM_NONE;
#ifdef FUSED_ROM_TEST
  if (!g_fused_rom_test_kind || !g_fused_rom_test_kind(read, ctx, size, &k)) return false;
#else
  RomCtx rc;                      /* ~350 B of stack: why the verdict is computed at boot */
  if (!rom_open(&rc, read, ctx, size)) return false;
  k = rc.kind;
#endif
  s_kind = (uint8_t)k;
  return true;
}

FuseVerdict fused_rom_verdict(void) {
  if (s_state) return (FuseVerdict)(s_state - 1u);   /* includes FUSE_CHECKING: no recursion */
  {
    FuseRec rec = rec_now();
    s_state = (uint8_t)(FUSE_CHECKING + 1u);
    s_kind = (uint8_t)ROM_NONE;
    FuseVerdict v = fuse_validate(raw_read, 0, min_off(), &rec, kind_check);
    if (v != FUSE_OK) s_kind = (uint8_t)ROM_NONE;
    s_state = (uint8_t)(v + 1u);
    return v;
  }
}

#ifdef FUSED_ROM_TEST
void fused_rom_test_reset(void) { s_state = 0; s_kind = 0; }
#endif

bool fused_rom_present(uint32_t* size) {
  if (fused_rom_verdict() != FUSE_OK) return false;
  if (size) *size = g_pdna_fuse.size;
  return true;
}

RomKind fused_rom_kind(void) {
  return fused_rom_verdict() == FUSE_OK ? (RomKind)s_kind : ROM_NONE;
}

bool fused_rom_ident(char code[5], uint8_t* rev) {
  FuseRec rec = rec_now();
  uint8_t h[0xC0];
  if (fused_rom_verdict() == FUSE_NONE) return false;
  if (rec.offset < min_off() || rec.offset > FUSE_LIMIT - sizeof h) return false;
  if (!raw_read(0, rec.offset, h, sizeof h)) return false;
  memcpy(code, h + 0xAC, 4);
  code[4] = 0;
  if (rev) *rev = h[0xBC];
  return true;
}

bool fused_rom_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  (void)ctx;
  uint32_t sz;
  if (!dst) return false;
  if (!fused_rom_present(&sz)) return false;
  if (off > sz || len > sz - off) return false;      /* short read == failure, as FatFs */
  if (!len) return true;

  /* Cartridge ROM is readable by 8/16/32-bit loads (only WRITES are the constrained
   * direction on this bus), so a plain memcpy is correct for any alignment. No OS-mode
   * concern here at all: nothing is unmapped, because there is no flashcart in the loop. */
  memcpy(dst, cart_ptr(g_pdna_fuse.offset + off), len);
  return true;
}

FusedChk fused_rom_check_begin(FusedChkState* st) {
  FuseVerdict v = fused_rom_verdict();
  FuseRec rec = rec_now();
  uint8_t tb[FUSE_TRAILER_BYTES];
  FuseTrailer t;
  if (!st || v == FUSE_NONE || v == FUSE_BAD_RECORD || v == FUSE_CHECKING) return FUSED_CHK_NONE;
  if (!raw_read(0, rec.offset + rec.size, tb, sizeof tb) || !fuse_trailer_unpack(tb, &t))
    return FUSED_CHK_NONE;
  st->base = rec.offset; st->want_crc = t.game_crc; st->want_fnv = t.game_fnv;
  fuse_game_begin(&st->h, rec.size);
  return FUSED_CHK_RUNNING;
}

FusedChk fused_rom_check_step(FusedChkState* st) {
  uint32_t buf[64];                  /* 256 B of stack: the game is streamed, never held */
  uint32_t end, crc, fnv;
  if (!st) return FUSED_CHK_NONE;
  end = st->h.pos + 0x10000u;
  if (end > st->h.size) end = st->h.size;
  while (st->h.pos < end) {
    uint32_t n = end - st->h.pos < sizeof buf ? end - st->h.pos : (uint32_t)sizeof buf;
    if (!raw_read(0, st->base + st->h.pos, buf, n) || !fuse_game_feed(&st->h, buf, n))
      return FUSED_CHK_NONE;
  }
  if (st->h.pos < st->h.size) return FUSED_CHK_RUNNING;
  if (!fuse_game_end(&st->h, &crc, &fnv)) return FUSED_CHK_NONE;
  return (crc == st->want_crc && fnv == st->want_fnv) ? FUSED_CHK_OK : FUSED_CHK_MISMATCH;
}

FusedMapPlan fused_map_plan(bool fused_ok, bool fused_matches, bool sd_path) {
  if (!fused_ok) return FUSED_MAP_SD;
  if (fused_matches) return FUSED_MAP_USE;
  return sd_path ? FUSED_MAP_SD : FUSED_MAP_WRONG;
}
