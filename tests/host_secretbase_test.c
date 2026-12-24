// cc -std=c11 -Wall -Wextra -I source tests/host_secretbase_test.c source/gen3_secretbase.c source/gen3_save.c source/gen3_warp.c source/gen3_sbmap.c -o /tmp/hb561_secretbase
/*
 * Host test for the pure Secret-Base core (gen3_secretbase.c). Runs on the PC:
 *   tests/run_host_tests.py passes the corpus saves; Emerald.sav and Ruby.sav are used.
 * Part 1 is a synthetic SaveBlock1 (every field offset). Part 2 is B566-S1 rows 1-5:
 * remove, keep-from-mixing, clear and the old damage, the list/duplicate rules, and the
 * landing rule. Every write is compared against an expected image built here, so a byte
 * changed outside the named ones fails.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gen3_save.h"
#include "gen3_secretbase.h"

static void w16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint16_t r16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void parse_and_write(void) {
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  memset(sb1, 0, sizeof sb1);
  uint32_t base = SB1_OFF_SECRET_BASES_EMERALD;
  assert(base == gen3_secret_base_offset(G3_VER_EMERALD));

  /* slot 0 (own) left empty; populate slot 1 (a friend's base) */
  uint8_t* r = sb1 + base + 1 * SB_RECORD;
  r[0x00] = 5;                       /* secretBaseId */
  r[0x01] = 0x10 | 0x20 | 0x40;      /* gender=1, battledToday=1, registryStatus=1 */
  w16(r + 0x09, 0x1234);             /* trainerId low16 */
  w16(r + 0x0E, 9);                  /* numSecretBasesReceived */
  r[0x10] = 7;                       /* numTimesEntered */
  r[0x12] = r[0x13] = r[0x14] = 0x40; /* 3 decorations placed */
  w16(r + 0x7C, 25);  w16(r + 0x7E, 1);   /* party species [0],[1] */
  w16(r + 0x88, 13);                      /* held item [0] */
  r[0x94] = 50; r[0x95] = 10;             /* levels [0],[1] */

  assert(sb_slot_empty(sb1, base, 0));
  assert(!sb_slot_empty(sb1, base, 1));

  uint8_t slots[SB_COUNT];
  SbRecord rec;
  assert(sb_list(sb1, base, slots) == 1 && slots[0] == 1);   /* only slot 1 is non-empty */
  assert(sb_parse(sb1, base, 1, &rec));
  assert(!sb_parse(sb1, base, 0, &rec) && !sb_parse(sb1, base, SB_COUNT, &rec));
  const SbRecord* b = &rec;
  assert(b->slot == 1 && !b->own);
  assert(b->id == 5);
  assert(b->gender == 1);
  assert(b->battledToday);
  assert(b->registryStatus == 1);
  assert(b->trainerId == 0x1234);
  assert(b->numReceived == 9);
  assert(b->numEntered == 7);
  assert(b->decorCount == 3);
  assert(b->partyCount == 2);
  assert(b->party.species[0] == 25 && b->party.species[1] == 1);
  assert(b->party.level[0] == 50 && b->party.level[1] == 10);
  assert(b->party.heldItem[0] == 13);

  /* ---- write-back: sb_write_mon round-trips every reduced field ---- */
  SbPartyMon m = { .species = 7, .level = 42, .heldItem = 0x55, .personality = 0xABCD1234u, .ev = 200,
                   .moves = { 33, 45, 0, 99 } };
  sb_write_mon(sb1, base, 1, 0, &m);
  assert(sb_parse(sb1, base, 1, &rec));
  assert(b->party.species[0] == 7 && b->party.level[0] == 42 && b->party.heldItem[0] == 0x55);
  assert(b->party.ev[0] == 200 && b->party.personality[0] == 0xABCD1234u);
  assert(b->party.moves[0] == 33 && b->party.moves[1] == 45 && b->party.moves[2] == 0 && b->party.moves[3] == 99);
  assert(b->party.species[1] == 1);        /* sibling mon untouched */

  /* ---- owner class: derived = gender*5 + trainerId[0]%5 (tid lo 0x34=52, 52%5=2, gender 1 -> 7) ---- */
  assert(sb_owner_class(sb1, base, 1) == 7);
  for (int cls = 0; cls < 10; cls++) {     /* set each preset, derivation must read it back */
    sb_set_owner_class(sb1, base, 1, cls);
    assert(sb_owner_class(sb1, base, 1) == cls);
  }
  sb_set_owner_class(sb1, base, 0, 3);     /* slot 0 (own) must be refused */
  assert(sb_owner_class(sb1, base, 0) == -1);   /* still empty */

  /* FR/LG maps to G3_VER_UNKNOWN here (offset 0) -> nothing */
  assert(gen3_secret_base_offset(G3_VER_UNKNOWN) == 0);
  assert(sb_list(sb1, 0, slots) == 0);

  sb_clear(sb1, base, 1);
  assert(sb_slot_empty(sb1, base, 1));
  assert(sb_list(sb1, base, slots) == 0);
}

