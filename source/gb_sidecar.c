#include "gb_sidecar.h"
#include "gen3_edit.h"     /* EditMon, gen3_edit_load/commit, em_set_*             */
#include "gen3_mon.h"      /* PkMon, pk_decode_mon, PK_* stat order                */
#include "gen3_box.h"      /* pk_resolve -- the ORIGINAL record's true level       */
#include "gen3_to_gb.h"   /* ITEMDST_* (P471 B2-1) */
#include "item_map_g2g3.h" /* item_g2_to_g3 (P471 B2-1) */
#include "bank_cell.h"     /* bc_is_native -- BACKLOG #150 S150-6, G-F4/G-H6 native refusal */
#include <string.h>

/* ---- little-endian codec, CRC-16/CCITT-FALSE -------------------------------- */

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* poly 0x1021, init 0xFFFF, no reflection, no xorout -- CRC-16/CCITT-FALSE. The
 * standard check value, crc16(("123456789"), 9) == 0x29B1, is asserted in the test. */
static uint16_t crc16(const uint8_t* data, uint32_t len) {
  uint16_t crc = 0xFFFFu;
  for (uint32_t i = 0; i < len; i++) {
    crc = (uint16_t)(crc ^ ((uint16_t)data[i] << 8));
    for (int b = 0; b < 8; b++)
      crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
  }
  return crc;
}

/* ---- the fingerprint --------------------------------------------------------- */

uint64_t gbsc_key(uint8_t gen, uint16_t otid16, const uint8_t dv4[4],
                  const uint8_t otname[GB_NAME_BYTES]) {
  uint8_t buf[1 + 2 + 4 + GB_NAME_BYTES];
  int p = 0;
  buf[p++] = gen;
  buf[p++] = (uint8_t)otid16;
  buf[p++] = (uint8_t)(otid16 >> 8);
  for (int i = 0; i < 4; i++) buf[p++] = dv4[i];
  for (int i = 0; i < GB_NAME_BYTES; i++) buf[p++] = otname[i];

  uint64_t h = 14695981039346656037ULL;   /* FNV-1a-64 offset basis */
  for (int i = 0; i < p; i++) {
    h ^= (uint64_t)buf[i];
    h *= 1099511628211ULL;                /* FNV-1a-64 prime */
  }
  return h;
}

void gbsc_key_hex(uint64_t key, char out[17]) {
  static const char digits[] = "0123456789ABCDEF";
  if (!out) return;
  for (int i = 0; i < 16; i++) out[i] = digits[(key >> ((15 - i) * 4)) & 0xFu];
  out[16] = 0;
}

int gbsc_path(char* out, int cap, const char* dir, uint64_t key) {
  if (!out || !dir || cap <= 0) return -1;
  int dl = 0;
  while (dir[dl]) dl++;
  int need = dl + 1 + 16 + 4 + 1;               /* dir + '/' + hex16 + ".pds" + NUL */
  if (need > cap) return -1;
  char hex[17];
  gbsc_key_hex(key, hex);
  int p = 0;
  for (int i = 0; i < dl; i++) out[p++] = dir[i];
  out[p++] = '/';
  for (int i = 0; i < 16; i++) out[p++] = hex[i];
  out[p++] = '.'; out[p++] = 'p'; out[p++] = 'd'; out[p++] = 's';
  out[p] = 0;
  return p;
}

/* ---- one entry, decoded ------------------------------------------------------ */

void gbsc_entry_from(GbscEntry* e, const GbEditMon* written, const uint8_t* original80,
                     uint32_t rtc_epoch) {
  if (!e) return;
  memset(e, 0, sizeof *e);
  if (!written || !original80) return;

  e->gen             = written->gen;
  e->claimed         = 0;
  e->kind            = XR_KIND_G3_HOME;
  e->state           = XR_STATE_NONE;
  e->direction       = XR_DIR_ABROAD_GB;
  e->species_written = gb_get_species_dex(written);
  e->otid16          = gb_get_otid(written);
  e->dv4[0] = gb_get_dv(written, GB_ATK);
  e->dv4[1] = gb_get_dv(written, GB_DEF);
  e->dv4[2] = gb_get_dv(written, GB_SPE);
  e->dv4[3] = gb_get_dv(written, GB_SPC);
  memcpy(e->otname_written, written->otname, GB_NAME_BYTES);
  memcpy(e->nick_written,   written->nick,   GB_NAME_BYTES);
  e->exp_written = gb_get_exp(written);
  e->written_level = gb_get_level(written);   /* BACKLOG #104 R1 */
  /* BACKLOG #150 S150-6 / D-Q1, design §11.6: the abroad MOVE snapshot, the exact
   * generalisation of written_level above -- what was ACTUALLY written to the GB
   * record, corrections included, so merge_moves never re-reads a correction as an
   * in-game change (G-H9). */
  for (int i = 0; i < 4; i++) e->moves_written[i] = gb_get_move(written, i);
  e->ppup_written = (uint8_t)((gb_get_ppup(written, 0) & 3u) |
                              ((gb_get_ppup(written, 1) & 3u) << 2) |
                              ((gb_get_ppup(written, 2) & 3u) << 4) |
                              ((gb_get_ppup(written, 3) & 3u) << 6));
  e->has_written_moves = 1;
  e->rtc_epoch   = rtc_epoch;
  memcpy(e->original80, original80, 80);
}

