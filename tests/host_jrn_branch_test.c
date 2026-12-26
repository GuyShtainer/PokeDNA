/* B578 slice A: the jump onto an undone branch (docs/B578-lanes/plan.md section 7 rows 1-4b). Real journal*.c, jrn_app.c
 * (compiled INTO this file so the test sees its statics), img_stage.c over the real FatFs on a RAM disk, the Emerald fixture.
 *
 *   cc -std=c11 -O1 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_branch_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hjbr && /tmp/hjbr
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
#define PCB G3_PC_BYTES
#define MONB 80u

static uint8_t file0[G3_SAVE_FILE_SIZE], sv[G3_SAVE_FILE_SIZE], sb2[G3_SECTOR_DATA_SIZE], pc[PCB];
static int slot;
static ImgRec RA;
static ImgFlags F;
static uint8_t g_segs;                                       /* 0 = the default ring */
static uint32_t g_ctr;                                       /* makes every staged image unique */
static uint32_t g_starts[JA_HIST_PAGES];

static uint8_t* sec_of(int region) {
  int s = gen3_find_section(sv, slot, region);
  return s < 0 ? 0 : sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}
static void sec_fix(uint8_t* s) {
  uint16_t cs = gen3_checksum(s, G3_SECTOR_DATA_SIZE);
  s[G3_OFF_CHECKSUM] = (uint8_t)cs; s[G3_OFF_CHECKSUM + 1] = (uint8_t)(cs >> 8);
}
static void sec_zero(int region, uint32_t off, uint32_t n) {
  uint8_t* s = sec_of(region);
  if (s) { memset(s + off, 0, n); sec_fix(s); }
}
static void read_pc(void) {
  int id;
  for (id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    const uint8_t* s = sec_of(id);
    if (s) memcpy(pc + (uint32_t)(id - G3_SID_PKMN_STORAGE_START) * G3_SECTOR_DATA_SIZE, s, G3_SECTOR_DATA_SIZE);
  }
}
static int app_open(void) {
  memset(&RA, 0, sizeof RA);
  imgf_clear(&F);
  s_j.max_segs = g_segs;
  return jrnapp_open(&RA, sv, slot, sb2, false, true, PATH_A) == JA_OK;
}
/* A fresh card + the fixture with an EMPTY mon area and party, a journal opened and prepared. */
static int world(void) {
  memcpy(sv, file0, sizeof sv);
  sec_zero(5, 0, G3_SECTOR_DATA_SIZE); sec_zero(6, 0, G3_SECTOR_DATA_SIZE); sec_zero(1, 0x234, 700);
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  g_ctr = 0;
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
/* one step of 12 changed bytes past the mon area under `name`, not flushed; returns its number */
static uint32_t named(const char* name) {
  uint32_t i, off, c0 = jrnapp_cursor();
  g_ctr++;
  off = 8000u + (g_ctr * 577u) % 20000u;
  memcpy(pc + 4904u, &g_ctr, 4);
  for (i = 0; i < 12u; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ (uint8_t)(0x11u + i + g_ctr));
  CHECK(stage_pc(name, 0) && jrnapp_cursor() != c0, "staging '%s' records a step", name);
  return jrnapp_cursor();
}
static uint32_t edit(void) { uint32_t q = named("Edit"); CHECK(jrnapp_flush() == JRN_OK, "flush"); return q; }
static void edits(int n) {
  int i;
  for (i = 0; i < n; i++) { (void)edit(); if (i % 50 == 49) CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK, "prepare"); }
}
static void go(uint32_t q) {
  char st[25];
  int mv, rc = jrnapp_jump(q, st, &mv);
  CHECK(rc == 0 && jrnapp_cursor() == q, "setup jump to %u (rc %d, cursor %u)", (unsigned)q, rc, (unsigned)jrnapp_cursor());
  read_pc();
}