/* ---- the corpus ---------------------------------------------------------- */
typedef struct {
  uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  uint8_t sb2[G3_SECTOR_DATA_SIZE];
  uint32_t off;
  PkGame g;
  bool have;
} Corpus;

static Corpus em, rs, sap;

static void load(Corpus* c, const char* path, Gen3Version v, PkGame g) {
  static uint8_t save[G3_SAVE_FILE_SIZE];
  FILE* f = fopen(path, "rb");
  if (!f) return;
  size_t n = fread(save, 1, sizeof save, f);
  fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(save, (uint32_t)n, &info)) return;
  gen3_read_saveblock1(save, info.slot, c->sb1);
  for (int i = 0; i < 14; i++) {                    /* SaveBlock2 = section 0 of the active slot */
    const uint8_t* s = save + (size_t)(info.slot * 14 + i) * 0x1000;
    if (r16(s + 0xFF4) == 0) memcpy(c->sb2, s, G3_SECTOR_DATA_SIZE);
  }
  c->off = gen3_secret_base_offset(v);
  c->g = g;
  c->have = true;
}

static uint8_t* rec(uint8_t* sb1, uint32_t off, int slot) { return sb1 + off + (uint32_t)slot * SB_RECORD; }

static bool same(const uint8_t* a, const uint8_t* b) { return memcmp(a, b, G3_SAVEBLOCK1_BYTES) == 0; }

/* Row 1: remove closes the gap; the last one is refused. */
static void row1_remove(void) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES], want[G3_SAVEBLOCK1_BYTES];
  memcpy(a, em.sb1, sizeof a);
  uint8_t* r = rec(a, em.off, 1);
  for (int i = 0; i < 6; i++) {          /* make all six entries tell each other apart */
    w16(r + 0x7C + 2 * i, (uint16_t)(10 + i));
    w16(r + 0x88 + 2 * i, (uint16_t)(20 + i));
    r[0x94 + i] = (uint8_t)(30 + i);
    r[0x9A + i] = (uint8_t)(40 + i);
    memset(r + 0x34 + 4 * i, 0x50 + i, 4);
    memset(r + 0x4C + 8 * i, 0x60 + i, 8);
  }
  memcpy(want, a, sizeof a);
  CHECK(sb_remove_mon(a, em.off, 1, 2), "remove index 2");
  uint8_t* w = rec(want, em.off, 1);
  for (int i = 2; i < 6; i++) {
    int s = i + 1;
    w16(w + 0x7C + 2 * i, s < 6 ? (uint16_t)(10 + s) : 0);
    w16(w + 0x88 + 2 * i, s < 6 ? (uint16_t)(20 + s) : 0);
    w[0x94 + i] = s < 6 ? (uint8_t)(30 + s) : 0;
    w[0x9A + i] = s < 6 ? (uint8_t)(40 + s) : 0;
    memset(w + 0x34 + 4 * i, s < 6 ? 0x50 + s : 0, 4);
    memset(w + 0x4C + 8 * i, s < 6 ? 0x60 + s : 0, 8);
  }
  CHECK(same(a, want), "six arrays shifted, index 5 zero, nothing else changed");

  memcpy(want, a, sizeof a);
  CHECK(!sb_remove_mon(a, em.off, 1, 5) && same(a, want), "an empty index is refused, 0 bytes");
  CHECK(!sb_remove_mon(a, em.off, 1, 6) && !sb_remove_mon(a, em.off, 1, -1) && !sb_remove_mon(a, em.off, 5, 0) && same(a, want),
        "bad index and empty slot refused");
  for (int i = 1; i < 6; i++) w16(rec(a, em.off, 1) + 0x7C + 2 * i, 0);
  memcpy(want, a, sizeof a);
  CHECK(!sb_remove_mon(a, em.off, 1, 0) && same(a, want), "the last Pokemon is refused, 0 bytes");
}