/* ---- the file ----------------------------------------------------------------
 * Entry byte layout (GBSC_ENTRY == 128), see gb_sidecar.h for the field table. */
enum {
  E_GEN = 0, E_CLAIMED = 1, E_SPECIES = 2, E_OTID = 4, E_DV4 = 6,
  E_OTNAME = 10, E_NICK = 21, E_EXP = 32, E_RTC = 36, E_ORIG80 = 40,
  E_LEVEL = 120,   /* BACKLOG #104 R1 -- 1 byte of the old 6-byte pad, see gb_sidecar.h */
  E_MOVES = 121, E_PPUP = 125,   /* BACKLOG #150 S150-6 -- the rest of the old pad */
  E_CRC = 126
};

/* Entry flags byte (E_CLAIMED, +1) bit layout -- BACKLOG #150 S150-6, decision D-Q1.
 * See gb_sidecar.h's entry layout comment for the field meanings. */
enum {
  EF_CLAIMED  = 0x01u,           /* b0 */
  EF_STATE_SH = 1, EF_STATE_MASK = 0x03u,       /* b1-b2, shifted */
  EF_KIND     = 0x08u,           /* b3 */
  EF_DIR      = 0x10u,           /* b4 */
  EF_HASMOVES = 0x20u,           /* b5 */
  EF_BANKKEEP = 0x40u,           /* b6 -- BACKLOG #150 S150-11 decision 7 */
  EF_ITEMOUT  = 0x80u            /* b7 -- P470 B477 */
};

static uint8_t ef_compose(uint8_t claimed, uint8_t state, uint8_t kind, uint8_t dir,
                          uint8_t has_moves, uint8_t bank_keep, uint8_t item_out) {
  uint8_t f = 0;
  if (claimed) f |= EF_CLAIMED;
  f |= (uint8_t)((state & EF_STATE_MASK) << EF_STATE_SH);
  if (kind) f |= EF_KIND;
  if (dir) f |= EF_DIR;
  if (has_moves) f |= EF_HASMOVES;
  if (bank_keep) f |= EF_BANKKEEP;
  if (item_out) f |= EF_ITEMOUT;
  return f;
}

int gbsc_init(uint8_t* buf, uint64_t key) {
  if (!buf) return -1;
  memset(buf, 0, GBSC_HEADER);
  memcpy(buf, "PDS1", 4);
  buf[4] = 1;    /* version */
  buf[5] = 0;    /* count   */
  /* bytes 6-7: flags, reserved 0 */
  for (int i = 0; i < 8; i++) buf[8 + i] = (uint8_t)(key >> (8 * i));
  wr16(buf + 16, crc16(buf, 16));
  return GBSC_HEADER;
}

/* #415: the header half of gbsc_count, callable on the first GBSC_HEADER bytes alone (`file_len` is the whole file's
 * size). Reads buf[0..GBSC_HEADER-1] only. gbsc_count calls THIS, so a header-only probe and the full parse can never
 * disagree about magic / version / count / exact length / header crc16. */
bool gbsc_header_ok(const uint8_t* buf, uint32_t file_len) {
  if (!buf || file_len < GBSC_HEADER) return false;
  if (memcmp(buf, "PDS1", 4) != 0) return false;
  if (buf[4] != 1) return false;                        /* version */
  uint8_t count = buf[5];
  if (count > GBSC_MAX_ENTRIES) return false;
  if (file_len != (uint32_t)GBSC_HEADER + (uint32_t)count * GBSC_ENTRY) return false;
  return rd16(buf + 16) == crc16(buf, 16);              /* header crc16 */
}

uint64_t gbsc_header_key(const uint8_t* buf) {
  uint64_t k = 0;
  for (int i = 0; i < 8; i++) k |= (uint64_t)buf[8 + i] << (8 * i);
  return k;
}

int gbsc_count(const uint8_t* buf, uint32_t len) {
  if (!gbsc_header_ok(buf, len)) return -1;
  uint8_t count = buf[5];
  for (uint8_t i = 0; i < count; i++) {
    const uint8_t* e = buf + GBSC_HEADER + (uint32_t)i * GBSC_ENTRY;
    if (rd16(e + E_CRC) != crc16(e, GBSC_ENTRY - 2)) return -1;
  }
  return (int)count;
}

