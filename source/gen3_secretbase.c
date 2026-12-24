#include "gen3_secretbase.h"
#include "gen3_save.h"     /* gen3_decode_char, gen3_secret_base_offset (pure) */
#include "gen3_sbmap.h"    /* which room an id opens */

#include <string.h>

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* within-record field offsets (RS == Emerald) */
#define O_ID      0x00
#define O_FLAGS   0x01
#define O_NAME    0x02
#define O_TID     0x09
#define O_RECV    0x0E
#define O_ENTER   0x10
#define O_DECOR   0x12
#define O_NAME_LEN 7
#define O_PARTY   0x34
#define O_P_PERS  (O_PARTY + 0x00)   /* u32[6] */
#define O_P_MOVE  (O_PARTY + 0x18)   /* u16[24] */
#define O_P_SPEC  (O_PARTY + 0x48)   /* u16[6]  -> record 0x7C */
#define O_P_ITEM  (O_PARTY + 0x54)   /* u16[6]  -> record 0x88 */
#define O_P_LVL   (O_PARTY + 0x60)   /* u8[6]   -> record 0x94 */
#define O_P_EV    (O_PARTY + 0x66)   /* u8[6]   -> record 0x9A */

static bool rec_empty(const uint8_t* r) {
  return r[O_ID] == 0;
}

bool sb_slot_empty(const uint8_t* sb1, uint32_t base_off, int slot) {
  if (base_off == 0 || slot < 0 || slot >= SB_COUNT) return true;
  return rec_empty(sb1 + base_off + (uint32_t)slot * SB_RECORD);
}

static void parse_rec(const uint8_t* r, int slot, SbRecord* o) {
  memset(o, 0, sizeof(*o));
  o->slot = slot;
  o->own  = (slot == 0);
  o->id   = r[O_ID];
  uint8_t f = r[O_FLAGS];
  o->gender         = (f >> 4) & 1;
  o->battledToday   = ((f >> 5) & 1) != 0;
  o->registryStatus = (f >> 6) & 3;
  int k = 0;
  for (; k < 7; k++) { char c = gen3_decode_char(r[O_NAME + k]); if (!c) break; o->trainerName[k] = c; }
  o->trainerName[k] = 0;
  o->trainerId  = rd16(r + O_TID);
  o->numReceived = rd16(r + O_RECV);
  o->numEntered  = r[O_ENTER];
  for (int i = 0; i < SB_DECOR; i++) if (r[O_DECOR + i]) o->decorCount++;
  for (int i = 0; i < SB_PARTY; i++) {
    o->party.species[i]     = rd16(r + O_P_SPEC + i * 2);
    o->party.heldItem[i]    = rd16(r + O_P_ITEM + i * 2);
    o->party.level[i]       = r[O_P_LVL + i];
    o->party.ev[i]          = r[O_P_EV + i];
    o->party.personality[i] = rd32(r + O_P_PERS + i * 4);
    for (int m = 0; m < 4; m++) o->party.moves[i * 4 + m] = rd16(r + O_P_MOVE + (i * 4 + m) * 2);
    if (o->party.species[i]) o->partyCount++;
  }
}

static bool slot_ok(uint32_t base_off, int slot) {
  return base_off != 0 && slot >= 0 && slot < SB_COUNT;
}
static uint8_t* rec_at(uint8_t* sb1, uint32_t base_off, int slot) {
  return sb1 + base_off + (uint32_t)slot * SB_RECORD;
}
static const uint8_t* rec_of(const uint8_t* sb1, uint32_t base_off, int slot) {
  return sb1 + base_off + (uint32_t)slot * SB_RECORD;
}

int sb_list(const uint8_t* sb1, uint32_t base_off, uint8_t slots[SB_COUNT]) {
  int n = 0;
  for (int slot = 0; slot < SB_COUNT; slot++)
    if (!sb_slot_empty(sb1, base_off, slot)) slots[n++] = (uint8_t)slot;
  return n;
}

bool sb_parse(const uint8_t* sb1, uint32_t base_off, int slot, SbRecord* out) {
  if (!out || sb_slot_empty(sb1, base_off, slot)) return false;
  parse_rec(rec_of(sb1, base_off, slot), slot, out);
  return true;
}