/* Row 2: keep-from-mixing. Emerald slots 1 and 2 are already kept. */
static void row2_keep(void) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES], want[G3_SAVEBLOCK1_BYTES];
  memcpy(a, em.sb1, sizeof a);
  CHECK((rec(a, em.off, 1)[1] >> 6) && (rec(a, em.off, 2)[1] >> 6), "corpus slots 1 and 2 registered");
  for (int s = 3; s <= 11; s++) {
    uint8_t* r = rec(a, em.off, s);
    memset(r, 0, SB_RECORD);
    r[0] = (uint8_t)(100 + s);
    r[1] = (uint8_t)(s <= 10 ? 0x40 : 0x10);
  }
  memcpy(want, a, sizeof a);
  CHECK(sb_set_registered(a, em.off, 11, true) == SB_REG_FULL && same(a, want), "the 11th is refused, 0 bytes");
  CHECK(sb_set_registered(a, em.off, 0, true) == SB_REG_NO && same(a, want), "slot 0 refused");
  CHECK(sb_set_registered(a, em.off, 15, true) == SB_REG_NO && same(a, want), "empty slot refused");
  CHECK(sb_set_registered(a, em.off, 10, true) == SB_REG_OK && same(a, want), "already kept: still one of the 10, no change");

  rec(a, em.off, 10)[1] = 0x10;          /* nine kept now: the 11th record may be kept */
  a[0x1291] &= (uint8_t)~0x10;           /* a save without the registry flag */
  memcpy(want, a, sizeof a);
  rec(want, em.off, 11)[1] = 0x50;       /* gender bit stays, bits 6-7 = 01 */
  want[0x1291] |= 0x10;
  CHECK(sb_set_registered(a, em.off, 11, true) == SB_REG_OK && same(a, want), "bits 6-7 and the flag byte only");
  rec(want, em.off, 11)[1] = 0x10;
  CHECK(sb_set_registered(a, em.off, 11, false) == SB_REG_OK && same(a, want), "off clears bits 6-7, flag stays");

  if (rs.have) {                         /* the RS flag byte */
    static uint8_t x[G3_SAVEBLOCK1_BYTES], y[G3_SAVEBLOCK1_BYTES];
    memcpy(x, rs.sb1, sizeof x);
    x[0x1241] &= (uint8_t)~0x10;
    memcpy(y, x, sizeof x);
    rec(y, rs.off, 19)[1] = (uint8_t)((rec(y, rs.off, 19)[1] & 0x3F) | 0x40);
    y[0x1241] |= 0x10;
    CHECK(sb_set_registered(x, rs.off, 19, true) == SB_REG_OK && same(x, y), "RS: record byte and +0x1241");
  }
}

