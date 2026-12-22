/* SPDX-License-Identifier: GPL-3.0-or-later */
/* save_second.c -- the rules of the second copy (B559 slice A). Pure C, see save_second.h. */
#include "save_second.h"

#include <string.h>

#include "gen1_save.h"
#include "gen2_save.h"
#include "gen3_save.h"
#include "journal.h"

#define SS_SPOIL_XOR  0x5Au
#define SS_GB_LEN     0x8000u
#define SS_G1_SUM_LO  0x2598u          /* first byte of the Gen 1 sum (GEN1_OFF_PLAYER_NAME) */
#define SS_G1_CUT0    0x2400u
#define SS_G1_NCUT    19u
#define SS_NAME_MAX   48u

/* record layout (little-endian) */
#define R_MAGIC 0u
#define R_LEN   4u
#define R_CRC   8u
#define R_TID   12u
#define R_HASH  16u
#define R_KIND  20u
#define R_SLOT  24u
#define R_MARK  28u
#define R_SPOIL 36u
#define R_OLD   40u
#define R_OPS   44u
#define R_GRP   68u
#define R_PCRC  100u
#define R_OWN   1020u

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t rd16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* ---- names ---------------------------------------------------------------------------------------- */
static uint8_t lower(uint8_t c) { return (c >= 'A' && c <= 'Z') ? (uint8_t)(c + 32u) : c; }

uint32_t ss_path_hash(const char* path) {
  uint32_t h = 2166136261u;
  if (!path) return h;
  for (uint32_t i = 0; path[i] != 0 && i < 4096u; i++) {
    h ^= lower((uint8_t)path[i]);
    h *= 16777619u;
  }
  return h;
}

static bool put_str(char* out, unsigned cap, unsigned* n, const char* s, unsigned max) {
  for (unsigned i = 0; s[i] != 0 && i < max; i++) {
    if (*n + 1u >= cap) return false;
    out[(*n)++] = s[i];
  }
  return true;
}

bool ss_name(const char* path, char* out, unsigned cap, const char* ext) {
  if (!path || !out || !ext || cap == 0) return false;
  unsigned base = 0;
  for (unsigned i = 0; path[i] != 0 && i < 4096u; i++)
    if (path[i] == '/' || path[i] == '\\') base = i + 1u;
  const char* name = path + base;
  unsigned nl = 0;
  while (name[nl] != 0 && nl < SS_NAME_MAX) nl++;
  if (nl == 0) return false;
  if (name[nl] != 0) while (nl > 1 && ((uint8_t)name[nl] & 0xC0u) == 0x80u) nl--;   /* never cut inside a UTF-8 character */
  unsigned n = 0;
  if (!put_str(out, cap, &n, SS_DIR, 64)) return false;
  if (!put_str(out, cap, &n, name, nl)) return false;
  if (n + 1u >= cap) return false;
  out[n++] = '.';
  uint32_t h = ss_path_hash(path);
  for (int i = 7; i >= 0; i--) {
    if (n + 1u >= cap) return false;
    out[n++] = "0123456789abcdef"[(h >> (4 * i)) & 15u];
  }
  if (!put_str(out, cap, &n, ext, 32)) return false;
  out[n] = 0;
  return true;
}

/* ---- Gen 3 slots ---------------------------------------------------------------------------------- */
enum { SL_EMPTY = 0, SL_EXACT = 1, SL_BAD = 2 };

static int g3_class(const uint8_t* img, uint32_t len, int slot) {
  if (!img || slot < 0 || slot > 1) return SL_EMPTY;
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  if (base + (uint32_t)G3_SLOT_BYTES > len) return SL_EMPTY;       /* a 64 KiB dump has no slot B */
  bool any = false;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++)
    if (rd32(img + base + (uint32_t)s * G3_SECTOR_SIZE + G3_OFF_SIGNATURE) == G3_SIGNATURE) any = true;
  if (!any) return SL_EMPTY;
  if (!gen3_slot_consistent(img, len, slot)) return SL_BAD;
  /* every signed section's checksum counts, not only the per-game ones: ids 1-3 and 5-12 sum their whole data
   * region (gen3_save.c), so one damaged byte there must not read WHOLE (the repair asks nobody). */
  if (!gen3_verify_full_checksums(img, slot, NULL)) return SL_BAD;
  if (gen3_slot_exact_ok(img, len, slot, 3884u, 3848u) || gen3_slot_exact_ok(img, len, slot, 2192u, 3136u) ||
      gen3_slot_exact_ok(img, len, slot, 3876u, 3816u))
    return SL_EXACT;
  return SL_BAD;
}

