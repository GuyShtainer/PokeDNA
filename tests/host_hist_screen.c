// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Guy Shtainer
/* B578: the History screen run on pressed keys. Built and run by host_hist_screen_test.py: the REAL source/pdna_hist.c (included below),
 * the REAL app_history_jump / app_history_branch / app_undo_redo cut out of source/pdna_main.c (app_cut.inc) and the real journal on a
 * RAM card with the Emerald fixture. Drawing is recorded, not shown. The screen runs on its own thread; each case below presses one key,
 * then reads what the screen drew and where the save and the journal stand. A step is found by its name (every step gets a unique one). */
#include <pthread.h>
#include <stdbool.h>
#define g_img harness_img
#include "jrn_harness.h"
#undef g_img
#include "gen3_save.h"
#include "gen3_box.h"
#include "img_stage.h"
#include "jrn_app.h"
#include "savefile.h"
#include "journal_int.h"
#include "pdna_layout.h"
#include "tonc.h"
void log_line(const char* f, ...) { (void)f; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}
#include "jrn_app.c"

#define PATH_A "/PokeDNA/t.sav"
#define MX 20000
static uint8_t file0[G3_SAVE_FILE_SIZE], sv[G3_SAVE_FILE_SIZE], card[G3_SAVE_FILE_SIZE], sb2[G3_SECTOR_DATA_SIZE], pc[G3_PC_BYTES];
static int slot;
static ImgRec g_rec;
static ImgFlags g_img;
static uint8_t g_segs;
static uint32_t g_ctr;
static int g_item_held;
static unsigned g_big = 12;
static char nm_of[MX][25];                      /* the name of the step at each number */

