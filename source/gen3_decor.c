/* Decorations pure core (P471 G1). Offsets are SaveBlock1 numbers (reference only, no code copied). */
#include <string.h>
#include "gen3_decor.h"
#include "gen3_save.h"
#include "gen3_sbplace.h"

#define SB_OWN_DECOR_OFF  0x12   /* in the base record: decorations[16] */
#define SB_OWN_POS_OFF    0x22   /* decorationPositions[16]             */

/* gDecorations[id].category for ids 1..120 (the table has 121 entries; entry 0 is "none").
 * [C] pokeemerald gDecorations (data/decoration) category field and DECORCAT_* order
 * (DESK, CHAIR, PLANT, ORNAMENT, MAT, POSTER, DOLL, CUSHION); numbers only, re-read from the
 * Ruby, Sapphire and Emerald ROMs' tables (byte 19 of each 32-byte entry), identical in all three. */
#define DC_MAX_ID 120
static const uint8_t kIdCat[DC_MAX_ID] = {
  0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2,
  2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
  3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
  4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6,
  6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
  7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
};

int dc_id_category(uint8_t id) {
  if (id == 0 || id > DC_MAX_ID) return -1;
  return kIdCat[id - 1];
}

int dc_cat_step(PkGame g, int cat, int dir) {
  int n = dc_cat_count(g);
  if (n <= 0 || cat < 0 || cat >= n) return -1;
  if (dir > 0) return (cat + 1 >= n) ? 0 : cat + 1;
  if (dir < 0) return (cat == 0) ? n - 1 : cat - 1;
  return cat;
}

static const uint8_t kCap[DC_CATS] = { 10, 10, 10, 30, 30, 10, 40, 10 };

typedef struct {
  uint16_t room, roomPos, base;
  uint16_t cat[DC_CATS];
} DcLayout;

static const DcLayout kEm = { 0x271C, 0x2728, SB1_OFF_SECRET_BASES_EMERALD,
  { 0x2734, 0x273E, 0x2748, 0x2752, 0x2770, 0x278E, 0x2798, 0x27C0 } };
static const DcLayout kRs = { 0x2688, 0x2694, SB1_OFF_SECRET_BASES_RS,
  { 0x26A0, 0x26AA, 0x26B4, 0x26BE, 0x26DC, 0x26FA, 0x2704, 0x272C } };

static const DcLayout* lay(PkGame g) {
  if (g == PK_EMERALD) return &kEm;
  if (g == PK_RS) return &kRs;
  return 0;
}

static bool cat_ok(PkGame g, int cat) { return lay(g) != 0 && cat >= 0 && cat < DC_CATS; }

int dc_cat_count(PkGame g) { return lay(g) ? DC_CATS : 0; }

int dc_cap(PkGame g, int cat) { return cat_ok(g, cat) ? kCap[cat] : 0; }

uint8_t dc_get(const uint8_t* sb1, PkGame g, int cat, int i) {
  if (!sb1 || !cat_ok(g, cat) || i < 0 || i >= kCap[cat]) return 0;
  return sb1[lay(g)->cat[cat] + i];
}

int dc_used(const uint8_t* sb1, PkGame g, int cat) {
  if (!sb1 || !cat_ok(g, cat)) return 0;
  int n = 0;
  for (int i = 0; i < kCap[cat]; i++) if (sb1[lay(g)->cat[cat] + i]) n++;
  return n;
}

int dc_held(const uint8_t* sb1, PkGame g, uint8_t id) {
  if (!sb1 || !lay(g) || id == 0) return 0;
  int n = 0;
  for (int c = 0; c < DC_CATS; c++)
    for (int i = 0; i < kCap[c]; i++) if (sb1[lay(g)->cat[c] + i] == id) n++;
  return n;
}

/* A placed byte is a real decoration only when 1..DC_MAX_ID; anything else is skipped by the list
 * and by put-away (same predicate, so indices agree) and left untouched in the save. */
static bool placed_ok(uint8_t v) { return v >= 1 && v <= DC_MAX_ID; }