/* Row 3: Clear as the game does it, and the repair of v3.2.0's Clear. */
static void row3_clear(void) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES], want[G3_SAVEBLOCK1_BYTES];
  memcpy(a, em.sb1, sizeof a);
  CHECK(r16(rec(a, em.off, 0) + 0x0E) == 225, "corpus slot 0 has 225 received");
  memcpy(want, a, sizeof a);
  sb_clear(a, em.off, 0);
  uint8_t* w = rec(want, em.off, 0);
  memset(w, 0, SB_RECORD); memset(w + 2, 0xFF, 7); w16(w + 0x0E, 225);
  CHECK(same(a, want), "slot 0: FF name, 225 kept, rest 00");

  w16(rec(a, em.off, 1) + 0x0E, 241);
  memcpy(want, a, sizeof a);
  sb_clear(a, em.off, 1);
  w = rec(want, em.off, 1);
  memset(w, 0, SB_RECORD); memset(w + 2, 0xFF, 7);
  CHECK(same(a, want), "slot 1: FF name, received 0");

  memset(rec(a, em.off, 4) + 2, 0, 7);                  /* what 3.2.0 left: id 0, name 00 */
  memset(rec(a, em.off, 5) + 2, 0, 7); rec(a, em.off, 5)[0] = 7;   /* an occupied record is not touched */
  memcpy(want, a, sizeof a);
  memset(rec(want, em.off, 4) + 2, 0xFF, 7);
  CHECK(sb_fix_names(a, em.off) == 1, "one repaired");
  CHECK(same(a, want), "only the id-0 name of 00s became FF");
  CHECK(sb_fix_names(a, 0) == 0 && same(a, want), "no bases: nothing");
}

/* Row 4: a gap in the team, two records with one id, id 0 with a team. */
static void row4_list(void) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES];
  memcpy(a, em.sb1, sizeof a);
  w16(rec(a, em.off, 1) + 0x7C + 2, 0);
  SbRecord r;
  CHECK(sb_parse(a, em.off, 1, &r) && r.partyCount == 5 && r.party.species[5] != 0 && r.party.species[1] == 0,
        "index 5 is reached past the gap");
  CHECK(sb_first_slot(a, em.off, 2) == 2 && sb_first_slot(a, em.off, 1) == 1, "distinct ids");
  rec(a, em.off, 2)[0] = 12;
  CHECK(sb_first_slot(a, em.off, 2) == 1 && sb_first_slot(a, em.off, 1) == 1, "the second record names the first");
  rec(a, em.off, 2)[0] = 0;
  uint8_t slots[SB_COUNT];
  int n = sb_list(a, em.off, slots);
  CHECK(n == 2 && slots[0] == 0 && slots[1] == 1 && !sb_parse(a, em.off, 2, &r), "id 0 with a team is not listed (n %d)", n);
  CHECK(sb_first_slot(a, em.off, 2) == 2, "an empty slot names itself");
}

/* ---- row 5: the landing table ------------------------------------------- */
enum { W_INSIDE, W_ENTRANCE, W_ELSE };

static void put_warp(uint8_t* at, int group, int num, int x, int y) {
  at[0] = (uint8_t)group; at[1] = (uint8_t)num; at[2] = 0xFF; at[3] = 0;
  w16(at + 4, (uint16_t)x); w16(at + 6, (uint16_t)y);
}

/* Put slot 1 of corpus c into the requested situation; way out = group.num. */
static void stage(const Corpus* c, uint8_t* sb1, uint8_t* sb2, int where, bool armed, int out_group, int out_num) {
  memcpy(sb1, c->sb1, G3_SAVEBLOCK1_BYTES);
  memcpy(sb2, c->sb2, G3_SECTOR_DATA_SIZE);
  uint32_t var = c->g == PK_EMERALD ? 0x1444 : 0x13E8;
  int room = 6;
  rec(sb1, c->off, 1)[0] = 12;                      /* id 12 = room 25.6 (Ruby's slot 1 is another id) */
  w16(sb1 + var, 1);
  int group = where == W_INSIDE ? 25 : 0, num = where == W_INSIDE ? room : where == W_ENTRANCE ? 34 : 9;
  put_warp(sb1 + 0x04, group, num, 2, 1);
  w16(sb1, 2); w16(sb1 + 2, 1);                     /* live pos */
  put_warp(sb1 + 0x14, out_group, out_num, 40, 12);
  sb2[9] &= (uint8_t)~1;
  if (c->g == PK_RS) sb2[9] = 0;
  if (armed) {
    put_warp(sb1 + 0x0C, group, num, 5, 6);
    sb2[9] |= 1;
    if (c->g == PK_RS) sb2[9] = 1;
  }
}