/* ---- the screen's recorded drawing ---- */
enum { UI_BG, UI_TEXT, UI_DIM, UI_WARN, UI_OK, UI_TITLE, UI_SEL, UI_SELTEXT, UI_BORDER };
#define UI_SCR_W 240
#define UI_SCR_H 160
typedef struct { int x, y; char s[48]; } Txt;
static Txt tx[128];
static int ntx, sel_y;
static void put(int x, int y, const char* s) { if (ntx < 128) { tx[ntx].x = x; tx[ntx].y = y; snprintf(tx[ntx].s, sizeof tx[0].s, "%s", s); ntx++; } }
static void ui_text(int x, int y, int c, const char* s) { (void)c; CHECK(x + 8 * (int)strlen(s) <= UI_SCR_W, "text too wide: '%s'", s); put(x, y, s); }
static void ui_ptext(int x, int y, int c, const char* s) { (void)c; put(x, y, s); }
static void ui_ptext_fit(int x, int y, int w, int c, const char* s) { (void)w; (void)c; put(x, y, s); }
static void ui_ptext_right(int x, int y, int c, const char* s) { (void)c; put(x, y, s); }
static void ui_clear(void) { ntx = 0; sel_y = -1; }
static void ui_hline(int a, int b, int c, int d) { (void)a; (void)b; (void)c; (void)d; }
static void ui_panel(int x, int y, int w, int h, int fill, int border) { (void)x; (void)w; (void)h; (void)border; if (fill == UI_SEL) sel_y = y + 1; }
static void ui_fill_rect(int a, int b, int c, int d, int e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
static char saidt[64], said1[64];
static int nsaid, nask, answer = 1;
static char asked_t[64], asked_l[64];
static void msg_wait(const char* t, int c, const char* a, const char* b) { (void)c; (void)b; nsaid++; snprintf(saidt, sizeof saidt, "%s", t); snprintf(said1, sizeof said1, "%s", a ? a : ""); }
static bool app_confirm(const char* t, const char* l) { nask++; snprintf(asked_t, sizeof asked_t, "%s", t); snprintf(asked_l, sizeof asked_l, "%s", l); return answer != 0; }

/* ---- keys: the screen thread waits in key_poll, the test hands it one key and waits until it asks again ---- */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int waiting, have_key, done;
static u16 curkey;
static void VBlankIntrWait(void) {}
static void snd_vblank(void) {}
static void snd_deny(void) {}
static void snd_ok(void) {}
static void snd_back(void) {}
static void snd_move(void) {}
static void key_poll(void) {
  pthread_mutex_lock(&mu);
  waiting = 1; pthread_cond_broadcast(&cv);
  while (!have_key) pthread_cond_wait(&cv, &mu);
  have_key = 0; waiting = 0;
  pthread_mutex_unlock(&mu);
}
static u16 key_hit(u16 m) { return (u16)(curkey & m); }
static u16 key_repeat(u16 m) { (void)m; return 0; }
static u16 key_curr_state(void) { return 0; }
static void* app_box_swap_acquire(size_t n) { static uint32_t b[19456 / 4]; CHECK(n <= sizeof b, "borrow too big"); memset(b, 0xA5, sizeof b); return b; }
static void app_box_swap_release(void) {}

/* ---- what the cut app functions ask for ---- */
static void read_pc(void) {
  int id;
  for (id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    const int s = gen3_find_section(sv, slot, id);
    if (s >= 0) memcpy(pc + (uint32_t)(id - G3_SID_PKMN_STORAGE_START) * G3_SECTOR_DATA_SIZE, sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE, G3_SECTOR_DATA_SIZE);
  }
}
static bool pdna_gen12_resident(void) { return false; }
static bool app_arena_held(void) { return false; }
static void app_journal_rederive(void) { read_pc(); }
enum { AUR_DONE = 0, AUR_OFF, AUR_ARENA, AUR_NOTHING, AUR_FLOOR, AUR_DIVERGED, AUR_ERR, AUR_PARTIAL, AUR_HALF, AUR_ITEM, AUR_GONE, AUR_STAY };
static bool app_undo_live(void) { return true; }
static bool app_undo_stopped(void) { return jrnapp_stopped(); }
static bool app_undo_gap(void) { return false; }
#include "app_cut.inc"
static int g_cap;                               /* 0 = the screen's own page-start count; a small one makes the "not shown" row */
static int view_capped(JaView* v, JaHist* rows, int max, int* more, int* floor_hit) {
  if (g_cap) v->cap = (uint16_t)g_cap;
  return jrnapp_view_rows(v, rows, max, more, floor_hit);
}
#define jrnapp_view_rows view_capped
#include "hist_copy.c"                          /* source/pdna_hist.c, copied beside the stub headers by the .py */
#undef jrnapp_view_rows

/* ---- the screen thread ---- */
static pthread_t th;
static void* run_screen(void* arg) {
  (void)arg;
  pdna_history_screen();
  pthread_mutex_lock(&mu); done = 1; waiting = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
  return 0;
}
static void wait_screen(void) {
  pthread_mutex_lock(&mu);
  while (!(waiting && !have_key) && !done) pthread_cond_wait(&cv, &mu);
  pthread_mutex_unlock(&mu);
}
static void open_screen(void) {
  done = waiting = have_key = 0; nsaid = nask = 0; saidt[0] = said1[0] = 0; answer = 1;
  CHECK(pthread_create(&th, 0, run_screen, 0) == 0, "thread");
  wait_screen();
}
static void press(u16 k) {
  if (done) { CHECK(0, "a key after the screen closed"); return; }
  pthread_mutex_lock(&mu); curkey = k; have_key = 1; waiting = 0; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
  wait_screen();
}
static void close_screen(void) {
  int i;
  for (i = 0; i < 8 && !done; i++) press(KEY_B);
  CHECK(done, "B leaves the screen");
  if (done) pthread_join(th, 0);
}

/* ---- reading the screen ---- */
static const char* sel_text(void) {
  static char b[160];
  int i;
  b[0] = 0;
  for (i = 0; i < ntx; i++) if (tx[i].y == sel_y) { strcat(b, tx[i].s); strcat(b, " "); }
  return b;
}
static bool shows(const char* s) { int i; for (i = 0; i < ntx; i++) if (strstr(tx[i].s, s)) return true; return false; }
static bool selected(const char* s) { return strstr(sel_text(), s) != 0; }
static bool title(const char* s) { return ntx && !strcmp(tx[0].s, s); }
static const char* footer(void) { int i; for (i = 0; i < ntx; i++) if (tx[i].y == 152) return tx[i].s; return ""; }
static const char* page_text(void) {                       /* the whole screen as one string */
  static char b[4096];
  int i, n = 0;
  b[0] = 0;
  for (i = 0; i < ntx && n < (int)sizeof b - 64; i++) n += snprintf(b + n, sizeof b - (size_t)n, "%d,%d %s\n", tx[i].x, tx[i].y, tx[i].s);
  return b;
}
static const char* sel_name(void) { int i; for (i = 0; i < ntx; i++) if (tx[i].y == sel_y && tx[i].x == 13) return tx[i].s; return ""; }
/* DOWN until the selected row holds `s` (pages included). */
static void down_to(const char* s) {
  int i;
  for (i = 0; i < 600 && !selected(s) && !done; i++) press(KEY_DOWN);
  CHECK(selected(s), "no row '%s' below", s);
}
static const char* cursor_name(void) { const uint32_t c = jrnapp_cursor(); return c && c < MX ? nm_of[c] : "(start)"; }

/* ---- building a history ---- */
static int stage_pc(const char* sc) {
  int ok;
  img_scope_open(&g_rec, sc);
  ok = img_stage_sections(&g_img, &g_rec, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
  return img_scope_close(&g_img, &g_rec, sv, slot) && ok;
}
static void named(const char* n) {
  uint32_t off, i;
  g_ctr++;
  off = 8000u + (g_ctr * 577u) % 20000u;
  memcpy(pc + 4904u, &g_ctr, 4);
  for (i = 0; i < g_big; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ (uint8_t)(0x11u + i + g_ctr));
  CHECK(stage_pc(n), "stage %s", n);
  { const uint32_t c = jrnapp_cursor(); if (c && c < MX) snprintf(nm_of[c], sizeof nm_of[0], "%s", n); }
  if (g_segs) (void)jrnapp_flush();                       /* a small ring: the card is written as in play, so segments fill */
  if (g_ctr % 20u == 0) (void)jrnapp_prepare(&g_rec, sb2, false);
}
/* `n` steps named "<tag> 000".. */
static void steps_of(const char* tag, int n) {
  int i;
  char b[25];
  for (i = 0; i < n; i++) { snprintf(b, sizeof b, "%s %03d", tag, i); named(b); }
}
static void go(uint32_t to) {
  char stop[25];
  int moved = 0;
  const int rc = app_history_jump(to, stop, &moved);
  CHECK(rc == AUR_DONE && jrnapp_cursor() == to, "setup: back to %u (rc %d)", (unsigned)to, rc);
}
static void save_now(void) { CHECK(jrnapp_flush() == 0, "flush"); memcpy(card, sv, sizeof sv); jrnapp_mark_saved(); imgf_clear(&g_img); (void)jrnapp_prepare(&g_rec, sb2, false); }
static void discard_now(void) { memcpy(sv, card, sizeof sv); read_pc(); imgf_clear(&g_img); jrnapp_after_discard(&g_rec); }
static int world(void) {
  uint8_t* s;
  int r;
  memcpy(sv, file0, sizeof sv);
  for (r = 0; r < 3; r++) {                                 /* an empty mon area and party */
    const int region = r == 0 ? 5 : r == 1 ? 6 : 1;
    const int at = gen3_find_section(sv, slot, region);
    uint16_t cs;
    if (at < 0) return 0;
    s = sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)at * G3_SECTOR_SIZE;
    if (region == 1) memset(s + 0x234, 0, 700); else memset(s, 0, G3_SECTOR_DATA_SIZE);
    cs = gen3_checksum(s, G3_SECTOR_DATA_SIZE); s[G3_OFF_CHECKSUM] = (uint8_t)cs; s[G3_OFF_CHECKSUM + 1] = (uint8_t)(cs >> 8);
  }
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  g_ctr = 0; g_cap = 0; memset(nm_of, 0, sizeof nm_of);
  if (gen3_find_section(sv, slot, 0) < 0) return 0;
  memcpy(sb2, sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)gen3_find_section(sv, slot, 0) * G3_SECTOR_SIZE, sizeof sb2);
  memset(&g_rec, 0, sizeof g_rec); imgf_clear(&g_img); imgf_partial_clear(&g_img);
  s_j.max_segs = g_segs;
  if (jrnapp_open(&g_rec, sv, slot, sb2, false, true, PATH_A) != JA_OK || jrnapp_prepare(&g_rec, sb2, false) != JRN_OK) return 0;
  read_pc();
  memcpy(card, sv, sizeof sv);
  return 1;
}
#define WORLD() do { CHECK(world(), "world"); } while (0)