int gbsc_add(uint8_t* buf, uint32_t* len, uint32_t cap, const GbscEntry* e) {
  if (!buf || !len || !e) return -1;
  int count = gbsc_count(buf, *len);
  if (count < 0 || count >= GBSC_MAX_ENTRIES) return -1;
  uint32_t new_len = (uint32_t)GBSC_HEADER + (uint32_t)(count + 1) * GBSC_ENTRY;
  if (new_len > cap) return -1;

  uint8_t* dst = buf + GBSC_HEADER + (uint32_t)count * GBSC_ENTRY;
  memset(dst, 0, GBSC_ENTRY);
  dst[E_GEN] = e->gen;
  dst[E_CLAIMED] = ef_compose(e->claimed, e->state, e->kind, e->direction,
                              e->has_written_moves, e->bank_keep, e->item_out);
  wr16(dst + E_SPECIES, e->species_written);
  wr16(dst + E_OTID, e->otid16);
  memcpy(dst + E_DV4, e->dv4, 4);
  memcpy(dst + E_OTNAME, e->otname_written, GB_NAME_BYTES);
  memcpy(dst + E_NICK, e->nick_written, GB_NAME_BYTES);
  wr32(dst + E_EXP, e->exp_written);
  wr32(dst + E_RTC, e->rtc_epoch);
  memcpy(dst + E_ORIG80, e->original80, 80);
  dst[E_LEVEL] = e->written_level;   /* BACKLOG #104 R1 */
  if (e->has_written_moves) {
    memcpy(dst + E_MOVES, e->moves_written, 4);
    dst[E_PPUP] = e->ppup_written;
  }
  wr16(dst + E_CRC, crc16(dst, GBSC_ENTRY - 2));

  buf[5] = (uint8_t)(count + 1);
  if (e->has_written_moves) {
    uint16_t hf = rd16(buf + 6);
    wr16(buf + 6, hf | GBSC_FLAG_HAS_WRITTEN_MOVES);   /* BACKLOG #150 D-Q2: file-level mirror */
  }
  wr16(buf + 16, crc16(buf, 16));
  *len = new_len;
  return count;
}

bool gbsc_get(const uint8_t* buf, uint32_t len, int idx, GbscEntry* out) {
  int count = gbsc_count(buf, len);
  if (count < 0 || !out || idx < 0 || idx >= count) return false;
  /* BACKLOG #104 R1: written_level's placement (last field, after original80[80])
   * leaves 3 bytes of trailing struct alignment padding this function never wrote
   * a single byte at, since every field above is explicitly assigned rather than
   * memcpy'd whole. Zeroing `out` first (matching gbsc_entry_from()'s own first
   * line) means two independently-built GbscEntry values with identical field
   * content are also identical BYTE FOR BYTE, including padding -- the exact thing
   * host_gen3gb_test.c's own whole-struct memcmp("sidecar entry decodes back
   * exactly") already assumed was true and, before this field added any padding at
   * all, happened to be true by accident. */
  memset(out, 0, sizeof *out);
  const uint8_t* e = buf + GBSC_HEADER + (uint32_t)idx * GBSC_ENTRY;
  out->gen             = e[E_GEN];
  uint8_t flags        = e[E_CLAIMED];
  out->claimed         = (uint8_t)(flags & EF_CLAIMED);
  out->state           = (uint8_t)((flags >> EF_STATE_SH) & EF_STATE_MASK);
  out->kind            = (uint8_t)((flags & EF_KIND) ? 1 : 0);
  out->direction       = (uint8_t)((flags & EF_DIR) ? 1 : 0);
  out->has_written_moves = (uint8_t)((flags & EF_HASMOVES) ? 1 : 0);
  out->bank_keep        = (uint8_t)((flags & EF_BANKKEEP) ? 1 : 0);
  out->item_out         = (uint8_t)((flags & EF_ITEMOUT) ? 1 : 0);
  out->species_written = rd16(e + E_SPECIES);
  out->otid16          = rd16(e + E_OTID);
  memcpy(out->dv4, e + E_DV4, 4);
  memcpy(out->otname_written, e + E_OTNAME, GB_NAME_BYTES);
  memcpy(out->nick_written,   e + E_NICK,   GB_NAME_BYTES);
  out->exp_written = rd32(e + E_EXP);
  out->written_level = e[E_LEVEL];   /* BACKLOG #104 R1 -- 0 on any pre-R1 entry */
  out->rtc_epoch   = rd32(e + E_RTC);
  memcpy(out->original80, e + E_ORIG80, 80);
  if (out->has_written_moves) {
    memcpy(out->moves_written, e + E_MOVES, 4);
    out->ppup_written = e[E_PPUP];
  }
  return true;
}

int gbsc_find(const uint8_t* buf, uint32_t len, const GbEditMon* now, int start,
             bool include_claimed, int want_kind) {
  int count = gbsc_count(buf, len);
  if (count < 0 || !now || start < 0) return -1;
  uint8_t dv4[4] = {
    gb_get_dv(now, GB_ATK), gb_get_dv(now, GB_DEF),
    gb_get_dv(now, GB_SPE), gb_get_dv(now, GB_SPC)
  };
  uint16_t otid = gb_get_otid(now);
  for (int i = start; i < count; i++) {
    const uint8_t* e = buf + GBSC_HEADER + (uint32_t)i * GBSC_ENTRY;
    if (!include_claimed && (e[E_CLAIMED] & EF_CLAIMED)) continue;
    if (want_kind >= 0) {
      uint8_t kind = (uint8_t)((e[E_CLAIMED] & EF_KIND) ? 1 : 0);
      if (kind != (uint8_t)want_kind) continue;
    }
    if (e[E_GEN] != now->gen) continue;
    if (rd16(e + E_OTID) != otid) continue;
    if (memcmp(e + E_DV4, dv4, 4) != 0) continue;
    if (memcmp(e + E_OTNAME, now->otname, GB_NAME_BYTES) != 0) continue;
    return i;                 /* species deliberately not compared -- see gb_sidecar.h */
  }
  return -1;
}

