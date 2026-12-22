/* B305: one undo / redo press costs the same however long the history is, and it still lands on the right save.
 * Real source/journal*.c, jrn_app.c (compiled INTO this file so the test sees its statics), img_stage.c over the real FatFs
 * on a RAM disk. Rows of docs/B305-lanes/plan.md section 6:
 *   1. a swap's undo and redo read <= 100 and <= 68 sectors after 0, 100 and 260 edits;
 *   2. 5 seeds x 1,500 random operations against a model of this test's own (the path root -> tip: for every state the save's
 *      hash, the cursor number and the step name), with max_segs = 2 so segments are retired;
 *   3. a wrong position hint is refused: jrn_i_locate answers as with an empty table;
 *   5. every record header damaged in turn, every listed History row jumped to: the cursor never moves away from the target.
 *
 *   cc -std=c11 -O1 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_press_reads_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hjpr && /tmp/hjpr
 */
#include "jrn_harness.h"
#include "gen3_save.h"
#include "gen3_box.h"
#include "img_stage.h"
#include "jrn_app.h"
#include "savefile.h"
#include "journal_int.h"
#include "pdna_layout.h"

void log_line(const char* fmt, ...) { (void)fmt; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}

#include "jrn_app.c"                                         /* the real app half, with its statics in reach */

#define FIXTURE "tests/fixtures/POKEMON_EMER_BPEE00.sav"
#define PATH_A "/PokeDNA/t.sav"
#define PATH_B "/PokeDNA/u.sav"
#define PCB G3_PC_BYTES
#define MONB 80u

static uint8_t file0[G3_SAVE_FILE_SIZE], sv[G3_SAVE_FILE_SIZE], sb2[G3_SECTOR_DATA_SIZE], pc[PCB];
static int slot;
static ImgRec RA;
static ImgFlags F;
static const char* g_path = PATH_A;
static uint8_t g_segs;                                       /* 0 = the default ring */
static uint32_t g_ctr;                                       /* makes every staged image unique */

static uint8_t* sec_of(int region) {
  int s = gen3_find_section(sv, slot, region);
  return s < 0 ? 0 : sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}
static void sec_zero(int region, uint32_t off, uint32_t n) {
  uint8_t* s = sec_of(region);
  uint16_t cs;
  if (!s) return;
  memset(s + off, 0, n);
  cs = gen3_checksum(s, G3_SECTOR_DATA_SIZE);
  s[G3_OFF_CHECKSUM] = (uint8_t)cs; s[G3_OFF_CHECKSUM + 1] = (uint8_t)(cs >> 8);
}
static void read_pc(void) {
  int id;
  for (id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    const uint8_t* s = sec_of(id);
    if (s) memcpy(pc + (uint32_t)(id - G3_SID_PKMN_STORAGE_START) * G3_SECTOR_DATA_SIZE, s, G3_SECTOR_DATA_SIZE);
  }
}
static uint32_t sv_hash(void) { return jrn_crc32_update(0, sv, sizeof sv); }

static int app_open(void) {
  memset(&RA, 0, sizeof RA);
  imgf_clear(&F);
  s_j.max_segs = g_segs;
  return jrnapp_open(&RA, sv, slot, sb2, false, true, g_path) == JA_OK;
}
/* A fresh card + the fixture with an EMPTY mon area and party, a journal opened and prepared. */
static int world(void) {
  memcpy(sv, file0, sizeof sv);
  sec_zero(5, 0, G3_SECTOR_DATA_SIZE); sec_zero(6, 0, G3_SECTOR_DATA_SIZE); sec_zero(1, 0x234, 700);
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  g_path = PATH_A;
  if (!sec_of(0)) return 0;
  memcpy(sb2, sec_of(0), sizeof sb2);
  if (!app_open() || jrnapp_prepare(&RA, sb2, false) != JRN_OK) return 0;
  read_pc();
  return 1;
}