/* ---- a line of steps: an edit, a swap (two drops), a Take .. Give with an edit between, an edit ------------------------- */
typedef struct Line { uint32_t k, mid, swap, take, inside, give, end; uint8_t mid_img[G3_SAVE_FILE_SIZE], end_img[G3_SAVE_FILE_SIZE]; } Line;
static void line(Line* L, unsigned base, int last_pending) {
  uint8_t x[MONB], y[MONB];
  L->k = edit();
  L->mid = edit(); memcpy(L->mid_img, sv, sizeof sv);
  mon_fill(x, base + 1u); mon_fill(y, base + 2u);
  memcpy(slot_at(base), x, MONB); memcpy(slot_at(base + 1u), y, MONB);
  CHECK(stage_pc("Setup", 0), "setup");
  memcpy(slot_at(base + 1u), x, MONB); memset(slot_at(base), 0, MONB);
  CHECK(stage_pc("Box move", "Swap"), "drop 1");
  L->swap = jrnapp_cursor();
  memcpy(slot_at(base + 2u), y, MONB);
  CHECK(stage_pc("Box move", 0) && jrnapp_flush() == JRN_OK, "drop 2");
  L->take = named("Take item"); L->inside = named("Edit"); L->give = named("Give item");
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  L->end = last_pending ? named("Edit") : edit();
  memcpy(L->end_img, sv, sizeof sv);
}
static Line A, B;
/* 20 edits, then two lines off step F. The cursor ends on B's end; B's last step is still pending when `pending`. */
static uint32_t g_fork, g_s15;
static uint8_t g_s15_img[G3_SAVE_FILE_SIZE], g_fork_img[G3_SAVE_FILE_SIZE];
static void fork_world(int pending) {
  g_segs = 0;
  CHECK(world(), "world");
  edits(14); g_s15 = edit(); memcpy(g_s15_img, sv, sizeof sv);
  edits(4); g_fork = edit(); memcpy(g_fork_img, sv, sizeof sv);
  line(&A, 10, 0);
  go(g_fork);
  line(&B, 20, pending);
}

/* ---- the sequence under test ----------------------------------------------------------------------------------------- */
/* The step after `parent` on the current branch (0 = none). */
static uint32_t child_on_branch(uint32_t parent) {
  JrnRec r;
  uint32_t t;
  for (t = jrn_tip(&s_j); t; t = r.parent) {
    if (jrn_find(&s_j, t, &r)) return 0;
    if (r.parent == parent) return t;
  }
  return 0;
}
/* The other branch off `parent` (a lone fork), as the screen opens it. */
static int open_other(JaView* v, uint32_t parent, uint32_t* steps) {
  memset(v, 0, sizeof *v);
  v->starts = g_starts; v->cap = JA_HIST_PAGES;
  return jrnapp_branch_open(v, parent, child_on_branch(parent), 0, steps);
}
static struct { uint32_t q; int down, up, moved; char stop[25]; unsigned long writes; } R;
/* check, jump(q), aim(w), jump(x). The check's refusal or the first failing step's rc; R.writes = sector writes after the check. */
static int jump_onto(uint32_t x, uint32_t w) {
  char st[25];
  int mv = 0, rc, ask;
  unsigned long w0;
  memset(&R, 0, sizeof R);
  ask = jrnapp_branch_check(x, w, &R.q, &R.down, &R.up, R.stop);
  if (ask != 0 && ask != JRNAPP_ASK_DROP) return ask;
  w0 = rd_writes;
  rc = jrnapp_jump(R.q, st, &mv);
  if (rc) return rc;
  R.moved = mv;
#ifdef MUT_AIM_X
  rc = jrnapp_branch_aim(x);
#else
  rc = jrnapp_branch_aim(w);
#endif
  if (rc) return rc;
  rc = jrnapp_jump(x, st, &mv);
  R.moved += mv;
  R.writes = rd_writes - w0;
  read_pc();
  return rc ? rc : ask;
}
static unsigned kids_of(uint32_t parent) {
  uint32_t par = parent, skip = child_on_branch(parent);
  uint16_t cnt = 0;
  CHECK(jrn_kid_counts(&s_j, &par, &skip, &cnt, 1) == JRN_OK, "kid counts");
  return cnt;
}