/* BACKLOG #150 S150-6, §11.6: DOWN's replace-not-append lookup. */
int gbsc_find_by_key(const uint8_t* buf, uint32_t len, const uint8_t id8[8]) {
  int count = gbsc_count(buf, len);
  if (count < 0 || !id8) return -1;
  for (int i = 0; i < count; i++) {
    const uint8_t* e = buf + GBSC_HEADER + (uint32_t)i * GBSC_ENTRY;
    if (memcmp(e + E_ORIG80, id8, 8) == 0) return i;
  }
  return -1;
}

/* BACKLOG #150 S150-6, §11.6: refuses eviction only when the file is not already
 * full, or when it is full and the OLDEST (index 0 -- gbsc_add appends, gbsc_remove
 * compacts) entry is itself XR_STATE_PENDING. */
int gbsc_evict_oldest(uint8_t* buf, uint32_t* len) {
  if (!buf || !len) return -1;
  int count = gbsc_count(buf, *len);
  if (count != GBSC_MAX_ENTRIES) return -1;
  const uint8_t* e0 = buf + GBSC_HEADER;
  uint8_t state0 = (uint8_t)((e0[E_CLAIMED] >> EF_STATE_SH) & EF_STATE_MASK);
  if (state0 == XR_STATE_PENDING) return -1;
  return gbsc_remove(buf, len, 0);
}

/* S5-C Part B2. */
int gbsc_set_claimed(uint8_t* buf, uint32_t len, int idx, bool claimed) {
  int count = gbsc_count(buf, len);
  if (count < 0 || idx < 0 || idx >= count) return -1;
  uint8_t* e = buf + GBSC_HEADER + (uint32_t)idx * GBSC_ENTRY;
  if (claimed) e[E_CLAIMED] |= EF_CLAIMED;
  else         e[E_CLAIMED] &= (uint8_t)~EF_CLAIMED;   /* bit 0 ONLY -- preserve kind/state/direction/b5 */
  wr16(e + E_CRC, crc16(e, GBSC_ENTRY - 2));
  return 0;
}

/* BACKLOG #150 S150-11 decision 10. */
int gbsc_set_state(uint8_t* buf, uint32_t len, int idx, uint8_t state) {
  int count = gbsc_count(buf, len);
  if (count < 0 || idx < 0 || idx >= count || state > EF_STATE_MASK) return -1;
  uint8_t* e = buf + GBSC_HEADER + (uint32_t)idx * GBSC_ENTRY;
  e[E_CLAIMED] = (uint8_t)((e[E_CLAIMED] & (uint8_t)~(EF_STATE_MASK << EF_STATE_SH)) |
                           (uint8_t)((state & EF_STATE_MASK) << EF_STATE_SH));
  wr16(e + E_CRC, crc16(e, GBSC_ENTRY - 2));
  return 0;
}

/* BACKLOG #150 S150-11 decision 7/10. */
int gbsc_set_bank_keep(uint8_t* buf, uint32_t len, int idx, bool keep) {
  int count = gbsc_count(buf, len);
  if (count < 0 || idx < 0 || idx >= count) return -1;
  uint8_t* e = buf + GBSC_HEADER + (uint32_t)idx * GBSC_ENTRY;
  if (keep) e[E_CLAIMED] |= EF_BANKKEEP;
  else      e[E_CLAIMED] &= (uint8_t)~EF_BANKKEEP;   /* bit 6 ONLY */
  wr16(e + E_CRC, crc16(e, GBSC_ENTRY - 2));
  return 0;
}

/* P470 B477 -- same shape as gbsc_set_bank_keep, bit b7 only. */
int gbsc_set_item_out(uint8_t* buf, uint32_t len, int idx, bool out) {
  int count = gbsc_count(buf, len);
  if (count < 0 || idx < 0 || idx >= count) return -1;
  uint8_t* e = buf + GBSC_HEADER + (uint32_t)idx * GBSC_ENTRY;
  if (out) e[E_CLAIMED] |= EF_ITEMOUT;
  else     e[E_CLAIMED] &= (uint8_t)~EF_ITEMOUT;   /* bit 7 ONLY */
  wr16(e + E_CRC, crc16(e, GBSC_ENTRY - 2));
  return 0;
}

/* BACKLOG #150 S150-11 decision 10 -- the gbsc_flags_get "absent == 0" convention. */
uint64_t gbsc_file_key(const uint8_t* buf, uint32_t len) {
  if (gbsc_count(buf, len) < 0) return 0;
  return gbsc_header_key(buf);
}

/* BACKLOG #384: a re-key moves the file to its new NAME, and the header key (bytes 8..15) must follow it --
 * the TRANSFERS screen matches rows by the header key. Entries are untouched (their crc16s do not cover the
 * header); only the header crc16 is rewritten. */
int gbsc_set_file_key(uint8_t* buf, uint32_t len, uint64_t key) {
  if (!buf || gbsc_count(buf, len) < 0) return -1;
  for (int i = 0; i < 8; i++) buf[8 + i] = (uint8_t)(key >> (8 * i));
  wr16(buf + 16, crc16(buf, 16));
  return 0;
}

