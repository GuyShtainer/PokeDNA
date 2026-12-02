/* BACKLOG #354 -- prefer the coherent slot over a damaged one (saves the old #353 bug already damaged).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_zs354_damaged_slot_test.c \
 *      source/gen3_save.c source/gen3_mon.c -o /tmp/hp470-lock-zs354 && /tmp/hp470-lock-zs354
 *
 * Fixture: the first 64 KiB of LeafGreen.sav over Ruby.sav (what the pre-#353 build wrote). Slot B is then
 * a mix of two saves (duplicate/missing section ids, mixed counters) with the HIGHER counter, so the old
 * counter rule opened a foreign trainer. Corpus (Guy's own dumps, outside the repo): a missing corpus SKIPS. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <glob.h>
#include "gen3_save.h"
#include "gen3_mon.h"

#define ROMS "/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms"
#define TK "/Users/guyshtainer/VSCodeProjects/gba-toolkit"   /* absolute: worktree-proof (the globs once pointed into docs/) */
#define HEAD 0x10000u
#define NG 5

static int g_fail = 0, g_check = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static const char* const NAMES[NG] = {"Emerald", "FireRed", "LeafGreen", "Ruby", "Sapphire"};
static uint8_t sav[NG][G3_SAVE_FILE_SIZE], img[G3_SAVE_FILE_SIZE];
static uint8_t sb1[G3_SAVEBLOCK1_BYTES];

static int slurp(const char* name, uint8_t* dst) {
  char p[512]; snprintf(p, sizeof p, "%s/%s.sav", ROMS, name);
  FILE* f = fopen(p, "rb"); if (!f) return 0;
  size_t n = fread(dst, 1, G3_SAVE_FILE_SIZE, f); fclose(f);
  return n == G3_SAVE_FILE_SIZE;
}
/* P470 LOCK D-1: the game of the image under test (0 Emerald, 1 FRLG, 2 RS, as pdna_main derives g_game); -1 = do not apply
 * the exact per-game lock (mixed fixtures); 3 = auto (corpus files of unknown game: the first game whose sizes the slot fits). */
static int g_cg = -1, g_cgr = 0;
static const uint16_t GZ0[3] = {3884, 3876, 2192}, GZ4[3] = {3848, 3816, 3136};
static bool parse(const uint8_t* b, uint32_t sz, Gen3SaveInfo* in) {
  memset(in, 0, sizeof *in);
  if (!(gen3_parse_into(b, sz, in, sb1) && in->valid)) return false;
  if (g_cg >= 0 && !in->game_loads_other) {                       /* the same step pdna_main runs once g_game is known */
    int lo = g_cg == 3 ? 0 : g_cg, hi = g_cg == 3 ? 2 : g_cg, found = -1;
    for (int c = lo; c <= hi && found < 0; c++) if (gen3_slot_exact_ok(b, sz, in->slot, GZ0[c], GZ4[c])) found = c;
    if (g_cg == 3 && found >= 0) g_cgr = found;
    if (found < 0) { in->ours_rejected = true; in->game_loads_other = true; }
  }
  return true;
}
static int same_trainer(const Gen3SaveInfo* a, const Gen3SaveInfo* b) {
  return strcmp(a->trainer_name, b->trainer_name) == 0 && a->tid_public == b->tid_public && a->tid_secret == b->tid_secret;
}


/* ---- P470 LOCK: an independent model of the GAME's loader (pokeemerald save.c GetSaveValidStatus + CopySaveSlotData,
 * reference only, numbers not code) used as the oracle for the fuzz below. A slot is OK when every one of the 14 sectors
 * has the signature and a checksum over the PER-ID size (per-game sizes for ids 0 / 4, 2000 for 13, else 3968) and the 14
 * ids are all present; gSaveCounter = the counter of the last checksum-valid sector of the slot the game prefers
 * (higher counter; one OK slot wins; none = nothing loads); the data is read from slot gSaveCounter % 2. */
static uint32_t gsz(unsigned id) { int c = g_cg == 3 ? g_cgr : (g_cg < 0 ? 0 : g_cg);
  return id == 0 ? GZ0[c] : id == 4 ? GZ4[c] : id == 13 ? 2000u : 3968u; }