/* ---- row 1 --------------------------------------------------------------------------------------------------------- */
static void t_exact(void) {
  JaView v;
  uint32_t steps = 0, pend;
  int rc;
  fork_world(1);
  pend = (uint32_t)jrn_pending(&s_j);
  CHECK(pend > 0, "row1: B's last step is still pending");
  rc = open_other(&v, g_fork, &steps);
  CHECK(rc == 0 && v.end == A.end && v.w == A.end && v.stop == g_fork && steps > 6u, "row1: open A: rc %d end %u w %u (A.end %u) steps %u", rc,
        (unsigned)v.end, (unsigned)v.w, (unsigned)A.end, (unsigned)steps);
  rc = jump_onto(v.w, v.w);
  CHECK(rc == 0 && R.q == g_fork && R.up == (int)steps && R.down > 6, "row1: jump onto A: rc %d q %u up %d down %d", rc, (unsigned)R.q, R.up, R.down);
  CHECK(!memcmp(sv, A.end_img, sizeof sv), "row1: the save is A's end, byte for byte");
  CHECK(R.writes == 0, "row1: 0 sector writes between the flush and the rest (%lu)", R.writes);
  CHECK(kids_of(g_fork) == 1u, "row1: after the jump the fork still has one other branch");
  rc = open_other(&v, g_fork, &steps);
  CHECK(rc == 0 && v.end == B.end && v.w == B.end, "row1: B is listed back: rc %d end %u (B.end %u)", rc, (unsigned)v.end, (unsigned)B.end);
  rc = jump_onto(v.w, v.w);
  CHECK(rc == 0 && !memcmp(sv, B.end_img, sizeof sv), "row1: back onto B, the pending step with it (rc %d)", rc);
  CHECK(kids_of(g_fork) == 1u, "row1: both branches still listed");
}

/* ---- row 2 --------------------------------------------------------------------------------------------------------- */
static void t_shapes(void) {
  JaView v;
  uint32_t steps, x, a1, b1;
  static uint8_t a_img[G3_SAVE_FILE_SIZE];
  int rc;
  char st[25];
  int mv;
  /* C below the fork */
  fork_world(0);
  go(g_s15);
  CHECK(!memcmp(sv, g_s15_img, sizeof sv), "row2: at step 15");
  memset(&v, 0, sizeof v); v.starts = g_starts; v.cap = JA_HIST_PAGES;
  rc = jrnapp_branch_open(&v, g_fork, child_on_branch(g_fork), 0, &steps);
  CHECK(rc == 0 && v.end == A.end, "row2: open A from below the fork (rc %d end %u)", rc, (unsigned)v.end);
  rc = jump_onto(v.w, v.w);
  CHECK(rc == 0 && R.q == g_s15 && R.down == 0 && !memcmp(sv, A.end_img, sizeof sv), "row2: below the fork: rc %d q %u down %d", rc, (unsigned)R.q, R.down);
  /* X in the middle, then redo up to W */
  fork_world(0);
  rc = open_other(&v, g_fork, &steps);
  x = A.mid;
  rc = jump_onto(x, v.w);
  CHECK(rc == 0 && jrnapp_cursor() == x && !memcmp(sv, A.mid_img, sizeof sv) && jrn_tip(&s_j) == v.w, "row2: a middle row: rc %d cursor %u tip %u", rc,
        (unsigned)jrnapp_cursor(), (unsigned)jrn_tip(&s_j));
  rc = jrnapp_jump(v.w, st, &mv);
  CHECK(rc == 0 && !memcmp(sv, A.end_img, sizeof sv), "row2: redo on up to W (rc %d)", rc);
  /* two lines from step 0 */
  g_segs = 0;
  CHECK(world(), "world");
  a1 = edit(); edits(2); memcpy(a_img, sv, sizeof sv);
  go(0);
  b1 = edit(); edits(3);
  memset(&v, 0, sizeof v); v.starts = g_starts; v.cap = JA_HIST_PAGES;
  rc = jrnapp_branch_open(&v, 0, b1, 0, &steps);
  CHECK(rc == 0 && steps == 3u && v.stop == 0 && a1 != b1, "row2: the root fork opens (rc %d steps %u)", rc, (unsigned)steps);
  rc = jump_onto(v.w, v.w);
  CHECK(rc == 0 && R.q == 0 && !memcmp(sv, a_img, sizeof sv), "row2: across the root: rc %d q %u", rc, (unsigned)R.q);
}