int sb_first_slot(const uint8_t* sb1, uint32_t base_off, int slot) {
  if (sb_slot_empty(sb1, base_off, slot)) return slot;
  uint8_t id = rec_of(sb1, base_off, slot)[O_ID];
  for (int i = 0; i < slot; i++)
    if (rec_of(sb1, base_off, i)[O_ID] == id) return i;
  return slot;
}

/* Drop entry idx of a 6-entry array of `w`-byte entries: the later ones move down. */
static void drop_entry(uint8_t* arr, int w, int idx) {
  memmove(arr + idx * w, arr + (idx + 1) * w, (size_t)((SB_PARTY - 1 - idx) * w));
  memset(arr + (SB_PARTY - 1) * w, 0, (size_t)w);
}

bool sb_remove_mon(uint8_t* sb1, uint32_t base_off, int slot, int idx) {
  if (sb_slot_empty(sb1, base_off, slot) || idx < 0 || idx >= SB_PARTY) return false;
  uint8_t* r = rec_at(sb1, base_off, slot);
  int left = 0;
  for (int i = 0; i < SB_PARTY; i++) if (rd16(r + O_P_SPEC + i * 2)) left++;
  if (!rd16(r + O_P_SPEC + idx * 2) || left < 2) return false;
  drop_entry(r + O_P_PERS, 4, idx);
  drop_entry(r + O_P_MOVE, 8, idx);
  drop_entry(r + O_P_SPEC, 2, idx);
  drop_entry(r + O_P_ITEM, 2, idx);
  drop_entry(r + O_P_LVL, 1, idx);
  drop_entry(r + O_P_EV, 1, idx);
  return true;
}

/* The game's "base registry on" flag, 0x10C: flags[] starts at SB1+0x1270 (Emerald)
 * and +0x1220 (RS), so it is bit 4 of +0x1291 / +0x1241. */
#define REG_FLAG_EM 0x1291u
#define REG_FLAG_RS 0x1241u
#define REG_FLAG_BIT 0x10u

int sb_set_registered(uint8_t* sb1, uint32_t base_off, int slot, bool on) {
  if (slot == 0 || sb_slot_empty(sb1, base_off, slot)) return SB_REG_NO;
  uint8_t* r = rec_at(sb1, base_off, slot);
  if (!on) { r[O_FLAGS] &= 0x3F; return SB_REG_OK; }
  int kept = 0;
  for (int i = 1; i < SB_COUNT; i++)
    if (i != slot && !sb_slot_empty(sb1, base_off, i) && (rec_of(sb1, base_off, i)[O_FLAGS] >> 6)) kept++;
  if (kept >= SB_REG_MAX) return SB_REG_FULL;
  r[O_FLAGS] = (uint8_t)((r[O_FLAGS] & 0x3F) | 0x40);
  sb1[base_off == gen3_secret_base_offset(G3_VER_EMERALD) ? REG_FLAG_EM : REG_FLAG_RS] |= REG_FLAG_BIT;
  return SB_REG_OK;
}

void sb_clear(uint8_t* sb1, uint32_t base_off, int slot) {
  if (!slot_ok(base_off, slot)) return;
  uint8_t* r = rec_at(sb1, base_off, slot);
  uint16_t recv = rd16(r + O_RECV);
  memset(r, 0, SB_RECORD);
  memset(r + O_NAME, 0xFF, O_NAME_LEN);
  if (slot == 0) wr16(r + O_RECV, recv);
}

/* VAR 0x4026, the region section of the own entrance's map: SB1+0x13E8 (Emerald) / +0x138C (RS).
 * (RS's VAR_CUR_RS is also 0x13E8: a different variable.) */
#define VAR_OWN_SEC_EM 0x13E8u
#define VAR_OWN_SEC_RS 0x138Cu