static void row5_one(const Corpus* c, int where, bool armed, SbWhat what, int og, int on) {
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES], sb2[G3_SECTOR_DATA_SIZE], keep1[G3_SAVEBLOCK1_BYTES], keep2[G3_SECTOR_DATA_SIZE];
  stage(c, sb1, sb2, where, armed, og, on);
  memcpy(keep1, sb1, sizeof sb1); memcpy(keep2, sb2, sizeof sb2);
  G3Warp out; memset(&out, 0x5A, sizeof out);
  SbLand got = sb_landing(sb1, sb2, c->g, 1, what, &out);
  bool door_ok = og == 0 && on == 36;
  SbLand want;
  if (what == SB_EDITED) want = (where == W_INSIDE && !armed) ? SB_LAND_SAME : SB_LAND_NONE;
  else if (where == W_INSIDE) want = door_ok ? SB_LAND_DOOR : SB_LAND_STUCK;
  else want = (!armed && where == W_ENTRANCE) ? SB_LAND_SAME : SB_LAND_NONE;
  CHECK(got == want, "g%d where %d armed %d what %d out %d.%d: got %d want %d", c->g, where, armed, what, og, on, got, want);
  CHECK(memcmp(sb1, keep1, sizeof sb1) == 0 && memcmp(sb2, keep2, sizeof sb2) == 0, "landing writes nothing");
  if (got == SB_LAND_DOOR) CHECK(out.group == 0 && out.num == 36 && out.x == 40 && out.y == 12 && !out.centre, "the way out");
  if (got == SB_LAND_SAME) CHECK(out.group == (where == W_INSIDE ? 25 : 0) && out.num == (where == W_INSIDE ? 6 : 34)
                                 && out.x == 2 && out.y == 1, "same map and tile");
  if (got == SB_LAND_NONE || got == SB_LAND_STUCK) CHECK(out.group == 0x5A, "out untouched");
  int x = -1, y = -1;
  bool in = sb_me_in(sb1, sb2, c->g, 1, &x, &y);
  CHECK(in == (where == W_INSIDE), "sb_me_in where %d armed %d", where, armed);
  if (in) CHECK(x == (armed ? 5 : 2) && y == (armed ? 6 : 1), "L's tile (%d,%d)", x, y);
}

static void row5_landing(const Corpus* c) {
  for (int where = W_INSIDE; where <= W_ELSE; where++)
    for (int armed = 0; armed < 2; armed++)
      for (int what = SB_GONE; what <= SB_EDITED; what++) {
        row5_one(c, where, armed, (SbWhat)what, 0, 36);   /* way out on 0.36 */
        row5_one(c, where, armed, (SbWhat)what, 1, 0);    /* way out on 1.0  */
      }
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES], sb2[G3_SECTOR_DATA_SIZE];
  G3Warp out;
  stage(c, sb1, sb2, W_INSIDE, false, 0, 36);
  uint32_t var = c->g == PK_EMERALD ? 0x1444 : 0x13E8;
  w16(sb1 + var, 2);                                        /* in the same room, another record's base */
  CHECK(sb_landing(sb1, sb2, c->g, 1, SB_EDITED, &out) == SB_LAND_NONE, "var names another slot");
  w16(sb1 + var, 1);
  CHECK(sb_landing(sb1, sb2, c->g, SB_COUNT, SB_GONE, &out) == SB_LAND_NONE, "bad slot");
  CHECK(sb_landing(sb1, sb2, c->g, 15, SB_GONE, &out) == SB_LAND_NONE, "empty slot");
  CHECK(sb_landing(sb1, sb2, PK_FRLG, 1, SB_GONE, &out) == SB_LAND_NONE, "FRLG");
}