/* ---- row 3: refusals move nothing ------------------------------------------------------------------------------------- */
static struct { uint8_t sv[G3_SAVE_FILE_SIZE]; uint32_t cur, tip; uint8_t pend_n; uint16_t pend_len; } H;
static void hold(void) {
  memcpy(H.sv, sv, sizeof sv);
  H.cur = jrn_cursor(&s_j); H.tip = jrn_tip(&s_j); H.pend_n = s_j.pend_n; H.pend_len = s_j.pend_len;
}
static void unmoved(const char* what) {
  CHECK(!memcmp(H.sv, sv, sizeof sv) && H.cur == jrn_cursor(&s_j) && H.tip == jrn_tip(&s_j), "row3 %s: save, cursor and tip unchanged", what);
  CHECK(H.pend_n == s_j.pend_n && H.pend_len == s_j.pend_len, "row3 %s: pending unchanged", what);
}
static void refused(uint32_t x, uint32_t w, int want, const char* name, const char* what) {
  int rc;
  CHECK(jrnapp_flush() == JRN_OK, "row3 %s: flush", what);       /* the check's own flush is not a move */
  hold();
  rc = jump_onto(x, w);
  CHECK(rc == want && strcmp(R.stop, name) == 0, "row3 %s: rc %d (want %d) stop '%s' (want '%s')", what, rc, want, R.stop, name);
  unmoved(what);
}
static void t_crossed(int on_undo_leg) {
  static uint8_t fimg[G3_SAVE_FILE_SIZE];
  JaView v;
  uint32_t steps, a_end;
  g_segs = 0;
  CHECK(world(), "world");
  edits(3); g_fork = jrnapp_cursor(); memcpy(fimg, sv, sizeof sv);
  edit(); if (!on_undo_leg) img_rec_cross(&RA);
  edit(); a_end = edit();
  if (on_undo_leg) go(g_fork);
  else { memcpy(sv, fimg, sizeof sv); CHECK(app_open() && jrnapp_cursor() == g_fork, "row3 crossed: the fork's save, reopened"); read_pc(); }   /* a floor cannot be undone past */
  edit(); if (on_undo_leg) img_rec_cross(&RA);
  edit(); edit();
  CHECK(open_other(&v, g_fork, &steps) == 0 && v.end == a_end, "row3 crossed: A opens");
  refused(v.w, v.w, JRN_E_CROSSED, "Edit", on_undo_leg ? "a floor on the undo leg" : "a floor on the redo leg");
}
static void t_refusals(void) {
  JaView v;
  uint32_t steps, b1, a1;
  int rc;
  fork_world(0);
  CHECK(open_other(&v, g_fork, &steps) == 0, "row3: A opens");
  refused(A.swap, v.w, JRN_E_CROSSED, "half a swap", "X is a Swap");
  refused(A.take, v.w, JRN_E_CROSSED, "Give item", "X is the Take");
  refused(A.inside, v.w, JRN_E_CROSSED, "Give item", "X is inside Take..Give");
  refused(v.w, 0, JRN_E_ARG, "", "no whole step");
  /* M1: the cursor rests two steps under A's end; aiming at B's end must not work */
  rc = jump_onto(v.w, v.w);
  CHECK(rc == 0, "row3: onto A");
  go(A.mid);
  hold();
  rc = jrn_aim(&s_j, B.end);
  CHECK(rc == JRN_E_DIVERGED, "row3 M1: aim at a tip that is not above the cursor -> %d (want %d)", rc, JRN_E_DIVERGED);
  unmoved("M1");
  /* a second root: the save changed outside, so the two root steps do not start from the same image */
  g_segs = 0;
  CHECK(world(), "world");
  a1 = edit();
  go(0);
  { uint8_t* s = sec_of(2); s[100] ^= 0x5A; sec_fix(s); }
  CHECK(app_open(), "reopen"); read_pc();
  b1 = edit();
  memset(&v, 0, sizeof v); v.starts = g_starts; v.cap = JA_HIST_PAGES;
  CHECK(jrnapp_branch_open(&v, 0, b1, 0, &steps) == 0 && v.end == a1, "row3 second root: the other root opens");
  refused(v.w, v.w, JRN_E_DIVERGED, "", "a second root, from its own line");
  go(0);
  refused(v.w, v.w, JRN_E_DIVERGED, "", "a second root, from step 0");
  /* the flush before the move fails */
  fork_world(1);
  CHECK(open_other(&v, g_fork, &steps) == 0, "row3: A opens");
  hold();
  rd_fail_all_writes = 1;
  rc = jump_onto(v.w, v.w);
  rd_fail_all_writes = 0;
  CHECK(rc < 0, "row3 failed flush: rc %d", rc);
  unmoved("failed flush");
}
/* Each check of jrnapp_branch_check / _aim on its own, asked directly (jump_onto's later legs would refuse some of these again). */
static int check_only(uint32_t x, uint32_t w) {
  uint32_t q;
  int down, up;
  memset(&R, 0, sizeof R);
  return jrnapp_branch_check(x, w, &q, &down, &up, R.stop);
}
/* Two lines off a step the screen could not rest on (`name`): each was recorded from that step's own save, loaded again. */
static void fork_on(const char* name, const char* want) {
  static uint8_t q_img[G3_SAVE_FILE_SIZE];
  JaView v;
  uint32_t steps, q, a_end;
  int rc;
  g_segs = 0;
  CHECK(world(), "world");
  edits(3); q = named(name); CHECK(jrnapp_flush() == JRN_OK, "flush");
  memcpy(q_img, sv, sizeof sv);
  if (!strcmp(name, "Take item")) (void)named("Give item");
  edit(); a_end = edit();
  memcpy(sv, q_img, sizeof sv);
  CHECK(app_open() && jrnapp_cursor() == q, "guards %s: the save of step %u, reopened (cursor %u)", name, (unsigned)q, (unsigned)jrnapp_cursor());
  read_pc();
  if (!strcmp(name, "Take item")) (void)named("Give item");
  edit(); edit();
  CHECK(open_other(&v, q, &steps) == 0 && v.w == a_end, "guards %s: the other line opens", name);
  rc = check_only(v.w, v.w);
  CHECK(rc == JRN_E_CROSSED && !strcmp(R.stop, want), "guards: two lines meet on a '%s' step: rc %d stop '%s' (want '%s')", name, rc, R.stop, want);
}
static void t_guards(void) {
  JaView v;
  uint32_t steps, f, a_end, tip;
  int rc;
  fork_on("Take item", "Give item");                          /* the shared step holds an item on nobody */
  fork_on("Swap", "half a swap");                             /* the shared step is the older half of a swap */
  /* The other line's first step was not made from the fork's image. The engine writes pre = the hash it holds, so this is forged: the
   * held hash is changed for that one step. (The fork world's own lines never do this.) */
  g_segs = 0;
  CHECK(world(), "world");
  edits(3); f = jrnapp_cursor();
  s_j.crc[2] ^= 1u;
  edit(); a_end = edit();
  go(f);
  s_j.crc[2] ^= 1u;
  edit(); edit();
  CHECK(open_other(&v, f, &steps) == 0 && v.w == a_end, "guards: the other line opens");
  rc = check_only(v.w, v.w);
  CHECK(rc == JRN_E_DIVERGED, "guards: the shared step's image is not the one the other line started from: rc %d (want %d)", rc, JRN_E_DIVERGED);
  /* a scope is open */
  fork_world(0);
  CHECK(open_other(&v, g_fork, &steps) == 0, "guards: A opens");
  go(g_fork);
  tip = jrn_tip(&s_j);
  img_scope_open(&RA, "Box move");
  rc = jrnapp_branch_aim(v.w);
  CHECK(rc == JRN_E_STATE && jrn_tip(&s_j) == tip, "guards: aim inside an open scope: rc %d tip %u (was %u)", rc, (unsigned)jrn_tip(&s_j), (unsigned)tip);
  (void)img_scope_close(&F, &RA, sv, slot);
  CHECK(jrnapp_branch_aim(v.w) == JRN_OK && jrn_tip(&s_j) == v.w, "guards: aim with the scope closed");
  /* the line being left cannot be written first */
  fork_world(1);
  CHECK(open_other(&v, g_fork, &steps) == 0 && jrn_pending(&s_j), "guards: a pending step");
  rd_fail_all_writes = 1;
  rc = check_only(v.w, v.w);
  rd_fail_all_writes = 0;
  CHECK(rc < 0, "guards: the check with the pending step unwritable answers %d (want an error)", rc);
}

