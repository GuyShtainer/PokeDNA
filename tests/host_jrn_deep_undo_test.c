/* B579: a deep undo in a full history keeps the redo. The clean-up of the oldest part waits while it holds the step the player
 * stands on or the step the card's .sav sits on, and runs when a new step finds no room. Real source/journal*.c, jrn_app.c (compiled
 * INTO this file so the test sees its statics), img_stage.c over the real FatFs on a RAM disk. Rows of docs/B579-lanes/plan.md
 * section 5 (a FAIL line starts with its row, "r1".."r14"):
 *   1. a deep undo into the oldest part, save, reopen: the redo is offered and reaches the newest state byte for byte;
 *   2. the same from the very start;
 *   3. re-apply at open, closed unsaved, reopened: offered again (the ring rolled once before; and from the very start);
 *   4. new edits after it are recorded and the drop then runs;
 *   5. a step too big for the last part is recorded, not lost;
 *   6. no room for a small step: the rest point runs the drop;
 *   7. a .sav changed by the game cleans up at open;   8. an ordinary full ring cleans up at open;
 *   9. the power goes off at every sector write of the edit that runs the waiting drop;
 *  10. undone to the very start and saved: the wait outlives the first new edit, a big step after it is recorded;
 *  11. never saved again: no drop was postponed, the .sav's part stays and the steps are offered after a power cut;
 *  12. no room for the undo's own marker, not saved: the redo stays;   13. one save allows one drop;
 *  14. more rest points after the save write nothing and drop nothing.
 * Mutants: tests/host_jrn_deep_undo_mutants_test.py.
 *
 *   cc -std=c11 -O1 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_deep_undo_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hjdu && /tmp/hjdu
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

static uint8_t file0[G3_SAVE_FILE_SIZE], sv[G3_SAVE_FILE_SIZE], sb2[G3_SECTOR_DATA_SIZE], pc[PCB];
static int slot;
static ImgRec RA;
static ImgFlags F;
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
  if (!sec_of(0)) return 0;
  memcpy(sb2, sec_of(0), sizeof sb2);
  if (!app_open() || jrnapp_prepare(&RA, sb2, false) != JRN_OK) return 0;
  read_pc();
  return 1;
}

/* ---- staging, as the app's funnel does it ---------------------------------------------------------------------------- */
static int stage_pc(const char* scope) {
  int ok;
  img_scope_open(&RA, scope);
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
  return stage_pc("Edit");
}

/* ---- the app's calls around an edit ----------------------------------------------------------------------------------- */
static int owed, g_roll;                                     /* g_roll: the ring already dropped part 1 before "deep" */
static uint8_t card[G3_SAVE_FILE_SIZE], imgDeep[G3_SAVE_FILE_SIZE], imgTip[G3_SAVE_FILE_SIZE];
static uint32_t g_deep, g_tip, offer_n, offer_av;
static JaHist rows[48];

static void rest(void) {                                     /* app_journal_rest */
  (void)jrnapp_flush_room(false);
  if (owed) { owed = 0; (void)jrnapp_prepare(&RA, sb2, false); }
}
static void save(void) { (void)jrnapp_flush(); memcpy(card, sv, sizeof card); jrnapp_mark_saved(); owed = 1; }   /* commit + app_journal_after_save */
static void boot(int accept) {                               /* a reopen of the card's .sav */
  char st[25];
  memcpy(sv, card, sizeof sv); app_open(); read_pc();
  offer_n = jrnapp_offer(&offer_av, st);
  if (offer_n && accept) (void)jrnapp_reapply();
  (void)jrnapp_prepare(&RA, sb2, false); read_pc();
}
static int nrows(void) { uint32_t op[4] = {0}; int more = 0, fl = 0; return jrnapp_history_tree(rows, 48, &more, &fl, op, 0); }
static int full_no_spare(uint16_t last) { return s_j.tail_seg == last && s_j.seg_last == last; }
static int parts(unsigned first, unsigned last) { return s_j.seg_first == first && s_j.seg_last == last; }

/* A History size of 2 (3 slots) filled until the last slot is the tail and at most `left` bytes of it are free; edits of 12 bytes,
 * saved every 20, stopped unsaved after the roll. "deep" = step `deep_at` (0 = the very start; with g_roll the 3rd step of part 2). */
