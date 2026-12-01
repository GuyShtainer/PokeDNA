/* fuse_core.c -- see fuse_core.h. Pure C; no tonc, no FatFs. */
#include <string.h>
#include "fuse_core.h"
#include "pdna_romver.h"

#define FUSE_FNV_INIT  0x811c9dc5u
#define FUSE_FNV_PRIME 0x01000193u

/* Trailer magic, XOR 0x5A and volatile for the same reason as the record magic below: release_guard
 * refuses an image that holds the trailer magic in the clear, and GCC folds a plain memcpy into a literal. */
static const volatile uint8_t k_fuse_trailer_magic_x[8] = { 'P' ^ 0x5A, 'D' ^ 0x5A, 'N' ^ 0x5A, 'A' ^ 0x5A,
                                                   'F' ^ 0x5A, 'T' ^ 0x5A, 'R' ^ 0x5A, '1' ^ 0x5A };
/* Stored XOR 0x5A, NOT as the plain string: the fuse tool refuses an image that holds the
 * record magic twice (it cannot tell which to patch), and a plain copy here is linked into
 * the firmware (the SAV twin of this pitfall: tools/fuse_rom.py's own error text). volatile: otherwise
 * GCC unrolls an inlined fuse_rec_pack and emits the plain 8 bytes as a literal (P451 B did). */
static const volatile uint8_t k_fuse_rec_magic_x[8] = { 'P' ^ 0x5A, 'D' ^ 0x5A, 'N' ^ 0x5A, 'A' ^ 0x5A,
                                               'F' ^ 0x5A, 'U' ^ 0x5A, 'S' ^ 0x5A, 'E' ^ 0x5A };

static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

/* ---- layout -------------------------------------------------------------------- */
bool fuse_layout(uint32_t base_len, uint32_t game_len, FuseLayout* out) {
  uint64_t off, total;
  if (!out || game_len < FUSE_MIN_GAME || (game_len & 3u)) return false;
  off = ((uint64_t)base_len + (FUSE_ALIGN - 1u)) & ~(uint64_t)(FUSE_ALIGN - 1u);
  total = off + game_len + FUSE_TRAILER_BYTES + FUSE_TAIL_PAD;
  if (total >= FUSE_LIMIT) return false;
  out->offset = (uint32_t)off;
  out->pad = (uint32_t)(off - base_len);
  out->trailer_off = (uint32_t)(off + game_len);
  out->tail_off = out->trailer_off + FUSE_TRAILER_BYTES;
  out->total = (uint32_t)total;
  return true;
}

void fuse_rec_pack(uint8_t out[FUSE_REC_BYTES], uint32_t offset, uint32_t size) {
  for (int i = 0; i < 8; i++) out[i] = (uint8_t)(k_fuse_rec_magic_x[i] ^ 0x5A);
  wr32(out + 8, offset);
  wr32(out + 12, size);
}

/* ---- CRC32 --------------------------------------------------------------------- */
void fuse_crc_begin(FuseCrc* c) {
  pdna_rv_crc32_table(c->tab);
  c->crc = PDNA_RV_CRC_INIT;
}
void fuse_crc_feed(FuseCrc* c, const void* data, uint32_t len) {
  c->crc = pdna_rv_crc32_upd(c->tab, c->crc, data, len, 0);
}
uint32_t fuse_crc_end(const FuseCrc* c) { return pdna_rv_crc32_fin(c->crc); }

/* ---- canonical game hash ------------------------------------------------------- */

/* The canonical value of the word at game offset `off` whose raw value is `v`. */
static uint32_t canon_word(uint32_t off, uint32_t v) {
  if (off == 0u) return 0u;
  if (v == PDNA_RV_PW0 || v == PDNA_RV_PW1) return PDNA_RV_PWC;
  return v;
}

static uint32_t fnv_bytes(uint32_t h, const uint8_t* p, uint32_t n) {
  while (n--) { h ^= *p++; h *= FUSE_FNV_PRIME; }
  return h;
}

/* FNV over `n` bytes (a multiple of 4) at game offset `off`, canonicalised word by word. */
static uint32_t fnv_canon(uint32_t h, uint32_t off, const uint8_t* p, uint32_t n) {
  uint32_t i;
  uint8_t w[4];
  for (i = 0; i + 4u <= n; i += 4u) {
    uint32_t v = canon_word(off + i, rd32(p + i));
    wr32(w, v);
    h = fnv_bytes(h, w, 4u);
  }
  return h;
}

/* Window w of a game of `size` bytes: a 4-aligned anchor, the last pulled back. */
static uint32_t win_anchor(uint32_t size, uint32_t w) {
  uint32_t a = (uint32_t)(((uint64_t)size * w) / FUSE_FNV_WINDOWS);
  if ((uint64_t)a + FUSE_FNV_WIN_BYTES > size) a = size - FUSE_FNV_WIN_BYTES;
  return a & ~3u;
}