/* jrn_aim's own refusals, and the other checks no path through the screen reaches. */
static void t_engine_guards(void) {
  JaView v;
  uint32_t steps, c, tip;
  static uint8_t f_img[G3_SAVE_FILE_SIZE];
  int rc;
  g_segs = 2;                                                 /* a ring of 3 with 2 parts live: not full, so nothing is dropped next */
  CHECK(world(), "world");
  CHECK(s_j.seg_last - s_j.seg_first + 1u == s_j.ring - 1u, "engine: one free slot (%u..%u, ring %u)", s_j.seg_first, s_j.seg_last, s_j.ring);
  CHECK(jrn_drops_next(&s_j, 0) == 0 && jrn_drops_next(&s_j, edit()) == 0, "engine: no drop question while the history is not full");
  g_segs = 0;
  CHECK(world(), "world");
  (void)named("Edit");
  c = jrnapp_cursor();
  CHECK(jrn_pending(&s_j) && jrn_aim(&s_j, c) == JRN_E_STATE, "engine: aim over an unwritten step is refused");
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  s_j.stopped = 1;
  rc = jrn_aim(&s_j, c);
  s_j.stopped = 0;
  CHECK(rc == JRN_E_STOPPED, "engine: aim on a stopped journal: rc %d (want %d)", rc, JRN_E_STOPPED);
  /* a branch's first step asked for under a fork it does not hang from */
  fork_world(0);
  memset(&v, 0, sizeof v); v.starts = g_starts; v.cap = JA_HIST_PAGES;
  rc = jrnapp_branch_open(&v, A.mid, 0, B.k, &steps);
  CHECK(rc == JRN_E_DIVERGED, "engine: open a step that is not under the fork: rc %d (want %d)", rc, JRN_E_DIVERGED);
  /* an open offer ends when the line is re-aimed */
  fork_world(0);
  memcpy(f_img, g_fork_img, sizeof f_img);
  tip = jrn_tip(&s_j);
  memcpy(sv, f_img, sizeof sv);
  CHECK(app_open() && jrnapp_cursor() == g_fork, "engine: the fork's save, reopened");
  read_pc();
  CHECK(jrn_offer(&s_j), "engine: the load offers the steps above");
  CHECK(jrn_aim(&s_j, tip) == JRN_OK && !jrn_offer(&s_j), "engine: aiming ends the offer");
}