/* A fork after "Base 004": the line "Old" (n_old steps) left behind, the line "New" (n_new steps) current. */
static void lone_fork(int n_base, int n_old, int n_new, uint32_t* fork, uint32_t* old_tip) {
  steps_of("Base", n_base); *fork = jrnapp_cursor();
  steps_of("Old", n_old); *old_tip = jrnapp_cursor();
  go(*fork);
  steps_of("New", n_new);
}

/* ---- the cases ---- */
/* Open a lone fork (its own screen), B back, open it again and jump onto it. */
static void t_lone(void) {
  uint32_t f, old;
  WORLD();
  lone_fork(5, 5, 4, &f, &old);
  open_screen();
  down_to("1 other branch");
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER) && selected("Old 004"), "lone: the branch opens on its newest step (%s)", sel_text());
  CHECK(!shows(PDNA_HIST_SPLITS), "lone: no step of an unsplit branch reads as split");
  CHECK(!shows("New "), "lone: the line shown is the other one, not this one");
  CHECK(!strcmp(footer(), PDNA_HIST_FOOT_JUMP), "lone: footer '%s'", footer());
  { const uint32_t c = jrnapp_cursor(), tip = jrnapp_tip();
    press(KEY_B);
    CHECK(title("HISTORY") && selected("1 other branch"), "lone: B returns to the same row (%s)", sel_text());
    CHECK(jrnapp_cursor() == c && jrnapp_tip() == tip && !nsaid, "lone: B moved nothing"); }
  press(KEY_A); press(KEY_A);
  CHECK(jrnapp_cursor() == old && jrnapp_tip() == old, "lone: the jump arrives (%u, want %u)", (unsigned)jrnapp_cursor(), (unsigned)old);
  CHECK(title("HISTORY") && selected("Old 004") && !strcmp(footer(), PDNA_HIST_MOVED_KEPT) && !nask, "lone: list on the new step, footer '%s'", footer());
  CHECK(shows("1 other branch"), "lone: the line left is listed");
  down_to("1 other branch");
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER) && selected("New 003") && !shows("Old "), "lone: the other one is now the line left (%s)", sel_text());
  close_screen();
}