void fuse_game_begin(FuseGameHash* h, uint32_t game_size) {
  fuse_crc_begin(&h->c);
  h->size = game_size;
  h->pos = 0;
  h->fnv = FUSE_FNV_INIT;
}

bool fuse_game_feed(FuseGameHash* h, const void* data, uint32_t len) {
  const uint8_t* p = (const uint8_t*)data;
  uint32_t w, lo, hi;
  if (!h || (!data && len) || h->size < FUSE_MIN_GAME || (len & 3u)) return false;
  if (len > h->size - h->pos) return false;
  if (!len) return true;
  lo = h->pos;
  hi = h->pos + len;
  /* sampled FNV: the part of each window that falls inside this chunk, in window order */
  for (w = 0; w < FUSE_FNV_WINDOWS; w++) {
    uint32_t a = win_anchor(h->size, w), b = a + FUSE_FNV_WIN_BYTES;
    uint32_t s = a > lo ? a : lo, e = b < hi ? b : hi;
    if (s < e) h->fnv = fnv_canon(h->fnv, s, p + (s - lo), e - s);
  }
  /* full CRC: word 0 as zero, the rest with the IRQ-word collapse */
  if (lo == 0u) {
    h->c.crc = pdna_rv_crc32_zeros(h->c.tab, h->c.crc, 4u);
    p += 4; len -= 4u;
  }
  if (len) h->c.crc = pdna_rv_crc32_upd(h->c.tab, h->c.crc, p, len, 1);
  h->pos = hi;
  return true;
}

bool fuse_game_end(const FuseGameHash* h, uint32_t* crc, uint32_t* fnv) {
  if (!h || !crc || !fnv || h->pos != h->size) return false;
  *crc = fuse_crc_end(&h->c);
  *fnv = h->fnv;
  return true;
}

__attribute__((noinline)) bool fuse_game_fnv_read(RomReadFn read, void* ctx, uint32_t game_size, uint32_t* out) {
  uint32_t h = FUSE_FNV_INIT, w;
  uint32_t buf[64];                       /* 256 bytes, word aligned */
  if (!read || !out || game_size < FUSE_MIN_GAME || (game_size & 3u)) return false;
  for (w = 0; w < FUSE_FNV_WINDOWS; w++) {
    uint32_t a = win_anchor(game_size, w), done = 0;
    while (done < FUSE_FNV_WIN_BYTES) {
      uint32_t n = FUSE_FNV_WIN_BYTES - done;
      if (n > sizeof buf) n = (uint32_t)sizeof buf;
      if (!read(ctx, a + done, buf, n)) return false;
      h = fnv_canon(h, a + done, (const uint8_t*)buf, n);
      done += n;
    }
  }
  *out = h;
  return true;
}

__attribute__((noinline)) bool fuse_game_crc_read(RomReadFn read, void* ctx, uint32_t game_size,
                        void* scratch, uint32_t scratch_len, uint32_t* out) {
  FuseGameHash h;
  uint32_t fnv, pos = 0;
  if (!read || !out || !scratch || !scratch_len || (scratch_len & 3u) ||
      ((uintptr_t)scratch & 3u))
    return false;
  fuse_game_begin(&h, game_size);
  while (pos < game_size) {
    uint32_t n = game_size - pos;
    if (n > scratch_len) n = scratch_len;
    if (!read(ctx, pos, scratch, n)) return false;
    if (!fuse_game_feed(&h, scratch, n)) return false;
    pos += n;
  }
  return fuse_game_end(&h, out, &fnv);
}

/* ---- trailer ------------------------------------------------------------------- */
static uint32_t crc_once(const uint8_t* p, uint32_t n) {
  FuseCrc c;
  fuse_crc_begin(&c);
  fuse_crc_feed(&c, p, n);
  return fuse_crc_end(&c);
}

void fuse_trailer_pack(const FuseTrailer* t, uint8_t out[FUSE_TRAILER_BYTES]) {
  memset(out, 0, FUSE_TRAILER_BYTES);
  for (int i = 0; i < 8; i++) out[i] = (uint8_t)(k_fuse_trailer_magic_x[i] ^ 0x5A);
  out[8] = (uint8_t)FUSE_FMT; out[9] = 0;
  out[10] = (uint8_t)FUSE_TRAILER_BYTES; out[11] = 0;
  memcpy(out + 12, t->code, 4);
  out[16] = t->rev;
  wr32(out + 20, t->rom_size);
  wr32(out + 24, t->game_crc);
  wr32(out + 28, t->game_fnv);
  wr32(out + 32, t->base_crc);
  wr32(out + 36, t->tail_pad);
  wr32(out + 40, t->total);
  wr32(out + 60, crc_once(out, 60u));
}