static uint32_t g3_counter(const uint8_t* img, int slot) {
  return rd32(img + (uint32_t)slot * G3_SLOT_BYTES + G3_OFF_COUNTER);   /* sector 0 of the slot */
}

bool ss_shadow_map(const uint8_t* save, int slotA, uint8_t dest[14]) {
  if (!save || !dest || slotA < 0 || slotA > 1) return false;
  if (!gen3_slot_consistent(save, G3_SAVE_FILE_SIZE, slotA)) return false;
  if (g3_counter(save, slotA) == 0) return false;
  const uint8_t* a = save + (uint32_t)slotA * G3_SLOT_BYTES;
  const uint8_t* o = save + (uint32_t)(1 - slotA) * G3_SLOT_BYTES;
  bool other = gen3_slot_consistent(save, G3_SAVE_FILE_SIZE, 1 - slotA);
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    dest[s] = (uint8_t)s;
    if (!other) continue;
    uint32_t id = rd16(a + (uint32_t)s * G3_SECTOR_SIZE + G3_OFF_ID);
    for (int t = 0; t < G3_SECTORS_PER_SLOT; t++)
      if (rd16(o + (uint32_t)t * G3_SECTOR_SIZE + G3_OFF_ID) == id) { dest[s] = (uint8_t)t; break; }
  }
  return true;
}

bool ss_shadow_finish(uint8_t* save, int slotA) {
  if (!save || slotA < 0 || slotA > 1) return false;
  uint32_t n = g3_counter(save, slotA);
  if (n == 0) return false;
  uint8_t* o = save + (uint32_t)(1 - slotA) * G3_SLOT_BYTES;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) wr32(o + (uint32_t)s * G3_SECTOR_SIZE + G3_OFF_COUNTER, n - 1u);
  return g3_class(save, G3_SAVE_FILE_SIZE, 1 - slotA) == SL_EXACT;
}

/* ---- piece geometry and CRCs ---------------------------------------------------------------------- */
static unsigned npieces(const SsPlan* pl) { return pl->piece ? pl->len / pl->piece : 0; }

/* scratch ranges the games rewrite on their own, as absolute [lo, hi). */
static unsigned scratch(const SsPlan* pl, unsigned k, uint32_t* lo, uint32_t* hi) {
  if (pl->kind == SS_G1) { if (k != 0) return 0; *lo = 0; *hi = GEN1_OFF_HOF; return 1; }
  if (pl->kind == SS_G2_GS || pl->kind == SS_G2_CRYSTAL) {
    if (k == 0) { *lo = 0; *hi = 0x0600u; return 1; }
    if (k == 1) { *lo = 0x0C60u; *hi = (pl->kind == SS_G2_CRYSTAL) ? 0x0C70u : 0x0C6Bu; return 1; }
  }
  return 0;
}

static bool is_scratch(const SsPlan* pl, uint32_t a) {
  uint32_t lo = 0, hi = 0;
  for (unsigned k = 0; k < 2; k++)
    if (scratch(pl, k, &lo, &hi) && a >= lo && a < hi) return true;
  return false;
}

static uint32_t crc_zero(uint32_t crc, uint32_t n) {
  uint8_t z[16];
  memset(z, 0, sizeof z);
  while (n > 0) {
    uint32_t c = n < 16u ? n : 16u;
    crc = jrn_crc32_update(crc, z, c);
    n -= c;
  }
  return crc;
}

/* CRC chain over piece offsets [lo, hi) of buf, scratch bytes counting as 0. */
static uint32_t crc_span(uint32_t crc, const SsPlan* pl, unsigned p, const uint8_t* buf, unsigned lo, unsigned hi) {
  uint32_t a0 = (uint32_t)p * pl->piece;
  unsigned pos = lo;
  for (unsigned it = 0; it < 8u && pos < hi; it++) {
    unsigned end = hi;
    bool zero = false;
    for (unsigned k = 0; k < 2; k++) {
      uint32_t rl = 0, rh = 0;
      if (!scratch(pl, k, &rl, &rh)) continue;
      if (a0 + pos >= rl && a0 + pos < rh) { zero = true; if (rh - a0 < end) end = rh - a0; }
      else if (rl > a0 + pos && rl - a0 < end) end = rl - a0;
    }
    if (zero) crc = crc_zero(crc, end - pos);
    else crc = jrn_crc32_update(crc, buf + pos, end - pos);
    pos = end;
  }
  return crc;
}