/* F1: one failed read at each point of a jump from the fork. Whatever changed, the list on show is the journal's: A lands on the row named. */
static void t_failed_read(void) {
  int n, refused_switched = 0, part = 0;
  for (n = 0; n < 230; n++) {
    uint32_t f, old, c, tip;
    char want[25];
    WORLD();
    lone_fork(10, 5, 70, &f, &old);                         /* the fork is on the second page */
    go(f);
    open_screen();
    down_to("1 other branch");
    press(KEY_A);
    CHECK(title(PDNA_HIST_OTHER), "read %d: the branch opens", n);
    c = jrnapp_cursor(); tip = jrnapp_tip();
    rd_fail_read_at = n; press(KEY_A); rd_fail_read_at = -1;
    if (jrnapp_cursor() == old) { close_screen(); continue; } /* the read fell outside the jump */
    if (jrnapp_cursor() != c) part++; else if (jrnapp_tip() != tip) refused_switched++;
    if (jrnapp_cursor() != c || jrnapp_tip() != tip) CHECK(title("HISTORY"), "read %d: the history moved, so the list is rebuilt (title %s)", n, tx[0].s);
    if (title(PDNA_HIST_OTHER)) press(KEY_B);
    press(KEY_UP); press(KEY_UP);
    snprintf(want, sizeof want, "%s", sel_name());
    { const uint32_t c1 = jrnapp_cursor(); nsaid = 0; press(KEY_A);
      CHECK(nsaid ? jrnapp_cursor() == c1 : !strcmp(cursor_name(), want), "read %d: A on '%s' landed on '%s'", n, want, cursor_name()); }
    close_screen();
  }
  CHECK(refused_switched > 0 && part > 0, "the sweep reaches both: a refused jump that switched the line (%d) and a half move (%d)", refused_switched, part);
  printf("  failed reads: %d refused-but-switched, %d stopped part way\n", refused_switched, part);
}

/* A fork before the first step: a jump that stops at the start selects the start line. */
static void t_root_fork(void) {
  int n, at_root = 0;
  for (n = 0; n < 700; n++) {
    WORLD();
    steps_of("Old", 3); go(0); steps_of("New", 4);
    open_screen();
    down_to("1 other branch");
    press(KEY_A);
    CHECK(title(PDNA_HIST_OTHER), "root %d: the branch opens", n);
    rd_fail_read_at = n; press(KEY_A); rd_fail_read_at = -1;
    if (jrnapp_cursor() == 0 && title("HISTORY")) {
      at_root++;
      CHECK(selected("before the first"), "root %d: the cursor is before the first step, selected '%s'", n, sel_text());
    }
    close_screen();
  }
  CHECK(at_root > 0, "a jump stopped at the start (%d)", at_root);
}