/* "<anything>/<16 hex digits>.pds" -> key. Inverse of gbsc_path's name; false on any other shape. */
bool gbsc_key_from_path(const char* path, uint64_t* key) {
  if (!path || !key) return false;
  size_t n = strlen(path);
  if (n < 20) return false;
  const char* e = path + n - 4;
  if (e[0] != '.' || (e[1] | 32) != 'p' || (e[2] | 32) != 'd' || (e[3] | 32) != 's') return false;
  if (n > 20 && path[n - 21] != '/') return false;
  uint64_t k = 0;
  for (int i = 0; i < 16; i++) {
    char c = path[n - 20 + i];
    uint8_t v;
    if (c >= '0' && c <= '9') v = (uint8_t)(c - '0');
    else if (c >= 'A' && c <= 'F') v = (uint8_t)(c - 'A' + 10);
    else if (c >= 'a' && c <= 'f') v = (uint8_t)(c - 'a' + 10);
    else return false;
    k = (k << 4) | v;
  }
  *key = k;
  return true;
}

uint16_t gbsc_flags_get(const uint8_t* buf, uint32_t len) {
  if (gbsc_count(buf, len) < 0) return 0;
  return rd16(buf + 6);
}

int gbsc_flags_set(uint8_t* buf, uint32_t len, uint16_t flags) {
  if (gbsc_count(buf, len) < 0) return -1;
  wr16(buf + 6, flags);
  wr16(buf + 16, crc16(buf, 16));
  return 0;
}

int gbsc_remove(uint8_t* buf, uint32_t* len, int idx) {
  if (!buf || !len) return -1;
  int count = gbsc_count(buf, *len);
  if (count < 0 || idx < 0 || idx >= count) return -1;

  uint8_t* dst = buf + GBSC_HEADER + (uint32_t)idx * GBSC_ENTRY;
  uint32_t tail_bytes = (uint32_t)(count - idx - 1) * GBSC_ENTRY;
  if (tail_bytes) memmove(dst, dst + GBSC_ENTRY, tail_bytes);
  memset(buf + GBSC_HEADER + (uint32_t)(count - 1) * GBSC_ENTRY, 0, GBSC_ENTRY);

  buf[5] = (uint8_t)(count - 1);
  wr16(buf + 16, crc16(buf, 16));
  *len = (uint32_t)GBSC_HEADER + (uint32_t)(count - 1) * GBSC_ENTRY;
  return 0;
}

/* ---- the merge UP, one stage per helper ---------------------------------------
 * docs/GEN3-TO-GB-SIDECAR-DESIGN.md section 4. Species mapping: National Dex and the
 * Gen-3 INTERNAL index are the same number for 1..251 (gen12_convert.c:304-307), and
 * every species a Game Boy record can hold is in that range, so em_set_species() takes
 * gb_get_species_dex()'s result directly -- no lookup table on this side either.
 *
 * `orig`/`have_orig`: the ORIGINAL Gen-3 record decoded once by the caller
 * (gbsc_merge_up below), with pk_resolve() already run so `orig->level` is its true
 * level even though it was stored as a box-shaped (is_party=false) record — pk_resolve
 * computes level from EXP+growth-rate for exactly that case (gen3_box.c). Every helper
 * takes `have_orig` rather than re-checking a NULL, because a failed decode is not
 * this function's problem to solve twice. */

static void merge_species_and_level(EditMon* em, const GbscEntry* e, const GbEditMon* now,
                                    const PkMon* orig, bool have_orig,
                                    bool apply_species, bool apply_level,
                                    GbscMergeReport* rep) {
  uint16_t dex_now = gb_get_species_dex(now);
  if (dex_now != 0 && dex_now != e->species_written) {
    rep->evolved = true;                                  /* report is mask-independent */
    if (apply_species) em_set_species(em, dex_now);
  }

  /* Gated on LEVEL, not EXP: Gen 2 shows a player only the level, and em_set_level()
   * writes the EXP FLOOR for that level under the (possibly new) species' growth
   * rate. Gating on "does EXP differ from exp_written" instead — an earlier revision
   * of this function did exactly that — meant ANY exp gain on the Game Boy without a
   * level-up (which happens on every single battle) called em_set_level() and reset
   * the Gen-3 mon's careful within-level EXP progress down to that level's floor:
   * measured on the real corpus, 101 of 314 accepted Gen-2 conversions would have
   * lost EXP this way, the worst by 14,454 points. There is no way to reflect a
   * Game-Boy-side EXP gain that has not produced a level-up: Gen 2 does not expose
   * it, and there is nothing else to write. So a same-level EXP change on the Game
   * Boy is simply not applied — the Gen-3 side keeps its own precise EXP — and only
   * an actual level change (the one thing the player can see and this merge can
   * therefore know really happened) moves it.
   *
   * BACKLOG #104 R1: the baseline this compares against is `e->written_level`, NOT
   * `orig->level`, whenever written_level is present (nonzero). Without this, a MAKE
   * LEGAL correction (which raises the level ACTUALLY WRITTEN to the Game Boy record,
   * while the ORIGINAL Gen-3 record it can still restore is deliberately left at its
   * true, uncorrected level — docs/TRANSFER-ROUNDTRIP-DESIGN.md section 3c, "the
   * ledger is written from KEEP AS IS's candidate, ALWAYS") would be indistinguishable
   * from a genuine in-game level-up the moment the mon merges back up with no further
   * Game-Boy-side edit: `now` (the corrected write) would differ from `orig->level`
   * (the true original) and this function would fold the correction into the merged
   * Gen-3 record instead of restoring the true original byte for byte. written_level
   * is what was ACTUALLY written (gbsc_entry_from() reads it off the same `written`
   * object species_written/exp_written already come from, so it already reflects a
   * MAKE LEGAL correction if one was applied before the write) — comparing against it
   * means "no further change since the write" reads as level_changed == false, and
   * the original 80 bytes come back untouched. written_level == 0 is a entry-format
   * sentinel (no Game Boy Pokemon is ever level 0): every entry gbsc_add() wrote
   * before this field existed has that byte at its old pad value, 0, so those entries
   * fall back to the exact pre-R1 comparison against `orig->level` — unchanged
   * behaviour for every sidecar file already on a user's card. */
  uint8_t level_now = gb_get_level(now);
  uint8_t baseline = e->written_level;
  bool have_baseline = (baseline >= 1 && baseline <= 100);   /* out of range == pre-R1 or garbage:
                                                             * fall back, never manufacture a level change (r1 review D2) */
  if (!have_baseline && have_orig) { baseline = (uint8_t)orig->level; have_baseline = true; }
  if (have_baseline && level_now != baseline) {
    rep->level_changed = true;                            /* report is mask-independent */
    rep->level_from = baseline;
    rep->level_to = level_now;
    if (apply_level) em_set_level(em, level_now);
  }
}