int dc_placed(const uint8_t* sb1, PkGame g, uint8_t id) {
  const DcLayout* L = lay(g);
  if (!sb1 || !L || id == 0) return 0;
  int n = 0;
  for (int i = 0; i < DC_ROOM_SLOTS; i++) if (placed_ok(sb1[L->room + i]) && sb1[L->room + i] == id) n++;
  for (int i = 0; i < DC_BASE_SLOTS; i++) {
    uint8_t v = sb1[L->base + SB_OWN_DECOR_OFF + i];
    if (placed_ok(v) && v == id) n++;
  }
  return n;
}

bool dc_add(uint8_t* sb1, PkGame g, int cat, uint8_t id) {
  if (!sb1 || !cat_ok(g, cat) || id == 0 || id > DC_MAX_ID) return false;
  if (dc_id_category(id) != cat) return false;
  uint8_t* p = sb1 + lay(g)->cat[cat];
  for (int i = 0; i < kCap[cat]; i++) {
    if (p[i] == 0) { p[i] = id; return true; }
  }
  return false;
}

bool dc_remove(uint8_t* sb1, PkGame g, int cat, int i) {
  if (!sb1 || !cat_ok(g, cat) || i < 0 || i >= kCap[cat]) return false;
  uint8_t* p = sb1 + lay(g)->cat[cat];
  uint8_t id = p[i];
  if (id == 0) return false;
  if (dc_placed(sb1, g, id) >= dc_held(sb1, g, id)) return false;
  for (int k = i; k + 1 < kCap[cat]; k++) p[k] = p[k + 1];
  p[kCap[cat] - 1] = 0;
  return true;
}

int dc_placed_list(const uint8_t* sb1, PkGame g, uint8_t out[DC_PLACED_MAX]) {
  const DcLayout* L = lay(g);
  if (!sb1 || !L || !out) return 0;
  int n = 0;
  for (int i = 0; i < DC_ROOM_SLOTS; i++) if (placed_ok(sb1[L->room + i])) out[n++] = sb1[L->room + i];
  for (int i = 0; i < DC_BASE_SLOTS; i++) {
    uint8_t v = sb1[L->base + SB_OWN_DECOR_OFF + i];
    if (placed_ok(v)) out[n++] = v;
  }
  return n;
}

int dc_placed_bad(const uint8_t* sb1, PkGame g) {
  const DcLayout* L = lay(g);
  if (!sb1 || !L) return 0;
  int n = 0;
  for (int i = 0; i < DC_ROOM_SLOTS; i++) if (sb1[L->room + i] && !placed_ok(sb1[L->room + i])) n++;
  for (int i = 0; i < DC_BASE_SLOTS; i++) {
    uint8_t v = sb1[L->base + SB_OWN_DECOR_OFF + i];
    if (v && !placed_ok(v)) n++;
  }
  return n;
}

bool dc_put_away(uint8_t* sb1, PkGame g, int placed_idx) {
  const DcLayout* L = lay(g);
  if (!sb1 || !L || placed_idx < 0) return false;
  int n = 0;
  for (int i = 0; i < DC_ROOM_SLOTS; i++) {
    if (!placed_ok(sb1[L->room + i])) continue;
    if (n++ == placed_idx) { sb1[L->room + i] = 0; sb1[L->roomPos + i] = 0; return true; }
  }
  for (int i = 0; i < DC_BASE_SLOTS; i++) {
    uint8_t* d = sb1 + L->base + SB_OWN_DECOR_OFF + i;
    if (!placed_ok(*d)) continue;
    if (n++ == placed_idx) {
      /* a desk, mat or brick takes the dolls standing on it, as in the game (the room has no holders) */
      uint8_t* ids = sb1 + L->base + SB_OWN_DECOR_OFF;
      uint8_t* pos = sb1 + L->base + SB_OWN_POS_OFF;
      uint16_t dolls = sbp_dolls_on(ids, pos, i);
      *d = 0; pos[i] = 0;
      sbp_remove(ids, pos, dolls);
      return true;
    }
  }
  return false;
}