/* Two pages with the branch under page 1: the branch's own paging does not disturb the list; a jump on page 2 stays on page 2. */
static void t_pages(void) {
  uint32_t f, old;
  char before[4096];
  int i;
  WORLD();
  lone_fork(3, 60, 110, &f, &old);
  save_now();
  open_screen();
  for (i = 0; i < 60; i++) press(KEY_DOWN);
  CHECK(shows("page 2"), "pages: page 2");
  CHECK(selected("SAVED") && !selected("undone"), "pages: the saved mark reaches page 2 (%s)", sel_text());
  press(KEY_A);                                             /* jump down to a step on page 2: everything above reads undone */
  CHECK(shows("page 2") && jrnapp_cursor() != 0, "pages: a jump on page 2 keeps page 2");
  { char nm[25]; snprintf(nm, sizeof nm, "%s", cursor_name()); CHECK(selected(nm), "pages: the selection stays on the row jumped to (%s, %s)", sel_text(), nm); }
  press(KEY_DOWN);
  CHECK(!selected("undone"), "pages: below the cursor is not undone (%s)", sel_text());
  for (i = 0; i < 120 && !shows("page 3"); i++) press(KEY_DOWN);
  CHECK(shows("page 3") && !selected("undone"), "pages: page 3 is below the cursor (%s)", sel_text());
  for (i = 0; i < 60 && !shows("page 2"); i++) press(KEY_UP);
  down_to("1 other branch");
  snprintf(before, sizeof before, "%s", page_text());
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER), "pages: the branch opens from a later page");
  for (i = 0; i < 70; i++) press(KEY_DOWN);
  press(KEY_B);
  CHECK(!strcmp(before, page_text()), "pages: B shows the same list page\n--- before\n%s--- after\n%s", before, page_text());
  close_screen();
}

/* A branch of three pages opened from the second page of the list: its paging leaves the list's own page starts alone. */
static void t_two_lists(void) {
  uint32_t f, old;
  char before[4096];
  int i;
  WORLD();
  lone_fork(3, 130, 70, &f, &old);
  open_screen();
  down_to("1 other branch");
  CHECK(shows("page 2"), "two lists: the fork is on page 2");
  snprintf(before, sizeof before, "%s", page_text());
  press(KEY_A);
  for (i = 0; i < 200 && !shows("page 3"); i++) press(KEY_DOWN);
  CHECK(title(PDNA_HIST_OTHER) && shows("page 3"), "two lists: the branch reaches its page 3");
  press(KEY_B);
  CHECK(!strcmp(before, page_text()), "two lists: B shows the same list page\n--- before\n%s--- after\n%s", before, page_text());
  close_screen();
}

/* A page of the main list below the cursor (at the tip) reads as recorded, not undone. */
static void t_below(void) {
  int i;
  WORLD();
  steps_of("Line", 100);
  open_screen();
  for (i = 0; i < 55; i++) press(KEY_DOWN);
  CHECK(shows("page 2") && selected("recorded") && !selected("undone"), "below: page 2 is in the image (%s)", sel_text());
  close_screen();
}

/* The branch's own saved mark reaches its second page. */
static void t_branch_saved(void) {
  uint32_t f;
  int i;
  WORLD();
  steps_of("Base", 3); f = jrnapp_cursor();
  steps_of("Old", 60); save_now(); go(f);
  steps_of("New", 3);
  open_screen();
  down_to("1 other branch");
  press(KEY_A);
  for (i = 0; i < 55; i++) press(KEY_DOWN);
  CHECK(title(PDNA_HIST_OTHER) && shows("page 2") && selected("SAVED"), "branch page 2 keeps SAVED (%s)", sel_text());
  close_screen();
}