/* ---- staging, as the app's funnel does it ---------------------------------------------------------------------------- */
static void mon_fill(uint8_t* m, uint32_t seed) {
  uint32_t i;
  for (i = 0; i < MONB; i++) m[i] = (uint8_t)(((seed * 131u + i * 29u + (seed >> 1) * 7u) % 251u) + 1u);
  memcpy(m, &seed, 4);
}
static uint8_t* slot_at(unsigned s) { return pc + 4u + s * MONB; }
static int stage_pc(const char* scope, const char* rename) {
  int ok;
  img_scope_open(&RA, scope);
  if (rename) img_rec_name(&RA, rename);
  ok = img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
  return img_scope_close(&F, &RA, sv, slot) && ok;
}
/* a plain step of `n` changed bytes past the mon area, named "Edit" */
static int stage_edit(uint32_t n) {
  uint32_t i, off;
  g_ctr++;
  off = 8000u + (g_ctr * 577u) % 20000u;
  memcpy(pc + 4904u, &g_ctr, 4);
  for (i = 0; i < n; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ (uint8_t)(0x11u + i + g_ctr));
  return stage_pc("Edit", 0);
}

/* ---- row 1: the read count of a swap press does not grow ------------------------------------------------------------- */
static void t_reads(void) {
  static const unsigned Ns[3] = { 0, 100, 260 };
  static uint8_t before[G3_SAVE_FILE_SIZE], after[G3_SAVE_FILE_SIZE];
  unsigned k, i;
  for (k = 0; k < 3; k++) {
    uint8_t x[MONB], y[MONB];
    unsigned long r0, u, r;
    char nm[25];
    int rc;
    g_segs = 0;
    CHECK(world(), "reads: world");
    for (i = 0; i < Ns[k]; i++) CHECK(stage_edit(12) && jrnapp_flush() == JRN_OK, "reads: edit %u", i);
    mon_fill(x, 1); mon_fill(y, 2);
    memcpy(slot_at(10), x, MONB); memcpy(slot_at(11), y, MONB);
    CHECK(stage_pc("Setup", 0), "reads: setup");
    memcpy(before, sv, sizeof sv);
    memcpy(slot_at(11), x, MONB); memset(slot_at(10), 0, MONB);
    CHECK(stage_pc("Box move", "Swap"), "reads: drop 1");
    memcpy(slot_at(12), y, MONB);
    CHECK(stage_pc("Box move", 0) && jrnapp_flush() == JRN_OK, "reads: drop 2");
    memcpy(after, sv, sizeof sv);
    r0 = rd_reads; rc = jrnapp_step_pair(-1, nm); u = rd_reads - r0;
    CHECK(rc == JRN_OK && strcmp(nm, "Swap") == 0 && memcmp(sv, before, sizeof sv) == 0, "reads: undo after %u edits (rc %d)", Ns[k], rc);
    r0 = rd_reads; rc = jrnapp_step_pair(1, nm); r = rd_reads - r0;
    CHECK(rc == JRN_OK && strcmp(nm, "Swap") == 0 && memcmp(sv, after, sizeof sv) == 0, "reads: redo after %u edits (rc %d)", Ns[k], rc);
    printf("  swap press after %3u edits: undo %lu reads, redo %lu reads\n", Ns[k], u, r);
    CHECK(u <= 100u, "reads: undo after %u edits reads %lu sectors > 100", Ns[k], u);
    CHECK(r <= 68u, "reads: redo after %u edits reads %lu sectors > 68", Ns[k], r);
  }
}

/* ---- row 2: random operations against a model ------------------------------------------------------------------------ */
#define PATHN 1600
typedef struct { uint32_t hash, cur; uint16_t seg; uint32_t id; char name[8]; } St;   /* st[i] = the state i presses above the root */
typedef struct {
  St st[PATHN];
  int len, pos;                                              /* st[len] is the tip, st[pos] the cursor */
  uint32_t saved;                                            /* id of the state the card holds */
  uint8_t card[G3_SAVE_FILE_SIZE];
  int made;
} Mod;
static Mod g_mod[2];
static uint32_t g_id, g_rng, g_max_first;
static unsigned long g_n[12], g_op;
static int g_seed;