/* Move ids agree 1:1 across Gen 1/2/3 for every id a Game Boy can hold (gb_editor.h:
 * "Gen-1/2 move ids ARE the Gen-3 ids for 1..251"). The baseline this compares the
 * CURRENT Game Boy moves against is, whenever the entry carries one (has_written_moves,
 * BACKLOG #150 S150-6 G-H9), `e->moves_written`/`e->ppup_written` -- the moves ACTUALLY
 * written to the Game Boy record at transfer time, which already reflects any
 * MAKE-LEGAL move swap applied before the write, exactly the written_level precedent
 * merge_species_and_level() above follows. Only a pre-#150 entry (has_written_moves
 * clear) falls back to decoding `original80` -- today's exact, pre-#150 behaviour. */
static void merge_moves(EditMon* em, const GbEditMon* now, const GbscEntry* e,
                        const PkMon* orig, bool have_orig, bool apply,
                        GbscMergeReport* rep) {
  bool have_baseline = e->has_written_moves || have_orig;
  if (!have_baseline) return;
  bool differ = false;
  for (int i = 0; i < 4; i++) {
    uint8_t base_mv, base_up;
    if (e->has_written_moves) {
      base_mv = e->moves_written[i];
      base_up = (uint8_t)((e->ppup_written >> (i * 2)) & 0x3u);
    } else {
      base_mv = (orig->moves[i] > 255u) ? 0 : (uint8_t)orig->moves[i];
      base_up = (uint8_t)((orig->ppBonuses >> (i * 2)) & 0x3u);
    }
    if (gb_get_move(now, i) != base_mv || gb_get_ppup(now, i) != base_up) {
      differ = true;
      break;
    }
  }
  if (!differ) return;
  rep->moves_changed = true;                              /* report is mask-independent */
  if (!apply) return;

  /* BACKLOG #150 S150-10, decision 9 (G-H8/G-H9): PER SLOT, not all four. Only a slot
   * whose move id or PP-Ups differs from its own baseline is written into the Gen-3
   * record -- every other slot keeps the ORIGINAL's move, PP and PP-Ups untouched.
   * Before this fix, `differ` (any slot differing) triggered an all-four overwrite
   * from `now`: a MAKE-LEGAL fill applied to slot 2 would get written into the Gen-3
   * record the moment the player changed slot 0 in-game, silently discarding the
   * original's slot-2 move (Rock Tomb, say) even though slot 2 was never touched
   * abroad -- "distinguishes moves the user changed abroad from moves that were only
   * re-encoded" is the property this loop restores.
   * Moves first: em_set_move resets PP/PP-Ups for the slot, so setting PP Ups (and
   * then current PP) has to follow it, not precede it -- and neither for an emptied
   * slot (cur_mv == 0), same rule set_moves() in gen3_to_gb.c follows. */
  for (int i = 0; i < 4; i++) {
    uint8_t base_mv, base_up;
    if (e->has_written_moves) {
      base_mv = e->moves_written[i];
      base_up = (uint8_t)((e->ppup_written >> (i * 2)) & 0x3u);
    } else {
      base_mv = (orig->moves[i] > 255u) ? 0 : (uint8_t)orig->moves[i];
      base_up = (uint8_t)((orig->ppBonuses >> (i * 2)) & 0x3u);
    }
    uint8_t cur_mv = gb_get_move(now, i), cur_up = gb_get_ppup(now, i);
    if (cur_mv == base_mv && cur_up == base_up) continue;   /* unchanged slot: keep the original */
    em_set_move(em, i, cur_mv);
    if (cur_mv) {
      em_set_ppups(em, i, cur_up);
      em_set_pp(em, i, gb_get_pp(now, i));
    }
    rep->moves_changed = true;
  }
  /* BACKLOG #150 S150-10, decision (orchestrator, review D3): this loop never packs.
   * A slot the player emptied abroad (cur_mv == 0, a changed slot) is written EMPTY
   * into the Gen-3 record even when a LATER slot the player never touched still
   * holds a kept-or-filled move -- the merged record can therefore carry a mid-list
   * hole in front of a real move. This is deliberate, not an oversight: original
   * wins where the user changed nothing (a slot merge_moves did not touch keeps the
   * ORIGINAL's move exactly, packed or not, wherever it already sat), and Gen 3
   * itself tolerates a MOVE_NONE hole mid-list -- pokemon_summary_screen.c's own
   * move list simply skips a zero id, and the next level-up (or move-relearner) fills
   * the hole the normal way any Gen-3 mon with fewer than four moves already does.
   * Packing here would mean relocating a move the player never touched to a new slot
   * index, which is its own small lie about "the original, restored" -- decision 4's
   * pack on the DOWN direction (source/gb_moves_legal.c's g3gb_moves_pack) exists for
   * a DIFFERENT reason (the Game Boy's own move-list walker stops at the first zero,
   * so a hole there hides a real move in-game); nothing forces the same rule on the
   * way back up. */
}