static int fill(int deep_at, uint32_t left) {
  int i, in2 = 0;
  const uint16_t last = (uint16_t)(3 + g_roll);
  g_segs = 2; owed = 0; g_deep = 0;
  if (!world()) return 0;
  memcpy(imgDeep, sv, sizeof sv); memcpy(card, sv, sizeof card);
  for (i = 1; i < 40000; i++) {
    if (!stage_edit(12)) return 0;
    rest();
    if (g_roll && s_j.tail_seg == 2u) in2++;
    if (g_roll ? (in2 == 3 && !g_deep) : i == deep_at) { g_deep = jrnapp_cursor(); memcpy(imgDeep, sv, sizeof sv); }
    if (full_no_spare(last) && JRN_SEG_SIZE - s_j.tail_off <= left) break;
    if (!full_no_spare(last) && i % 20 == 0) { save(); rest(); }
  }
  g_tip = jrnapp_cursor(); memcpy(imgTip, sv, sizeof sv);
  return i < 40000;
}
static int deep(void) {                                      /* SELECT+L held, or a History jump */
  char s[25]; int mv, rc = jrnapp_jump(g_deep, s, &mv);
  read_pc();
  return rc == JRN_OK && !memcmp(sv, imgDeep, sizeof sv);
}
static int back(void) {                                      /* redo all the way */
  char s[25]; int mv, rc = jrnapp_jump(g_tip, s, &mv);
  read_pc();
  return rc == JRN_OK && !memcmp(sv, imgTip, sizeof sv);
}

/* ---- the rows --------------------------------------------------------------------------------------------------------- */
static void deep_save_reopen(const char* r, int at, uint32_t want) {
  CHECK(fill(at, 99999) && deep(), "%s setup", r);
  save(); rest();
  CHECK(nrows() > 0, "%s no rows in the same session", r);
  boot(0);
  CHECK(nrows() > 0, "%s no rows after reopen", r);
  CHECK(offer_n == want && offer_av == want, "%s offer %u/%u, want %u", r, offer_av, offer_n, want);
  CHECK(offer_n && back(), "%s redo all the way is not byte-equal", r);
}
static void reapply_unsaved(int at, int roll, uint32_t want) {
  g_roll = roll;
  CHECK(fill(at, 99999) && deep(), "r3 setup (from %d)", at);
  save(); rest();
  boot(1);
  CHECK(!memcmp(sv, imgTip, sizeof sv), "r3 (from %d) re-apply did not reach the newest state", at);
  boot(0);                                                   /* closed without saving: the .sav is still the deep one */
  CHECK(nrows() > 0 && offer_n == want, "r3 (from %d) offered %u again, want %u", at, offer_n, want);
  g_roll = 0;
}
static void edits_then_drop(void) {
  int i;
  CHECK(fill(3, 99999) && deep(), "r4 setup");
  save(); rest();
  CHECK(parts(1, 3), "r4 the drop did not wait: parts %u..%u", s_j.seg_first, s_j.seg_last);
  for (i = 0; i < 3; i++) { CHECK(stage_edit(12), "r4 stage"); rest(); save(); rest(); }
  CHECK(parts(2, 4) && !RA.lost, "r4 parts %u..%u lost %u, want 2..4", s_j.seg_first, s_j.seg_last, (unsigned)RA.lost);
  boot(0);
  CHECK(nrows() == 3, "r4 rows %d after reopen", nrows());
}
static void big_step(void) {
  static uint8_t was[G3_SAVE_FILE_SIZE];
  uint32_t c0; char s[25];
  CHECK(fill(3, 99999) && deep(), "r5 setup");
  save(); rest();
  c0 = jrnapp_cursor();
  CHECK(stage_edit(3000), "r5 stage"); rest();
  CHECK(!RA.lost && jrnapp_state(&RA) == JA_OK && jrnapp_cursor() != c0 && parts(2, 4),
        "r5 lost %u state %d parts %u..%u", (unsigned)RA.lost, jrnapp_state(&RA), s_j.seg_first, s_j.seg_last);
  memcpy(was, sv, sizeof was);
  CHECK(stage_edit(12), "r5 stage 2"); rest();
  CHECK(jrnapp_step(-1, s) == JRN_OK && !memcmp(was, sv, sizeof was), "r5 the next small edit does not undo");
}
static void no_room_small(void) {
  int i;
  CHECK(fill(3, 150) && deep(), "r6 setup");
  CHECK(JRN_SEG_SIZE - s_j.tail_off < 96u, "r6 setup: %u bytes still free", (unsigned)(JRN_SEG_SIZE - s_j.tail_off));
  save(); rest();
  boot(0);
  CHECK(parts(1, 3) && offer_n, "r6 reopened: parts %u..%u offer %u", s_j.seg_first, s_j.seg_last, offer_n);
  for (i = 0; i < 6; i++) {
    CHECK(stage_edit(12), "r6 stage"); rest();
    CHECK(!s_j.pend_n && !RA.lost, "r6 edit %d: pending %u lost %u", i + 1, s_j.pend_n, (unsigned)RA.lost);
  }
  CHECK(parts(2, 4), "r6 parts %u..%u", s_j.seg_first, s_j.seg_last);
}
static void changed_by_game(void) {
  uint8_t* q; uint16_t cs;
  CHECK(fill(3, 99999), "r7 setup");
  save();                                                    /* no rest point: the clean-up is still owed */
  CHECK(full_no_spare(3), "r7 setup: a spare already exists");
  memcpy(sv, card, sizeof sv);
  q = sec_of(7);
  CHECK(q != 0, "r7 section");
  if (!q) return;
  q[100] ^= 0x5A; cs = gen3_checksum(q, G3_SECTOR_DATA_SIZE);
  q[G3_OFF_CHECKSUM] = (uint8_t)cs; q[G3_OFF_CHECKSUM + 1] = (uint8_t)(cs >> 8);
  memcpy(card, sv, sizeof card);
  boot(0);
  CHECK(parts(2, 4), "r7 parts %u..%u at open, want 2..4", s_j.seg_first, s_j.seg_last);
}
static void ordinary_full(void) {
  CHECK(fill(3, 99999), "r8 setup");
  save();
  boot(0);
  CHECK(parts(2, 4), "r8 parts %u..%u at open, want 2..4", s_j.seg_first, s_j.seg_last);
}