/* A branch with a Take..Give across its page break: every row inside refuses A on both pages. */
static void t_branch_item(void) {
  uint32_t f;
  int i;
  WORLD();
  steps_of("Base", 3); f = jrnapp_cursor();
  steps_of("Old", 3); named("Take item"); steps_of("Mid", 55); named("Give item"); steps_of("Top", 2);
  go(f);
  steps_of("New", 3);
  open_screen();
  down_to("1 other branch");
  press(KEY_A);
  for (i = 0; i < 90 && !(shows("page 2") && selected("Mid")); i++) press(KEY_DOWN);
  CHECK(shows("page 2") && selected("Mid"), "item: a row inside the span on page 2 (%s)", sel_text());
  CHECK(!strcmp(footer(), PDNA_HIST_FOOT_DENY), "item: it refuses, footer '%s'", footer());
  { const uint32_t c = jrnapp_cursor(), tip = jrnapp_tip(); press(KEY_A); CHECK(jrnapp_cursor() == c && jrnapp_tip() == tip && !nsaid, "item: A moves nothing"); }
  close_screen();
}

/* A branch whose newest step cannot be rested on (a Take with no Give): it opens on the newest whole step; the cut row refuses A. */
static void t_cut_off(void) {
  uint32_t f;
  WORLD();
  steps_of("Base", 3); f = jrnapp_cursor();
  steps_of("Old", 3); named("Take item");
  go(f);
  steps_of("New", 3);
  open_screen();
  down_to("1 other branch");
  press(KEY_A);
  CHECK(selected("Old 002"), "cut: opens on the newest whole step (%s)", sel_text());
  press(KEY_UP);
  CHECK(selected(PDNA_HIST_CUTOFF) && !strcmp(footer(), PDNA_HIST_FOOT_DENY), "cut: the row above reads cut off (%s, %s)", sel_text(), footer());
  { const uint32_t c = jrnapp_cursor(), tip = jrnapp_tip(); press(KEY_A); CHECK(jrnapp_cursor() == c && jrnapp_tip() == tip && !nsaid && title(PDNA_HIST_OTHER), "cut: A moves nothing"); }
  close_screen();
}

/* Everything thrown away at "Save changes?" -> NO: the branch's rows say so. */
static void t_discarded(void) {
  WORLD();
  steps_of("Gone", 3);
  discard_now();
  open_screen();
  CHECK(shows("1 " PDNA_HIST_DISC), "disc: the fork row (%s)", page_text());
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER) && selected("Gone 002") && selected(PDNA_HIST_DISC), "disc: its rows read discarded (%s)", sel_text());
  close_screen();
}

/* Two other branches at one fork: open the list, open one, jump. The fork is closed again on the new list. */
static void t_open_then_jump(void) {
  uint32_t f, x_tip;
  WORLD();
  steps_of("Base", 3); f = jrnapp_cursor();
  steps_of("Xline", 3); x_tip = jrnapp_cursor(); go(f);
  steps_of("Yline", 3); go(f);
  steps_of("New", 3);
  open_screen();
  down_to("2 other branches");
  press(KEY_A);
  CHECK(shows("Xline 000") && shows("Yline 000") && title("HISTORY"), "open: the two first steps are listed");
  down_to("Xline 000");
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER) && selected("Xline 002"), "open: that branch (%s)", sel_text());
  press(KEY_A);
  CHECK(jrnapp_cursor() == x_tip, "open: the jump arrives");
  CHECK(title("HISTORY") && shows("+ 2 other branches") && !shows("- 2 other"), "open: the fork list is closed after a move\n%s", page_text());
  close_screen();
}

/* A branch inside a branch: jump onto the outer one, then onto the inner one. */
static void t_nested(void) {
  uint32_t f, g, inner_tip, outer_tip;
  WORLD();
  steps_of("Base", 3); f = jrnapp_cursor();
  steps_of("Out", 3); g = jrnapp_cursor();
  steps_of("Deep", 3); inner_tip = jrnapp_cursor(); go(g);
  steps_of("More", 3); outer_tip = jrnapp_cursor(); go(f);
  steps_of("New", 3);
  open_screen();
  down_to("1 other branch");
  press(KEY_A);
  CHECK(shows(PDNA_HIST_SPLITS) && selected("More 002"), "nested: the newest line, with its split marked (%s)", sel_text());
  press(KEY_A);
  CHECK(jrnapp_cursor() == outer_tip, "nested: outer jump");
  down_to("1 other branch");
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER) && selected("Deep 002"), "nested: the inner branch (%s)", sel_text());
  press(KEY_A);
  CHECK(jrnapp_cursor() == inner_tip && !strcmp(footer(), PDNA_HIST_MOVED_KEPT), "nested: inner jump");
  close_screen();
}

