/* B487 (P470-JRNFIX part 1): a History redo (jrnapp_jump toward the tip, jrnapp_reapply) reads the card LINEARLY in the number of
 * steps, and does exactly what N plain jrnapp_step(+1) presses do. Real source/journal*.c, jrn_app.c (compiled INTO this file so the
 * test sees its statics), img_stage.c over the real FatFs on a RAM disk.
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_redo_reads_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hjrr && /tmp/hjrr <saves...>
 *
 * Pins: (1) reads(N) <= L * (D + 2N + 8) (the jump: 2D, it measures its budget with a D-walk first) for a redo jump of N = 11, 22, 44, 88 and for jrnapp_reapply over 44 and 88 (L = the largest
 * read count of ONE jrn_find; D = the tip's depth above the cursor); (2) equivalence against the plain jrnapp_step(+1) loop (the jump)
 * and the old per-record jrn_redo loop (re-apply): image bytes, cursor, tip, moved, stop, rc. Arms: plain, FULL (the engine says
 * JRN_E_FULL at every 3rd redo call), TORN (a read fault armed inside ONE chained redo, swept over every read of it), a crossed record
 * mid-path, a target off the tip's branch. */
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

/* ---- the engine seen through two knobs: a simulated JRN_E_FULL every g_press-th redo call, and a read fault armed inside the
 * redo call that starts with the cursor on g_arm_cur (k reads let through, then every read fails). Both the new walker and the old
 * loops go through these, so both see the SAME trouble at the SAME logical step. ---- */
static int g_press, g_pcnt;
static uint32_t g_arm_cur;
static long g_arm_k = -1;
static unsigned long g_arm_span;                             /* the reads the armed call used (set when it ran) */
static unsigned long g_arm_r0;
static int tst_pre(Jrn* j) {
  if (g_press && ++g_pcnt % g_press == 0) { j->flush_wanted = 1; return 1; }
  if (g_arm_k >= 0 && jrn_cursor(j) == g_arm_cur) { rd_fail_reads_after = g_arm_k; g_arm_r0 = rd_reads; }
  return 0;
}
static void tst_post(Jrn* j, uint32_t cur_before) {
  if (g_arm_k >= 0 && cur_before == g_arm_cur) g_arm_span = rd_reads - g_arm_r0;
  rd_fail_reads_after = -1;
  (void)j;
}
static int tst_redo(Jrn* j, const JrnImage* img, JrnRec* out) {
  int rc;
  uint32_t c0 = jrn_cursor(j);
  if (tst_pre(j)) return JRN_E_FULL;
  rc = (jrn_redo)(j, img, out);
  tst_post(j, c0);
  return rc;
}
static int tst_redo_child(Jrn* j, const JrnImage* img, uint32_t child, JrnRec* out) {
  int rc;
  uint32_t c0 = jrn_cursor(j);
  if (tst_pre(j)) return JRN_E_FULL;
  rc = (jrn_redo_child)(j, img, child, out);
  tst_post(j, c0);
  return rc;
}
#define jrn_redo tst_redo
#define jrn_redo_child tst_redo_child
#include "jrn_app.c"                                         /* the real app half, with its statics in reach */

#define PCB G3_PC_BYTES
static const char* safe(const char* n) {
  static char b[4][32];
  static int k;
  char* o = b[k++ & 3];
  int i;
  for (i = 0; i < 31 && n && n[i]; i++) o[i] = (n[i] >= 0x20 && n[i] < 0x7F) ? n[i] : '?';
  o[i] = 0;
  return o;
}

static uint8_t sv[G3_SAVE_FILE_SIZE], orig[G3_SAVE_FILE_SIZE], pre_sv[G3_SAVE_FILE_SIZE];
static uint8_t pc[PCB];
static int slot;
typedef struct { uint8_t* save; int slot; } Acc;
static Acc acc;
static uint8_t* sec_of(int region) {
  int s = gen3_find_section(acc.save, acc.slot, region);
  return s < 0 ? 0 : acc.save + (uint32_t)acc.slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}