uint32_t fuse_trailer_name_crc(const uint8_t in[FUSE_TRAILER_BYTES]) {
  return rd32(in + 60);
}

bool fuse_trailer_unpack(const uint8_t in[FUSE_TRAILER_BYTES], FuseTrailer* out) {
  uint32_t i;
  if (!in || !out) return false;
  for (int m = 0; m < 8; m++) if (in[m] != (uint8_t)(k_fuse_trailer_magic_x[m] ^ 0x5A)) return false;
  if ((uint32_t)in[8] + ((uint32_t)in[9] << 8) != FUSE_FMT) return false;
  if ((uint32_t)in[10] + ((uint32_t)in[11] << 8) != FUSE_TRAILER_BYTES) return false;
  if (crc_once(in, 60u) != rd32(in + 60)) return false;
  for (i = 17; i < 20; i++) if (in[i]) return false;
  for (i = 44; i < 60; i++) if (in[i]) return false;
  memcpy(out->code, in + 12, 4);
  out->rev = in[16];
  out->rom_size = rd32(in + 20);
  out->game_crc = rd32(in + 24);
  out->game_fnv = rd32(in + 28);
  out->base_crc = rd32(in + 32);
  out->tail_pad = rd32(in + 36);
  out->total = rd32(in + 40);
  return true;
}

bool fuse_name(const char code[4], uint8_t rev, uint32_t base_crc, char* out, uint32_t cap) {
  static const char hex[] = "0123456789ABCDEF";
  static const char pre[] = "PokeDNA-";
  uint32_t i, n = 0;
  if (!code || !out || cap < FUSE_NAME_BYTES) return false;
  for (i = 0; i < 4; i++) {
    char ch = code[i];
    if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))) return false;
  }
  for (i = 0; pre[i]; i++) out[n++] = pre[i];
  for (i = 0; i < 4; i++) out[n++] = code[i];
  out[n++] = '-'; out[n++] = 'r';
  if (rev >= 100u) out[n++] = (char)('0' + rev / 100u);
  if (rev >= 10u) out[n++] = (char)('0' + (rev / 10u) % 10u);
  out[n++] = (char)('0' + rev % 10u);
  out[n++] = '-';
  for (i = 0; i < 8; i++) out[n++] = hex[(base_crc >> (28u - 4u * i)) & 0xFu];
  out[n++] = '.'; out[n++] = 'g'; out[n++] = 'b'; out[n++] = 'a';
  out[n] = 0;
  return true;
}

/* ---- boot validation ----------------------------------------------------------- */
typedef struct { RomReadFn read; void* ctx; uint32_t base; uint32_t size; } GameWin;

/* A game-relative reader over the fused file. */
static __attribute__((noinline)) bool game_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const GameWin* g = (const GameWin*)ctx;
  if (off > g->size || len > g->size - off) return false;
  return g->read(g->ctx, g->base + off, dst, len);
}

const char* fuse_verdict_name(FuseVerdict v) {
  switch (v) {
    case FUSE_OK:           return "OK";
    case FUSE_NONE:         return "NONE";
    case FUSE_BAD_RECORD:   return "BAD_RECORD";
    case FUSE_BAD_TRAILER:  return "BAD_TRAILER";
    case FUSE_WRONG_HEADER: return "WRONG_HEADER";
    case FUSE_BAD_HASH:     return "BAD_HASH";
    case FUSE_CHECKING:     return "CHECKING";
    default:                return "?";
  }
}


/* ---- lane B: record find + base CRC -------------------------------------------- */
FuseFind fuse_rec_find(RomReadFn read, void* ctx, uint32_t file_size,
                       void* scratch, uint32_t scratch_len,
                       uint32_t* rec_off, FuseRec* rec, uint32_t* base_len) {
  uint8_t* buf = (uint8_t*)scratch;
  uint32_t limit, pos = 0, hits = 0, first = 0, bound;
  uint8_t rb[FUSE_REC_BYTES], mg[FUSE_REC_BYTES];
  if (!read || !buf || !rec_off || !rec || !base_len || scratch_len < 64u) return FUSE_FIND_IO;
  fuse_rec_pack(mg, 0, 0);               /* the magic, rebuilt: never a second plain copy in the firmware */
  limit = file_size < FUSE_BASE_SCAN_MAX ? file_size : FUSE_BASE_SCAN_MAX;
  bound = limit;
  /* Windows overlap by 7 bytes so a hit straddling two reads is seen once. */
  while (pos + 8u <= bound) {
    uint32_t n = bound - pos, i;
    if (n > scratch_len) n = scratch_len;
    if (!read(ctx, pos, buf, n)) return FUSE_FIND_IO;
    for (i = 0; i + 8u <= n && pos + i + 8u <= bound; i++) {
      if (buf[i] == 'P' && memcmp(buf + i, mg, 8) == 0) {
        if (hits == 0u) {
          first = pos + i;
          hits = 1u;
          /* The first hit decides the scan bound: O when the record is non-zero. */
          if (first + FUSE_REC_BYTES > limit || !read(ctx, first, rb, FUSE_REC_BYTES))
            return FUSE_FIND_IO;
          rec->offset = rd32(rb + 8);
          rec->size = rd32(rb + 12);
          if (rec->offset || rec->size) {
            if (!rec->offset || !rec->size || (rec->offset % FUSE_ALIGN) ||
                rec->offset < first + FUSE_REC_BYTES || rec->offset > limit)
              return FUSE_FIND_BADREC;
            bound = rec->offset;
          }
        } else {
          return FUSE_FIND_MULTI;
        }
      }
    }
    if (pos + n >= bound) break;
    pos += n - 7u;                     /* keep 7 bytes of overlap */
  }
  if (hits == 0u) return FUSE_FIND_NONE;
  if (first & 3u) return FUSE_FIND_UNALIGNED;
  *rec_off = first;
  *base_len = (rec->offset || rec->size) ? rec->offset : file_size;
  if (*base_len > FUSE_BASE_SCAN_MAX) return FUSE_FIND_BADREC;
  return FUSE_FIND_OK;
}