bool sb_move_own(uint8_t* sb1, uint32_t base_off, uint8_t id, uint8_t mapsec) {
  if (!sb1 || sb_slot_empty(sb1, base_off, 0) || id == 0 || sbmap_interior(id) < 0) return false;
  for (int i = 0; i < SB_COUNT; i++)
    if (rec_of(sb1, base_off, i)[O_ID] == id) return false;
  uint8_t* r = rec_at(sb1, base_off, 0);
  const bool same_room = sbmap_interior(r[O_ID]) == sbmap_interior(id);
  r[O_ID] = id;
  if (!same_room) memset(r + O_DECOR, 0, 2 * SB_DECOR);     /* ids, then positions */
  const bool em = base_off == gen3_secret_base_offset(G3_VER_EMERALD);
  wr16(sb1 + (em ? VAR_OWN_SEC_EM : VAR_OWN_SEC_RS), mapsec);
  return true;
}

int sb_fix_names(uint8_t* sb1, uint32_t base_off) {
  static const uint8_t zero[O_NAME_LEN] = { 0 };
  int n = 0;
  for (int slot = 0; slot < SB_COUNT; slot++) {
    if (!slot_ok(base_off, slot)) break;
    uint8_t* r = rec_at(sb1, base_off, slot);
    if (r[O_ID] == 0 && memcmp(r + O_NAME, zero, O_NAME_LEN) == 0) {
      memset(r + O_NAME, 0xFF, O_NAME_LEN);
      n++;
    }
  }
  return n;
}

/* The 13 maps of group 0 that hold secret-base entrances (measured, identical in R/S/E). */
static bool entrance_map(uint8_t group, uint8_t num) {
  static const uint8_t k_maps[13] = { 25, 26, 28, 29, 30, 31, 33, 34, 35, 36, 38, 40, 42 };
  if (group != 0) return false;
  for (int i = 0; i < 13; i++) if (k_maps[i] == num) return true;
  return false;
}

/* VAR_CURRENT_SECRET_BASE (0x4054): the record slot of the base being visited. */
#define VAR_CUR_EM 0x1444u
#define VAR_CUR_RS 0x13E8u

/* L = the armed warp, else the current location; true when L is inside this slot's base. */
static bool landing_spot(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int slot,
                         G3Warp* l, bool* armed) {
  *armed = g3warp_get_pending(sb1, sb2, g, l);
  if (!*armed) (void)g3warp_get_current(sb1, l);     /* cannot fail: both pointers checked */
  uint32_t off = gen3_secret_base_offset(g == PK_EMERALD ? G3_VER_EMERALD : G3_VER_RS);
  uint32_t var = (g == PK_EMERALD) ? VAR_CUR_EM : VAR_CUR_RS;
  int room = sbmap_interior(rec_of(sb1, off, slot)[O_ID]);
  return l->group == SB_INTERIOR_GROUP && room >= 0 && l->num == room && rd16(sb1 + var) == slot;
}

static bool landing_args_ok(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int slot) {
  if (!sb1 || !sb2 || (g != PK_EMERALD && g != PK_RS)) return false;
  return !sb_slot_empty(sb1, gen3_secret_base_offset(g == PK_EMERALD ? G3_VER_EMERALD : G3_VER_RS), slot);
}

SbLand sb_landing(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int slot, SbWhat what, G3Warp* out) {
  if (!out || !landing_args_ok(sb1, sb2, g, slot)) return SB_LAND_NONE;
  G3Warp l = { 0 }; bool armed = false;
  bool inside = landing_spot(sb1, sb2, g, slot, &l, &armed);
  if (what == SB_EDITED) {
    if (!inside || armed) return SB_LAND_NONE;
    *out = l;
    return SB_LAND_SAME;
  }
  if (inside) {                                        /* the way out stored on the way in */
    const uint8_t* d = sb1 + G3W_DYNAMIC_OFF;
    if (!entrance_map(d[0], d[1])) return SB_LAND_STUCK;
    out->group = d[0];
    out->num = d[1];
    out->x = (int16_t)rd16(d + 4);
    out->y = (int16_t)rd16(d + 6);
    out->centre = (out->x < 0 || out->y < 0);
    return SB_LAND_DOOR;
  }
  if (armed || !entrance_map(l.group, l.num)) return SB_LAND_NONE;
  *out = l;
  return SB_LAND_SAME;
}