uint32_t ss_piece_crc(const SsPlan* pl, unsigned p, const uint8_t* buf) {
  if (!pl || !buf || pl->piece == 0 || p >= npieces(pl)) return 0;
  return crc_span(0, pl, p, buf, 0, pl->piece);
}

int ss_mark_of_piece(const SsPlan* pl, unsigned p) {
  if (!pl || pl->piece == 0) return -1;
  for (unsigned m = 0; m < pl->nmark && m < 2u; m++)
    if (pl->mark[m] / pl->piece == p) return (int)m;
  return -1;
}

static unsigned grp_get(const SsPlan* pl, unsigned p) { return (pl->grp[p >> 2] >> ((p & 3u) * 2u)) & 3u; }
static void grp_set(SsPlan* pl, unsigned p, unsigned g) {
  unsigned sh = (p & 3u) * 2u;
  pl->grp[p >> 2] = (uint8_t)((pl->grp[p >> 2] & ~(3u << sh)) | (g << sh));
}

/* ---- plan ----------------------------------------------------------------------------------------- */
static bool g1_sum_ok(const uint8_t* img) {
  uint8_t s = 0;
  for (uint32_t i = SS_G1_SUM_LO; i < GEN1_OFF_CHECKSUM; i++) s = (uint8_t)(s + img[i]);
  return (uint8_t)~s == img[GEN1_OFF_CHECKSUM];
}

static bool marks_fit(const SsPlan* pl) {
  for (unsigned m = 0; m < pl->nmark && m < 2u; m++) {
    if (pl->mark[m] + pl->marklen > pl->len) return false;
    if (pl->mark[m] / pl->piece != (pl->mark[m] + pl->marklen - 1u) / pl->piece) return false;
  }
  return pl->nmark < 2u || pl->mark[0] / pl->piece != pl->mark[1] / pl->piece;
}

static bool begin_g3(SsPlan* pl, const uint8_t* img, uint32_t len, int slot, bool shadow) {
  if (slot < 0 || slot > 1) return false;
  if (len == 65536u && (slot != 0 || shadow)) return false;       /* no slot B in a 64 KiB dump */
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    const uint8_t* sec = img + base + (uint32_t)s * G3_SECTOR_SIZE;
    if (rd32(sec + G3_OFF_SIGNATURE) != G3_SIGNATURE || rd16(sec + G3_OFF_ID) != 0) continue;
    pl->kind = SS_G3; pl->len = len; pl->piece = 1024; pl->slot = (uint8_t)slot; pl->shadow = shadow ? 1u : 0u;
    pl->nmark = 1; pl->marklen = 1;
    pl->mark[0] = base + (uint32_t)s * G3_SECTOR_SIZE + G3_OFF_SIGNATURE;
    return true;
  }
  return false;
}

static bool begin_gb(SsPlan* pl, const uint8_t* img, uint32_t len) {
  G2Save sv;
  if (g2_detect(img, len, &sv) && !sv.ambiguous && (sv.version == G2_VER_GS || sv.version == G2_VER_CRYSTAL)) {
    pl->kind = (sv.version == G2_VER_GS) ? SS_G2_GS : SS_G2_CRYSTAL;
    pl->nmark = 2; pl->marklen = 2;
    pl->mark[0] = g2_checksum_backup_off(sv.version);
    pl->mark[1] = g2_checksum_primary_off(sv.version);
  } else if (g1_sum_ok(img)) {
    pl->kind = SS_G1; pl->nmark = 1; pl->marklen = 1; pl->mark[0] = GEN1_OFF_CHECKSUM;
  } else {
    return false;
  }
  pl->len = SS_GB_LEN; pl->piece = 512;
  return marks_fit(pl);
}

bool ss_plan_begin(SsPlan* pl, const uint8_t* img, uint32_t len, int slot, bool shadow) {
  if (!pl) return false;
  memset(pl, 0, sizeof *pl);
  if (!img) return false;
  bool ok = false;
  if (len == G3_SAVE_FILE_SIZE || len == 65536u) ok = begin_g3(pl, img, len, slot, shadow);
  else if (len >= SS_GB_LEN && len <= SS_GB_LEN + 48u) ok = begin_gb(pl, img, len);
  if (!ok) memset(pl, 0, sizeof *pl);
  return ok;
}

