#include "gen3_clip.h"
#include "gen3_edit.h"     /* gen3_edit_load/commit, em_set_party_flag */
#include "gen3_mon.h"      /* pk_decode_mon (validation) */
#include "gen3_box.h"      /* G3_IN_BOX */
#include <string.h>

#define BOX_MON   80
#define PARTY_MON 100
#define PC_OFF_BOXES 0x0004
#define PARTY_MAX 6

/* live-party offsets within SaveBlock1 (FRLG moved the block to the start). */
static uint16_t party_count_off(bool frlg) { return frlg ? 0x0034 : 0x0234; }
static uint16_t party_data_off(bool frlg)  { return frlg ? 0x0038 : 0x0238; }

void clip_copy_from(ClipMon* c, const uint8_t* rec, bool is_party) {
  memset(c, 0, sizeof(*c));
  memcpy(c->rec, rec, is_party ? PARTY_MON : BOX_MON);
  c->is_party = is_party;
  c->occupied = true;
}

bool clip_to_record(const ClipMon* c, bool dst_is_party, uint8_t out[100]) {
  if (!c->occupied) return false;
  if (!dst_is_party) { memcpy(out, c->rec, BOX_MON); return true; }   /* any -> box: first 80 */
  if (c->is_party)   { memcpy(out, c->rec, PARTY_MON); return true; } /* party -> party: exact */
  EditMon e;                                                          /* box -> party: derive stats */
  gen3_edit_load(c->rec, false, &e);
  em_set_party_flag(&e, true);
  gen3_edit_commit(&e, out);
  return true;
}

bool pk3_validate(const uint8_t rec80[80]) {
  PkMon m;
  if (!pk_decode_mon(rec80, false, &m)) return false;   /* empty slot */
  if (m.isBadEgg) return false;                          /* checksum failed */
  return m.species >= 1 && m.species <= 411;
}

bool g3_cell_writable(const uint8_t rec80[80]) {
  if (!rec80) return false;
  for (int i = 0; i < 80; i++)
    if (rec80[i] != 0) return false;
  return true;
}

/* The decode (a PkMon on the frame) stays out of every caller's frame. */
static G3CellClass __attribute__((noinline)) cell_class_decoded(const uint8_t* rec80) {
  PkMon m;
  bool occupied = pk_decode_mon(rec80, false, &m);
  if (m.isBadEgg) return G3C_BAD;      /* flags bit0 or a failed checksum */
  if (!occupied) return G3C_DMG;       /* checksum ok, species 0, not an egg, yet not all zero */
  return G3C_MON;
}

G3CellClass g3_cell_class(const uint8_t rec80[80]) {
  if (!rec80 || g3_cell_writable(rec80)) return G3C_FREE;
  return cell_class_decoded(rec80);
}

bool g3_item_is_mail(uint16_t item) {
  return item >= G3_ITEM_MAIL_LO && item <= G3_ITEM_MAIL_HI;
}

/* ---- box slots ---- */
uint8_t* pk_box_slot(uint8_t* pc, int box, int slot) {
  return pc + PC_OFF_BOXES + ((uint32_t)(box * G3_IN_BOX + slot)) * BOX_MON;
}
void clip_clear_box_slot(uint8_t* pc, int box, int slot) {
  memset(pk_box_slot(pc, box, slot), 0, BOX_MON);
}

/* ---- party (count-tracked, gap-free) ---- */
int party_count(const uint8_t* sb1, bool frlg) {
  return sb1[party_count_off(frlg)];
}
uint8_t* pk_party_slot(uint8_t* sb1, bool frlg, int idx) {
  return sb1 + party_data_off(frlg) + (uint32_t)idx * PARTY_MON;
}
bool party_append(uint8_t* sb1, bool frlg, const uint8_t rec100[100]) {
  int n = party_count(sb1, frlg);
  if (n >= PARTY_MAX) return false;
  memcpy(pk_party_slot(sb1, frlg, n), rec100, PARTY_MON);
  sb1[party_count_off(frlg)] = (uint8_t)(n + 1);
  return true;
}
void party_release(uint8_t* sb1, bool frlg, int idx) {
  int n = party_count(sb1, frlg);
  if (idx < 0 || idx >= n) return;
  for (int i = idx; i < n - 1; i++)                      /* shift the rest down to stay gap-free */
    memcpy(pk_party_slot(sb1, frlg, i), pk_party_slot(sb1, frlg, i + 1), PARTY_MON);
  memset(pk_party_slot(sb1, frlg, n - 1), 0, PARTY_MON); /* clear the now-vacant last slot */
  sb1[party_count_off(frlg)] = (uint8_t)(n - 1);
}

/* ---- P460 #4260: restore a declined party deposit to its index (see gen3_clip.h) ---- */
bool party_insert_at(uint8_t* sb1, bool frlg, int idx, const uint8_t rec100[100]) {
  if (!sb1 || !rec100) return false;
  int n = party_count(sb1, frlg);
  if (n < 0 || n >= PARTY_MAX || idx < 0 || idx > n) return false;
  for (int i = n; i > idx; i--)                          /* open a hole at idx, last slot first */
    memcpy(pk_party_slot(sb1, frlg, i), pk_party_slot(sb1, frlg, i - 1), PARTY_MON);
  memcpy(pk_party_slot(sb1, frlg, idx), rec100, PARTY_MON);
  sb1[party_count_off(frlg)] = (uint8_t)(n + 1);
  return true;
}

bool party_dep_exact(const uint8_t* cell80, const uint8_t* expect80) {
  if (!cell80 || !expect80) return false;
  return memcmp(cell80, expect80, BOX_MON) == 0;
}

PduOutcome party_dep_undo_apply(uint8_t* sb1, bool frlg, uint8_t* cell80, bool exact, int idx,
                                const uint8_t rec100[100]) {
  if (!sb1 || !cell80 || !rec100) return PDU_LEFT;
  PduOutcome out = PDU_LEFT;
  if (exact && party_insert_at(sb1, frlg, idx, rec100)) out = PDU_EXACT;
  else if (party_append(sb1, frlg, rec100))             out = PDU_APPENDED;
  if (out != PDU_LEFT) memset(cell80, 0, BOX_MON);       /* never destroy: only a placed mon frees its cell */
  return out;
}
