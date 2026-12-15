/* B512-L2: see gen3_savscan.h. Offsets are documented reverse engineering numbers from gen3_save.h / gen3_mon.c / gen3_box.h. */
#include <string.h>
#include "gen3_savscan.h"
#include "gen3_save.h"
#include "gen3_mon.h"

#define SS_REC       80u
#define SS_MAX_REC   420u     /* 14 boxes x 30 */
#define SS_PC_BASE   4u       /* currentBox u32 */

static uint16_t ss_le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t ss_le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void ss_footer(const uint8_t foot12[12], SsFoot* out) {
  if (foot12 == NULL || out == NULL) return;
  out->id = ss_le16(foot12);
  out->sum = ss_le16(foot12 + 2);
  out->sig_ok = ss_le32(foot12 + 4) == G3_SIGNATURE;
  out->counter = ss_le32(foot12 + 8);
}

/* Slot counter = the first signed sector's; returns false when no sector is signed. */
static bool ss_slot_counter(const SsFoot f[14], uint32_t* counter) {
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    if (f[s].sig_ok) { *counter = f[s].counter; return true; }
  }
  return false;
}

/* gen3_slot_consistent: 14 signed sectors, ids 0..13 once each, equal counters. */
static bool ss_coherent(const SsFoot f[14]) {
  uint32_t seen = 0;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    if (!f[s].sig_ok || f[s].id >= G3_SECTORS_PER_SLOT || (seen & (1u << f[s].id))) return false;
    seen |= 1u << f[s].id;
    if (f[s].counter != f[0].counter) return false;
  }
  return seen == (1u << G3_SECTORS_PER_SLOT) - 1u;
}

int ss_pick_slot(const SsFoot f[2][14]) {
  uint32_t c[2] = {0, 0};
  bool v[2];
  if (f == NULL) return -1;
  v[0] = ss_slot_counter(f[0], &c[0]);
  v[1] = ss_slot_counter(f[1], &c[1]);
  if (!v[0] && !v[1]) return -1;
  int slot = v[0] && v[1] ? (c[1] > c[0] ? 1 : 0) : (v[0] ? 0 : 1);
  if (v[0] && v[1]) {
    bool bad0 = !ss_coherent(f[0]), bad1 = !ss_coherent(f[1]);
    if (bad0 != bad1) slot = bad0 ? 1 : 0;
  }
  return slot;
}

int ss_phys_of(const SsFoot f[14], int id) {
  if (f == NULL || id < 0 || id >= G3_SECTORS_PER_SLOT) return -1;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    if (f[s].id == (uint16_t)id) return s;
  }
  return -1;
}

bool ss_section_ok(const uint8_t* sec) {
  if (sec == NULL) return false;
  uint16_t id = ss_le16(sec + G3_OFF_ID);
  if (ss_le32(sec + G3_OFF_SIGNATURE) != G3_SIGNATURE) return false;
  uint16_t size;
  if ((id >= 1 && id <= 3) || (id >= 5 && id <= 12)) size = G3_SECTOR_DATA_SIZE;
  else if (id == 13) size = 2000;
  else return false;
  return gen3_checksum(sec, size) == ss_le16(sec + G3_OFF_CHECKSUM);
}

int ss_party(const uint8_t* sec1, const uint8_t* rec[6]) {
  if (sec1 == NULL || rec == NULL) return 0;
  bool frlg = pk_party_is_frlg(sec1, NULL);
  uint32_t count_off = frlg ? 0x34u : 0x234u, party_off = frlg ? 0x38u : 0x238u;
  uint8_t n = sec1[count_off];
  if (n == 0 || n > 6) return 0;
  for (uint8_t i = 0; i < n; i++) rec[i] = sec1 + party_off + (uint32_t)i * 100u;
  return n;
}

void ss_pc_begin(SsPcCursor* c) {
  if (c == NULL) return;
  memset(c, 0, sizeof *c);
  c->sid = 4;
}

bool ss_pc_section(SsPcCursor* c, int sid, const uint8_t* data) {
  if (c == NULL || data == NULL || sid != c->sid + 1 || sid > 13) return false;
  if (c->data != NULL) {                       /* keep the unread tail (< 80 B) for the join */
    uint32_t rem = G3_SECTOR_DATA_SIZE - c->pos;
    if (rem >= SS_REC) rem = 0;                /* only reached once idx hit the cap; nothing to stitch */
    if (rem > 0) memcpy(c->carry, c->data + c->pos, rem);
    c->have = (uint16_t)rem;
    c->pos = 0;
  } else {
    c->pos = SS_PC_BASE;
  }
  c->data = data;
  c->sid = (int16_t)sid;
  return true;
}

const uint8_t* ss_pc_next(SsPcCursor* c, int* idx) {
  if (c == NULL || idx == NULL || c->data == NULL || c->idx >= SS_MAX_REC) return NULL;
  if (c->have > 0) {                           /* stitch the record that crossed the join */
    uint32_t need = SS_REC - c->have;
    memcpy(c->carry + c->have, c->data + c->pos, need);
    c->pos += need;
    c->have = 0;
    *idx = c->idx++;
    return c->carry;
  }
  if (G3_SECTOR_DATA_SIZE - c->pos < SS_REC) return NULL;
  const uint8_t* r = c->data + c->pos;
  c->pos += SS_REC;
  *idx = c->idx++;
  return r;
}
