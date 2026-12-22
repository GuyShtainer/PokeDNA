/* B559-A: the rules of the second copy (source/save_second.c). Tests 10-15 of docs/B559-lanes/plan.md.
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_save_second_test.c source/save_second.c \
 *      source/gen1_save.c source/gen2_save.c source/gen3_save.c source/journal.c -o /tmp/hsecond && /tmp/hsecond
 *
 * Gen 3 inputs: tests/fixtures (three .sav files). Game Boy inputs: $PDNA_ROMS/gb/{Crystal,Gold,Red}.sav, a missing one prints "skipped". */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "save_second.h"
#include "gen1_save.h"
#include "gen2_save.h"
#include "gen3_save.h"
#include "journal.h"

static int g_fail = 0, g_check = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

#define IMG 131072u
static uint8_t g_em[IMG], g_fr[IMG], g_ru[IMG], g_cr[32768], g_go[32768], g_rd[32768];
static bool h_em, h_fr, h_ru, h_cr, h_go, h_rd;
static uint32_t g_rng = 0x12345678u;
static uint32_t rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

static size_t slurp(const char* path, uint8_t* dst, size_t cap) {
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  size_t n = fread(dst, 1, cap, f);
  fclose(f);
  return n;
}
static uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static const uint8_t* csec(const uint8_t* b, int slot, int pos) { return b + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)pos * G3_SECTOR_SIZE; }
static uint8_t* sec(uint8_t* b, int slot, int pos) { return b + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)pos * G3_SECTOR_SIZE; }
static void fixck(uint8_t* s) { uint16_t c = gen3_checksum(s, G3_SECTOR_DATA_SIZE); s[G3_OFF_CHECKSUM] = (uint8_t)c; s[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8); }

static int active_slot(const uint8_t* img) {
  Gen3SaveInfo in;
  return gen3_parse(img, IMG, &in) ? in.slot : -1;
}
static int pos_of_id(const uint8_t* img, int slot, int id) { return gen3_find_section(img, slot, id); }

/* ---- T10 states ------------------------------------------------------------------------------------ */
static const char* nm(SsState s) { return s == SS_WHOLE ? "WHOLE" : s == SS_LOADS ? "LOADS" : s == SS_DEAD ? "DEAD" : "UNKNOWN"; }