/* Gen 2: 0 = outside both regions and both sums, 1 = backup region or sum, 2 = primary region or sum. */
static unsigned g2_zone(G2Version ver, uint32_t a) {
  const G2MirrorRegion* r = 0;
  int n = g2_mirror_map(ver, &r);
  uint32_t ps = g2_checksum_primary_off(ver), bs = g2_checksum_backup_off(ver);
  if (a == ps || a == ps + 1u) return 2;
  if (a == bs || a == bs + 1u) return 1;
  for (int i = 0; i < n; i++) {
    if (a >= r[i].from && a <= r[i].to) return 2;
    if (a >= r[i].dest && a <= r[i].dest + (r[i].to - r[i].from)) return 1;
  }
  return 0;
}

static unsigned g2_group(const SsPlan* pl, unsigned p, const uint8_t* np, const uint8_t* op) {
  G2Version ver = (pl->kind == SS_G2_GS) ? G2_VER_GS : G2_VER_CRYSTAL;
  bool backup = false;
  for (unsigned i = 0; i < pl->piece; i++) {
    uint32_t a = (uint32_t)p * pl->piece + i;
    if (np[i] == op[i] || is_scratch(pl, a)) continue;
    unsigned z = g2_zone(ver, a);
    if (z == 0) return 1;
    if (z == 1) backup = true;
  }
  return backup ? 0u : 2u;
}

static unsigned g3_group(const SsPlan* pl, unsigned p) {
  uint32_t a = (uint32_t)p * pl->piece, lo = (uint32_t)(1u - pl->slot) * G3_SLOT_BYTES;
  return (pl->len == G3_SAVE_FILE_SIZE && a >= lo && a < lo + G3_SLOT_BYTES) ? 0u : 1u;
}

/* Gen 1: running old sum at the cuts, kept in pl->g1old; pieces arrive ascending. */
static void g1_old_run(SsPlan* pl, unsigned p, const uint8_t* oldpiece) {
  uint32_t s = (uint32_t)p * 512u;
  if (s < SS_G1_CUT0 || s >= SS_G1_CUT0 + 0x100u * (SS_G1_NCUT - 1u)) return;
  unsigned idx = (s - SS_G1_CUT0) >> 8;
  uint8_t run = (idx == 0) ? 0u : pl->g1old[idx];
  for (unsigned h = 0; h < 2; h++) {
    for (unsigned i = 0; i < 256u; i++) {
      uint32_t a = s + h * 256u + i;
      if (a >= SS_G1_SUM_LO && a < GEN1_OFF_CHECKSUM) run = (uint8_t)(run + oldpiece[h * 256u + i]);
    }
    pl->g1old[idx + 1u + h] = run;
  }
}

void ss_plan_old(SsPlan* pl, uint8_t* rec, const uint8_t* img, unsigned p, const uint8_t* oldpiece) {
  if (!pl || !rec || !img || !oldpiece || p >= npieces(pl)) return;
  unsigned pc = pl->piece;
  wr32(rec + R_PCRC + 4u * p, ss_piece_crc(pl, p, oldpiece));
  for (unsigned m = 0; m < pl->nmark; m++) {
    if (pl->mark[m] / pc != p) continue;
    for (unsigned i = 0; i < pl->marklen; i++) pl->old[m][i] = oldpiece[pl->mark[m] % pc + i];
  }
  unsigned g = 0;
  if (pl->kind == SS_G3) {
    g = g3_group(pl, p);
    /* the plain order never writes the other slot: an image that changes it has no safe order here */
    if (g == 0 && !pl->shadow && memcmp(img + (uint32_t)p * pc, oldpiece, pc) != 0) pl->mark_out = 1;
  }
  else if (pl->kind == SS_G2_GS || pl->kind == SS_G2_CRYSTAL) {
    g = g2_group(pl, p, img + (uint32_t)p * pc, oldpiece);
    int m = ss_mark_of_piece(pl, p);
    if (m >= 0) {                                             /* the active box starts in the primary mark's piece */
      if (g == 1u) pl->mark_out = 1;
      g = (m == 0) ? 0u : 2u;
    }
  }
  grp_set(pl, p, g);
  if (pl->kind == SS_G1) g1_old_run(pl, p, oldpiece);
}