/* Row 9. After cut `k` the card is reopened: the history is at the deep step (the old place), or offers exactly the new edit, or is
 * empty. Then a new edit must be recorded and undo. Returns 1 kept, 2 new edit offered, 3 empty, 0 wrong. */
static int one_cut(long k) {
  static uint8_t imgNew[G3_SAVE_FILE_SIZE], was[G3_SAVE_FILE_SIZE];
  int got = 0, state; uint32_t lost0; char s[25];
  rd_restore(); card_remount(); boot(0);
  rd_cut_sectors = k; rd_cut_torn = (int)(k % 3) * 200;
  (void)stage_edit(12); memcpy(imgNew, sv, sizeof sv); rest();
  rd_cut_sectors = -1; rd_cut_torn = 0; rd_cut_fired = 0;
  card_remount(); boot(0);
  state = jrnapp_state(&RA);
  if (s_j.cursor == g_deep && offer_n && back()) got = 1;
  else if (offer_n == 1u && s_j.tip > g_tip) {
    int rc = jrnapp_reapply(); read_pc();
    if (!rc && !memcmp(sv, imgNew, sizeof sv)) got = 2;
  } else if (!s_j.cursor && !offer_n) got = 3;
  lost0 = RA.lost;
  (void)stage_edit(12); rest();
  memcpy(was, sv, sizeof was);
  (void)stage_edit(12); rest();
  if (state != JA_OK || RA.lost != lost0 || jrnapp_step(-1, s) != JRN_OK || memcmp(was, sv, sizeof was)) got = 0;
  read_pc();
  return got;
}
static void power_cuts(void) {
  long k, n; unsigned long w0; int seen[4] = {0, 0, 0, 0};
  CHECK(fill(3, 150) && deep(), "r9 setup");
  save(); rest();
  rd_snapshot();
  rd_restore(); card_remount(); boot(0);
  w0 = rd_writes; (void)stage_edit(12); rest(); n = (long)(rd_writes - w0);
  CHECK(n > 100 && parts(2, 4), "r9 setup: %ld sector writes, parts %u..%u: the drop is not inside this edit", n, s_j.seg_first, s_j.seg_last);
  for (k = 0; k <= n; k++) {
    int got = one_cut(k);
    CHECK(got != 0, "r9 cut %ld of %ld", k, n);
    seen[got]++;
  }
  CHECK(seen[1] > 0 && seen[2] > 0, "r9 kept %d offered %d empty %d", seen[1], seen[2], seen[3]);
  printf("  r9: %ld sector writes: place kept at %d cuts, empty at %d, new edit offered at %d\n", n, seen[1], seen[3], seen[2]);
}