/* Five forks of two branches each, under M4 (top) down to M0. */
static void five_forks(void) {
  uint32_t at;
  int i, k;
  char tag[8];
  WORLD();
  steps_of("Base", 2);
  for (i = 0; i < 5; i++) {
    at = jrnapp_cursor();
    for (k = 0; k < 2; k++) { snprintf(tag, sizeof tag, "S%d%d", i, k); steps_of(tag, 1); go(at); }
    snprintf(tag, sizeof tag, "M%d", i); steps_of(tag, 1);
  }
}

/* Opening the fifth closes the one opened first; the hand stays on the fork that was opened. */
static void t_fifth_fork(void) {
  int i, k, open_marks[6];
  five_forks();
  open_screen();
  /* The forks hang under M4 (top) down to M0. Open them from the top: M4, M3, M2, M1 are open, then M0. */
  for (i = 0; i < 4; i++) { down_to("+ 2 other branches"); press(KEY_A); CHECK(selected("- 2 other"), "fifth: opened %d (%s)", i, sel_text()); }
  down_to("+ 2 other branches");
  press(KEY_A);
  CHECK(shows("S01 000") || shows("S00 000"), "fifth: the fifth opens (%s)", page_text());
  CHECK(selected("- 2 other"), "fifth: the hand stays on the fork opened (%s)", sel_text());   /* the oldest list, above it, closed */
  press(KEY_DOWN);
  CHECK(selected("S01 000") || selected("S00 000"), "fifth: and its own list is right below (%s)", sel_text());
  for (i = 0; i < 40 && !selected("M4 "); i++) press(KEY_UP);
  press(KEY_DOWN);
  for (i = 0, k = 0; i < 40 && k < 5; i++, press(KEY_DOWN)) if (selected("other branches")) open_marks[k++] = selected("- 2 other");
  CHECK(k == 5 && !open_marks[0] && open_marks[1] && open_marks[2] && open_marks[3] && open_marks[4], "fifth: the first one closed (%d: %d%d%d%d%d)", k, open_marks[0], open_marks[1], open_marks[2], open_marks[3], open_marks[4]);
  close_screen();
}

/* The same from the bottom up: the list that closes is below the hand, which does not move. */
static void t_fifth_fork_below(void) {
  int i;
  five_forks();
  open_screen();
  for (i = 0; i < 40 && !selected("Base 001"); i++) press(KEY_DOWN);
  for (i = 0; i < 5; i++) {                                 /* M0's fork first, then upwards; the fifth is M4's */
    int n;
    for (n = 0; n < 40 && !selected("+ 2 other"); n++) press(KEY_UP);
    press(KEY_A);
    CHECK(selected("- 2 other"), "fifth below: opened %d (%s)", i, sel_text());
  }
  press(KEY_DOWN);
  CHECK(selected("S41 000") || selected("S40 000"), "fifth below: the top fork's list is below the hand (%s)", sel_text());
  close_screen();
}

/* Closing a fork below an open one: only its own list goes, the hand stays on it. */
static void t_close_lower(void) {
  five_forks();
  open_screen();
  down_to("+ 2 other branches"); press(KEY_A);
  down_to("+ 2 other branches"); press(KEY_A);
  CHECK(selected("- 2 other"), "close lower: opened (%s)", sel_text());
  press(KEY_A);
  CHECK(selected("+ 2 other"), "close lower: the hand stays on the fork closed (%s)", sel_text());
  press(KEY_DOWN);
  CHECK(selected("M2 000"), "close lower: the next step is right below (%s)", sel_text());
  close_screen();
}

/* The row that says older steps are not shown (a two-page start budget makes it) refuses A, in the list and in the branch. */
static void t_not_shown(void) {
  uint32_t f, old;
  int i;
  WORLD();
  lone_fork(3, 110, 110, &f, &old);
  g_cap = 2;
  open_screen();
  for (i = 0; i < 200 && !selected(JA_HIST_CUT_TEXT); i++) press(KEY_DOWN);
  CHECK(selected(JA_HIST_CUT_TEXT), "cut list: the row is there (%s)", sel_text());
  { const uint32_t c = jrnapp_cursor(), tip = jrnapp_tip(); press(KEY_A); CHECK(jrnapp_cursor() == c && jrnapp_tip() == tip && !nsaid && selected(JA_HIST_CUT_TEXT), "cut list: A does nothing"); }
  close_screen();
}