static uint16_t rd16o(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32o(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
typedef struct { bool ok[2]; bool any; int loaded; uint32_t counter; } Oracle;
static void oracle(const uint8_t* b, Oracle* o) {
  uint32_t ctr[2] = {0, 0};
  memset(o, 0, sizeof *o); o->loaded = -1;
  for (int sl = 0; sl < 2; sl++) {
    uint32_t flags = 0;
    for (int p = 0; p < 14; p++) {
      const uint8_t* sec = b + (uint32_t)sl * G3_SLOT_BYTES + (uint32_t)p * G3_SECTOR_SIZE;
      unsigned id = rd16o(sec + G3_OFF_ID);
      if (rd32o(sec + G3_OFF_SIGNATURE) != G3_SIGNATURE || id >= 14) continue;
      if (gen3_checksum(sec, (uint16_t)gsz(id)) == rd16o(sec + G3_OFF_CHECKSUM)) { ctr[sl] = rd32o(sec + G3_OFF_COUNTER); flags |= 1u << id; }
    }
    o->ok[sl] = flags == 0x3FFFu;
  }
  if (!o->ok[0] && !o->ok[1]) return;
  o->any = true;
  if (o->ok[0] && o->ok[1]) {                                      /* the game's own -1/0 wrap rule: 0 is NEWER than 0xFFFFFFFF */
    if (ctr[0] == 0xFFFFFFFFu && ctr[1] == 0u) o->counter = ctr[1];
    else if (ctr[1] == 0xFFFFFFFFu && ctr[0] == 0u) o->counter = ctr[0];
    else o->counter = ctr[0] < ctr[1] ? ctr[1] : ctr[0];
  } else o->counter = o->ok[0] ? ctr[0] : ctr[1];
  o->loaded = (int)(o->counter & 1u);
}
/* the residual: PokeDNA would let the user edit (parses, game_loads_other clear) but the game loads a different slot
 * than the one shown, or loads the shown slot while its own test rejects it */
static bool residual(const uint8_t* b, uint32_t sz, Gen3SaveInfo* in) {
  Oracle o;
  if (!parse(b, sz, in) || in->game_loads_other) return false;
  oracle(b, &o);
  return o.any && (o.loaded != in->slot || !o.ok[in->slot]);
}
static uint32_t g_rng = 0x2468ACE1u;
static uint32_t rnd(uint32_t n) { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) % n; }
static void fixck(uint8_t* sec) { uint16_t c = gen3_checksum(sec, G3_SECTOR_DATA_SIZE); sec[G3_OFF_CHECKSUM] = (uint8_t)c; sec[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8); }
static uint8_t* secp(uint8_t* b, int sl, int p) { return b + (uint32_t)sl * G3_SLOT_BYTES + (uint32_t)p * G3_SECTOR_SIZE; }
static void mutate(uint8_t* b) {
  int sl = (int)rnd(2), p = (int)rnd(14), q = (int)rnd(14);
  switch (rnd(14)) {
    case 0: for (int i = 0; i < 14; i++) secp(b, sl, i)[G3_OFF_COUNTER] += (uint8_t)(1 + rnd(3)); break;           /* slot-wide counter shift (parity) */
    case 1: secp(b, sl, p)[G3_OFF_COUNTER] += (uint8_t)(1 + rnd(3)); break;                                       /* one torn counter */
    case 2: { uint8_t* a = secp(b, sl, p); uint8_t* c = secp(b, sl, q);                                          /* swap two sector labels, sums re-fixed */
              uint16_t ia = rd16o(a + G3_OFF_ID), ic = rd16o(c + G3_OFF_ID);
              a[G3_OFF_ID] = (uint8_t)ic; a[G3_OFF_ID + 1] = (uint8_t)(ic >> 8); c[G3_OFF_ID] = (uint8_t)ia; c[G3_OFF_ID + 1] = (uint8_t)(ia >> 8);
              fixck(a); fixck(c); } break;
    case 3: { uint8_t* a = secp(b, sl, p); a[(uint32_t)rnd(3968)] ^= (uint8_t)(1 + rnd(255)); } break;             /* stale checksum */
    case 4: { uint8_t* a = secp(b, sl, p); a[3884u + rnd(84)] ^= (uint8_t)(1 + rnd(255)); fixck(a); } break;      /* tail byte, sum re-fixed */
    case 11: { uint8_t* a = secp(b, sl, p); unsigned id = rd16o(a + G3_OFF_ID); unsigned n = id == 0 ? GZ0[g_cg] : id == 4 ? GZ4[g_cg] : 2000u;
               if (n < 3968u) { a[n + rnd(3968u - n)] ^= (uint8_t)(1 + rnd(255)); fixck(a); } } break;   /* byte in [game size, 3968), sum re-fixed */
    case 12: { uint8_t* a = secp(b, sl, p); a[G3_OFF_COUNTER] = 0; a[G3_OFF_COUNTER+1] = 0; a[G3_OFF_COUNTER+2] = 0; a[G3_OFF_COUNTER+3] = 0; } break; /* counter 0 */
    case 13: { uint8_t* a = secp(b, sl, p); for (int i = 0; i < 4; i++) a[G3_OFF_COUNTER+i] = 0xFF; } break;                       /* counter -1 */
    case 5: { uint8_t t[G3_SLOT_BYTES]; memcpy(t, b, G3_SLOT_BYTES); memcpy(b, b + G3_SLOT_BYTES, G3_SLOT_BYTES); memcpy(b + G3_SLOT_BYTES, t, G3_SLOT_BYTES); } break; /* swap slots */
    case 6: secp(b, sl, p)[G3_OFF_SIGNATURE] ^= 0xFF; break;
    case 7: memcpy(b + (uint32_t)(1 - sl) * G3_SLOT_BYTES, b + (uint32_t)sl * G3_SLOT_BYTES, G3_SLOT_BYTES); break; /* mirror: a tie */
    case 8: memset(b + (uint32_t)sl * G3_SLOT_BYTES, 0xFF, G3_SLOT_BYTES); break;                                  /* erase a slot */
    case 9: { uint8_t* a = secp(b, sl, p); a[G3_OFF_ID] = (uint8_t)rnd(14); fixck(a); } break;                      /* free relabel (dup ids) */
    default: { uint8_t* a = secp(b, sl, p); uint16_t c = (uint16_t)(rnd(2) ? 0 : rnd(3) ? 4 : 13);                  /* relabel a full-size sector as 0/4/13 */
               a[G3_OFF_ID] = (uint8_t)c; a[G3_OFF_ID + 1] = 0; fixck(a); } break;
  }
}

int main(void) {
  for (int g = 0; g < NG; g++)
    if (!slurp(NAMES[g], sav[g])) { printf("SKIP (corpus %s.sav not present under %s)\n", NAMES[g], ROMS); return 0; }
  enum { EM, FR, LG, RU, SA };

  /* 1. the reported fixture */
  memcpy(img, sav[RU], sizeof img); memcpy(img, sav[LG], HEAD);
  Gen3SaveInfo lg64, d;
  CHECK(parse(sav[LG], HEAD, &lg64), "LeafGreen 64K head parses");
  CHECK(parse(img, G3_SAVE_FILE_SIZE, &d), "damaged image parses");
  CHECK(strcmp(d.trainer_name, "poop") == 0, "damaged image opens on poop, got '%s'", d.trainer_name);
  CHECK(d.damaged_fallback, "damaged_fallback set");
  CHECK(d.slot == 0 && !d.slot_damaged[0] && d.slot_damaged[1], "slot A intact/chosen, slot B flagged (slot %d dmg %d%d)", d.slot, d.slot_damaged[0], d.slot_damaged[1]);
  CHECK(!d.game_loads_other, "LG/RU fixture: the game rejects the damaged copy (ids missing), flag clear");
  CHECK(d.counter[1] > d.counter[0], "fixture really has the higher damaged counter (%u vs %u)", (unsigned)d.counter[1], (unsigned)d.counter[0]);
  printf("  fixture: slot=%d ctr=[%u,%u] name=%s fallback=%d\n", d.slot, (unsigned)d.counter[0], (unsigned)d.counter[1], d.trainer_name, d.damaged_fallback);

  /* 2. pristine corpus: counter rule unchanged, nothing flagged */
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo in;
    CHECK(parse(sav[g], G3_SAVE_FILE_SIZE, &in), "%s parses", NAMES[g]);
    int want = (in.counter[1] > in.counter[0]) ? 1 : 0;
    CHECK(in.slot == want, "%s: slot %d, counter rule says %d", NAMES[g], in.slot, want);
    CHECK(!in.game_loads_other && !in.ours_rejected, "%s: game_loads_other / ours_rejected clear", NAMES[g]);
    CHECK(!in.damaged_fallback && !in.slot_damaged[0] && !in.slot_damaged[1], "%s: flags clear (%d%d fb %d)", NAMES[g], in.slot_damaged[0], in.slot_damaged[1], in.damaged_fallback);
    CHECK(gen3_slot_consistent(sav[g], G3_SAVE_FILE_SIZE, 0) && gen3_slot_consistent(sav[g], G3_SAVE_FILE_SIZE, 1), "%s: both slots consistent", NAMES[g]);
    Gen3SaveInfo h;   /* 64 KiB view: slot B absent, never flagged */
    CHECK(parse(sav[g], HEAD, &h) && h.slot == 0 && !h.damaged_fallback && !h.slot_damaged[1], "%s 64K: blank/absent slot B not flagged", NAMES[g]);
  }

  /* 3. hand-built torn slot: bump ONE sector's counter in the newer slot -- first, middle and last physical sector
   *    (sector 0 is the reference the others are compared against; sector 13 is the one the game takes the counter from) */
  static const int TORN[14] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};   /* every sector (re-verify F3) */
  for (int g = 0; g < NG; g++) for (int k = 0; k < 14; k++) {
    Gen3SaveInfo in, t;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    memcpy(img, sav[g], sizeof img);
    uint32_t off = (uint32_t)in.slot * G3_SLOT_BYTES + (uint32_t)TORN[k] * G3_SECTOR_SIZE + G3_OFF_COUNTER;
    img[off]++;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s torn@%d parses", NAMES[g], TORN[k]);
    CHECK(t.slot_damaged[in.slot] && !t.slot_damaged[1 - in.slot], "%s torn@%d: newer slot flagged only", NAMES[g], TORN[k]);
    CHECK(t.slot == 1 - in.slot && t.damaged_fallback, "%s torn@%d: falls back to the older intact slot (slot %d)", NAMES[g], TORN[k], t.slot);
    /* the game never compares counters and takes the slot counter from the LAST sector (13): it still loads the newer slot */
    CHECK(t.game_loads_other, "%s torn@%d: the GAME still loads the damaged newer slot", NAMES[g], TORN[k]);
  }

  /* 3b. duplicate id with ONE counter throughout (counters alone cannot see it): sector 5 relabelled 6 */
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo in, t;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    memcpy(img, sav[g], sizeof img);
    uint32_t off = (uint32_t)in.slot * G3_SLOT_BYTES + 5u * G3_SECTOR_SIZE + G3_OFF_ID;
    CHECK(img[off] == 5 || img[off] == 6 || img[off] < 14, "%s: id byte located", NAMES[g]);
    img[off] = 6;   /* little-endian low byte; high byte stays 0 */
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s dup-id parses", NAMES[g]);
    CHECK(!gen3_slot_consistent(img, G3_SAVE_FILE_SIZE, in.slot), "%s dup-id: slot not consistent", NAMES[g]);
    CHECK(t.slot == 1 - in.slot && t.damaged_fallback, "%s dup-id: falls back (slot %d)", NAMES[g], t.slot);
    CHECK(!t.game_loads_other, "%s dup-id: the game rejects it too (id missing)", NAMES[g]);
  }

  /* 3d. #361: a complete-ids slot with ONE bad sector checksum is rejected by the game too.
   *     Covered ids (1-3, 5-12): torn counter on a DIFFERENT sector so the slot is damaged+id-complete, then
   *     flip a data byte (checksum left stale) -> game_loads_other FALSE. Exempt ids 0/4/13 (per-game sizes) stay
   *     "game loads" (we never guess a size). */
  for (int g = 0; g < NG; g++) for (int id = 0; id < 14; id++) {
    Gen3SaveInfo in, t;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    memcpy(img, sav[g], sizeof img);
    int sec = gen3_find_section(img, in.slot, id);
    CHECK(sec >= 0, "%s id %d located", NAMES[g], id);
    uint32_t base = (uint32_t)in.slot * G3_SLOT_BYTES;
    img[base + (uint32_t)((sec + 1) % 14) * G3_SECTOR_SIZE + G3_OFF_COUNTER]++;          /* damage the slot (torn counter) */
    img[base + (uint32_t)sec * G3_SECTOR_SIZE + 0x10] ^= 0x5A;                           /* stale checksum on `id` */
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s bad-cks@%d parses", NAMES[g], id);
    int exempt = (id == 0 || id == 4 || id == 13);
    CHECK(t.slot_damaged[in.slot], "%s bad-cks@%d: newer slot damaged", NAMES[g], id);
    CHECK(t.game_loads_other == exempt, "%s bad-cks@%d: game_loads_other %d, want %d", NAMES[g], id, t.game_loads_other, exempt);
  }

  /* 3e. #363: the GAME rejects the slot we show while it accepts the other -> game_loads_other + ours_rejected.
   *     N = the newer slot of the pristine save, Ol = the older one.
   *     C: neither slot damaged, ONE sector of N has a stale checksum (any id 0..13) -- the game rejects N.
   *        Before #363 only the other-slot test was strict, so this slipped through unlocked (ids 0/4/13 included).
   *     A: Ol torn (a mid-slot counter -2, ids complete) + N consistent but id-0 checksum bad.
   *     B: Ol torn + N missing a sector (both damaged).
   *     D: a TIE -- Ol is a copy of N with one torn sector: equal last-sector counters are uncertain -> lock. */
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo in, t;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    int N = in.slot, O = 1 - N;
    uint32_t bn = (uint32_t)N * G3_SLOT_BYTES, bo = (uint32_t)O * G3_SLOT_BYTES;
    for (int id = 0; id < 14; id++) {                                              /* C */
      memcpy(img, sav[g], sizeof img);
      int sec = gen3_find_section(img, N, id);
      img[bn + (uint32_t)sec * G3_SECTOR_SIZE + 0x10] ^= 0x5A;
      CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s C@%d parses", NAMES[g], id);
      CHECK(t.slot == N && !t.slot_damaged[0] && !t.slot_damaged[1], "%s C@%d: shows the newer slot, nothing structurally damaged", NAMES[g], id);
      CHECK(t.game_loads_other && t.ours_rejected, "%s C@%d: game_loads_other %d ours_rejected %d", NAMES[g], id, t.game_loads_other, t.ours_rejected);
    }
    memcpy(img, sav[g], sizeof img);                                               /* A */
    img[bo + 5u * G3_SECTOR_SIZE + G3_OFF_COUNTER] -= 2;
    img[bn + (uint32_t)gen3_find_section(img, N, 0) * G3_SECTOR_SIZE + 0x10] ^= 0x5A;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s A parses", NAMES[g]);
    CHECK(t.slot == N && t.slot_damaged[O] && !t.slot_damaged[N] && t.game_loads_other && t.ours_rejected,
          "%s A: slot %d dmg %d%d loads_other %d rej %d", NAMES[g], t.slot, t.slot_damaged[0], t.slot_damaged[1], t.game_loads_other, t.ours_rejected);
    memcpy(img, sav[g], sizeof img);                                               /* B */
    img[bo + 5u * G3_SECTOR_SIZE + G3_OFF_COUNTER] -= 2;
    img[bn + 3u * G3_SECTOR_SIZE + G3_OFF_SIGNATURE] ^= 0xFF;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s B parses", NAMES[g]);
    CHECK(t.slot == N && t.slot_damaged[O] && t.slot_damaged[N] && t.game_loads_other && t.ours_rejected,
          "%s B: slot %d dmg %d%d loads_other %d rej %d", NAMES[g], t.slot, t.slot_damaged[0], t.slot_damaged[1], t.game_loads_other, t.ours_rejected);
    memcpy(img, sav[g], sizeof img);                                               /* D (tie) */
    memcpy(img + bo, img + bn, G3_SLOT_BYTES);
    img[bo + 5u * G3_SECTOR_SIZE + G3_OFF_COUNTER] -= 2;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s D parses", NAMES[g]);
    CHECK(t.slot_damaged[O] && !t.slot_damaged[N] && t.game_loads_other && !t.ours_rejected,
          "%s D (tie): dmg %d%d loads_other %d rej %d", NAMES[g], t.slot_damaged[0], t.slot_damaged[1], t.game_loads_other, t.ours_rejected);
    memcpy(img, sav[g], sizeof img);                                               /* E: neither slot passes -> no flag (review-zv F1) */
    img[bn + (uint32_t)gen3_find_section(img, N, 0) * G3_SECTOR_SIZE + 0x10] ^= 0x5A;
    img[bo + 3u * G3_SECTOR_SIZE + G3_OFF_SIGNATURE] ^= 0xFF;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s E parses", NAMES[g]);
    CHECK(t.slot == N && !t.game_loads_other && !t.ours_rejected,
          "%s E (neither passes): slot %d loads_other %d rej %d", NAMES[g], t.slot, t.game_loads_other, t.ours_rejected);
  }

  /* 3f. the 3968-byte sum equals the stored (per-game-size) checksum on EVERY genuine corpus sector -- the claim
   *     the strict ids 0/4/13 test rests on (genuine tails are zero). 5 games x 2 slots x 14 = 140 sectors. */
  { int n = 0;
    for (int g = 0; g < NG; g++) for (int sl = 0; sl < 2; sl++) for (int p = 0; p < 14; p++) {
      const uint8_t* sec = sav[g] + (uint32_t)sl * G3_SLOT_BYTES + (uint32_t)p * G3_SECTOR_SIZE;
      CHECK(gen3_checksum(sec, G3_SECTOR_DATA_SIZE) == (uint16_t)(sec[G3_OFF_CHECKSUM] | (sec[G3_OFF_CHECKSUM + 1] << 8)),
            "%s slot %d sector %d: 3968-byte sum != stored", NAMES[g], sl, p);
      n++;
    }
    CHECK(n == 140, "140 corpus sectors checked (%d)", n); }

  /* 3c. a LONE damaged slot A (slot B erased) still opens: nothing intact to prefer, nothing to warn about */
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo in, t;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    memcpy(img, sav[g], sizeof img);
    memset(img + G3_SLOT_BYTES, 0xFF, G3_SLOT_BYTES);
    img[5u * G3_SECTOR_SIZE + G3_OFF_COUNTER]++;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s lone damaged A parses", NAMES[g]);
    CHECK(t.slot == 0 && t.slot_damaged[0] && !t.damaged_fallback && !t.game_loads_other,
          "%s lone damaged A: slot %d dmg %d fb %d game_other %d", NAMES[g], t.slot, t.slot_damaged[0], t.damaged_fallback, t.game_loads_other);
  }

  /* 4. all 20 head-over-tail pairs open on the head's trainer */
  int pairs = 0;
  for (int h = 0; h < NG; h++) for (int t = 0; t < NG; t++) {
    if (h == t) continue;
    Gen3SaveInfo ref, o;
    memcpy(img, sav[t], sizeof img); memcpy(img, sav[h], HEAD);
    CHECK(parse(sav[h], HEAD, &ref) && parse(img, G3_SAVE_FILE_SIZE, &o), "%s over %s parses", NAMES[h], NAMES[t]);
    CHECK(same_trainer(&ref, &o) && o.slot == 0, "%s head over %s tail: opened '%s' slot %d, want '%s'", NAMES[h], NAMES[t], o.trainer_name, o.slot, ref.trainer_name);
    CHECK(o.damaged_fallback == (o.counter[1] > o.counter[0]), "%s over %s: damaged_fallback %d vs counters %u/%u", NAMES[h], NAMES[t], o.damaged_fallback, (unsigned)o.counter[0], (unsigned)o.counter[1]);
    /* the GAME loads the damaged tail slot B exactly when its complete ids + last-sector counter beat slot A's */
    CHECK(o.game_loads_other == ((h == LG && (t == FR || t == SA)) || (h == SA && t == FR)),
          "%s over %s: game_loads_other %d", NAMES[h], NAMES[t], o.game_loads_other);
    CHECK(!o.ours_rejected, "%s over %s: the shown (intact) head slot is never rejected (#363)", NAMES[h], NAMES[t]);
    pairs++;
  }
  CHECK(pairs == 20, "20 pairs");

  /* 5. P470 LOCK. 5a: the real corpus -- every genuine save read gets 0 false locks (no flag set, slot editable) and
   *     agrees with the game model. The count actually READ is printed: fewer than the 21 saves the review used = unproven. */
  { static const char* const pat[] = { ROMS "/*.sav", TK "/projects/PokeDNA/tests/fixtures/*.sav", TK "/projects/PokeLinkSim/tests/fixtures/*.sav",
                                  TK "/projects/rec2mp4/local/*.sav", TK "/projects/rec2mp4/local/alt-saves/*.sav",
                                  TK "/projects/PokeDNA/docs/emu-proofs/*/*.sav", TK "/projects/emerald-express/tmp/fixtures/p15-oldsaves/*.sav" };
    static uint8_t cbuf[G3_SAVE_FILE_SIZE];
    int read = 0, locked = 0, modelbad = 0;
    g_cg = 3;
    for (size_t pi = 0; pi < sizeof pat / sizeof *pat; pi++) {
      glob_t gl; if (glob(pat[pi], 0, NULL, &gl) != 0) continue;
      for (size_t k = 0; k < gl.gl_pathc; k++) {
        FILE* f = fopen(gl.gl_pathv[k], "rb"); if (!f) continue;
        size_t n = fread(cbuf, 1, sizeof cbuf, f); fclose(f);
        if (n != G3_SAVE_FILE_SIZE) continue;
        Gen3SaveInfo t; Oracle o;
        read++;
        if (!parse(cbuf, G3_SAVE_FILE_SIZE, &t)) { printf("  corpus %s: does not parse (not a Gen-3 save)\n", gl.gl_pathv[k]); read--; continue; }
        oracle(cbuf, &o);
        { uint8_t sb2b[G3_SECTOR_DATA_SIZE]; PkMon pm[6]; bool fr = false;           /* fix2: and through the REAL detection mapping */
          memcpy(sb2b, secp(cbuf, t.slot, gen3_find_section(cbuf, t.slot, 0)), sizeof sb2b);
          (void)pk_read_party_auto(sb1, pm, &fr);
          if (!gen3_exact_ok_for(cbuf, G3_SAVE_FILE_SIZE, t.slot, fr, (int)t.version_guess, t.bases_em == t.bases_rs, sb1, sb2b)) { locked++; printf("  !! false lock (real detection): %s\n", gl.gl_pathv[k]); } }
        if (t.game_loads_other || t.counter_parity || t.counter_tie /*NEW*/ || t.ours_rejected) { locked++; printf("  !! false lock: %s\n", gl.gl_pathv[k]); }
        if (!o.any || o.loaded != t.slot) { modelbad++; printf("  !! model disagrees on %s: loaded %d slot %d\n", gl.gl_pathv[k], o.loaded, t.slot); }
      }
      globfree(&gl);
    }
    CHECK(read >= 8, "corpus: only %d genuine saves read", read);
    CHECK(locked == 0, "corpus: %d false locks", locked);
    CHECK(modelbad == 0, "corpus: %d saves where the game model loads another slot", modelbad);
    printf("host_zs354: P470 corpus: %d genuine saves read, %d false locks, %d model disagreements (the review used 16: %s)\n",
           read, locked, modelbad, read >= 16 ? "matched" : "fewer read here -> the rest is UNPROVEN"); }

  g_cg = -1;
  /* 5b. the fuzz: seeded 1-3 mutations of each genuine base, 6000 images per game; count the residual. */
  { int residual_n = 0, total = 0, locked_n = 0;
    for (int g = 0; g < NG; g++) for (int it = 0; it < 6000; it++) {
      Gen3SaveInfo t;
      g_cg = g == 0 ? 0 : g <= 2 ? 1 : 2;
      memcpy(img, sav[g], sizeof img);
      for (int m = 1 + (int)rnd(3); m > 0; m--) mutate(img);
      total++;
      if (residual(img, G3_SAVE_FILE_SIZE, &t)) residual_n++;
      else if (t.game_loads_other) locked_n++;
    }
    printf("host_zs354: P470 fuzz: %d images, %d locked, residual (game rejects, PokeDNA would edit) = %d\n", total, locked_n, residual_n);
    CHECK(residual_n == 0, "fuzz residual %d, want 0", residual_n); }

  /* 5c. the three new locks on a pristine save, each by itself */
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo in, t;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    int N = in.slot;
    g_cg = g == 0 ? 0 : g <= 2 ? 1 : 2;
    uint32_t bn = (uint32_t)N * G3_SLOT_BYTES;
    memcpy(img, sav[g], sizeof img);                                   /* F5: every sector of N shifted by one -> parity wrong, all else intact */
    for (int i = 0; i < 14; i++) img[bn + (uint32_t)i * G3_SECTOR_SIZE + G3_OFF_COUNTER]++;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s F5 parses", NAMES[g]);
    CHECK(t.game_loads_other && t.counter_parity /*NEW*/ && !t.ours_rejected, "%s F5 parity: loads_other %d", NAMES[g], t.game_loads_other);
    memcpy(img, sav[g], sizeof img);                                   /* F7: a full-size section (nonzero past 3884) relabelled id 0, id 0 relabelled in its place, sums re-fixed to 3968 */
    { int rid = -1;                                                    /* a full-size section whose bytes past 3884 are not all zero */
      for (int id = 1; id < 14 && rid < 0; id++) {
        if (id == 4) continue;
        const uint8_t* q = secp(img, N, gen3_find_section(img, N, id));
        for (int k = 3884; k < 3968; k++) if (q[k]) { rid = id; break; }
      }
      CHECK(rid > 0, "%s F7: a section with a nonzero tail exists", NAMES[g]);
      uint8_t* a = secp(img, N, gen3_find_section(img, N, 0)); uint8_t* c = secp(img, N, gen3_find_section(img, N, rid));
      a[G3_OFF_ID] = (uint8_t)rid; c[G3_OFF_ID] = 0; fixck(a); fixck(c); }
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s F7 parses", NAMES[g]);
    CHECK(t.ours_rejected && t.game_loads_other, "%s F7 id-swapped SB1 locks: rej %d loads_other %d", NAMES[g], t.ours_rejected, t.game_loads_other);
    memcpy(img, sav[g], sizeof img);                                   /* F6: older slot an exact copy of N -> equal counters, both intact */
    memcpy(img + (uint32_t)(1 - N) * G3_SLOT_BYTES, img + bn, G3_SLOT_BYTES);
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s F6 parses", NAMES[g]);
    CHECK(t.counter_tie /*NEW*/ && t.game_loads_other && !t.slot_damaged[0] && !t.slot_damaged[1], "%s F6 tie: tie %d loads_other %d", NAMES[g], 0, t.game_loads_other);
  }

  /* D-1 pin: a PURE label swap of ids 0 and 4 (no checksum touched) on every game's shown slot must LOCK (the review's T1:
   * on Ruby/Sapphire the sizes differ, so the swapped sectors fail the game's per-id sum; a wrong unlock before the fix). */
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo in, t;
    g_cg = g == 0 ? 0 : g <= 2 ? 1 : 2;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    memcpy(img, sav[g], sizeof img);
    uint8_t* a = secp(img, in.slot, gen3_find_section(img, in.slot, 0)); uint8_t* c = secp(img, in.slot, gen3_find_section(img, in.slot, 4));
    a[G3_OFF_ID] = 4; c[G3_OFF_ID] = 0;
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s 0<->4 swap parses", NAMES[g]);
    CHECK(t.game_loads_other, "%s pure 0<->4 label swap LOCKS (T1)", NAMES[g]);
    /* T3/T4: a nonzero byte in [game size, 3968) with the sum re-fixed */
    memcpy(img, sav[g], sizeof img);
    a = secp(img, in.slot, gen3_find_section(img, in.slot, 0)); a[GZ0[g_cg] + 1] = 0x5A; fixck(a);
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t) && t.game_loads_other && t.ours_rejected, "%s id0 tail byte past %u locks (T3)", NAMES[g], GZ0[g_cg]);
    memcpy(img, sav[g], sizeof img);
    c = secp(img, in.slot, gen3_find_section(img, in.slot, 4)); c[GZ4[g_cg] + 1] = 0x5A; fixck(c);
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t) && t.game_loads_other && t.ours_rejected, "%s id4 tail byte past %u locks (T4)", NAMES[g], GZ4[g_cg]);
    /* D-2 / T2: slot 0 counter 0 (all sectors), slot 1 counter 0xFFFFFFFF, both intact: the game reads slot 0 (0 is newer);
     * PokeDNA shows slot 1 -> must lock. The mirrored case (slot 1 = 0, slot 0 = -1) shows slot 1 = the game's pick: no wrap lock. */
    memcpy(img, sav[g], sizeof img);
    for (int sl = 0; sl < 2; sl++) for (int i = 0; i < 14; i++) {
      uint8_t* q = secp(img, sl, i); uint8_t v = sl ? 0xFF : 0x00;
      for (int k = 0; k < 4; k++) q[G3_OFF_COUNTER + k] = v;
    }
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s T2 parses", NAMES[g]);
    CHECK(t.game_loads_other, "%s T2 counter 0 vs -1: locked (slot %d)", NAMES[g], t.slot);
  }


  /* ---- P470 LOCK FIX 2: pins THROUGH THE REAL DETECTION (parse -> pk_read_party_auto -> version_guess -> the one
   * mapping pdna_main calls, gen3_exact_ok_for). No game is passed in. ---- */
  g_cg = -1;
  for (int pin = 0; pin < 2; pin++) {          /* 0 = Sapphire (tied 0/0 bases, RS), 1 = FireRed with an emptied party */
    const int N0 = pin == 0 ? SA : FR;
    Gen3SaveInfo in0, t;
    parse(sav[N0], G3_SAVE_FILE_SIZE, &in0);
    int N = in0.slot, O = 1 - N;
    memcpy(img, sav[N0], sizeof img);
    if (pin == 0) {                                  /* RS: Battle-Tower-like word at SB2 0xAC; newer slot gets junk the game's sizes hide */
      for (int sl = 0; sl < 2; sl++) {
        uint8_t* a = secp(img, sl, gen3_find_section(img, sl, 0));
        a[0xAC] = 0xC1; a[0xAD] = 0xCF; a[0xAE] = 0xD3; a[0xAF] = 0xFF;
        uint16_t c = gen3_checksum(a, 2192); a[G3_OFF_CHECKSUM] = (uint8_t)c; a[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8);   /* the game's own sum */
      }
      uint8_t* a = secp(img, N, gen3_find_section(img, N, 0)); uint8_t* c4 = secp(img, N, gen3_find_section(img, N, 4));
      a[3000] = 0x5A; c4[3500] = 0x5A; fixck(a); fixck(c4);   /* newer slot: junk past the RS sizes, sums over 3968 (the game's 2192 sum now fails) */
    } else {                                         /* FRLG: empty party in the shown slot, junk past FRLG's 3876 in id 0, sum over 3884 */
      uint8_t* b1 = secp(img, N, gen3_find_section(img, N, 1));
      memset(b1 + 0x34, 0, 4); fixck(b1);
      uint8_t* a = secp(img, N, gen3_find_section(img, N, 0));
      a[3880] = 0x5A; { uint16_t c = gen3_checksum(a, 3884); a[G3_OFF_CHECKSUM] = (uint8_t)c; a[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8); }
    }
    (void)O;
    memset(&t, 0, sizeof t);
    bool ok = gen3_parse_into(img, G3_SAVE_FILE_SIZE, &t, sb1) && t.valid;
    CHECK(ok && t.slot == N, "fix2 pin %d parses on slot %d", pin, N);
    uint8_t sb2b[G3_SECTOR_DATA_SIZE]; PkMon pm[6]; bool fr = false;
    memcpy(sb2b, secp(img, t.slot, gen3_find_section(img, t.slot, 0)), sizeof sb2b);
    (void)pk_read_party_auto(sb1, pm, &fr);
    bool tie = t.bases_em == t.bases_rs;
    CHECK(!t.game_loads_other, "fix2 pin %d: nothing but the exact lock can see it (parse alone leaves it unlocked)", pin);
    CHECK(tie && t.version_guess == G3_VER_EMERALD && !fr, "fix2 pin %d really is misdetected as Emerald (tie %d guess %d frlg %d)", pin, tie, (int)t.version_guess, fr);
    bool xok = gen3_exact_ok_for(img, G3_SAVE_FILE_SIZE, t.slot, fr, (int)t.version_guess, tie, sb1, sb2b);
    CHECK(!xok, "fix2 pin %d (%s): the exact lock LOCKS the slot the game rejects", pin, NAMES[N0]);
    CHECK(t.other_ok, "fix2 pin %d: the other copy loads in game (other_ok)", pin);
    /* healthy transforms still unlock: the pristine corpus save of the same game */
    memcpy(img, sav[N0], sizeof img);
    memset(&t, 0, sizeof t); gen3_parse_into(img, G3_SAVE_FILE_SIZE, &t, sb1);
    memcpy(sb2b, secp(img, t.slot, gen3_find_section(img, t.slot, 0)), sizeof sb2b);
    (void)pk_read_party_auto(sb1, pm, &fr);
    CHECK(gen3_exact_ok_for(img, G3_SAVE_FILE_SIZE, t.slot, fr, (int)t.version_guess, t.bases_em == t.bases_rs, sb1, sb2b),
          "fix2 pin %d: pristine %s stays unlocked", pin, NAMES[N0]);
  }
  /* every pristine corpus save, real detection, no false lock */
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo t; uint8_t sb2b[G3_SECTOR_DATA_SIZE]; PkMon pm[6]; bool fr = false;
    memset(&t, 0, sizeof t); gen3_parse_into(sav[g], G3_SAVE_FILE_SIZE, &t, sb1);
    memcpy(sb2b, secp(sav[g], t.slot, gen3_find_section(sav[g], t.slot, 0)), sizeof sb2b);
    (void)pk_read_party_auto(sb1, pm, &fr);
    CHECK(gen3_exact_ok_for(sav[g], G3_SAVE_FILE_SIZE, t.slot, fr, (int)t.version_guess, t.bases_em == t.bases_rs, sb1, sb2b),
          "fix2: pristine %s: no false lock through real detection", NAMES[g]);
  }

  /* fix2 finding 3 (M5): the OTHER copy is damaged with counter 0xFFFFFFFF, the intact shown copy has counter 0: the game's
   * own wrap rule says 0 is NEWER, so the game loads OUR copy. Dropping `!wrap_ours_newer` would call `lo >= ls` and lock. */
  g_cg = -1;
  for (int g = 0; g < NG; g++) {
    Gen3SaveInfo t;
    memcpy(img, sav[g], sizeof img);
    for (int sl = 0; sl < 2; sl++) for (int i = 0; i < 14; i++) {
      uint8_t* q = secp(img, sl, i); uint8_t v = sl ? 0xFF : 0x00;
      for (int k = 0; k < 4; k++) q[G3_OFF_COUNTER + k] = v;
    }
    secp(img, 1, 5)[G3_OFF_COUNTER] = 7;                   /* torn sector: slot 1 is damaged, and still the higher counter */
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t), "%s mirrored wrap parses", NAMES[g]);
    CHECK(t.slot == 0 && t.damaged_fallback && t.other_ok, "%s mirrored wrap: shown slot %d fallback %d other_ok %d", NAMES[g], t.slot, t.damaged_fallback, t.other_ok);
    CHECK(!t.game_loads_other, "%s mirrored wrap (ours 0, other 0xFFFFFFFF): the game loads OURS, no lock (M5)", NAMES[g]);
  }

  /* fix2 finding 4 (M8): a nonzero tail whose 16-bit-lane sum cancels (+1 / -1 in two 32-bit words), so the checksum over
   * the section still matches the stored one. (a) the OTHER copy erased: only gen3_slot_exact_ok's zero-tail loop can see it
   * (all five games, ids 0 and 4). (b) the other copy intact: the strict zero-tail loop of the parse locks it (Emerald/FRLG
   * sizes sit at the strict floor 3884/3848). */
  for (int g = 0; g < NG; g++) for (int which = 0; which < 2; which++) {
    Gen3SaveInfo in, t;
    g_cg = g == 0 ? 0 : g <= 2 ? 1 : 2;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    memcpy(img, sav[g], sizeof img);
    uint8_t* a = secp(img, in.slot, gen3_find_section(img, in.slot, which ? 4 : 0));
    uint32_t n = which ? GZ4[g_cg] : GZ0[g_cg];
    uint16_t before = gen3_checksum(a, G3_SECTOR_DATA_SIZE);
    a[n] = 1; a[n + 4] = 0xFF; a[n + 5] = 0xFF; a[n + 6] = 0xFF; a[n + 7] = 0xFF;
    CHECK(gen3_checksum(a, G3_SECTOR_DATA_SIZE) == before && gen3_checksum(a, (uint16_t)n) == before, "%s id%d: the cancelling tail leaves every checksum unchanged", NAMES[g], which ? 4 : 0);
    memset(img + (uint32_t)(1 - in.slot) * G3_SLOT_BYTES, 0xFF, G3_SLOT_BYTES);       /* (a) other copy erased */
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t) && t.ours_rejected && t.game_loads_other && !t.other_ok,
          "%s id%d cancelling tail, other erased: exact zero-tail locks (rej %d)", NAMES[g], which ? 4 : 0, t.ours_rejected);
  }
  g_cg = -1;

  /* (b) the other copy intact, parse ALONE (no per-game step): the strict zero-tail loop (floor 3884 / 3848) must see it */
  g_cg = -1;
  for (int g = 0; g < NG; g++) for (int which = 0; which < 2; which++) {
    Gen3SaveInfo in, t;
    parse(sav[g], G3_SAVE_FILE_SIZE, &in);
    memcpy(img, sav[g], sizeof img);
    uint8_t* a = secp(img, in.slot, gen3_find_section(img, in.slot, which ? 4 : 0));
    uint32_t n = which ? 3852u : 3888u;
    uint16_t before = gen3_checksum(a, G3_SECTOR_DATA_SIZE);
    a[n] = 1; a[n + 4] = 0xFF; a[n + 5] = 0xFF; a[n + 6] = 0xFF; a[n + 7] = 0xFF;
    CHECK(gen3_checksum(a, G3_SECTOR_DATA_SIZE) == before, "%s id%d: strict-floor cancelling tail leaves the 3968 sum unchanged", NAMES[g], which ? 4 : 0);
    CHECK(parse(img, G3_SAVE_FILE_SIZE, &t) && t.ours_rejected && t.game_loads_other && t.other_ok,
          "%s id%d cancelling tail, other intact: the strict zero-tail loop locks (rej %d)", NAMES[g], which ? 4 : 0, t.ours_rejected);
  }

  for (int g = RU; g <= SA; g++) {                    /* fix3: RS, party emptied, SB1[0x34]=4 -> the FRLG probe wins */
    Gen3SaveInfo in, t; parse(sav[g], G3_SAVE_FILE_SIZE, &in); int N = in.slot;
    memcpy(img, sav[g], sizeof img);
    uint8_t* b1 = secp(img, N, gen3_find_section(img, N, 1)); b1[0x234] = 0; b1[0x34] = 4; fixck(b1);
    uint8_t* a = secp(img, N, gen3_find_section(img, N, 0)); a[3000] = 0x5A; fixck(a);
    memset(&t, 0, sizeof t); gen3_parse_into(img, G3_SAVE_FILE_SIZE, &t, sb1);
    uint8_t sb2b[G3_SECTOR_DATA_SIZE]; PkMon pm[6]; bool fr = false;
    memcpy(sb2b, secp(img, t.slot, gen3_find_section(img, t.slot, 0)), sizeof sb2b);
    (void)pm; fr = true;   /* B470: the detector no longer produces this verdict (host_b470_detect_test pins that); feed it straight in */
    CHECK(!pk_party_is_frlg(sb1, sb2b) && !t.game_loads_other, "fix3 %s: B470 detector says RSE, not FRLG", NAMES[g]);
    CHECK(!gen3_exact_ok_for(img, G3_SAVE_FILE_SIZE, t.slot, fr, (int)t.version_guess, t.bases_em == t.bases_rs, sb1, sb2b),
          "fix3 %s empty party read as FRLG: the exact lock LOCKS the slot the game rejects", NAMES[g]);
  }

  { Gen3SaveInfo in, t; parse(sav[EM], G3_SAVE_FILE_SIZE, &in); int N = in.slot;   /* fix3 defect 3: Emerald, party emptied, SB1[0x34]=4 */
    memcpy(img, sav[EM], sizeof img);
    uint8_t* b1 = secp(img, N, gen3_find_section(img, N, 1)); b1[0x234] = 0; b1[0x34] = 4; fixck(b1);
    memset(&t, 0, sizeof t); gen3_parse_into(img, G3_SAVE_FILE_SIZE, &t, sb1);
    uint8_t sb2b[G3_SECTOR_DATA_SIZE]; PkMon pm[6]; bool fr = false;
    memcpy(sb2b, secp(img, t.slot, gen3_find_section(img, t.slot, 0)), sizeof sb2b);
    (void)pm; fr = pk_party_is_frlg(sb1, sb2b);
    CHECK(!fr, "fix3 Emerald empty party: B470 reads it as RSE (the probe no longer misreads FRLG)");
    CHECK(gen3_exact_ok_for(img, G3_SAVE_FILE_SIZE, t.slot, fr, (int)t.version_guess, t.bases_em == t.bases_rs, sb1, sb2b),
          "fix3 Emerald empty party read as RSE (not FRLG): stays EDITABLE (the intact save is no longer false-locked)");
  }

  /* 5d. fix2 finding 1, the random-image harness: 9 bases x 20,000 images, the REAL chain (parse -> pk_read_party_auto ->
   * version_guess -> gen3_exact_ok_for, no game passed in) against the model of the game's own loader for the base's TRUE
   * game. A "wrong unlock" = the chain leaves the image editable while the game rejects the shown slot or loads the other. */
  { static uint8_t base8[9][G3_SAVE_FILE_SIZE];
    static const int tg[9] = {0, 1, 1, 2, 2, 2, 2, 1, 2};            /* true game: 0 Emerald, 1 FRLG, 2 RS */
    static const int src[9] = {EM, FR, LG, RU, SA, RU, SA, FR, SA};
    for (int b = 0; b < 9; b++) {
      memcpy(base8[b], sav[src[b]], sizeof base8[b]);
      if (b == 5 || b == 6)                                       /* RS with a Battle-Tower-like word at 0xAC, game sums re-fixed */
        for (int sl = 0; sl < 2; sl++) { uint8_t* a = secp(base8[b], sl, gen3_find_section(base8[b], sl, 0));
          a[0xAC] = 0xC1; a[0xAD] = 0xCF; a[0xAE] = 0xD3; a[0xAF] = 0xFF;
          uint16_t c = gen3_checksum(a, 2192); a[G3_OFF_CHECKSUM] = (uint8_t)c; a[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8); }
      if (b == 7)                                                 /* FireRed with an emptied party (both slots) */
        for (int sl = 0; sl < 2; sl++) { uint8_t* b1 = secp(base8[b], sl, gen3_find_section(base8[b], sl, 1)); memset(b1 + 0x34, 0, 4); fixck(b1); }
      if (b == 8)                                                 /* fix3: Sapphire with the party emptied (count 0 at SB1 0x234, both slots) */
        for (int sl = 0; sl < 2; sl++) { uint8_t* b1 = secp(base8[b], sl, gen3_find_section(base8[b], sl, 1)); b1[0x234] = 0; fixck(b1); }
    }
    int wrong = 0, total = 0, locked_n = 0;
    for (int b = 0; b < 9; b++) for (int it = 0; it < 20000; it++) {
      g_cg = tg[b]; total++;
      memcpy(img, base8[b], sizeof img);
      if (tg[b] == 2) {                                           /* junk past the RS sizes the way the report's pin does, sums over 3968 */
        int sl = (int)rnd(2);
        if (rnd(3) == 0) { uint8_t* a = secp(img, sl, gen3_find_section(img, sl, 0)); a[2192u + rnd(1692)] = (uint8_t)(1 + rnd(255)); fixck(a); }
        if (rnd(3) == 0) { uint8_t* a = secp(img, sl, gen3_find_section(img, sl, 4)); a[3136u + rnd(712)] = (uint8_t)(1 + rnd(255)); fixck(a); }
      }
      if (tg[b] == 1 && rnd(3) == 0) {                            /* FRLG: junk past 3876 / 3816, party emptied in a random slot */
        int sl = (int)rnd(2);
        uint8_t* a = secp(img, sl, gen3_find_section(img, sl, 0)); a[3876u + rnd(8)] = (uint8_t)(1 + rnd(255)); fixck(a);
        if (rnd(2)) { uint8_t* b1 = secp(img, sl, gen3_find_section(img, sl, 1)); memset(b1 + 0x34, 0, 4); fixck(b1); }
      }
      if (b == 8) for (int sl = 0; sl < 2; sl++) {                /* fix3: SB1[0x34] = 1..6 (the FRLG probe's party-count byte) + junk past 2192 */
        uint8_t* b1 = secp(img, sl, gen3_find_section(img, sl, 1)); b1[0x34] = (uint8_t)(1 + rnd(6)); fixck(b1);
        if (rnd(2)) { uint8_t* a = secp(img, sl, gen3_find_section(img, sl, 0)); a[2192u + rnd(1692)] = (uint8_t)(1 + rnd(255)); fixck(a); } }
      if (rnd(4) == 0) { int sl = (int)rnd(2); uint8_t* a = secp(img, sl, gen3_find_section(img, sl, 0));   /* a random word at 0xAC, game sum re-fixed */
        uint32_t w = rnd(2) ? 1u : (uint32_t)(rnd(1u << 24) << 8 | rnd(256));
        /* base 8 (RS, empty party): a word of exactly 1 at 0xAC IS FRLG's marker (report defect 6, disclosed: a genuine RS 0xAC is the
         * Battle Tower name, so this needs a 1-char name of code 0x01); the harness leaves that one forgery to the report. */
        if (b == 8 && w == 1u) w = 0xFFu; memcpy(a + 0xAC, &w, 4);
        if (tg[b] == 2) { uint16_t c = gen3_checksum(a, 2192); a[G3_OFF_CHECKSUM] = (uint8_t)c; a[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8); } else fixck(a); }
      for (int m = (int)rnd(3); m > 0; m--) mutate(img);
      Gen3SaveInfo t; memset(&t, 0, sizeof t);
      if (!(gen3_parse_into(img, G3_SAVE_FILE_SIZE, &t, sb1) && t.valid)) continue;
      bool lk = t.game_loads_other || t.counter_parity || t.counter_tie || t.ours_rejected;
      if (!lk) {
        uint8_t sb2b[G3_SECTOR_DATA_SIZE]; PkMon pm[6]; bool fr = false; int s0 = gen3_find_section(img, t.slot, 0);
        if (s0 < 0) continue;
        memcpy(sb2b, secp(img, t.slot, s0), sizeof sb2b);
        (void)pk_read_party_auto(sb1, pm, &fr);
        lk = !gen3_exact_ok_for(img, G3_SAVE_FILE_SIZE, t.slot, fr, (int)t.version_guess, t.bases_em == t.bases_rs, sb1, sb2b);
      }
      if (lk) { locked_n++; continue; }
      Oracle o; oracle(img, &o);
      if (o.any && (o.loaded != t.slot || !o.ok[t.slot])) { wrong++; printf("  wrong unlock: base %d it %d slot %d loaded %d ok %d%d guess %d bases %d/%d\n", b, it, t.slot, o.loaded, o.ok[0], o.ok[1], (int)t.version_guess, t.bases_em, t.bases_rs); }
    }
    printf("host_zs354: P470 fix2 random-image harness (real detection): %d images, %d locked, wrong unlocks = %d\n", total, locked_n, wrong);
    CHECK(wrong == 0, "random-image harness: %d wrong unlocks", wrong); }
  g_cg = -1;

  printf("host_zs354: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}