static void t10(void) {
  static uint8_t w[IMG];
  printf("T10 states\n");
  if (h_em) CHECK(ss_state(g_em, IMG) == SS_WHOLE, "Emerald %s", nm(ss_state(g_em, IMG)));
  if (h_fr) CHECK(ss_state(g_fr, IMG) == SS_WHOLE, "FireRed %s", nm(ss_state(g_fr, IMG)));
  if (h_ru) CHECK(ss_state(g_ru, IMG) == SS_WHOLE, "Ruby %s", nm(ss_state(g_ru, IMG)));
  if (h_cr) CHECK(ss_state(g_cr, 32768) == SS_WHOLE, "Crystal %s", nm(ss_state(g_cr, 32768)));
  if (h_rd) CHECK(ss_state(g_rd, 32768) == SS_WHOLE, "Red %s", nm(ss_state(g_rd, 32768)));
  if (h_go) {
    SsState s = ss_state(g_go, 32768);
    /* PIN (measured on this corpus): Gold as shipped is LOADS, its backup copy is stale (plan section 2). */
    printf("  Gold as shipped: %s (pinned LOADS)\n", nm(s));
    CHECK(s == SS_LOADS, "Gold %s", nm(s));
  }
  if (h_em) {
    int a = active_slot(g_em), o = 1 - a, id0;
    CHECK(a >= 0, "active slot");
    memcpy(w, g_em, IMG); memset(w + (uint32_t)o * G3_SLOT_BYTES, 0xFF, G3_SLOT_BYTES);
    CHECK(ss_state(w, IMG) == SS_WHOLE, "Emerald, other slot blanked: %s", nm(ss_state(w, IMG)));
    memcpy(w, g_em, IMG); id0 = pos_of_id(w, a, 0); sec(w, a, id0)[0x40] ^= 1;
    CHECK(ss_state(w, IMG) == SS_LOADS, "one byte flipped in the newer slot: %s", nm(ss_state(w, IMG)));
    memcpy(w, g_em, IMG); id0 = pos_of_id(w, o, 0); sec(w, o, id0)[0x40] ^= 1;
    CHECK(ss_state(w, IMG) == SS_LOADS, "one byte flipped in the older slot: %s", nm(ss_state(w, IMG)));
    sec(w, a, pos_of_id(w, a, 0))[0x40] ^= 1;
    CHECK(ss_state(w, IMG) == SS_DEAD, "both: %s", nm(ss_state(w, IMG)));
    /* the spoil itself: signature byte of the id-0 sector of the newer slot */
    memcpy(w, g_em, IMG); sec(w, a, pos_of_id(w, a, 0))[G3_OFF_SIGNATURE] = 0x5A;
    CHECK(ss_state(w, IMG) == SS_LOADS, "spoiled mark in the newer slot: %s", nm(ss_state(w, IMG)));
    /* every signed section's sum counts: ids 1-3 and 5-12 sum the whole 3968-byte data region; the unused bytes after
     * it are summed by nobody. */
    for (int id = 1; id <= 12; id++) {
      if (id == 4) continue;
      for (int slot = 0; slot < 2; slot++) {
        memcpy(w, g_em, IMG); sec(w, slot, pos_of_id(w, slot, id))[0x100] ^= 1;
        CHECK(ss_state(w, IMG) == SS_LOADS, "byte in id %d slot %d: %s", id, slot, nm(ss_state(w, IMG)));
        memcpy(w, g_em, IMG); sec(w, slot, pos_of_id(w, slot, id))[G3_SECTOR_DATA_SIZE - 1] ^= 1;
        CHECK(ss_state(w, IMG) == SS_LOADS, "last summed byte of id %d slot %d: %s", id, slot, nm(ss_state(w, IMG)));
        memcpy(w, g_em, IMG); sec(w, slot, pos_of_id(w, slot, id))[G3_SECTOR_DATA_SIZE + 8] ^= 1;
        CHECK(ss_state(w, IMG) == SS_WHOLE, "byte outside the sum of id %d slot %d: %s", id, slot, nm(ss_state(w, IMG)));
      }
    }
    CHECK(ss_state(g_em, 65536) == SS_WHOLE || ss_state(g_em, 65536) == SS_DEAD, "64 KiB dump has a verdict");
    memcpy(w, g_em, IMG);
    if (a == 0) { CHECK(ss_state(w, 65536) == SS_WHOLE, "64 KiB dump of slot 0: %s", nm(ss_state(w, 65536))); }
  }
  CHECK(ss_state(g_em, 1000) == SS_UNKNOWN, "other size is UNKNOWN");
  if (h_cr) {
    G2Save sv; uint8_t c[32768]; memcpy(c, g_cr, 32768); (void)g2_detect(c, 32768, &sv);
    c[g2_checksum_primary_off(sv.version)] ^= 1;
    CHECK(ss_state(c, 32768) == SS_LOADS, "Crystal, one sum wrong: %s", nm(ss_state(c, 32768)));
    c[g2_checksum_backup_off(sv.version)] ^= 1;
    CHECK(ss_state(c, 32768) == SS_DEAD, "Crystal, both sums wrong: %s", nm(ss_state(c, 32768)));
  }
  if (h_rd) {
    uint8_t c[32768]; memcpy(c, g_rd, 32768); c[GEN1_OFF_CHECKSUM] ^= 1;
    CHECK(ss_state(c, 32768) == SS_DEAD, "Red, sum wrong: %s", nm(ss_state(c, 32768)));
  }
}

/* ---- the case machinery ---------------------------------------------------------------------------- */
typedef struct { uint8_t op; unsigned piece; } Wr;
typedef struct {
  const char* name; uint32_t len; unsigned pc, np;
  uint8_t old[IMG], neu[IMG];
  SsPlan pl;
  uint8_t rec[1024];
  const char* path;
  Wr w[400]; unsigned nw;
} Case;

static bool piece_same(const Case* c, unsigned p) {
  return ss_piece_crc(&c->pl, p, c->old + p * c->pc) == ss_piece_crc(&c->pl, p, c->neu + p * c->pc);
}

static bool build(Case* c, const char* name, const uint8_t* o, const uint8_t* n, uint32_t len, int slot, bool shadow, const char* path) {
  SsPlan tmp;
  c->name = name; c->path = path;
  memcpy(c->old, o, len); memcpy(c->neu, n, len);
  if (!ss_plan_begin(&c->pl, c->neu, len, slot, shadow)) return false;
  c->len = c->pl.len; c->pc = c->pl.piece; c->np = c->len / c->pc;
  memset(c->rec, 0, sizeof c->rec);
  for (unsigned p = 0; p < c->np; p++) ss_plan_old(&c->pl, c->rec, c->neu, p, c->old + p * c->pc);
  ss_plan_end(&c->pl, c->rec, path, c->neu);
  if (!ss_rec_check(c->rec, path, c->len, &tmp)) return false;
  c->pl = tmp;
  /* the write list, modelled independently of the proof */
  c->nw = 0;
  for (unsigned i = 0; i < c->pl.nop; i++) {
    unsigned op = c->pl.op[i].op, arg = c->pl.op[i].arg;
    if (op == 'S' || op == 'F') { c->w[c->nw].op = (uint8_t)op; c->w[c->nw++].piece = c->pl.mark[arg] / c->pc; }
    if (op != 'P') continue;
    for (unsigned p = 0; p < c->np; p++) {
      unsigned g = (c->pl.grp[p >> 2] >> ((p & 3) * 2)) & 3;
      if (g == arg && ss_mark_of_piece(&c->pl, p) < 0 && !piece_same(c, p)) { c->w[c->nw].op = 'P'; c->w[c->nw++].piece = p; }
    }
  }
  return true;
}