static uint32_t rnd(uint32_t n) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng % n; }

/* the step that leads INTO state i is still on the card (its segment was not retired) */
static int alive(const Mod* m, int i) { return i > 0 ? m->st[i].seg >= s_j.seg_first : s_j.seg_first <= 1u; }
static int find_id(const Mod* m, uint32_t id) { int i; for (i = 0; i <= m->len; i++) if (m->st[i].id == id) return i; return -1; }

static int bad(const char* what) {
  printf("FAIL: model seed %d op %lu: %s\n", g_seed, g_op, what);
  fails++;
  return 0;
}
static int verify(const Mod* m, const char* what) {
  checks++;
  if (sv_hash() != m->st[m->pos].hash) { printf("  [%s] pos %d len %d\n", what, m->pos, m->len); return bad("the save is not the model's state"); }
  if (jrnapp_cursor() != m->st[m->pos].cur) { printf("  [%s] cursor %u, model %u\n", what, (unsigned)jrnapp_cursor(), (unsigned)m->st[m->pos].cur); return bad("the cursor is not the model's"); }
  return 1;
}
static void push(Mod* m, const char* name, uint16_t seg) {
  St* s = &m->st[++m->pos];
  m->len = m->pos;
  s->hash = sv_hash(); s->cur = jrnapp_cursor(); s->seg = seg; s->id = ++g_id;
  snprintf(s->name, sizeof s->name, "%s", name);
}
static uint16_t tail_now(void) { return s_j.tail_seg ? s_j.tail_seg : 1u; }