static const char k_ops_g3_shadow[] = "P0V0S0P1F0";
static const char k_ops_g3_plain[]  = "S0P1F0";
static const char k_ops_g2_flat[]   = "S0P0F0V0S1P2F1";
static const char k_ops_g2_box[]    = "S0P0V0S1P1F0P2F1";
static const char k_ops_g1[]        = "S0P0F0";

static void set_ops(SsPlan* pl, const char* s) {
  unsigned n = 0;
  for (unsigned i = 0; s[i] != 0 && s[i + 1u] != 0 && n < SS_OPS_MAX; i += 2u, n++) {
    pl->op[n].op = (uint8_t)s[i];
    pl->op[n].arg = (uint8_t)(s[i + 1u] - '0');
  }
  pl->nop = (uint8_t)n;
}

static bool any_group1(const SsPlan* pl) {
  for (unsigned p = 0; p < npieces(pl); p++) if (grp_get(pl, p) == 1) return true;
  return pl->mark_out != 0;
}

/* Gen 1: the first value from 0x5A up that no half-written state of this save sums to, and that is not the new byte. */
static uint8_t g1_pick(const SsPlan* pl, const uint8_t* img) {
  uint8_t forb[SS_G1_NCUT + 1u];
  uint8_t run = 0;
  uint32_t pos = SS_G1_SUM_LO;
  for (unsigned k = 0; k < SS_G1_NCUT; k++) {
    uint32_t c = SS_G1_CUT0 + 0x100u * k;
    for (; pos < c && pos < GEN1_OFF_CHECKSUM; pos++) run = (uint8_t)(run + img[pos]);
    forb[k] = (uint8_t)~(uint8_t)(run + pl->g1old[SS_G1_NCUT - 1u] - pl->g1old[k]);
  }
  forb[SS_G1_NCUT] = img[GEN1_OFF_CHECKSUM];
  uint8_t v = 0x5A;
  for (unsigned t = 0; t < 256u; t++, v++) {
    bool hit = false;
    for (unsigned k = 0; k <= SS_G1_NCUT; k++) if (forb[k] == v) hit = true;
    if (!hit) return v;
  }
  return 0x5A;
}

static void rec_fill(const SsPlan* pl, uint8_t* rec, const char* path, const uint8_t* img) {
  memset(rec, 0, SS_REC_BYTES);
  memcpy(rec + R_MAGIC, "PSC1", 4);
  wr32(rec + R_LEN, pl->len);
  wr32(rec + R_CRC, jrn_crc32_update(0, img, pl->len));
  wr32(rec + R_TID, ss_trainer_id(img, pl->len));
  wr32(rec + R_HASH, ss_path_hash(path));
  rec[R_KIND] = pl->kind; rec[R_KIND + 1] = pl->nmark; rec[R_KIND + 2] = pl->marklen; rec[R_KIND + 3] = pl->nop;
  rec[R_SLOT] = pl->slot; rec[R_SLOT + 1] = pl->shadow; rec[R_SLOT + 2] = (uint8_t)(pl->piece / 512u);
  wr32(rec + R_MARK, pl->mark[0]); wr32(rec + R_MARK + 4, pl->mark[1]);
  for (unsigned m = 0; m < 2; m++)
    for (unsigned i = 0; i < 2; i++) { rec[R_SPOIL + 2 * m + i] = pl->spoil[m][i]; rec[R_OLD + 2 * m + i] = pl->old[m][i]; }
  for (unsigned i = 0; i < SS_OPS_MAX; i++) { rec[R_OPS + 2 * i] = pl->op[i].op; rec[R_OPS + 2 * i + 1] = pl->op[i].arg; }
  memcpy(rec + R_GRP, pl->grp, 32);
}