static void content(const Case* c, const uint8_t* work, unsigned k, uint8_t* out) {
  unsigned p = c->w[k].piece;
  if (c->w[k].op == 'S') {
    int m = ss_mark_of_piece(&c->pl, p);
    memcpy(out, (m == 1 ? c->neu : work) + p * c->pc, c->pc);   /* mark 1: the rest is new already */
    memcpy(out + c->pl.mark[m] % c->pc, c->pl.spoil[m], c->pl.marklen);
  } else memcpy(out, c->neu + p * c->pc, c->pc);
}

static bool prove(const Case* c, const uint8_t* work, const char* path, const uint8_t* rec) {
  SsPlan pl; uint8_t cls[64];
  if (!ss_rec_check(rec, path, c->len, &pl)) return false;
  memset(cls, 0, sizeof cls);
  for (unsigned p = 0; p < c->np; p++) {
    uint8_t nm2[2] = {0, 0};
    int m = ss_mark_of_piece(&pl, p);
    if (m >= 0) memcpy(nm2, c->neu + pl.mark[m], pl.marklen);
    ss_proof_piece(&pl, rec, cls, p, work + p * c->pc, ss_piece_crc(&pl, p, c->neu + p * c->pc), nm2);
  }
  return ss_proof_end(&pl, cls);
}

static void apply(const Case* c, uint8_t* work, unsigned k) {
  uint8_t t[1024];
  memcpy(work, c->old, c->len);
  for (unsigned i = 0; i < k; i++) { content(c, work, i, t); memcpy(work + c->w[i].piece * c->pc, t, c->pc); }
}

/* the plan's own rule, modelled independently on the write list: some write k is in flight and every other piece
 * holds exactly what the first k writes leave there (k == nw: everything done). */
static bool oracle(const Case* c, const uint8_t* work) {
  static uint8_t ref[IMG];
  if (memcmp(work, c->old, c->len) == 0 || memcmp(work, c->neu, c->len) == 0) return false;
  for (unsigned k = 0; k <= c->nw; k++) {
    apply(c, ref, k);
    bool ok = true;
    for (unsigned q = 0; q < c->np && ok; q++) {
      if (k < c->nw && c->w[k].piece == q) continue;
      ok = memcmp(ref + q * c->pc, work + q * c->pc, c->pc) == 0;
    }
    if (ok) return true;
  }
  return false;
}

/* Nothing written yet, or everything: no proof on purpose (the user was told NOT SAVED / there is nothing to finish). */
static bool at_end(const Case* c, const uint8_t* work) { return memcmp(work, c->old, c->len) == 0 || memcmp(work, c->neu, c->len) == 0; }

static void flip_piece_byte(const Case* c, uint8_t* work, unsigned p) { work[p * c->pc + 100] ^= 0x40; }