/* The Gen-3 charset can only spell ASCII PLUS the 8 non-ASCII glyphs
 * gen3_utf8_storable() owns (e-acute, the 6 umlauts, x -- BACKLOG #224), so a
 * decoded Game Boy PLAIN-ASCII byte is refused here for ANY of two reasons: it
 * needed a "{XX}" escape (a byte with no text spelling at all -- gb_edit.h
 * NAMES); or it is one of the three ASCII glyphs with no Gen-3 code point ([, ],
 * and $ which maps to FF the string terminator -- '(' ')' ':' ';' '&' got real
 * code points in BACKLOG #183 and are fine). Non-ASCII bytes (>= 0x80) are NOT
 * decided here at all -- merge_nickname's own loop below walks those by UTF-8
 * SEQUENCE, through gen3_utf8_storable(), never by lone byte (a lone byte from
 * inside a 2-byte sequence is never >= 0x80 on its own -- \xC3 is, but the second
 * byte generally is too, so this function is simply never called on a
 * continuation byte at all). Keep the sidecar's own nickname untouched rather
 * than silently substitute a space for a character the player actually typed. */
static bool gb_nick_char_ok_for_gen3(unsigned char c) {
  if (c == '{') return false;
  switch (c) {
    /* BACKLOG #183 gave gen3_encode_char real code points for ( ) : ; & (charmap
     * 5C/5D/F0/36/2D), so only these three are still unrepresentable: '[' and ']'
     * have no Gen-3 code point at all, and '$' maps to FF, the string terminator. */
    case '[': case ']': case '$':
      return false;
    default:
      return true;
  }
}

/* BACKLOG #224 (gb_nick_char_ok_for_gen3's old body): a byte >= 0x80 used to be an
 * automatic refusal, which blocked the SAME 8 non-ASCII glyphs BACKLOG #216b/#224
 * taught Gen 3 to store exactly (e-acute, the 6 umlauts, x -- gen3_utf8_storable(),
 * gen3_edit.c/.h, routed through the SAME table gen3_encode_char's own 2-byte
 * accents live in). Walk `text` by UTF-8 sequence, not by byte: plain ASCII goes
 * through gb_nick_char_ok_for_gen3 unchanged; a lead byte (>= 0x80) is checked
 * against gen3_utf8_storable -- storable advances past the whole sequence,
 * anything else (the gender signs, or a byte gen3_utf8_storable does not
 * recognise) refuses, the same conservative posture as '[' ']' '$'. */
static bool gb_nick_text_ok_for_gen3(const char* text, int n) {
  for (int i = 0; i < n; ) {
    unsigned char c = (unsigned char)text[i];
    if (c < 0x80u) {
      if (!gb_nick_char_ok_for_gen3(c)) return false;
      i++;
      continue;
    }
    int adv = 0;
    if (!gen3_utf8_storable(&text[i], &adv) || adv <= 0) return false;  /* adv > 0 keeps this walk provably bounded */
    i += adv;
  }
  return true;
}

static void merge_nickname(EditMon* em, const GbscEntry* e, const GbEditMon* now,
                           bool apply, GbscMergeReport* rep) {
  if (memcmp(now->nick, e->nick_written, GB_NAME_BYTES) == 0) return;

  char text[GB_TEXT_MAX];
  int n = gb_name_decode(now->gen, text, (int)sizeof text, now->nick, GB_NAME_BYTES);
  if (!gb_nick_text_ok_for_gen3(text, n)) {
    rep->rename_refused = true;
  } else {
    rep->renamed = true;                                  /* report is mask-independent */
    if (apply) em_set_nickname(em, text);
  }
}

/* Rebuild the Gen-3 record: start from `e->original80` (so PID, nature, ability,
 * shininess, gender, met data, ball, ribbons, contest, markings, secret ID and EVs
 * all come back exactly), then fold in what changed on the Game Boy between the
 * conversion and now. See gb_sidecar.h for the full contract. */
/* BACKLOG #150 S150-9 decision 1: `accept` (the XR_ACCEPT_* bits, source/xfer_rec.h --
 * not included here on purpose, see that header's own circular-include note) gates
 * which fields the walk APPLIES; `rep` is filled identically no matter what `accept`
 * is. `gbsc_merge_up` is the ACCEPT_ALL wrapper every existing caller and test keeps
 * using unchanged. */