static int op_edit(Mod* m) {
  uint16_t seg = tail_now();
  uint32_t c0 = jrnapp_cursor();
  if (!stage_edit(20u + rnd(400u)) || jrnapp_cursor() == c0) return bad("edit not recorded");
  push(m, "Edit", seg);
  return verify(m, "edit");
}
/* halves = 2: Swap + Box move; 3: Swap + Swap + Box move. A Setup step first, then the group as ONE model state. */
static int op_swap(Mod* m, unsigned halves) {
  unsigned s[4], i, j;
  uint8_t mon[3][MONB];
  uint16_t seg;
  uint32_t c0;
  for (i = 0; i <= halves; i++) {
    do { s[i] = rnd(60u); for (j = 0; j < i && s[j] != s[i]; j++) ; } while (j < i);
  }
  for (i = 0; i < halves; i++) { mon_fill(mon[i], ++g_ctr); memcpy(slot_at(s[i]), mon[i], MONB); }
  memset(slot_at(s[halves]), 0, MONB);
  seg = tail_now(); c0 = jrnapp_cursor();
  if (!stage_pc("Setup", 0) || jrnapp_cursor() == c0) return bad("setup not recorded");
  push(m, "Setup", seg);
  seg = tail_now();
  memcpy(slot_at(s[1]), mon[0], MONB); memset(slot_at(s[0]), 0, MONB);
  if (!stage_pc("Box move", "Swap")) return bad("drop 1 refused");
  for (i = 1; i + 1u < halves; i++) {
    memcpy(slot_at(s[i + 1u]), mon[i], MONB);
    if (!stage_pc("Box move", "Swap")) return bad("middle drop refused");
  }
  memcpy(slot_at(s[halves]), mon[halves - 1u], MONB);
  if (!stage_pc("Box move", 0) || jrnapp_flush() != JRN_OK) return bad("last drop refused");
  push(m, "Swap", seg);
  return verify(m, "swap");
}
static int op_undo(Mod* m) {
  char nm[25];
  int rc, floor_near = !alive(m, m->pos) || (m->pos && !alive(m, m->pos - 1));   /* a retired segment below: a refusal is fine */
  rc = jrnapp_step_pair(-1, nm);
  read_pc();
  if (!m->pos) { if (rc == JRN_OK) return bad("undo at the root moved"); return verify(m, "undo at root"); }
  if (rc == JRN_E_FLOOR && floor_near) return verify(m, "undo at the retention floor");
  if (rc != JRN_OK) { printf("  rc %d\n", rc); return bad("undo refused"); }
  if (strcmp(nm, m->st[m->pos].name) != 0) { printf("  name '%s', model '%s'\n", nm, m->st[m->pos].name); return bad("undo name"); }
  m->pos--;
  g_n[1]++;
  return verify(m, "undo");
}
static int op_redo(Mod* m) {
  char nm[25];
  int rc;
  if (m->pos < m->len && !alive(m, m->pos + 1)) return 1;
  rc = jrnapp_step_pair(1, nm);
  read_pc();
  if (m->pos == m->len) { if (rc == JRN_OK) return bad("redo at the tip moved"); return verify(m, "redo at tip"); }
  if (rc != JRN_OK) { printf("  rc %d pos %d len %d\n", rc, m->pos, m->len); return bad("redo refused"); }
  if (strcmp(nm, m->st[m->pos + 1].name) != 0) { printf("  name '%s', model '%s'\n", nm, m->st[m->pos + 1].name); return bad("redo name"); }
  m->pos++;
  g_n[2]++;
  return verify(m, "redo");
}
static int op_jump(Mod* m) {
  int lo = m->pos, hi = m->pos, to, rc, moved = 0;
  char stop[25];
  while (lo > 0 && alive(m, lo - 1)) lo--;                   /* an undo needs the step it lands on */
  while (hi < m->len && alive(m, hi + 1)) hi++;
  to = lo + (int)rnd((uint32_t)(hi - lo + 1));
  if (rnd(2u) && to < m->pos - 6) to = m->pos - 1 - (int)rnd(6u);      /* mostly short jumps */
  if (to == m->pos) return 1;
  rc = jrnapp_jump(m->st[to].cur, stop, &moved);
  read_pc();
  if (rc != 0) { printf("  rc %d moved %d from %d to %d\n", rc, moved, m->pos, to); return bad("jump stopped"); }
  m->pos = to;
  g_n[3]++;
  return verify(m, "jump");
}
/* the card takes the image (a rest point flushes first). 0 = not done (the cursor sits below the retention floor). */
static int op_save(Mod* m) {
  if (!alive(m, m->pos)) return 0;
  if (jrnapp_flush() != JRN_OK) return 0;
  jrnapp_mark_saved();
  memcpy(m->card, sv, sizeof sv);
  m->saved = m->st[m->pos].id;
  return 1;
}
/* make sure the card holds a state still on the model's path and above the floor */
static int saved_ok(Mod* m) {
  int i = find_id(m, m->saved);
  if (i >= 0 && alive(m, i)) return 1;
  return op_save(m);
}
static int op_reopen(Mod* m) {
  if (!alive(m, m->pos)) return 1;
  if (jrnapp_flush() != JRN_OK) return bad("flush before reopen");
  if (!app_open()) return bad("reopen");
  read_pc();
  g_n[4]++;
  return verify(m, "reopen");
}
/* one unflushed edit, one undo press (which must make it durable), then the power goes */
static int op_power(Mod* m) {
  int i;
  if (!op_save(m)) return 1;                                 /* saved just below the edit: the redo after the cut must be it */
  if (!op_edit(m)) return 0;
  if (!alive(m, m->pos - 1)) return 1;
  {                                                          /* the single step, not the chord: the chord flushes by itself */
    char nm[25];
    int rc = jrnapp_step(-1, nm);
    read_pc();
    if (rc != JRN_OK) return bad("undo of the unflushed edit");
    m->pos--;
    if (!verify(m, "undo before the cut")) return 0;
  }
  i = find_id(m, m->saved);
  if (i < 0 || !alive(m, i)) return 1;
  memcpy(sv, m->card, sizeof sv);
  if (!app_open()) return bad("reopen after a power cut");
  read_pc();
  m->pos = i;
  g_n[5]++;
  if (!verify(m, "power loss")) return 0;
  return op_redo(m);                                         /* the edit comes back if the card state sits below it */
}
static int op_discard(Mod* m) {
  int i;
  if (!saved_ok(m)) return 1;
  i = find_id(m, m->saved);
  memcpy(sv, m->card, sizeof sv);
  jrnapp_after_discard(&RA);
  read_pc();
  m->pos = m->len = i;
  g_n[6]++;
  return verify(m, "discard");
}
static void root_here(Mod* m) {
  m->pos = m->len = 0;
  m->st[0].hash = sv_hash(); m->st[0].cur = 0; m->st[0].seg = 1; m->st[0].id = ++g_id;
  m->saved = m->st[0].id;
  memcpy(m->card, sv, sizeof sv);
}
static int op_clear(Mod* m) {
  if (jrnapp_flush() != JRN_OK) return bad("flush before clear");
  if (jrnapp_clear(&RA, g_segs) < 0) return bad("clear");
  root_here(m);
  g_n[7]++;
  return verify(m, "clear");
}
static int g_who;
static int op_switch(void) {
  Mod* m = &g_mod[g_who];
  int i;
  if (!saved_ok(m)) return 1;
  if (jrnapp_flush() != JRN_OK) return bad("flush before a save switch");
  jrnapp_close(&RA);
  g_who ^= 1;
  g_path = g_who ? PATH_B : PATH_A;
  m = &g_mod[g_who];
  if (m->made) memcpy(sv, m->card, sizeof sv);
  if (!app_open()) return bad("open the other save");
  if (!m->made) {
    if (jrnapp_prepare(&RA, sb2, false) != JRN_OK) return bad("prepare the other save");
    m->made = 1;
    root_here(m);
  }
  read_pc();
  g_n[8]++;
  i = find_id(m, m->saved);
  if (i < 0) return bad("model lost the saved state");
  m->pos = i;
  return verify(m, "save switch");
}