void ss_plan_end(SsPlan* pl, uint8_t* rec, const char* path, const uint8_t* img) {
  if (!pl || !rec || !path || !img || pl->kind == 0) return;
  if (pl->kind == SS_G3 && pl->mark_out) { ss_rec_noplan(rec, path, img, pl->len); return; }
  uint8_t keep[SS_PIECES_MAX * 4u];
  unsigned np = npieces(pl);
  memcpy(keep, rec + R_PCRC, np * 4u);
  if (pl->kind == SS_G3) {
    set_ops(pl, pl->shadow ? k_ops_g3_shadow : k_ops_g3_plain);
    pl->spoil[0][0] = (uint8_t)SS_SPOIL_XOR;
  } else if (pl->kind == SS_G1) {
    set_ops(pl, k_ops_g1);
    pl->spoil[0][0] = g1_pick(pl, img);
  } else {
    set_ops(pl, any_group1(pl) ? k_ops_g2_box : k_ops_g2_flat);
    for (unsigned m = 0; m < 2; m++)
      for (unsigned i = 0; i < 2; i++) {                      /* off the NEW sum: OLD may itself be a spoiled mark */
        uint8_t v = (uint8_t)(img[pl->mark[m] + i] ^ SS_SPOIL_XOR);
        pl->spoil[m][i] = (v == pl->old[m][i]) ? (uint8_t)~v : v;
      }
  }
  rec_fill(pl, rec, path, img);
  memcpy(rec + R_PCRC, keep, np * 4u);
  wr32(rec + R_OWN, jrn_crc32_update(0, rec, R_OWN));
}

void ss_rec_noplan(uint8_t* rec, const char* path, const uint8_t* img, uint32_t len) {
  if (!rec || !path || !img) return;
  memset(rec, 0, SS_REC_BYTES);
  memcpy(rec + R_MAGIC, "PSC1", 4);
  wr32(rec + R_LEN, len);
  wr32(rec + R_CRC, jrn_crc32_update(0, img, len));
  wr32(rec + R_TID, ss_trainer_id(img, len));
  wr32(rec + R_HASH, ss_path_hash(path));
  wr32(rec + R_OWN, jrn_crc32_update(0, rec, R_OWN));
}

uint32_t ss_trainer_id(const uint8_t* img, uint32_t len) {
  if (!img) return 0;
  if (len == G3_SAVE_FILE_SIZE || len == 65536u) {
    Gen3SaveInfo info;
    if (!gen3_parse_into(img, len, &info, 0)) return 0;
    int s = gen3_find_section(img, info.slot, G3_SID_SAVEBLOCK2);
    if (s < 0) return 0;
    return rd32(img + (uint32_t)info.slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE + SB2_OFF_TRAINER_ID);
  }
  if (len >= SS_GB_LEN && len <= SS_GB_LEN + 48u) {
    G2Save sv;
    (void)g2_detect(img, len, &sv);
    uint32_t o = (sv.version != G2_VER_NONE) ? 0x2009u : GEN1_OFF_TRAINER_ID;
    return ((uint32_t)img[o] << 8) | img[o + 1u];
  }
  return 0;
}

/* ---- the record check ----------------------------------------------------------------------------- */
static bool kind_fits(const uint8_t* rec, uint32_t len) {
  unsigned kind = rec[R_KIND], nmark = rec[R_KIND + 1], marklen = rec[R_KIND + 2], pc = rec[R_SLOT + 2];
  unsigned slot = rec[R_SLOT], shadow = rec[R_SLOT + 1];
  if (rec[R_SLOT + 3] != 0 || slot > 1 || shadow > 1) return false;
  if (kind == SS_G3) {
    if (len != G3_SAVE_FILE_SIZE && len != 65536u) return false;
    if (len == 65536u && (slot != 0 || shadow != 0)) return false;
    return pc == 2 && nmark == 1 && marklen == 1;
  }
  if (kind == SS_G1) return len == SS_GB_LEN && pc == 1 && nmark == 1 && marklen == 1 && slot == 0 && shadow == 0;
  if (kind == SS_G2_GS || kind == SS_G2_CRYSTAL)
    return len == SS_GB_LEN && pc == 1 && nmark == 2 && marklen == 2 && slot == 0 && shadow == 0;
  return false;
}

static bool ops_fit(const uint8_t* rec) {
  unsigned nop = rec[R_KIND + 3], nmark = rec[R_KIND + 1];
  if (nop < 1 || nop > SS_OPS_MAX) return false;
  for (unsigned i = 0; i < SS_OPS_MAX; i++) {
    unsigned op = rec[R_OPS + 2 * i], arg = rec[R_OPS + 2 * i + 1];
    if (i >= nop) { if (op != 0 || arg != 0) return false; continue; }
    if (op == SS_OP_S || op == SS_OP_F) { if (arg >= nmark) return false; }
    else if (op == SS_OP_P || op == SS_OP_V) { if (arg > 2) return false; }
    else return false;
  }
  return true;
}