bool sb_unchanged(const uint8_t* save, int slot, const uint8_t* sb1, PkGame g) {
  if (!save || !sb1 || (g != PK_EMERALD && g != PK_RS)) return false;
  uint32_t flag = (g == PK_EMERALD) ? REG_FLAG_EM : REG_FLAG_RS;
  for (int id = G3_SID_SAVEBLOCK1_START; id <= G3_SID_SAVEBLOCK1_END; id++) {
    int s = gen3_find_section(save, slot, id);
    if (s < 0) return false;
    const uint8_t* sec = save + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
    uint32_t at = (uint32_t)(id - G3_SID_SAVEBLOCK1_START) * G3_SECTOR_DATA_SIZE;
    for (uint32_t i = 0; i < G3_SECTOR_DATA_SIZE; i++) {
      uint8_t diff = (uint8_t)(sec[i] ^ sb1[at + i]);
      if (diff && !(at + i == flag && diff == REG_FLAG_BIT)) return false;
    }
  }
  return true;
}

/* VAR 0x4089: vars[] starts at SB1+0x139C (Emerald) / +0x1340 (RS), 2 B each. */
#define VAR_DECOR_SET_EM 0x14AEu
#define VAR_DECOR_SET_RS 0x1452u

void sb_redraw_on_load(uint8_t* sb1, PkGame g) {
  if (!sb1 || (g != PK_EMERALD && g != PK_RS)) return;
  wr16(sb1 + (g == PK_EMERALD ? VAR_DECOR_SET_EM : VAR_DECOR_SET_RS), 0);
}

bool sb_me_in(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int slot, int* x, int* y) {
  if (!x || !y || !landing_args_ok(sb1, sb2, g, slot)) return false;
  G3Warp l = { 0 }; bool armed = false;
  if (!landing_spot(sb1, sb2, g, slot, &l, &armed)) return false;
  *x = l.x;
  *y = l.y;
  return true;
}

void sb_write_mon(uint8_t* sb1, uint32_t base_off, int slot, int idx, const SbPartyMon* m) {
  if (base_off == 0 || slot < 0 || slot >= SB_COUNT || idx < 0 || idx >= SB_PARTY || !m) return;
  uint8_t* r = sb1 + base_off + (uint32_t)slot * SB_RECORD;
  wr16(r + O_P_SPEC + idx * 2, m->species);
  wr16(r + O_P_ITEM + idx * 2, m->heldItem);
  r[O_P_LVL + idx] = m->level;
  r[O_P_EV  + idx] = m->ev;
  wr32(r + O_P_PERS + idx * 4, m->personality);
  for (int k = 0; k < 4; k++) wr16(r + O_P_MOVE + (idx * 4 + k) * 2, m->moves[k]);
}

int sb_owner_class(const uint8_t* sb1, uint32_t base_off, int slot) {
  if (base_off == 0 || slot < 0 || slot >= SB_COUNT) return -1;
  const uint8_t* r = sb1 + base_off + (uint32_t)slot * SB_RECORD;
  if (rec_empty(r)) return -1;
  int gender = (r[O_FLAGS] >> 4) & 1;
  return gender * 5 + (r[O_TID] % 5);                  /* trainerId[0] is the low byte at O_TID */
}

void sb_set_owner_class(uint8_t* sb1, uint32_t base_off, int slot, int cls) {
  if (base_off == 0 || slot <= 0 || slot >= SB_COUNT || cls < 0 || cls > 9) return;  /* never slot 0 */
  uint8_t* r = sb1 + base_off + (uint32_t)slot * SB_RECORD;
  int gender = cls / 5, col = cls % 5;
  r[O_FLAGS] = (uint8_t)((r[O_FLAGS] & ~0x10) | (gender ? 0x10 : 0));   /* flags bit4 = gender */
  int base5 = r[O_TID] - (r[O_TID] % 5);              /* keep trainerId[0] close, set residue=col */
  if (base5 + col > 255) base5 -= 5;
  r[O_TID] = (uint8_t)(base5 + col);
}