static int sset(void* c, uint8_t region, uint16_t off, const uint8_t* src, uint16_t n) {
  uint8_t* s = sec_of(region);
  uint16_t cs;
  (void)c;
  if (!s || (uint32_t)off + n > G3_SECTOR_DATA_SIZE) return -1;
  memcpy(s + off, src, n);
  cs = gen3_checksum(s, G3_SECTOR_DATA_SIZE);
  s[G3_OFF_CHECKSUM] = (uint8_t)cs; s[G3_OFF_CHECKSUM + 1] = (uint8_t)(cs >> 8);
  return 0;
}
static int read_pc(uint8_t* dst) {
  int id;
  for (id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    const uint8_t* s = sec_of(id);
    if (!s) return 0;
    memcpy(dst + (uint32_t)(id - G3_SID_PKMN_STORAGE_START) * G3_SECTOR_DATA_SIZE, s, G3_SECTOR_DATA_SIZE);
  }
  return 1;
}
static void poke(uint32_t off, uint32_t n, uint8_t x) {
  uint32_t i;
  for (i = 0; i < n; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ x ^ (uint8_t)i);
}

static ImgRec RA;
static ImgFlags F;
static uint8_t app_file[G3_SAVE_FILE_SIZE];
static uint8_t sb2[G3_SECTOR_DATA_SIZE];
static int app_world_empty(const uint8_t* file) {            /* a fresh card + the save with an EMPTY mon area, a journal opened and prepared */
  static uint8_t z[G3_SECTOR_DATA_SIZE];
  if (file != app_file) memcpy(app_file, file, G3_SAVE_FILE_SIZE);
  memcpy(sv, app_file, G3_SAVE_FILE_SIZE);
  acc.save = sv; acc.slot = slot;
  sset(0, 5, 0, z, sizeof z); sset(0, 6, 0, z, sizeof z);
  memcpy(orig, sv, G3_SAVE_FILE_SIZE);
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  if (!sec_of(0)) return 0;
  memcpy(sb2, sec_of(0), sizeof sb2);
  if (jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/t.sav") != JA_OK) return 0;
  if (jrnapp_prepare(&RA, sb2, false) != JRN_OK) return 0;
  return read_pc(pc);
}
static int app_reopen(void) { return jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/t.sav") == JA_OK; }
static int stage_at(uint32_t off) {
  poke(off, 6, 0x11);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
}
static int stage_chain(void) {                               /* ~1000 changed bytes over regions 5 and 6: recorded as a CHAIN of records */
  poke(3500, 1000, 0x5A);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
}

#define MAXS 100
static uint32_t g_seq[MAXS + 1];                             /* g_seq[i] = the cursor after the i-th recorded step (g_seq[0] = 0) */

/* n recorded + flushed steps; step `chain_at` is a chain, step `cross_at` follows a crossed epoch (0 = none); then undone to the root. */
static int build(unsigned n, unsigned chain_at, unsigned cross_at, int undo) {
  unsigned i;
  char nm[25];
  g_seq[0] = 0;
  for (i = 1; i <= n; i++) {
    int ok;
    if (cross_at == i) img_rec_cross(&RA);
    ok = (chain_at == i) ? stage_chain() : stage_at(300u + 40u * i);
    if (!ok || jrnapp_flush() != JRN_OK) { printf("FAIL: build step %u\n", i); fails++; return 0; }
    g_seq[i] = jrnapp_cursor();
  }
  if (!undo) {                                               /* the power cut: the card keeps the original image, the journal keeps its steps */
    memcpy(sv, orig, sizeof sv);
    return jrnapp_flush() == JRN_OK && app_reopen() && jrnapp_cursor() == 0;
  }
  for (i = 0; i < n; i++) {
    if (jrnapp_step(-1, nm) != JRN_OK) { printf("FAIL: build undo %u\n", i); fails++; return 0; }
  }
  return jrnapp_flush() == JRN_OK && jrnapp_cursor() == 0;
}

/* ---- the read bound ---- */
static unsigned long g_L;
static void measure_L(unsigned n) {
  unsigned i;
  JrnRec rec;
  g_L = 0;
  for (i = 1; i <= n; i++) {
    unsigned long r0 = rd_reads, d;
    int rc = jrn_find(&s_j, g_seq[i], &rec);
    d = rd_reads - r0;
    CHECK(rc == 0, "L: find %u", i);
    if (d > g_L) g_L = d;
  }
}
static void from_snapshot(void) { rd_restore(); memcpy(sv, pre_sv, sizeof sv); card_remount(); g_pcnt = 0; CHECK(app_reopen(), "reopen"); }

static void t_read_bound(const uint8_t* file) {
  static const unsigned Ns[4] = { 11, 22, 44, 88 };
  unsigned k;
  unsigned long r0, R, bound;
  int moved = 0, rc;
  char stop[25];
  CHECK(app_world_empty(file) && build(88, 0, 0, 1), "bound: build 88 steps, undo to the root");
  memcpy(pre_sv, sv, sizeof sv);
  rd_snapshot();
  measure_L(88);
  CHECK(g_L > 0 && g_L < 40, "bound: L (the largest read count of one jrn_find) is %lu", g_L);
  for (k = 0; k < 4; k++) {
    unsigned N = Ns[k];
    from_snapshot();
    r0 = rd_reads;
    rc = jrnapp_jump(g_seq[N], stop, &moved);
    R = rd_reads - r0;
    bound = g_L * (2u * 88u + 2u * N + 8u);                    /* the jump's budget (jrn_redo_info) is one more D-pass before the walk's own */
    printf("  jump  N=%2u D=88: %lu reads (bound %lu, L %lu)\n", N, R, bound, g_L);
    CHECK(rc == 0 && moved == (int)N && jrnapp_cursor() == g_seq[N], "bound: the jump lands (rc %d moved %d)", rc, moved);
    CHECK(R <= bound, "bound: redo jump of N=%u reads %lu sectors > L*(2D+2N+8) = %lu (not linear in N)", N, R, bound);
  }
  for (k = 2; k < 4; k++) {                                  /* re-apply over an offer of 44 and of 88 */
    unsigned N = Ns[k];
    CHECK(app_world_empty(file) && build(N, 0, 0, 1), "bound: build %u for the re-apply", N);
    memcpy(pre_sv, sv, sizeof sv);
    rd_snapshot();
    from_snapshot();
    r0 = rd_reads;
    rc = jrnapp_reapply();
    R = rd_reads - r0;
    bound = g_L * (N + 2u * N + 8u);
    printf("  reapply N=%2u D=%2u: %lu reads (bound %lu)\n", N, N, R, bound);
    CHECK(rc == (int)N && jrnapp_cursor() == g_seq[N], "bound: the re-apply lands (rc %d)", rc);
    CHECK(R <= bound, "bound: re-apply over %u reads %lu sectors > L*(D+2N+8) = %lu (not linear in N)", N, R, bound);
  }
}

/* ---- the engine door: a child that is not directly above the cursor is refused, nothing touched ---- */
static void t_wrong_child(const uint8_t* file) {
  JrnRec rec;
  uint32_t cur, tip;
  int rc;
  CHECK(app_world_empty(file) && build(10, 0, 0, 1), "child: build");
  cur = jrnapp_cursor(); tip = jrnapp_tip();
  memcpy(pre_sv, sv, sizeof sv);
  rc = jrn_redo_child(&s_j, &s_r->img, g_seq[3], &rec);        /* two above the cursor (0): its parent is step 2, not the cursor */
  CHECK(rc == JRN_E_STATE, "child: a grandchild is refused with JRN_E_STATE, got %d", rc);
  rc = jrn_redo_child(&s_j, &s_r->img, g_seq[10], &rec);
  CHECK(rc == JRN_E_STATE, "child: the tip is refused with JRN_E_STATE, got %d", rc);
  CHECK(memcmp(sv, pre_sv, sizeof sv) == 0 && jrnapp_cursor() == cur && jrnapp_tip() == tip, "child: a refused child touches nothing");
  rc = jrn_redo_child(&s_j, &s_r->img, g_seq[1], &rec);
  CHECK(rc == JRN_OK && jrnapp_cursor() == g_seq[1] && rec.seq == g_seq[1], "child: the true child applies (rc %d)", rc);
}

/* ---- equivalence ---- */
typedef struct { int rc, moved; uint32_t cur, tip; char stop[25]; uint8_t* img; unsigned long hash; } Res;
static uint8_t img_new[G3_SAVE_FILE_SIZE], img_ref[G3_SAVE_FILE_SIZE];

/* THE OLD LOOPS, kept here as the reference: the jump's redo through plain jrnapp_step(+1), and re-apply's per-record jrn_redo. */
static int ref_jump(uint32_t target, char stop[25], int* moved) {
  uint32_t hops;
  int rc = 0, n = 0;
  stop[0] = 0;
  for (hops = 0; hops < 4096u && jrn_cursor(&s_j) != target; hops++) {
    char nm[25];
    rc = jrnapp_step(1, nm);
    if (rc != JRN_OK) break;
    n++;
    if (strcmp(nm, "partial step") == 0) { rc = JRN_E_TORN; break; }
  }
  *moved = n;
  if (rc == JRN_E_CROSSED) {
    uint32_t av = 0, tot = 0;
    JrnRec st;
    memset(&st, 0, sizeof st);
    if (jrn_redo_info(&s_j, &av, &tot, &st) == 1) { memcpy(stop, st.name, 24); stop[24] = 0; }
  }
  if (rc == JRN_OK && jrn_cursor(&s_j) != target) rc = JRN_E_NOTHING;
  return rc;
}
static int ref_reapply(void) {
  uint32_t av = 0, total = 0, i, cut = 0;
  int rc, n = 0, retried = 0;
  rc = jrn_redo_info(&s_j, &av, &total, 0);
  if (rc < 0) return rc;
  const int alone = av == total;
  if (ja_cut_tail(av, total, &cut) != 0) return JRN_E_IO;
  av -= cut;
  for (i = 0; i < av; i++) {
    rc = jrn_redo(&s_j, &s_r->img, 0);
    if (rc == JRN_E_FULL && !retried) { retried = 1; (void)jrnapp_flush(); rc = jrn_redo(&s_j, &s_r->img, 0); }
    if (rc == JRN_E_TORN) { img_rec_cross(s_r); return JRN_E_TORN; }
    if (rc != JRN_OK) break;
    n++;
  }
  if (cut && alone && (uint32_t)n == av) jrnapp_decline();
  return (n == 0 && rc < 0) ? rc : n;
}

static void snap(Res* r, uint8_t* buf) {
  r->cur = jrnapp_cursor(); r->tip = jrnapp_tip();
  memcpy(buf, sv, sizeof sv); r->img = buf;
}
static void run_jump(Res* r, uint8_t* buf, int ref, uint32_t target) {
  r->moved = -1; r->stop[0] = 0;
  r->rc = ref ? ref_jump(target, r->stop, &r->moved) : jrnapp_jump(target, r->stop, &r->moved);
  snap(r, buf);
}
static void run_reapply(Res* r, uint8_t* buf, int ref) {
  r->moved = -1; r->stop[0] = 0;
  r->rc = ref ? ref_reapply() : jrnapp_reapply();
  r->moved = r->rc;
  snap(r, buf);
}
static int same(const Res* a, const Res* b) {
  return a->rc == b->rc && a->moved == b->moved && a->cur == b->cur && a->tip == b->tip && strcmp(a->stop, b->stop) == 0 && memcmp(a->img, b->img, sizeof sv) == 0;
}
static void show(const char* what, const Res* a, const Res* b) {
  printf("  %s: new rc %d moved %d cur %u tip %u stop '%s' | ref rc %d moved %d cur %u tip %u stop '%s' | image %s\n", what, a->rc, a->moved,
         (unsigned)a->cur, (unsigned)a->tip, safe(a->stop), b->rc, b->moved, (unsigned)b->cur, (unsigned)b->tip, safe(b->stop),
         memcmp(a->img, b->img, sizeof sv) ? "DIFFERS" : "same");
}

/* One arm: from the snapshot run the new code, then the reference, and compare. `caller` 0 = jump, 1 = re-apply. */
static int arm(const char* what, int caller, uint32_t target, int press, uint32_t arm_cur, long arm_k) {
  Res a, b;
  int ok;
  g_press = press; g_arm_cur = arm_cur; g_arm_k = arm_k;
  from_snapshot();
  if (caller == 0) run_jump(&a, img_new, 0, target); else run_reapply(&a, img_new, 0);
  from_snapshot();
  if (caller == 0) run_jump(&b, img_ref, 1, target); else run_reapply(&b, img_ref, 1);
  g_press = 0; g_arm_k = -1; rd_fail_reads_after = -1;
  ok = same(&a, &b);
  CHECK(ok, "equivalence (%s, %s): the new walk differs from the plain loop", caller ? "re-apply" : "jump", what);
  if (!ok) show(what, &a, &b);
  return a.rc == JRN_E_TORN ? 2 : ok;
}

typedef struct { int rc, moved; uint32_t cur, tip, h, ep; char stop[25]; } Tup;
typedef struct { Tup t[512]; unsigned n; } TupSet;
static uint32_t fnv(const uint8_t* p, size_t n) { uint32_t h = 2166136261u; while (n--) h = (h ^ *p++) * 16777619u; return h; }
static int tup_eq(const Tup* a, const Tup* b) { return a->rc == b->rc && a->moved == b->moved && a->cur == b->cur && a->tip == b->tip && a->h == b->h && a->ep == b->ep && strcmp(a->stop, b->stop) == 0; }
static int tup_has(const TupSet* s, const Tup* t) { unsigned i; for (i = 0; i < s->n; i++) if (tup_eq(&s->t[i], t)) return 1; return 0; }
static void tup_add(TupSet* s, const Tup* t) { if (!tup_has(s, t) && s->n < 512) s->t[s->n++] = *t; }
static uint32_t g_e0;
static void tup_run(int caller, int ref, uint32_t arm_cur, long k, Tup* t) {
  Res r;
  g_press = 0; g_arm_cur = arm_cur; g_arm_k = k;
  from_snapshot(); g_e0 = RA.epoch;
  if (caller == 0) run_jump(&r, img_new, ref, g_seq[30]); else run_reapply(&r, img_new, ref);
  g_arm_k = -1; rd_fail_reads_after = -1;
  memset(t, 0, sizeof *t);
  t->rc = r.rc; t->moved = r.moved; t->cur = r.cur; t->tip = r.tip; t->h = fnv(r.img, sizeof sv); memcpy(t->stop, r.stop, 25);
  t->ep = RA.epoch - g_e0;                                  /* review F3: the crossing (img_rec_cross) bumps the epoch; TORN and OK must cross alike */
}

static void t_equivalence(const uint8_t* file) {
  unsigned c;
  long k;
  unsigned torn_pts = 0, sweep = 0;
  unsigned long Rn;
  for (c = 0; c < 2; c++) {
    const char* nm = c ? "re-apply" : "jump";
    uint32_t tgt;
    /* plain: 44 steps, the jump targets the tip, then a mid target, then an in-between target */
    CHECK(app_world_empty(file) && build(44, 0, 0, 1), "eq: build plain"); memcpy(pre_sv, sv, sizeof sv); rd_snapshot();
    arm("plain, to the tip", c, g_seq[44], 0, 0, -1);
    if (!c) { arm("plain, mid target", c, g_seq[17], 0, 0, -1); arm("plain, one step", c, g_seq[1], 0, 0, -1); arm("plain, target 0 (no-op direction)", c, g_seq[0], 0, 0, -1); }
    /* FULL: the engine says JRN_E_FULL at every 3rd redo call */
    arm("FULL every 3rd call", c, g_seq[44], 3, 0, -1);
    arm("FULL every 2nd call", c, g_seq[44], 2, 0, -1);
    arm("FULL every 7th call", c, g_seq[30], 7, 0, -1);
    /* a crossed record mid-path (step 25 follows a crossed epoch): the redo stops BEFORE it and names it */
    CHECK(app_world_empty(file) && build(44, 0, 25, 0), "eq: build crossed"); memcpy(pre_sv, sv, sizeof sv); rd_snapshot();
    arm("crossed mid-path", c, g_seq[44], 0, 0, -1);
    arm("crossed mid-path + FULL", c, g_seq[44], 3, 0, -1);
    arm("target below the crossed record", c, g_seq[20], 0, 0, -1);
    /* a target off the tip's branch: 30 steps, undo 10 (cursor 20), a new branch of 6 steps, undo it, then jump to an old-branch seq */
    {
      unsigned i;
      char nmb[25];
      CHECK(app_world_empty(file) && build(30, 0, 0, 1), "eq: build branch");
      for (i = 0; i < 20; i++) CHECK(jrnapp_step(1, nmb) == JRN_OK, "branch: redo to 20");
      CHECK(jrnapp_flush() == JRN_OK, "branch flush");
      for (i = 0; i < 6; i++) CHECK(stage_at(2000u + 40u * i) && jrnapp_flush() == JRN_OK, "branch: new step %u", i);
      tgt = g_seq[27];
      for (i = 0; i < 6; i++) CHECK(jrnapp_step(-1, nmb) == JRN_OK, "branch: undo the new steps");
      CHECK(jrnapp_flush() == JRN_OK && jrnapp_cursor() == g_seq[20], "branch: cursor back on 20");
      memcpy(pre_sv, sv, sizeof sv); rd_snapshot();
      arm("a target off the tip's branch", c, tgt, 0, 0, -1);
      arm("a target off the tip's branch + FULL", c, tgt, 3, 0, -1);
    }
    /* TORN: step 20 of 30 is a chain; a read fault is armed INSIDE its redo (cursor on step 19), swept over every read of it */
    CHECK(app_world_empty(file) && build(30, 20, 0, 1), "eq: build torn"); memcpy(pre_sv, sv, sizeof sv); rd_snapshot();
    Rn = 0;
    {
      int rf;
      for (rf = 0; rf < 2; rf++) {                           /* the reads the armed call spends, in the new walk and in the old loop (which scans from the tip first): sweep the larger */
        Res h;
        g_press = 0; g_arm_cur = g_seq[19]; g_arm_k = 1L << 30; g_arm_span = 0; from_snapshot();
        if (c == 0) run_jump(&h, img_new, rf, g_seq[30]); else run_reapply(&h, img_new, rf);
        CHECK(h.rc == (c ? 30 : 0) && h.moved == 30, "torn: the healthy %s run (rc %d moved %d)", rf ? "old" : "new", h.rc, h.moved);
        CHECK(g_arm_span > 0, "torn: the armed chain step ran (span %lu)", g_arm_span);
        if (g_arm_span > Rn) Rn = g_arm_span;
        g_arm_k = -1;
      }
    }
    /* The fault lands at the same READ INDEX in both runs, but the old redo spends its first reads scanning from the tip and the new
     * one does not, so the same k is a different moment. The comparison is therefore of the OUTCOME SETS over the whole sweep: every
     * distinct (rc, moved, cursor, tip, stop, image bytes) the old loop can end in is one the new walk ends in, and the reverse. */
    {
      TupSet na, nb;
      unsigned x, miss_a = 0, miss_b = 0;
      memset(&na, 0, sizeof na); memset(&nb, 0, sizeof nb);
      for (k = 0; k <= (long)Rn; k++) {
        Tup t;
        tup_run(c, 0, g_seq[19], k, &t); tup_add(&na, &t); if (t.rc == JRN_E_TORN) torn_pts++;
        tup_run(c, 1, g_seq[19], k, &t); tup_add(&nb, &t);
      }
      for (x = 0; x < na.n; x++) if (!tup_has(&nb, &na.t[x])) { miss_a++; printf("  %s: NEW-only outcome rc %d moved %d cur %u\n", nm, na.t[x].rc, na.t[x].moved, (unsigned)na.t[x].cur); }
      for (x = 0; x < nb.n; x++) if (!tup_has(&na, &nb.t[x])) { miss_b++; printf("  %s: OLD-only outcome rc %d moved %d cur %u\n", nm, nb.t[x].rc, nb.t[x].moved, (unsigned)nb.t[x].cur); }
      printf("  %s: TORN sweep over %lu reads: %u points TORN, %u distinct outcomes new / %u old\n", nm, Rn, torn_pts, na.n, nb.n);
      CHECK(miss_a == 0 && miss_b == 0, "equivalence (%s, TORN sweep): the outcome sets differ (%u new-only, %u old-only)", nm, miss_a, miss_b);
      CHECK(torn_pts > 0, "torn: the sweep reaches the TORN path (%s)", nm);
      g_arm_k = -1; rd_fail_reads_after = -1;
    }
    torn_pts = 0;
  }
  (void)sweep;
}

int main(int argc, char** argv) {
  int a;
  static uint8_t file[G3_SAVE_FILE_SIZE];
  setvbuf(stdout, 0, _IONBF, 0);
  for (a = 1; a < argc; a++) {
    FILE* fp = fopen(argv[a], "rb");
    Gen3SaveInfo info;
    static uint8_t scratch[G3_SECTOR_DATA_SIZE * 4];
    if (!fp) continue;
    if (fread(file, 1, sizeof file, fp) != sizeof file) { fclose(fp); continue; }
    fclose(fp);
    if (!gen3_parse_into(file, sizeof file, &info, scratch)) continue;
    slot = info.slot;
    printf("== %s (slot %d)\n", argv[a], slot);
    t_read_bound(file);
    t_wrong_child(file);
    t_equivalence(file);
    break;                                                    /* one save is enough: the journal logic does not read the mons */
  }
  CHECK(checks > 0, "at least one save ran");
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