static bool grp_fit(const SsPlan* pl) {
  for (unsigned p = 0; p < SS_PIECES_MAX; p++) {
    unsigned g = grp_get(pl, p);
    if (p < npieces(pl) ? g > 2u : g != 0u) return false;
  }
  return true;
}

static void rec_to_plan(const uint8_t* rec, uint32_t len, SsPlan* out) {
  memset(out, 0, sizeof *out);
  out->len = len; out->kind = rec[R_KIND]; out->nmark = rec[R_KIND + 1]; out->marklen = rec[R_KIND + 2];
  out->nop = rec[R_KIND + 3]; out->slot = rec[R_SLOT]; out->shadow = rec[R_SLOT + 1];
  out->piece = (uint16_t)(rec[R_SLOT + 2] * 512u);
  out->mark[0] = rd32(rec + R_MARK); out->mark[1] = rd32(rec + R_MARK + 4);
  for (unsigned m = 0; m < 2; m++)
    for (unsigned i = 0; i < 2; i++) { out->spoil[m][i] = rec[R_SPOIL + 2 * m + i]; out->old[m][i] = rec[R_OLD + 2 * m + i]; }
  for (unsigned i = 0; i < SS_OPS_MAX; i++) { out->op[i].op = rec[R_OPS + 2 * i]; out->op[i].arg = rec[R_OPS + 2 * i + 1]; }
  memcpy(out->grp, rec + R_GRP, 32);
}

bool ss_rec_check(const uint8_t* rec, const char* path, uint32_t len, SsPlan* out) {
  if (!rec || !path || !out) return false;
  memset(out, 0, sizeof *out);
  if (memcmp(rec + R_MAGIC, "PSC1", 4) != 0) return false;
  if (rd32(rec + R_OWN) != jrn_crc32_update(0, rec, R_OWN)) return false;
  if (rd32(rec + R_LEN) != len || rd32(rec + R_HASH) != ss_path_hash(path)) return false;
  if (rec[R_KIND + 3] == 0) {                                  /* no plan: everything else is zero */
    for (unsigned i = R_KIND; i < R_OWN; i++) if (rec[i] != 0) return false;
    rec_to_plan(rec, len, out);
    return true;
  }
  if (!kind_fits(rec, len) || !ops_fit(rec)) return false;
  rec_to_plan(rec, len, out);
  if (!marks_fit(out) || !grp_fit(out)) { memset(out, 0, sizeof *out); return false; }
  return true;
}

uint32_t ss_rec_len(const uint8_t* rec) { return rec ? rd32(rec + R_LEN) : 0; }
uint32_t ss_rec_tid(const uint8_t* rec) { return rec ? rd32(rec + R_TID) : 0; }
uint32_t ss_rec_piece_crc(const uint8_t* rec, unsigned p) { return (rec && p < SS_PIECES_MAX) ? rd32(rec + R_PCRC + 4u * p) : 0; }
uint32_t ss_rec_imgcrc(const uint8_t* rec) { return rec ? rd32(rec + R_CRC) : 0; }

/* ---- state ---------------------------------------------------------------------------------------- */
SsState ss_state(const uint8_t* img, uint32_t len) {
  if (!img) return SS_UNKNOWN;
  if (len == G3_SAVE_FILE_SIZE || len == 65536u) {
    int a = g3_class(img, len, 0);
    int b = g3_class(img, len, 1);
    int exact = (a == SL_EXACT) + (b == SL_EXACT), bad = (a == SL_BAD) + (b == SL_BAD);
    if (exact == 0) return SS_DEAD;
    return bad == 0 ? SS_WHOLE : SS_LOADS;
  }
  if (len >= SS_GB_LEN && len <= SS_GB_LEN + 48u) {
    G2Save sv;
    (void)g2_detect(img, len, &sv);
    if (sv.version != G2_VER_NONE) {
      if (sv.primary_ok && sv.backup_ok) return SS_WHOLE;
      return (sv.primary_ok || sv.backup_ok) ? SS_LOADS : SS_DEAD;
    }
    return g1_sum_ok(img) ? SS_WHOLE : SS_DEAD;
  }
  return SS_UNKNOWN;
}

/* ---- proof ---------------------------------------------------------------------------------------- */
enum { C_OLD = 1, C_NEW = 2, C_SPOILED = 4, C_SAME = 8 };

static unsigned cls_get(const uint8_t cls[64], unsigned p) { return (cls[p >> 1] >> ((p & 1u) * 4u)) & 15u; }