static void t11_case(Case* c) {
  static uint8_t work[IMG], keep[IMG];
  uint8_t t[1024];
  unsigned acc = 0, tot = 0, ordr = 0, ordt = 0, ordm = 0, fr = 0, ft = 0, sr = 0, st = 0;
  printf("T11 %s: %u writes, %u pieces, %u ops\n", c->name, c->nw, c->np, c->pl.nop);
  CHECK(c->nw > 0, "%s: a write list", c->name);
  for (unsigned k = 0; k <= c->nw; k++) {
    apply(c, work, k);
    tot++; if (prove(c, work, c->path, c->rec) != at_end(c, work)) acc++; else CHECK(0, "%s: clean cut after %u writes: wrong answer", c->name, k);
    if (k < c->nw) {
      unsigned p = c->w[k].piece;
      memcpy(keep, work, c->len);
      content(c, work, k, t);
      memcpy(work + p * c->pc, t, c->pc / 2);                   /* half of the write landed */
      tot++; if (prove(c, work, c->path, c->rec) != at_end(c, work)) acc++; else CHECK(0, "%s: half write %u refused", c->name, k);
      memcpy(work, keep, c->len);
      for (unsigned i = 0; i < c->pc; i++) work[p * c->pc + i] = (uint8_t)rnd();   /* noise in that piece */
      tot++; if (prove(c, work, c->path, c->rec)) acc++; else CHECK(0, "%s: noise in write %u refused", c->name, k);
      memcpy(work, keep, c->len);
    }
    /* order: a later P piece landed early, an earlier P piece missing */
    if (k + 2 < c->nw && c->w[k + 2].op == 'P') {
      unsigned q = c->w[k + 2].piece;
      memcpy(keep, work, c->len);
      memcpy(work + q * c->pc, c->neu + q * c->pc, c->pc);
      ordt++; { bool o = oracle(c, work); if (!o) ordm++; if (prove(c, work, c->path, c->rec) == o) ordr++; }
      memcpy(work, keep, c->len);
    }
    if (k >= 2 && c->w[k - 2].op == 'P') {
      unsigned q = c->w[k - 2].piece;
      memcpy(keep, work, c->len);
      memcpy(work + q * c->pc, c->old + q * c->pc, c->pc);
      ordt++; { bool o = oracle(c, work); if (!o) ordm++; if (prove(c, work, c->path, c->rec) == o) ordr++; }
      memcpy(work, keep, c->len);
    }
    /* a foreign byte in a piece nobody writes (not the cut's own) */
    for (unsigned q = 0; q < c->np; q++) {
      if (!piece_same(c, q) || ss_mark_of_piece(&c->pl, q) >= 0) continue;
      if (c->pl.kind == SS_G3) { if (q / 4 != 30) continue; }
      else if (q * c->pc < 0x1000) continue;
      if (k < c->nw && c->w[k].piece == q) continue;
      memcpy(keep, work, c->len);
      flip_piece_byte(c, work, q);
      ft++; if (!prove(c, work, c->path, c->rec)) fr++;
      memcpy(work, keep, c->len);
      break;
    }
    /* the game's own save landed over a slot, j sectors, changed data */
    if (c->pl.kind == SS_G3 && c->len == IMG && k % 3 == 0) {
      for (int slot = 0; slot < 2; slot++)
        for (int j = 1; j <= 13; j += 4) {
          memcpy(keep, work, c->len);
          for (int s = 0; s < j; s++)
            for (unsigned i = 0; i < 4; i++) sec(work, slot, s)[i * 1024 + 7] ^= 0xA5;
          st++; if (!prove(c, work, c->path, c->rec)) sr++;
          memcpy(work, keep, c->len);
        }
    }
  }
  CHECK(acc == tot, "%s: %u of %u cuts accepted", c->name, acc, tot);
  CHECK(ordt > 0 && ordr == ordt, "%s: out-of-order states agree with the write-list model %u of %u", c->name, ordr, ordt);
  CHECK(ordm > 0, "%s: some out-of-order state is refused by the model (%u)", c->name, ordm);
  CHECK(ft > 0 && fr == ft, "%s: foreign byte in an unwritten piece refused %u of %u", c->name, fr, ft);
  if (c->pl.kind == SS_G3 && c->len == IMG) CHECK(st > 0 && sr == st, "%s: game's own save cut refused %u of %u", c->name, sr, st);
  printf("  accepted %u/%u cuts; order states agree with the model %u/%u (model refuses %u); refused: foreign byte %u/%u, game save %u/%u\n", acc, tot, ordr, ordt, ordm, fr, ft, sr, st);
  /* record and path refusals */
  { SsPlan p2; uint8_t r2[1024];
    CHECK(!ss_rec_check(c->rec, "/other/path.sav", c->len, &p2), "%s: other path accepted", c->name);
    memcpy(r2, c->rec, 1024); r2[500] ^= 1;
    CHECK(!ss_rec_check(r2, c->path, c->len, &p2), "%s: bad record CRC accepted", c->name);
    CHECK(!ss_rec_check(c->rec, c->path, c->len + 1, &p2), "%s: other length accepted", c->name);
    memcpy(r2, c->rec, 1024); r2[44] = 'X'; put32(r2 + 1020, jrn_crc32_update(0, r2, 1020));
    CHECK(!ss_rec_check(r2, c->path, c->len, &p2), "%s: bad op accepted", c->name); }
}

/* Gen 3 only: the game's own save cut after 1..13 sections, from the old file, in the slot the game would write. */
static void t11_gamecut(Case* c) {
  static uint8_t work[IMG];
  unsigned ref = 0, tot = 0;
  for (int slot = 0; slot < 2; slot++)
    for (int j = 1; j <= 13; j++) {
      memcpy(work, c->old, c->len);
      for (int s = 0; s < j; s++) {
        uint8_t* d = sec(work, slot, s);
        for (unsigned i = 0; i < 4; i++) d[i * 1024 + 9] ^= 0x3C;
        put32(d + G3_OFF_COUNTER, le32(d + G3_OFF_COUNTER) + 2u);
      }
      tot++; if (!prove(c, work, c->path, c->rec)) ref++;
    }
  CHECK(ref == tot, "%s: game save from the old file refused %u of %u", c->name, ref, tot);
  /* PIN, a stated limit: a foreign byte inside the very piece the cut was in is accepted. */
  apply(c, work, 1);
  work[c->w[1].piece * c->pc + 3] ^= 0x10;
  CHECK(prove(c, work, c->path, c->rec), "%s: pin: foreign byte inside the cut's own piece is accepted", c->name);
}

/* ---- building edits -------------------------------------------------------------------------------- */
static void g3_edit(uint8_t* img, int slot) {            /* two places: SB1 section 1 and section 5, checksums right */
  uint8_t* a = sec(img, slot, pos_of_id(img, slot, 1)); a[0x200] ^= 0x11; fixck(a);
  uint8_t* b = sec(img, slot, pos_of_id(img, slot, 5)); b[0x300] ^= 0x22; fixck(b);
}
static void g3_make_shadow(uint8_t* neu, const uint8_t* old, int slot, bool* ok) {
  uint8_t dest[14];
  *ok = ss_shadow_map(old, slot, dest);
  if (!*ok) return;
  memcpy(neu, old, IMG);
  g3_edit(neu, slot);
  for (int s = 0; s < 14; s++) memcpy(sec(neu, 1 - slot, dest[s]), csec(old, slot, s), G3_SECTOR_SIZE);
  *ok = ss_shadow_finish(neu, slot);
}