bool fuse_base_crc(RomReadFn read, void* ctx, uint32_t rec_off, uint32_t data_len,
                   uint32_t O, void* scratch, uint32_t scratch_len, uint32_t* out) {
  FuseCrc c;
  uint8_t* buf = (uint8_t*)scratch;
  uint32_t pos = 0;
  if (!read || !buf || !out || !scratch_len || (scratch_len & 3u) || ((uintptr_t)scratch & 3u) ||
      data_len > O || rec_off + FUSE_REC_BYTES > data_len)
    return false;
  fuse_crc_begin(&c);
  while (pos < data_len) {
    uint32_t n = data_len - pos, i;
    if (n > scratch_len) n = scratch_len;
    if (!read(ctx, pos, buf, n)) return false;
    /* zero the record's offset+size fields (bytes rec_off+8 .. rec_off+15) */
    for (i = 0; i < n; i++)
      if (pos + i >= rec_off + 8u && pos + i < rec_off + FUSE_REC_BYTES) buf[i] = 0;
    fuse_crc_feed(&c, buf, n);
    pos += n;
  }
  /* the 0xFF alignment pad */
  memset(buf, 0xFF, scratch_len);
  while (pos < O) {
    uint32_t n = O - pos;
    if (n > scratch_len) n = scratch_len;
    fuse_crc_feed(&c, buf, n);
    pos += n;
  }
  *out = fuse_crc_end(&c);
  return true;
}

FuseVerdict fuse_validate(RomReadFn read, void* ctx, uint32_t min_off,
                          const FuseRec* rec, FuseKindFn kind) {
  uint64_t end;
  uint8_t tb[FUSE_TRAILER_BYTES];
  uint32_t hdr[0xC0 / 4u];
  const uint8_t* hb = (const uint8_t*)hdr;
  FuseTrailer t;
  GameWin g;
  uint32_t fnv;
  if (!read || !rec) return FUSE_BAD_RECORD;
  if (rec->offset == 0u && rec->size == 0u) return FUSE_NONE;       /* the record check runs first */

  if ((rec->offset & (FUSE_ALIGN - 1u)) || rec->offset < min_off ||
      rec->size != FUSE_GAME_BYTES)
    return FUSE_BAD_RECORD;
  end = (uint64_t)rec->offset + rec->size + FUSE_TRAILER_BYTES + FUSE_TAIL_PAD;
  if (end >= FUSE_LIMIT) return FUSE_BAD_RECORD;

  if (!read(ctx, rec->offset + rec->size, tb, FUSE_TRAILER_BYTES)) return FUSE_BAD_TRAILER;
  if (!fuse_trailer_unpack(tb, &t)) return FUSE_BAD_TRAILER;
  if (t.rom_size != rec->size || t.tail_pad != FUSE_TAIL_PAD || (uint64_t)t.total != end)
    return FUSE_BAD_TRAILER;

  g.read = read; g.ctx = ctx; g.base = rec->offset; g.size = rec->size;
  if (!game_read(&g, 0, hdr, sizeof hdr)) return FUSE_WRONG_HEADER;
  if (memcmp(hb + 0xAC, t.code, 4) != 0 || hb[0xBC] != t.rev) return FUSE_WRONG_HEADER;
  if (!kind || !kind(game_read, &g, rec->size)) return FUSE_WRONG_HEADER;

  if (!fuse_game_fnv_read(game_read, &g, rec->size, &fnv) || fnv != t.game_fnv)
    return FUSE_BAD_HASH;
  return FUSE_OK;
}