bool gbsc_merge_up_sel(const GbscEntry* e, const GbEditMon* now, uint8_t accept,
                       uint8_t out80[80], GbscMergeReport* rep) {
  GbscMergeReport local;
  if (!rep) rep = &local;
  memset(rep, 0, sizeof *rep);
  if (!e || !now || !out80) return false;
  /* G-F4/G-H6: belt (the braces are app_paste_gb_commit's independent
   * !bc_is_native(merged) assert before the clipboard memcpy, source/pdna_main.c).
   * A native cell (S150-1's bc_pack output, kind byte absent on pre-#150 entries so
   * this check cannot rely on e->kind alone) must never reach gen3_edit_load below --
   * that would decrypt it with key = magic XOR ident32 and re-encrypt the wreckage
   * into the real save via the clipboard path. */
  if (bc_is_native(e->original80)) return false;
  if (e->gen != now->gen) return false;

  EditMon em;
  gen3_edit_load(e->original80, false, &em);
  /* P470 B477: item_out = the held item went into the Game Boy bag at paste settle (and the lift took it
   * back if it was still there), so the restored mon must not carry it a second time. item_out is NOT
   * set by the B468 PRESENT settle nor the lift's PENDING settle (a mon whose paste never settled): there
   * the item can come back twice -- a duplicate, never a loss. */
  if (e->item_out) em_set_item(&em, 0);

  PkMon orig;
  bool have_orig = pk_decode_mon(e->original80, false, &orig);
  if (have_orig) pk_resolve(&orig);

  /* XR_ACCEPT_SPECIES = 0x08, XR_ACCEPT_LEVEL = 0x01, XR_ACCEPT_MOVES = 0x02,
   * XR_ACCEPT_NICK = 0x04 (source/xfer_rec.h) -- literal bits, not the macro, to
   * avoid the circular include. */
  merge_species_and_level(&em, e, now, &orig, have_orig,
                          (accept & 0x08u) != 0, (accept & 0x01u) != 0, rep);
  merge_moves(&em, now, e, &orig, have_orig, (accept & 0x02u) != 0, rep);
  merge_nickname(&em, e, now, (accept & 0x04u) != 0, rep);

  /* DVs are deliberately NOT re-checked here. dv4 is part of the sidecar's own
   * fingerprint (gbsc_key/gbsc_find), so a DV edit on the Game Boy already changes
   * what gbsc_find() looks for -- by the time a caller reaches this function through
   * the supported find-then-merge path, `now`'s DVs and `e->dv4` cannot disagree. A
   * caller that bypasses gbsc_find and hands over a mismatched entry gets the
   * sidecar's ORIGINAL IVs, unedited: there is no "which side wins" question to
   * answer, because in the supported flow the question cannot arise. See
   * gb_sidecar.h's GbscMergeReport comment and design doc section 4: a DV edit on
   * the Game Boy orphans that Pokemon's sidecar on purpose (S5-B's UI must warn
   * before letting a DV edit happen on a mon that still has one). */

  if (now->gen == GB_GEN2) {
    em_set_friendship(&em, gb_get_friendship(now));      /* same 0..255 scale, always */
    /* P471 B2-1: the Game Boy record is the truth for a Gen-2 mon's item (case A, KEEP): it returns holding the
     * Gen-3 id the Game Boy item maps to, 0 when the player took it off in Gold. Never the item out of original80.
     * item_taken_off = the ledger's original held an item that is no longer on the Game Boy record (a legacy
     * item_out entry moved the item to the bag on purpose, so it is not a "taken off" note). */
    uint16_t held = item_g2_to_g3(gb_get_held_item(now));
    /* An original item with no Gen-2 counterpart never lived on the Game Boy record (the ladder cannot KEEP it), so the
     * Game Boy record says nothing about it: the ledger's own item stays (an older paste; a new paste cleared it at the dest). */
    const bool never_on_gb = have_orig && orig.heldItem != 0 && item_g3_to_g2(orig.heldItem) == 0;
    /* P471 BFIX-A F1: a Game Boy item the return cannot carry (no Gen-3 counterpart, or the original's own item stays)
     * would be dropped with the native cell: flag it so the callers REFUSE instead of losing it silently. */
    if (gb_get_held_item(now) != 0 && (never_on_gb || held == 0)) rep->gb_item_lost = true;
    if (!never_on_gb) {
      em_set_item(&em, held);
      if (have_orig && orig.heldItem != 0 && held == 0 && !e->item_out) rep->item_taken_off = true;
    }
  }

  gen3_edit_commit(&em, out80);
  return true;
}

void gbsc_orig_for_dest(uint8_t orig80[80], uint8_t dest) {
  if (orig80 == NULL || dest == ITEMDST_KEEP) return;
  (void)g3_rec_set_held_item(orig80, 0);   /* false = an undecodable record: nothing to clear, left untouched */
}

bool gbsc_merge_up(const GbscEntry* e, const GbEditMon* now, uint8_t out80[80],
                   GbscMergeReport* rep) {
  return gbsc_merge_up_sel(e, now, 0x0Fu /* XR_ACCEPT_ALL, source/xfer_rec.h */,
                           out80, rep);
}