/* A read that fails at any point of the check is JRN_E_IO, never one of the other answers. */
static void t_check_faults(void) {
  JaView v;
  uint32_t steps, q;
  int down, up, rc = -1, k, io = 0;
  char stop[25];
  fork_world(0);
  CHECK(open_other(&v, g_fork, &steps) == 0, "faults: A opens");
  hold();
  for (k = 0; k < 4000; k++) {
    rd_fail_reads_after = k;
    rc = jrnapp_branch_check(v.w, v.w, &q, &down, &up, stop);
    rd_fail_reads_after = -1;
    if (rc == 0) break;
    io++;
    CHECK(rc == JRN_E_IO, "faults: the check with read %d failing answers %d (want JRN_E_IO)", k, rc);
    if (rc != JRN_E_IO) break;
  }
  CHECK(rc == 0 && io > 3, "faults: the sweep ran to a clean check (%d faulted)", io);
  unmoved("check faults");
}

/* ---- row 4: power cut at every written sector of the marker's flush ----------------------------------------------------- */
/* The fork jump done in RAM (marker pending). mid: X is A's middle row, else X = W. */
static void jumped(int mid) {
  JaView v;
  uint32_t steps;
  fork_world(0);
  CHECK(open_other(&v, g_fork, &steps) == 0, "row4: A opens");
  CHECK(jump_onto(mid ? A.mid : v.w, v.w) == 0 && jrn_pending(&s_j), "row4: jumped, the marker pending");
}
/* Reopen the card as it was cut, with `img` as the .sav; returns the offer's step count. */
static uint32_t boot(const uint8_t* img) {
  uint32_t av = 0;
  char st[25];
  rd_restore(); card_remount();
  memcpy(sv, img, sizeof sv);
  CHECK(app_open(), "row4: reopen");
  return jrnapp_offer(&av, st);
}
static uint32_t branch_len(uint32_t from, uint32_t to) {
  JrnRec r;
  uint32_t n = 0, t;
  for (t = from; t && t != to; t = r.parent, n++) if (jrn_find(&s_j, t, &r)) { CHECK(0, "walk"); break; }
  return n;
}
static void t_cut(int mid) {
  static uint8_t x_img[G3_SAVE_FILE_SIZE], f_img[G3_SAVE_FILE_SIZE], b_img[G3_SAVE_FILE_SIZE];
  unsigned long w0, n;
  uint32_t x, w, landed_seen = 0, missing_seen = 0, len_b, len_fx, len_xw, len_s15x, off;
  long k;
  jumped(mid);
  x = mid ? A.mid : A.end; w = A.end;
  memcpy(x_img, mid ? A.mid_img : A.end_img, sizeof sv); memcpy(f_img, g_fork_img, sizeof sv);
  memcpy(b_img, B.end_img, sizeof sv);
  len_b = branch_len(B.end, g_fork); len_fx = branch_len(x, g_fork); len_xw = branch_len(w, x); len_s15x = branch_len(x, g_s15);
  w0 = rd_writes; CHECK(jrnapp_flush() == JRN_OK, "row4: the marker flush"); n = rd_writes - w0;
  CHECK(n > 0 && n < 40, "row4: the marker flush writes %lu sectors", n);
  for (k = 0; k <= (long)n; k++) {
    int landed;
    jumped(mid);
    rd_cut_sectors = k; rd_cut_torn = 0;
    (void)jrnapp_flush();
    rd_cut_sectors = -1; rd_cut_fired = 0;
    card_remount();
    rd_snapshot();
    off = boot(f_img);
    landed = jrn_tip(&s_j) == x;                             /* a .sav at the fork is offered up to X once the marker is there, else the old branch */
    if (landed) {
      landed_seen = 1;
      CHECK(jrn_cursor(&s_j) == g_fork && off == len_fx, "row4 cut %ld landed, .sav at the fork: cursor %u offer %u (want %u)", k,
            (unsigned)jrn_cursor(&s_j), (unsigned)off, (unsigned)len_fx);
      off = boot(x_img);
      CHECK(jrn_cursor(&s_j) == x && jrn_tip(&s_j) == w && off == (mid ? len_xw : 0u), "row4 cut %ld landed, .sav at X: cursor %u tip %u offer %u", k,
            (unsigned)jrn_cursor(&s_j), (unsigned)jrn_tip(&s_j), (unsigned)off);
      off = boot(b_img);
      CHECK(jrn_cursor(&s_j) == B.end && off == 0, "row4 cut %ld landed, .sav at the old end: cursor %u offer %u", k, (unsigned)jrn_cursor(&s_j), (unsigned)off);
      off = boot(g_s15_img);
      CHECK(jrn_cursor(&s_j) == g_s15 && off == len_s15x, "row4 cut %ld landed, .sav older than the fork: offer %u (want %u), tip %u", k, (unsigned)off,
            (unsigned)len_s15x, (unsigned)jrn_tip(&s_j));
    } else {
      missing_seen = 1;
      CHECK(!landed_seen, "row4 cut %ld: the marker is missing after it had landed at a smaller cut", k);
      CHECK(jrn_cursor(&s_j) == g_fork && jrn_tip(&s_j) == B.end && off == len_b, "row4 cut %ld not landed, .sav at the fork: the old branch offered: tip %u offer %u", k,
            (unsigned)jrn_tip(&s_j), (unsigned)off);
      off = boot(x_img);
      CHECK(jrn_cursor(&s_j) == x && jrn_tip(&s_j) == x && off == 0, "row4 cut %ld not landed, .sav at X: cursor %u tip %u offer %u", k,
            (unsigned)jrn_cursor(&s_j), (unsigned)jrn_tip(&s_j), (unsigned)off);
      off = boot(b_img);
      CHECK(jrn_cursor(&s_j) == B.end && jrn_tip(&s_j) == B.end && off == 0, "row4 cut %ld not landed, .sav at the old end: offer %u", k, (unsigned)off);
    }
  }
  CHECK(landed_seen && missing_seen, "row4 %s: the sweep met both outcomes (%u, %u)", mid ? "middle X" : "X = W", (unsigned)missing_seen, (unsigned)landed_seen);
  printf("  power cut (%s): %lu sectors, both outcomes\n", mid ? "middle X" : "X = W", n);
}