/* The reload of the room the player stands in: variable 0x4089 goes 1 -> 0, nothing else. */
static void row6_redraw(const Corpus* c) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES], want[G3_SAVEBLOCK1_BYTES];
  uint32_t var = c->g == PK_EMERALD ? 0x14AE : 0x1452;
  memcpy(a, c->sb1, sizeof a);
  w16(a + var, 1);
  memcpy(want, a, sizeof a);
  w16(want + var, 0);
  sb_redraw_on_load(a, c->g);
  CHECK(same(a, want), "g%d: var 0x4089 1 -> 0, every other byte as it was", c->g);
  memcpy(a, c->sb1, sizeof a);
  w16(a + var, 1);
  memcpy(want, a, sizeof a);
  sb_redraw_on_load(a, PK_FRLG);
  CHECK(same(a, want), "FRLG: no byte changed");
}

/* All 13 maps with a base entrance, and their neighbours that have none. */
static void row7_entrances(const Corpus* c) {
  static const uint8_t maps[13] = { 25, 26, 28, 29, 30, 31, 33, 34, 35, 36, 38, 40, 42 };
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES], sb2[G3_SECTOR_DATA_SIZE];
  int hit = 0;
  for (int num = 0; num < 64; num++) {
    bool is = false;
    for (int i = 0; i < 13; i++) is = is || maps[i] == num;
    stage(c, sb1, sb2, W_ELSE, false, 0, 36);
    sb1[0x05] = (uint8_t)num;
    G3Warp out;
    SbLand got = sb_landing(sb1, sb2, c->g, 1, SB_GONE, &out);
    CHECK(got == (is ? SB_LAND_SAME : SB_LAND_NONE), "g%d standing on 0.%d: %d", c->g, num, got);
    stage(c, sb1, sb2, W_INSIDE, false, 0, num);
    got = sb_landing(sb1, sb2, c->g, 1, SB_GONE, &out);
    CHECK(got == (is ? SB_LAND_DOOR : SB_LAND_STUCK), "g%d way out 0.%d: %d", c->g, num, got);
    if (is) hit++;
  }
  CHECK(hit == 13, "13 maps (%d)", hit);
}

/* Your own base (slot 0) does not count toward the ten kept, whatever its keep bits say. */
static void row8_own_not_counted(void) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES];
  memcpy(a, em.sb1, sizeof a);
  for (int s = 0; s <= 11; s++) {
    uint8_t* r = rec(a, em.off, s);
    memset(r, 0, SB_RECORD);
    r[0] = (uint8_t)(100 + s);
    r[1] = (uint8_t)(s <= 9 ? 0x40 : 0);          /* slot 0 and slots 1..9 */
  }
  for (int s = 12; s < SB_COUNT; s++) memset(rec(a, em.off, s), 0, SB_RECORD);
  CHECK(sb_set_registered(a, em.off, 10, true) == SB_REG_OK, "the tenth, with slot 0's bits set");
  CHECK(sb_set_registered(a, em.off, 11, true) == SB_REG_FULL, "the eleventh is refused");
}

/* Row 9 (B566 plan row 21): moving the own base writes its id, var 0x4026 and, for another room
 * only, the decoration bytes. The changed offsets are listed and compared one by one. */
#define VAR_OWN_SEC_EM 0x13E8u
#define VAR_OWN_SEC_RS 0x138Cu

static int changed(const uint8_t* a, const uint8_t* b, uint32_t* at, int max) {
  int n = 0;
  for (uint32_t i = 0; i < G3_SAVEBLOCK1_BYTES; i++)
    if (a[i] != b[i]) { if (n < max) at[n] = i; n++; }
  return n;
}