static void t_model(void) {
  int seed;
  for (seed = 1; seed <= 5; seed++) {
    uint32_t first = 0;
    int ok = 1;
    g_seed = seed; g_rng = 0x9E3779B9u * (uint32_t)seed + 1u; g_segs = 2;
    memset(g_mod, 0, sizeof g_mod);
    memset(g_n, 0, sizeof g_n);
    g_who = 0;
    CHECK(world(), "model: world");
    g_mod[0].made = 1;
    root_here(&g_mod[0]);
    for (g_op = 0; ok && g_op < 1500u; g_op++) {
      Mod* m = &g_mod[g_who];
      uint32_t r = rnd(1000u);
      if (jrnapp_prepare(&RA, sb2, false) != JRN_OK) { ok = bad("rest point"); continue; }   /* the app's rest point: the spare segment */
      if (m->len > PATHN - 8) { ok = op_clear(m); continue; }
      if (r < 330) ok = op_edit(m);
      else if (r < 420) ok = op_swap(m, 2);
      else if (r < 460) ok = op_swap(m, 3);
      else if (r < 700) ok = op_undo(m);
      else if (r < 840) ok = op_redo(m);
      else if (r < 890) ok = op_jump(m);
      else if (r < 920) ok = jrnapp_flush() == JRN_OK || bad("flush");
      else if (r < 955) { (void)op_save(m); ok = 1; }
      else if (r < 970) ok = op_reopen(m);
      else if (r < 980) ok = (g_op % 1500u < 400u || g_who) ? op_switch() : 1;
      else if (r < 990) ok = op_discard(m);
      else if (r < 995) ok = op_power(m);
      else ok = g_op < 300u ? op_clear(m) : op_power(m);
      if (s_j.seg_first > first) first = s_j.seg_first;
      if (g_who && g_op >= 400u) ok = ok && op_switch();     /* the long run stays on one save, so its ring retires segments */
    }
    printf("  seed %d: %lu undo, %lu redo, %lu jump, %lu reopen, %lu power, %lu discard, %lu clear, %lu switch, first live segment up to %u\n",
           seed, g_n[1], g_n[2], g_n[3], g_n[4], g_n[5], g_n[6], g_n[7], g_n[8], (unsigned)first);
    CHECK(first > 1u, "model seed %d: no segment was ever retired", seed);
    if (first > g_max_first) g_max_first = first;
  }
}