static void g2_fix(uint8_t* img, G2Save sv) {   /* the version comes from the unedited image: an edit breaks the sums */
  const G2MirrorRegion* r;
  int n = g2_mirror_map(sv.version, &r);
  for (int i = 0; i < n; i++) memcpy(img + r[i].dest, img + r[i].from, r[i].to - r[i].from + 1u);
  uint16_t p = g2_checksum_primary(img, sv.version), b = g2_checksum_backup(img, sv.version);
  img[g2_checksum_primary_off(sv.version)] = (uint8_t)p; img[g2_checksum_primary_off(sv.version) + 1] = (uint8_t)(p >> 8);
  img[g2_checksum_backup_off(sv.version)] = (uint8_t)b; img[g2_checksum_backup_off(sv.version) + 1] = (uint8_t)(b >> 8);
}
static void g2_edit(uint8_t* img, bool box) {
  G2Save sv; const G2MirrorRegion* r;
  (void)g2_detect(img, 32768, &sv);
  int n = g2_mirror_map(sv.version, &r);
  img[r[0].from + 0x30] ^= 0x11; img[r[n - 1].from + 0x10] ^= 0x22;
  if (box) { img[0x4100] ^= 0x33; img[0x6100] ^= 0x44; }
  g2_fix(img, sv);
}
static void g1_fixsum(uint8_t* img) {
  uint8_t s = 0;
  for (uint32_t i = 0x2598; i < 0x3523; i++) s = (uint8_t)(s + img[i]);
  img[0x3523] = (uint8_t)~s;
}

static Case* mk(void) { Case* c = (Case*)calloc(1, sizeof(Case)); if (!c) { printf("oom\n"); exit(2); } return c; }

static Case *c_s, *c_p, *c_cf, *c_cb, *c_gf, *c_gb, *c_r;

static void t11(void) {
  static uint8_t neu[IMG], t[32768];
  bool ok = false;
  printf("T11 proof\n");
  if (h_em) {
    int a = active_slot(g_em);
    g3_make_shadow(neu, g_em, a, &ok);
    CHECK(ok, "shadow built");
    c_s = mk(); CHECK(build(c_s, "Emerald shadow", g_em, neu, IMG, a, true, "/GBA/Pokemon/Emerald.sav"), "plan");
    t11_case(c_s); t11_gamecut(c_s);
    memcpy(neu, g_em, IMG); g3_edit(neu, a);
    c_p = mk(); CHECK(build(c_p, "Emerald no shadow", g_em, neu, IMG, a, false, "/GBA/Pokemon/Emerald.sav"), "plan");
    t11_case(c_p); t11_gamecut(c_p);
  }
  if (h_cr) {
    memcpy(t, g_cr, 32768); g2_edit(t, false);
    c_cf = mk(); CHECK(build(c_cf, "Crystal flat", g_cr, t, 32768, 0, false, "/GBA/Pokemon/Crystal.sav"), "plan");
    t11_case(c_cf);
    memcpy(t, g_cr, 32768); g2_edit(t, true);
    c_cb = mk(); CHECK(build(c_cb, "Crystal box", g_cr, t, 32768, 0, false, "/GBA/Pokemon/Crystal.sav"), "plan");
    t11_case(c_cb);
  }
  if (h_go) {
    memcpy(t, g_go, 32768); g2_edit(t, false);
    c_gf = mk(); CHECK(build(c_gf, "Gold flat", g_go, t, 32768, 0, false, "/GBA/Pokemon/Gold.sav"), "plan");
    t11_case(c_gf);
    memcpy(t, g_go, 32768); g2_edit(t, true);
    c_gb = mk(); CHECK(build(c_gb, "Gold box", g_go, t, 32768, 0, false, "/GBA/Pokemon/Gold.sav"), "plan");
    t11_case(c_gb);
  }
  if (h_rd) {
    memcpy(t, g_rd, 32768);
    for (int i = 0; i < 9; i++) t[0x2600 + (rnd() % 0xD00)] ^= (uint8_t)(1 + rnd() % 255);
    t[0x4100] ^= 0x55;
    g1_fixsum(t);
    c_r = mk(); CHECK(build(c_r, "Red", g_rd, t, 32768, 0, false, "/GBA/Pokemon/Red.sav"), "plan");
    t11_case(c_r);
  }
  /* scratch bytes do not count (Gen 1 below 0x598, Gen 2 below 0x600 and 0xC60..) */
  Case* cs[] = {c_cf, c_gf, c_r};
  for (unsigned i = 0; i < 3; i++) {
    if (!cs[i]) continue;
    static uint8_t work[IMG];
    unsigned acc = 0;
    for (unsigned k = 1; k < cs[i]->nw; k++) {
      apply(cs[i], work, k);
      work[0x100] ^= 0xFF; if (cs[i]->pl.kind != SS_G1) work[0x0C62] ^= 0xFF;
      if (cs[i]->pl.kind == SS_G1) work[0x500] ^= 0x7;
      if (prove(cs[i], work, cs[i]->path, cs[i]->rec)) acc++;
    }
    CHECK(acc == cs[i]->nw - 1, "%s: scratch bytes ignored (%u of %u)", cs[i]->name, acc, cs[i]->nw - 1);
  }
  /* no plan */
  if (h_em) {
    uint8_t r[1024]; SsPlan p2; uint8_t cls[64]; memset(cls, 0x11, sizeof cls);
    ss_rec_noplan(r, "/x/y.sav", g_em, IMG);
    CHECK(ss_rec_check(r, "/x/y.sav", IMG, &p2) && p2.nop == 0, "noplan record checks");
    CHECK(!ss_proof_end(&p2, cls), "nop = 0 proves nothing");
    CHECK(!ss_rec_check(r, "/x/z.sav", IMG, &p2), "noplan: other path refused");
    SsPlan q;
    CHECK(!ss_plan_begin(&q, g_em, 1000, 0, false), "begin: odd length refused");
    CHECK(!ss_plan_begin(&q, g_em, 65536, 0, true), "begin: shadow on a 64 KiB dump refused");
    CHECK(!ss_plan_begin(&q, g_em, IMG, 2, false), "begin: slot 2 refused");
  }
  if (h_rd) {
    SsPlan q; uint8_t z[32768]; memset(z, 0, sizeof z);
    CHECK(!ss_plan_begin(&q, z, 32768, 0, false), "begin: unknown Game Boy image refused");
    memcpy(z, g_rd, 32768); z[GEN1_OFF_CHECKSUM] ^= 1;
    CHECK(!ss_plan_begin(&q, z, 32768, 0, false), "begin: Gen 1 with a wrong sum refused");
  }
}