static void row9_move(const Corpus* c, uint8_t id, uint8_t mapsec, bool same_room, uint8_t old_sec) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES];
  memcpy(a, c->sb1, sizeof a);
  const uint32_t var = c->g == PK_EMERALD ? VAR_OWN_SEC_EM : VAR_OWN_SEC_RS;
  CHECK(r16(a + var) == old_sec, "var 0x4026 holds %u, not the old door's section %u", r16(a + var), old_sec);
  CHECK(sb_move_own(a, c->off, id, mapsec), "move to %u refused", id);

  uint32_t want[64], got[64];
  int nw = 0, decor = 0;
  if (var < c->off) want[nw++] = var;          /* ascending order: the var lies below the records */
  want[nw++] = c->off;
  for (uint32_t i = 0x12; i < 0x32; i++)
    if (c->sb1[c->off + i]) { decor++; if (!same_room) want[nw++] = c->off + i; }
  CHECK(decor > 0, "the corpus base holds no decoration: the row would prove nothing");
  const int ng = changed(c->sb1, a, got, 64);
  CHECK(ng == nw, "%d bytes changed, %d listed (id %u)", ng, nw, id);
  for (int i = 0; i < nw && i < ng; i++)
    CHECK(got[i] == want[i], "changed byte %d is 0x%X, listed 0x%X", i, (unsigned)got[i], (unsigned)want[i]);
  CHECK(a[c->off] == id && r16(a + var) == mapsec, "id %u var %u", a[c->off], r16(a + var));
}

static void row9_refused(const Corpus* c, uint8_t id, const char* why) {
  static uint8_t a[G3_SAVEBLOCK1_BYTES];
  memcpy(a, c->sb1, sizeof a);
  CHECK(!sb_move_own(a, c->off, id, 26), "%s: accepted", why);
  CHECK(same(a, c->sb1), "%s: bytes changed", why);
}

static void row9_all(void) {
  row9_move(&em, 164, 26, false, 34);          /* room 25.17 -> 25.4 */
  row9_move(&em, 222, 35, true, 34);           /* the same room, 25.17 */
  row9_move(&rs, 164, 26, false, 36);          /* RS offsets */
  CHECK(sap.have, "no corpus Sapphire.sav");
  if (sap.have) {
    CHECK(sb_slot_empty(sap.sb1, sap.off, 0), "Sapphire has a base now");
    row9_refused(&sap, 164, "no own base");
  }
  row9_refused(&em, 12, "id taken by slot 1");
  row9_refused(&em, 221, "the own id again");
  row9_refused(&em, 0, "id 0");
  row9_refused(&em, 250, "no such room");
}

int main(int argc, char** argv) {
  parse_and_write();
  for (int i = 1; i < argc; i++) {
    const char* n = strrchr(argv[i], '/');
    n = n ? n + 1 : argv[i];
    if (strcmp(n, "Emerald.sav") == 0) load(&em, argv[i], G3_VER_EMERALD, PK_EMERALD);
    if (strcmp(n, "Ruby.sav") == 0) load(&rs, argv[i], G3_VER_RS, PK_RS);
    if (strcmp(n, "Sapphire.sav") == 0) load(&sap, argv[i], G3_VER_RS, PK_RS);
  }
  if (!em.have || !rs.have) {
    printf("SKIP (no corpus Emerald.sav + Ruby.sav: only the synthetic part ran)\n");
    return fails ? 1 : 0;
  }
  row1_remove();
  row2_keep();
  row3_clear();
  row4_list();
  row5_landing(&em);
  row5_landing(&rs);
  row6_redraw(&em);
  row6_redraw(&rs);
  row7_entrances(&em);
  row7_entrances(&rs);
  row8_own_not_counted();
  row9_all();
  if (fails) { printf("%d FAILED\n", fails); return 1; }
  printf("host_secretbase_test: OK (parse, write-back, rows 1-9 on Emerald + Ruby + Sapphire)\n");
  return 0;
}