/* ---- row 3: a wrong position hint answers as an empty table ---------------------------------------------------------- */
typedef struct { int rc; uint16_t seg; uint32_t base; } Where;
static Where where(uint32_t seq) {
  JrnRec r;
  JrnSrc s;
  Where w;
  memset(&s, 0, sizeof s);
  w.rc = jrn_i_locate(&s_j, seq, &r, &s);
  w.seg = w.rc ? 0 : s.seg; w.base = w.rc ? 0 : s.base;
  return w;
}
static void same(uint32_t seq, uint16_t seg, uint16_t off, const char* what) {
  Where a, b;
  memset(s_j.pos, 0, sizeof s_j.pos);
  a = where(seq);
  memset(s_j.pos, 0, sizeof s_j.pos);
  s_j.pos[3].seq = seq; s_j.pos[3].seg = seg; s_j.pos[3].off = off;
  b = where(seq);
  CHECK(a.rc == b.rc && a.seg == b.seg && a.base == b.base,
        "position (%s): seq %u answers rc %d seg %u off %u with the hint, rc %d seg %u off %u without", what, (unsigned)seq, b.rc, b.seg, (unsigned)b.base, a.rc, a.seg, (unsigned)a.base);
}
static void t_positions(void) {
  static uint8_t rec[JRN_REC_MAX];
  uint32_t seq[8], keep;
  Where at[8];
  unsigned i;
  g_segs = 2;
  CHECK(world(), "positions: world");
  for (i = 0; i < 8; i++) { CHECK(stage_edit(40) && jrnapp_flush() == JRN_OK, "positions: edit"); seq[i] = jrnapp_cursor(); }
  for (i = 0; i < 8; i++) { memset(s_j.pos, 0, sizeof s_j.pos); at[i] = where(seq[i]); CHECK(at[i].rc == 0, "positions: find %u", i); }

  same(seq[2], at[5].seg, (uint16_t)at[5].base, "another step's offset");
  same(seq[6], at[1].seg, (uint16_t)at[1].base, "an earlier step's offset");

  /* a valid header with the wanted number, planted past the tail */
  CHECK(raw_read(s_j.key, at[3].seg, at[3].base, rec, JRN_REC_HDR) == 0, "positions: read a header");
  keep = s_j.tail_off + 1024u;
  CHECK(raw_write(s_j.key, s_j.tail_seg, keep, rec, JRN_REC_HDR) == 0, "positions: plant");
  same(seq[3], s_j.tail_seg, (uint16_t)keep, "a header past the tail");

  /* a retired segment: first while its records are still on the card, then after its file is reused */
  keep = seq[7];
  for (i = 0; i < 2000u && s_j.seg_first < 2u; i++) CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && stage_edit(300) && jrnapp_flush() == JRN_OK, "positions: fill");
  CHECK(s_j.seg_first == 2u, "positions: segment 1 retired (first live %u)", s_j.seg_first);
  memset(s_j.pos, 0, sizeof s_j.pos);
  CHECK(where(keep).rc == JRN_E_FLOOR, "positions: the step is gone");
  same(keep, at[7].seg, (uint16_t)at[7].base, "a retired segment");
  for (i = 0; i < 2000u && s_j.seg_first < 3u; i++) CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && stage_edit(300) && jrnapp_flush() == JRN_OK, "positions: fill on");
  CHECK(s_j.seg_first >= 3u, "positions: its file is reused (first live %u)", s_j.seg_first);
  same(keep, at[7].seg, (uint16_t)at[7].base, "a recycled segment");
  same(jrnapp_cursor(), at[7].seg, (uint16_t)at[7].base, "a live step hinted into a recycled segment");
}