/* ---- T12 Gen 1 mark -------------------------------------------------------------------------------- */
static void t12(void) {
  static uint8_t neu[32768], rec[1024];
  unsigned bad = 0, same_new = 0;
  printf("T12 Gen 1 mark, 20000 random edits\n");
  if (!h_rd) { printf("  skipped (Red.sav absent)\n"); return; }
  for (unsigned e = 0; e < 20000; e++) {
    SsPlan pl;
    memcpy(neu, g_rd, 32768);
    unsigned nb = 1 + rnd() % 40;
    for (unsigned i = 0; i < nb; i++) neu[0x2598 + rnd() % (0x3523 - 0x2598)] += (uint8_t)(1 + rnd() % 255);
    if (e % 3 == 0) neu[0x4000 + rnd() % 0x1000] ^= 1;
    g1_fixsum(neu);
    if (!ss_plan_begin(&pl, neu, 32768, 0, false)) { CHECK(0, "plan_begin at edit %u", e); return; }
    for (unsigned p = 0; p < 64; p++) ss_plan_old(&pl, rec, neu, p, g_rd + p * 512);
    ss_plan_end(&pl, rec, "/r.sav", neu);
    uint8_t sp = pl.spoil[0][0];
    for (unsigned k = 0; k < 19; k++) {
      uint32_t c = 0x2400 + 0x100 * k;
      uint8_t s = 0;
      for (uint32_t i = 0x2598; i < 0x3523; i++) s = (uint8_t)(s + (i < c ? neu[i] : g_rd[i]));
      if ((uint8_t)~s == sp) bad++;
    }
    if (sp == neu[0x3523]) same_new++;
  }
  CHECK(bad == 0, "half states with a right checksum: %u", bad);
  CHECK(same_new == 0, "spoil equal to the new checksum byte: %u", same_new);
  printf("  half states matching: %u\n", bad);
}