/* A full history asks. B stays on the branch; A goes, and the footer does not claim the old branch is kept. */
static void t_full(void) {
  uint32_t f, a;
  int n = 0;
  g_segs = 2; g_big = 380;
  WORLD();
  steps_of("Base", 5); f = jrnapp_cursor();
  steps_of("Alt", 10); a = jrnapp_cursor();
  go(f);
  while (!(jrn_drops_next(&s_j, f) == 1 && JRN_SEG_SIZE - s_j.tail_off < 2000) && n < 6000) { char b[25]; snprintf(b, sizeof b, "Fill %04d", n++); named(b); (void)jrnapp_prepare(&g_rec, sb2, false); }
  CHECK(jrnapp_prepare(&g_rec, sb2, false) == JRN_OK, "full: prepare");
  CHECK(jrn_drops_next(&s_j, f) == 1, "full: the fork is in the part dropped next");
  open_screen();
  down_to("1 other branch");
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER) && selected("Alt 009"), "full: the branch (%s)", sel_text());
  { const uint32_t c = jrnapp_cursor(), tip = jrnapp_tip();
    answer = 0; press(KEY_A);
    CHECK(nask == 1 && !strcmp(asked_t, PDNA_HIST_ASK_T) && !strcmp(asked_l, PDNA_HIST_ASK_L), "full: asked (%d)", nask);
    CHECK(title(PDNA_HIST_OTHER) && selected("Alt 009") && jrnapp_cursor() == c && jrnapp_tip() == tip && !nsaid, "full: B stays on the branch");
    g_item_held = 1; press(KEY_A); g_item_held = 0;           /* an item in hand: refused before anything is asked */
    CHECK(nask == 1 && nsaid == 1 && !strcmp(saidt, PDNA_CARRY_TITLE) && jrnapp_cursor() == c, "full: item held (%d asked, '%s')", nask, saidt);
    nsaid = 0; }
  answer = 1; press(KEY_A);
  CHECK(nask == 2 && jrnapp_cursor() == a && title("HISTORY"), "full: A goes (%u, want %u)", (unsigned)jrnapp_cursor(), (unsigned)a);
  CHECK(!strcmp(footer(), PDNA_HIST_MOVED), "full: footer '%s'", footer());
  close_screen();
  g_segs = 0; g_big = 12;
}

/* The branch on show is dropped from the history before A: said as gone, not as a floor. */
static void t_gone(void) {
  uint32_t f;
  int n = 0;
  g_segs = 2; g_big = 380;
  WORLD();
  steps_of("Base", 5); f = jrnapp_cursor();
  steps_of("Alt", 10);
  go(f);
  while (!(jrn_drops_next(&s_j, f) == 1 && JRN_SEG_SIZE - s_j.tail_off < 2000) && n < 6000) { char b[25]; snprintf(b, sizeof b, "Fill %04d", n++); named(b); (void)jrnapp_prepare(&g_rec, sb2, false); }
  open_screen();
  down_to("1 other branch");
  press(KEY_A);
  CHECK(title(PDNA_HIST_OTHER), "gone: the branch opens");
  CHECK(jrn_compact(&s_j) == JRN_OK, "gone: the oldest part is dropped");
  press(KEY_A);
  CHECK(nsaid == 1 && !strcmp(saidt, "HISTORY") && !strcmp(said1, PDNA_HIST_GONE), "gone: said '%s' / '%s'", saidt, said1);
  close_screen();
  g_segs = 0; g_big = 12;
}

int main(int argc, char** argv) {
  static uint8_t sc[G3_SECTOR_DATA_SIZE * 4];
  Gen3SaveInfo info;
  FILE* f = fopen(argc > 1 ? argv[1] : "tests/fixtures/POKEMON_EMER_BPEE00.sav", "rb");
  if (!f || fread(file0, 1, sizeof file0, f) != sizeof file0) { printf("no fixture\n"); return 2; }
  fclose(f);
  if (!gen3_parse_into(file0, sizeof file0, &info, sc)) return 3;
  slot = info.slot;
  t_lone();
  t_failed_read();
  t_root_fork();
  t_pages();
  t_two_lists();
  t_below();
  t_branch_saved();
  t_branch_item();
  t_cut_off();
  t_discarded();
  t_open_then_jump();
  t_nested();
  t_fifth_fork();
  t_fifth_fork_below();
  t_close_lower();
  t_not_shown();
  t_full();
  t_gone();
  printf("hist screen: %lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