/* ---- row 5: a jump never goes the wrong way past a damaged record ---------------------------------------------------- */
#define JN 30u
static void t_damage(void) {
  static uint8_t sv0[G3_SAVE_FILE_SIZE], sv_cur[G3_SAVE_FILE_SIZE];
  static uint32_t H[JN + 1], Q[JN + 1], off[JN + 1];
  static JaHist rows[JN + 4];
  Jrn clean, listed;
  ImgRec ra;
  unsigned i, k, behind = 0, jumps = 0;
  char nm[25], stop[25];
  g_segs = 0;
  CHECK(world(), "damage: world");
  H[0] = sv_hash(); Q[0] = 0;
  for (i = 1; i <= JN; i++) {
    JrnRec r;
    JrnSrc s;
    CHECK(stage_edit(30) && jrnapp_flush() == JRN_OK, "damage: edit %u", i);
    H[i] = sv_hash(); Q[i] = jrnapp_cursor();
    CHECK(jrn_i_locate(&s_j, Q[i], &r, &s) == 0, "damage: locate %u", i);
    off[i] = s.base;
  }
  CHECK(jrnapp_step(-1, nm) == JRN_OK && jrnapp_step(-1, nm) == JRN_OK && jrnapp_flush() == JRN_OK, "damage: two undone");
  memcpy(sv0, sv, sizeof sv);
  clean = s_j; ra = RA;
  for (k = 1; k <= JN; k++) {
    uint8_t was, bent;
    int n, more, floor_hit, j;
    s_j = clean; RA = ra; card_remount();
    CHECK(raw_read(s_j.key, 1, off[k], &was, 1) == 0, "damage: read %u", k);
    bent = (uint8_t)(was ^ 0xFFu);
    CHECK(raw_write(s_j.key, 1, off[k], &bent, 1) == 0, "damage: header %u", k);
    n = jrnapp_history(rows, (int)JN + 4, &more, &floor_hit);
    listed = s_j;
    memcpy(sv_cur, sv0, sizeof sv);
    for (j = 0; j < n; j++) {
      uint32_t cur0, cur1, t = rows[j].seq;
      int moved = 0, rc;
      unsigned at;
      rd_snapshot();
      s_j = listed; RA = ra; memcpy(sv, sv_cur, sizeof sv); card_remount();
      cur0 = jrnapp_cursor();
      rc = jrnapp_jump(t, stop, &moved);
      cur1 = jrnapp_cursor();
      jumps++;
      if (t > Q[k] && t < cur0) behind++;
      CHECK(t < cur0 ? (cur1 <= cur0 && cur1 >= t) : (cur1 >= cur0 && cur1 <= t),
            "damage: header %u, jump to %u from %u moved to %u (rc %d)", k, (unsigned)t, (unsigned)cur0, (unsigned)cur1, rc);
      for (at = 0; at <= JN && Q[at] != cur1; at++) ;
      CHECK(at <= JN && sv_hash() == H[at], "damage: header %u, jump to %u: the save is not step %u's", k, (unsigned)t, (unsigned)cur1);
      rd_restore();
    }
    s_j = clean; card_remount();
    CHECK(raw_write(s_j.key, 1, off[k], &was, 1) == 0, "damage: mend %u", k);
  }
  printf("  damage: %u jumps over %u damaged headers, %u to a row listed behind the damage\n", jumps, JN, behind);
  CHECK(behind > 0, "damage: History never listed a row behind a damaged header");
}

int main(void) {
  Gen3SaveInfo info;
  static uint8_t scratch[G3_SECTOR_DATA_SIZE * 4];
  FILE* fp = fopen(FIXTURE, "rb");
  setvbuf(stdout, 0, _IONBF, 0);
  if (!fp) { printf("SKIP (no %s)\n", FIXTURE); return 0; }
  if (fread(file0, 1, sizeof file0, fp) != sizeof file0) { fclose(fp); printf("FAIL: short fixture\n"); return 1; }
  fclose(fp);
  if (!gen3_parse_into(file0, sizeof file0, &info, scratch)) { printf("FAIL: the fixture does not parse\n"); return 1; }
  slot = info.slot;
  t_reads();
  t_model();
  t_positions();
  t_damage();
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