/* ---- T13 shadow ------------------------------------------------------------------------------------ */
static void t13_one(const uint8_t* fx, uint32_t X, int rot, const char* nmx) {
  static uint8_t img[IMG], old[IMG];
  Gen3SaveInfo in;
  int a = (int)(X & 1u), act = active_slot(fx);
  uint8_t dest[14];
  memcpy(img, fx, IMG);
  for (int s = 0; s < 14; s++) {                                  /* slot a = the active content, rotated, counter X */
    memcpy(sec(img, a, (s + rot) % 14), csec(fx, act, s), G3_SECTOR_SIZE);
    put32(sec(img, a, (s + rot) % 14) + G3_OFF_COUNTER, X);
  }
  for (int s = 0; s < 14; s++) {                                  /* the other slot: an older, differently rotated save */
    memcpy(sec(img, 1 - a, (s + 5) % 14), csec(fx, 1 - act, s), G3_SECTOR_SIZE);
    put32(sec(img, 1 - a, (s + 5) % 14) + G3_OFF_COUNTER, X >= 2u ? X - 2u : 0u);
  }
  memcpy(old, img, IMG);
  bool m = ss_shadow_map(img, a, dest);
  if (X == 0) { CHECK(!m, "%s: counter 0 refused", nmx); return; }
  CHECK(m, "%s: map", nmx);
  if (!m) return;
  { uint8_t tmp[IMG]; memcpy(tmp, img, IMG);
    for (int s = 0; s < 14; s++) memcpy(sec(img, 1 - a, dest[s]), sec(tmp, a, s), G3_SECTOR_SIZE);
    for (int s = 0; s < 14; s++) {                                /* the id sits where the old other slot had it */
      uint32_t id = le32((uint8_t*)sec(tmp, a, s) + G3_OFF_ID) & 0xFFFF;
      CHECK((le32(sec(old, 1 - a, dest[s]) + G3_OFF_ID) & 0xFFFF) == id, "%s: dest of position %d", nmx, s);
    } }
  CHECK(ss_shadow_finish(img, a), "%s: finish passes the exact test", nmx);
  for (int s = 0; s < 14; s++) CHECK(le32(sec(img, 1 - a, s) + G3_OFF_COUNTER) == X - 1u, "%s: counter of %d lowered", nmx, s);
  CHECK(gen3_parse(img, IMG, &in), "%s: parse", nmx);
  CHECK(in.slot == a, "%s: parse picks slot %d (got %d)", nmx, a, in.slot);
  CHECK(!in.game_loads_other && !in.counter_parity && !in.counter_tie && !in.ours_rejected, "%s: not locked", nmx);
  CHECK(!in.slot_damaged[0] && !in.slot_damaged[1], "%s: both slots coherent", nmx);
  CHECK(ss_state(img, IMG) == SS_WHOLE, "%s: whole", nmx);
  for (int id = 0; id < 14; id++)                                  /* the shadow holds the old content by id */
    CHECK(memcmp(sec(img, 1 - a, pos_of_id(img, 1 - a, id)), sec(old, a, pos_of_id(old, a, id)), G3_SECTOR_DATA_SIZE) == 0, "%s: id %d content", nmx, id);
}

static void t13(void) {
  static const uint32_t xs[] = {0u, 1u, 2u, 0xFFFFFFFEu, 0xFFFFFFFFu};
  char nmx[64];
  printf("T13 shadow\n");
  const uint8_t* fx[3] = {h_em ? g_em : 0, h_fr ? g_fr : 0, h_ru ? g_ru : 0};
  static const char* const fn[3] = {"Emerald", "FireRed", "Ruby"};
  for (int f = 0; f < 3; f++) {
    if (!fx[f]) continue;
    for (unsigned i = 0; i < 5; i++)
      for (int rot = 0; rot < 14; rot += 7) {
        snprintf(nmx, sizeof nmx, "%s counter %08X rot %d", fn[f], xs[i], rot);
        t13_one(fx[f], xs[i], rot, nmx);
      }
  }
  if (h_em) {                                                      /* the other slot not coherent: positions stay */
    static uint8_t img[IMG]; uint8_t dest[14];
    memcpy(img, g_em, IMG);
    int a = active_slot(img);
    memset(sec(img, 1 - a, 0), 0xFF, G3_SECTOR_SIZE);
    CHECK(ss_shadow_map(img, a, dest), "map with a blank other slot");
    for (int s = 0; s < 14; s++) CHECK(dest[s] == s, "blank other slot: dest %d", s);
    CHECK(!ss_shadow_map(img, 2, dest), "slot 2 refused");
  }
}

/* ---- T14 names ------------------------------------------------------------------------------------- */
static bool eqi(const char* a, const char* b) {
  for (; *a && *b; a++, b++) if ((*a | 32) != (*b | 32)) return false;
  return *a == *b;
}
static void t14(void) {
  char a[160], b[160], c[160];
  printf("T14 names\n");
  CHECK(ss_path_hash("") == 0x811C9DC5u, "FNV empty");
  CHECK(ss_path_hash("a") == 0xE40C292Cu && ss_path_hash("A") == 0xE40C292Cu, "FNV of a, lower-cased");
  CHECK(ss_name("/GBA/Pokemon/Emerald.sav", a, sizeof a, ".sav"), "name a");
  CHECK(ss_name("/SAVER/Emerald.sav", b, sizeof b, ".sav"), "name b");
  CHECK(strcmp(a, b) != 0, "same file name, two folders: %s vs %s", a, b);
  CHECK(strncmp(a, "/PokeDNA/second/Emerald.sav.", 28) == 0 && strlen(a) == 28 + 8 + 4, "shape: %s", a);
  CHECK(ss_name("/GBA/POKEMON/EMERALD.SAV", c, sizeof c, ".sav") && ss_path_hash("/GBA/POKEMON/EMERALD.SAV") == ss_path_hash("/gba/pokemon/emerald.sav"), "case hash");
  CHECK(eqi(a, c) && strcmp(a + strlen(a) - 12, c + strlen(c) - 12) == 0, "upper and lower case agree: %s vs %s", a, c);
  size_t n = strlen(a);
  CHECK(ss_name("/GBA/Pokemon/Emerald.sav", c, (unsigned)n + 1, ".sav"), "exact cap");
  CHECK(!ss_name("/GBA/Pokemon/Emerald.sav", c, (unsigned)n, ".sav"), "cap one too small");
  CHECK(!ss_name("/GBA/Pokemon/Emerald.sav", c, 0, ".sav"), "cap 0");
  CHECK(ss_name("/d/Emerald.sav", b, sizeof b, ".kept.sav") && strcmp(b + strlen(b) - 9, ".kept.sav") == 0, "kept ext");
  CHECK(ss_name("/d/abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz0123456789.sav", b, sizeof b, ".rec"), "long");
  CHECK(strlen(b) == 16 + 48 + 1 + 8 + 4, "file name cut to 48: %s", b);
  CHECK(!ss_name("/d/", b, sizeof b, ".sav") && !ss_name(0, b, sizeof b, ".sav"), "no file name");
}