/* ---- row 4b: a full history asks ---------------------------------------------------------------------------------------- */
static uint16_t tail_free(void) { return (uint16_t)(JRN_SEG_SIZE - s_j.tail_off); }
/* max_segs 2, segment 1 full, the spare prepared. Line A: `a_len` steps off F, line B fills until the ring is full. */
static void full_world(uint32_t* f, uint32_t* a, int a_in_seg2) {
  int n = 0;
  g_segs = 2;
  CHECK(world(), "world");
  edits(5); *f = jrnapp_cursor();
  if (a_in_seg2) { while (s_j.tail_seg < 2 && n < 3000) { edits(1); if (++n % 20 == 0) (void)jrnapp_prepare(&RA, sb2, false); } edits(5); }
  else edits(10);
  *a = jrnapp_cursor();
  go(*f);
  while (!(s_j.tail_seg == 2 && tail_free() < 2000) && n < 6000) { edits(1); if (++n % 20 == 0) (void)jrnapp_prepare(&RA, sb2, false); }
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK, "prepare");
  CHECK(s_j.seg_first == 1 && s_j.seg_last - s_j.seg_first + 1u >= s_j.ring, "row4b: the ring is full (%u..%u, ring %u)", s_j.seg_first, s_j.seg_last, s_j.ring);
}
static void t_full(int x_in_seg2) {
  static uint8_t say[8000];
  uint32_t f, a, b, top, q, steps;
  JaView v;
  int rc, i, wrong = 0;
  JrnRec r;
  full_world(&f, &a, x_in_seg2);
  b = jrnapp_cursor();
  CHECK(open_other(&v, f, &steps) == 0 && v.w == a, "row4b: A opens (w %u a %u)", (unsigned)v.w, (unsigned)a);
  CHECK(jrn_drops_next(&s_j, f) == 1, "row4b: the fork is in the part dropped next");
  if (x_in_seg2) CHECK(jrn_drops_next(&s_j, a) == 0, "row4b: X is in the next part");
  top = s_j.next_seq;
  CHECK(top < sizeof say, "row4b: %u numbers", (unsigned)top);
  for (q = 1; q < top; q++) {                                   /* bit 0: a step now; bit 1: predicted to be dropped */
    say[q] = (uint8_t)(jrn_find(&s_j, q, &r) == 0 && r.kind == JRN_KIND_STEP);
    if (jrn_drops_next(&s_j, q)) say[q] |= 2u;
  }
  rc = jump_onto(a, v.w);
  steps = 0;
  CHECK(rc == JRNAPP_ASK_DROP && jrnapp_cursor() == a && R.q == f, "row4b %s: the check says ask, and the jump works (rc %d)", x_in_seg2 ? "X in the next part" : "E1", rc);
  /* the real drop */
  for (i = 0; i < 200 && s_j.seg_first == 1; i++) { edits(1); (void)jrnapp_prepare(&RA, sb2, false); }
  CHECK(s_j.seg_first == 2, "row4b: the oldest part was dropped");
  for (q = 1; q < top; q++) {
    int found;
    if (!(say[q] & 1u)) continue;                              /* a marker's number is never found: steps only */
    steps++;
    found = jrn_find(&s_j, q, &r);
    if (found == 0 ? (say[q] & 2u) != 0u : (found != JRN_E_FLOOR || !(say[q] & 2u))) {
      if (!wrong) printf("  first wrong prediction: step %u, found %d, predicted dropped %d\n", (unsigned)q, found, (say[q] & 2u) != 0u);
      wrong++;
    }
  }
  CHECK(wrong == 0 && steps > 100, "row4b %s: every step's prediction holds (%d wrong of %u)", x_in_seg2 ? "X next part" : "E1", wrong, (unsigned)steps);
  CHECK(jrn_find(&s_j, f, &r) == JRN_E_FLOOR, "row4b: the fork went with it, as predicted");
  if (x_in_seg2) CHECK(jrn_find(&s_j, a, &r) == 0, "row4b: X stayed");
  if (x_in_seg2) {                                             /* q is gone now: its own answer */
    uint32_t qq; int down, up; char stop[25];
    rc = jrnapp_branch_check(b, b, &qq, &down, &up, stop);
    CHECK(rc == JRN_E_FLOOR, "row4b: the shared step is no longer kept -> %d (want %d)", rc, JRN_E_FLOOR);
  }
  printf("  full history (%s): %u numbers, %d steps not as predicted\n", x_in_seg2 ? "X next part" : "E1", (unsigned)top, wrong);
}
static void t_not_full(void) {
  JaView v;
  uint32_t steps, q;
  int down, up;
  char stop[25];
  fork_world(0);
  CHECK(open_other(&v, g_fork, &steps) == 0, "row4b: A opens");
  CHECK(jrn_drops_next(&s_j, 1) == 0 && jrn_drops_next(&s_j, 0) == 0, "row4b: a ring that is not full drops nothing");
  CHECK(jrnapp_branch_check(v.w, v.w, &q, &down, &up, stop) == 0, "row4b: and the check does not ask");
}

int main(void) {
  FILE* f = fopen(FIXTURE, "rb");
  if (!f || fread(file0, 1, sizeof file0, f) != sizeof file0) return 2;
  fclose(f);
  { static Gen3SaveInfo info; static uint8_t scr[G3_SECTOR_DATA_SIZE * 4]; if (!gen3_parse_into(file0, sizeof file0, &info, scr)) return 3; slot = info.slot; }
  t_exact();
  t_shapes();
  t_refusals();
  t_crossed(1);
  t_crossed(0);
  t_check_faults();
  t_guards();
  t_engine_guards();
  t_cut(0);
  t_cut(1);
  t_not_full();
  t_full(0);
  t_full(1);
  printf("%lu checks, %lu failed\n", (unsigned long)checks, (unsigned long)fails);
  return fails != 0;
}