/* ---- only the drop a save or an open postponed may run inside an edit --------------------------------------------------- */
static unsigned room(void) { return (unsigned)(JRN_SEG_SIZE - s_j.tail_off); }
/* The wait must outlive the edit that moves the cursor off the very start (nothing on the card names that place in this session). */
static void start_then_big(void) {
  CHECK(fill(0, 99999) && deep(), "r10 setup");
  save(); rest();
  CHECK(parts(1, 3), "r10 the drop did not wait: parts %u..%u", s_j.seg_first, s_j.seg_last);
  CHECK(stage_edit(12) && stage_edit(3000), "r10 stage"); rest();
  CHECK(!RA.lost && parts(2, 4), "r10 lost %u parts %u..%u", (unsigned)RA.lost, s_j.seg_first, s_j.seg_last);
}
/* A long session that is never saved: nothing was postponed, so the .sav's own part stays and a power cut still offers the steps. */
static void never_saved(void) {
  char s[25]; int i, mv;
  g_segs = 2; owed = 0;
  CHECK(world(), "r11 setup"); memcpy(card, sv, sizeof card);
  for (i = 1; i < 40000 && !(s_j.seg_last == 3u && s_j.tail_seg == 2u); i++) { (void)stage_edit(12); rest(); if (i % 20 == 0) { save(); rest(); } }
  CHECK(jrnapp_jump(3, s, &mv) == JRN_OK, "r11 undo"); read_pc();
  save(); rest();
  for (i = 0; i < 9000 && !RA.lost && parts(1, 3); i++) { (void)stage_edit(12); rest(); }
  CHECK(RA.lost && parts(1, 3), "r11 parts %u..%u lost %u after %d unsaved edits", s_j.seg_first, s_j.seg_last, (unsigned)RA.lost, i);
  boot(0);
  CHECK(offer_n > 500u, "r11 offered %u", offer_n);
}
/* No room even for the undo's own marker, nothing saved: the redo stays. */
static void marker_no_room(void) {
  unsigned a, c;
  CHECK(fill(3, 400), "r12 setup");
  a = room(); (void)stage_edit(12); rest(); c = a - room();
  while (room() >= 56u && !RA.lost) { (void)stage_edit(room() < 2u * c ? 12u + (room() - c) / 2u - 4u : 12u); rest(); }   /* the old and the new bytes are both kept */
  CHECK(!RA.lost && room() < 56u, "r12 setup: %u bytes free, lost %u", room(), (unsigned)RA.lost);
  g_tip = jrnapp_cursor(); memcpy(imgTip, sv, sizeof sv);
  CHECK(deep(), "r12 undo"); rest(); rest();
  CHECK(parts(1, 3) && back(), "r12 the redo went without a save: parts %u..%u", s_j.seg_first, s_j.seg_last);
}
/* One save postpones one drop: after it ran, a session that never saves again stops recording as before, it does not eat the next part. */
static void one_drop(void) {
  int i;
  CHECK(fill(3, 99999) && deep(), "r13 setup");
  save(); rest();
  for (i = 0; i < 9000 && !RA.lost && s_j.seg_first < 3u; i++) { (void)stage_edit(12); rest(); }
  CHECK(RA.lost && parts(2, 4), "r13 parts %u..%u lost %u after %d edits", s_j.seg_first, s_j.seg_last, (unsigned)RA.lost, i);
}

/* Coming home again and again after the save changes nothing: the drop waits for a step, not for a rest point. */
static void more_rests(void) {
  unsigned long w0; int i;
  CHECK(fill(3, 99999) && deep(), "r14 setup");
  save(); rest(); w0 = rd_writes;
  for (i = 0; i < 5; i++) rest();
  CHECK(rd_writes == w0 && parts(1, 3) && back(), "r14 parts %u..%u, %lu sector writes at idle rest points", s_j.seg_first, s_j.seg_last, rd_writes - w0);
}

int main(void) {
  static Gen3SaveInfo info;
  static uint8_t scr[G3_SECTOR_DATA_SIZE * 4];
  FILE* f = fopen(FIXTURE, "rb");
  if (!f) { printf("SKIP: no %s\n", FIXTURE); return 0; }
  if (fread(file0, 1, sizeof file0, f) != sizeof file0) { fclose(f); printf("FAIL: short fixture\n"); return 1; }
  fclose(f);
  if (!gen3_parse_into(file0, sizeof file0, &info, scr)) { printf("FAIL: fixture does not parse\n"); return 1; }
  slot = info.slot;
  deep_save_reopen("r1", 3, 1380u);
  deep_save_reopen("r2", 0, 1383u);
  reapply_unsaved(3, 1, 1380u);
  reapply_unsaved(0, 0, 1383u);
  edits_then_drop();
  big_step();
  no_room_small();
  changed_by_game();
  ordinary_full();
  power_cuts();
  start_then_big();
  never_saved();
  marker_no_room();
  one_drop();
  more_rests();
  printf("host_jrn_deep_undo_test: %lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