/* ---- T15 order ------------------------------------------------------------------------------------- */
static void ops_str(const SsPlan* pl, char* out) {
  unsigned n = 0;
  for (unsigned i = 0; i < pl->nop; i++) {
    if (i) out[n++] = ' ';
    out[n++] = (char)pl->op[i].op; out[n++] = (char)('0' + pl->op[i].arg);
  }
  out[n] = 0;
}
static void t15_one(const Case* c, const char* want) {
  char s[64];
  if (!c) return;
  ops_str(&c->pl, s);
  CHECK(strcmp(s, want) == 0, "%s: ops [%s] want [%s]", c->name, s, want);
}
static void t15(void) {
  printf("T15 op order\n");
  t15_one(c_s, "P0 V0 S0 P1 F0");
  t15_one(c_p, "S0 P1 F0");
  t15_one(c_cf, "S0 P0 F0 V0 S1 P2 F1");
  t15_one(c_cb, "S0 P0 V0 S1 P1 F0 P2 F1");
  t15_one(c_gf, "S0 P0 F0 V0 S1 P2 F1");
  t15_one(c_gb, "S0 P0 V0 S1 P1 F0 P2 F1");
  t15_one(c_r, "S0 P0 F0");
  if (c_cf) CHECK(c_cf->pl.spoil[1][0] == (uint8_t)(c_cf->neu[c_cf->pl.mark[1]] ^ 0x5A) && c_cf->pl.marklen == 2, "Gen 2 spoil is new XOR 5A");
  if (c_s) CHECK(c_s->pl.spoil[0][0] == 0x5A && c_s->pl.mark[0] % 4096 == G3_OFF_SIGNATURE, "Gen 3 mark is the signature byte, 0x5A");
  if (c_r) CHECK(c_r->pl.mark[0] == 0x3523, "Gen 1 mark is the checksum byte");
  if (h_em && c_s) CHECK(ss_trainer_id(g_em, IMG) != 0 && ss_trainer_id(g_em, IMG) == le32(c_s->rec + 12), "trainer id in the record");
  if (h_cr) CHECK(ss_trainer_id(g_cr, 32768) == (uint32_t)((g_cr[0x2009] << 8) | g_cr[0x200A]), "Gen 2 trainer id");
  if (h_rd) CHECK(ss_trainer_id(g_rd, 32768) == (uint32_t)((g_rd[0x2605] << 8) | g_rd[0x2606]), "Gen 1 trainer id");
}

int main(void) {
  char p[512];
  h_em = slurp("tests/fixtures/POKEMON_EMER_BPEE00.sav", g_em, IMG) == IMG;
  h_fr = slurp("tests/fixtures/POKEMON_FIRE_BPRE01.sav", g_fr, IMG) == IMG;
  h_ru = slurp("tests/fixtures/POKEMON_RUBY_AXVE02.sav", g_ru, IMG) == IMG;
  snprintf(p, sizeof p, "%s/gb/Crystal.sav", PDNA_ROMS); h_cr = slurp(p, g_cr, 32768) == 32768;
  snprintf(p, sizeof p, "%s/gb/Gold.sav", PDNA_ROMS);    h_go = slurp(p, g_go, 32768) == 32768;
  snprintf(p, sizeof p, "%s/gb/Red.sav", PDNA_ROMS);     h_rd = slurp(p, g_rd, 32768) == 32768;
  if (!h_em || !h_fr || !h_ru) { printf("FAIL: the Gen 3 fixtures are missing (run from the repo root)\n"); return 1; }
  if (!h_cr) printf("skipped: Crystal.sav absent under %s/gb\n", PDNA_ROMS);
  if (!h_go) printf("skipped: Gold.sav absent\n");
  if (!h_rd) printf("skipped: Red.sav absent\n");
  t10(); t11(); t12(); t13(); t14(); t15();
  printf("host_save_second: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}