/* CRC of piece p with `n` bytes at offset `off` replaced by `repl`: three chained updates, no copy. */
static uint32_t crc_repl(const SsPlan* pl, unsigned p, const uint8_t* buf, unsigned off, const uint8_t* repl, unsigned n) {
  uint32_t c = crc_span(0, pl, p, buf, 0, off);
  c = jrn_crc32_update(c, repl, n);
  return crc_span(c, pl, p, buf, off + n, pl->piece);
}

static bool is_spoiled(const SsPlan* pl, unsigned p, const uint8_t* buf, int m, uint32_t oldc, uint32_t crcNew,
                       const uint8_t* newMark) {
  unsigned off = pl->mark[m] % pl->piece;
  if (memcmp(buf + off, pl->spoil[m], pl->marklen) != 0) return false;
  if (crc_repl(pl, p, buf, off, pl->old[m], pl->marklen) == oldc) return true;
  return crc_repl(pl, p, buf, off, newMark, pl->marklen) == crcNew;
}

void ss_proof_piece(const SsPlan* pl, const uint8_t* rec, uint8_t cls[64], unsigned p, const uint8_t* buf,
                    uint32_t crcNew, const uint8_t newMark[2]) {
  if (!pl || !rec || !cls || !buf || !newMark || p >= npieces(pl)) return;
  uint32_t oldc = rd32(rec + R_PCRC + 4u * p), c = ss_piece_crc(pl, p, buf);
  unsigned bits = 0;
  if (c == oldc) bits |= C_OLD;
  if (c == crcNew) bits |= C_NEW;
  if (oldc == crcNew) bits |= C_SAME;
  int m = ss_mark_of_piece(pl, p);
  if (m >= 0 && is_spoiled(pl, p, buf, m, oldc, crcNew, newMark)) bits |= C_SPOILED;
  unsigned sh = (p & 1u) * 4u;
  cls[p >> 1] = (uint8_t)((cls[p >> 1] & ~(15u << sh)) | (bits << sh));
}

/* Does op i write piece q? (P: group members that are not mark pieces and not SAME.) */
static bool op_writes(const SsPlan* pl, const uint8_t cls[64], unsigned i, unsigned q) {
  unsigned op = pl->op[i].op, arg = pl->op[i].arg;
  if (op == SS_OP_S || op == SS_OP_F) return ss_mark_of_piece(pl, q) == (int)arg && arg < pl->nmark;
  if (op == SS_OP_P) return grp_get(pl, q) == arg && ss_mark_of_piece(pl, q) < 0 && (cls_get(cls, q) & C_SAME) == 0;
  return false;
}

/* The state piece q is expected in just before the write of piece qk by op o. */
static unsigned expected(const SsPlan* pl, const uint8_t cls[64], unsigned q, unsigned o, unsigned qk) {
  for (unsigned i = o + 1u; i-- > 0;) {
    bool w = op_writes(pl, cls, i, q);
    if (i == o) w = w && pl->op[i].op == SS_OP_P && q < qk;
    if (w) return pl->op[i].op == SS_OP_S ? C_SPOILED : C_NEW;
  }
  return C_OLD;
}

static bool matches(unsigned have, unsigned want) { return (have & want) != 0; }

static bool others_match(const SsPlan* pl, const uint8_t cls[64], unsigned o, unsigned qk) {
  for (unsigned q = 0; q < npieces(pl); q++) {
    if (q == qk) continue;
    if (!matches(cls_get(cls, q), expected(pl, cls, q, o, qk))) return false;
  }
  return true;
}

bool ss_proof_end(const SsPlan* pl, const uint8_t cls[64]) {
  if (!pl || !cls || pl->nop == 0 || pl->nop > SS_OPS_MAX || pl->piece == 0) return false;
  bool moved = false, left = false;
  for (unsigned q = 0; q < npieces(pl); q++) {
    unsigned c = cls_get(cls, q);
    if ((c & C_OLD) == 0) moved = true;
    if ((c & C_NEW) == 0) left = true;
  }
  if (!moved || !left) return false;
  for (unsigned o = 0; o < pl->nop; o++) {
    for (unsigned qk = 0; qk < npieces(pl); qk++) {
      if (!op_writes(pl, cls, o, qk)) continue;                  /* write k = (op o, piece qk) */
      if (others_match(pl, cls, o, qk)) return true;
    }
  }
  return false;
}
