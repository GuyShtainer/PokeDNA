// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Guy Shtainer
/* B567 L1 harness, built and run by host_undo_half_move_test.py (cut.inc = the real functions out of pdna_main.c).
 * For every move of one Pokemon from one place to another: exactly one journal step. So one undo press gives back the
 * SaveBlocks and the PC exactly as before the move (never "nowhere", never "twice"), one redo gives the moved state back,
 * and a second undo finds nothing older. A move out of the Bank is a floor (#301): undo refuses and changes nothing.
 * A refused move records no step and leaves no scope open. */
#define g_img harness_img
#include "jrn_harness.h"
#undef g_img
#include "gen3_save.h"
#include "gen3_box.h"
#include "gen3_mon.h"
#include "gen3_edit.h"
#include "gen3_clip.h"
#include "gen3_daycare.h"
#include "gen3_dex.h"
#include "data_tables.h"
#include "img_stage.h"
#include "jrn_app.h"
#include "chord.h"
/* B570: jrn_app.c is built with its engine calls renamed to these (the .py), so a row can make the n-th applied step answer what a card would. */
static int inj[4], inj_n, engine_calls;
static int no_drop;   /* B578: 1 = the journal drops nothing next. 0 = the real predicate (this card's ring is 2 segments, so it asks) */
int ut_jrn_drops_next(const Jrn* j, uint32_t seq) { return no_drop ? 0 : jrn_drops_next(j, seq); }
static int ut_take(void) { engine_calls++; return inj_n < 4 ? inj[inj_n++] : 0; }
int ut_jrn_undo(Jrn* j, const JrnImage* img, JrnRec* u) { int rc = ut_take(); return rc ? rc : jrn_undo(j, img, u); }
int ut_jrn_redo(Jrn* j, const JrnImage* img, JrnRec* u) { int rc = ut_take(); return rc ? rc : jrn_redo(j, img, u); }
int ut_jrn_redo_child(Jrn* j, const JrnImage* img, uint32_t c, JrnRec* u) { int rc = ut_take(); return rc ? rc : jrn_redo_child(j, img, c, u); }
#include "savefile.h"
#define bc_is_native(p) (!memcmp(p, "GBC1", 4))
#undef EWRAM_BSS
#define EWRAM_BSS
#define G3_SECT 3968u
enum { AUR_DONE = 0, AUR_OFF, AUR_ARENA, AUR_NOTHING, AUR_FLOOR, AUR_DIVERGED, AUR_ERR, AUR_PARTIAL, AUR_HALF, AUR_ITEM, AUR_GONE, AUR_STAY };
enum { BANK_DOWN_REFUSED, BANK_DOWN_CONVERTED, BANK_DOWN_LANDED }; typedef int BankDownResult;
enum { BOXSCOPE_PC = 0 }; typedef struct { int scope; void (*mark_dirty)(void); } BoxSource;
typedef unsigned short u16;
#define UI_WARN 0
#define UI_OK 0
#define UI_DIM 0
#define KEY_A 1
#define KEY_B 2
#define KEY_UP 4
#define KEY_DOWN 8
#define PDNA_DCPOP_ROW_H 12
#define PDNA_DCPOP_HEAD 18
#define PDNA_DCPOP_FOOT 4
#define ui_popup_vfit(n, r, h, f, y, hh) (*(y) = 0, *(hh) = 0)
#define ui_panel(...) ((void)0)
#define ui_text(...) ((void)0)
#define ui_hline(...) ((void)0)
#define ui_fill_rect(...) ((void)0)
#define UI_BG 0
#define UI_SCR_W 240
#define UI_SCR_H 160
#define PDNA_CARRY_TITLE "NOT NOW"
#define PDNA_CARRY_SAVE_L1 ""
#define PDNA_CARRY_BANK_L1 ""
#define PDNA_CARRY_SIDE_L2 ""
#define PDNA_CARRY_FAIL_T "NOT SAVED"
#define PDNA_CARRY_FAIL_L1 ""
#define PDNA_CARRY_FAIL_L2 ""
#define PDNA_GBEDIT_PICKPARTY_TITLE ""
#define PDNA_XFER_PARTYFULL_TITLE ""
#define PDNA_XFER_PARTYFULL_L1 ""
#define PDNA_XFER_PARTYFULL_L2 ""
#define PDNA_XFER_PARTYFULL_MAIL_TITLE ""
#define PDNA_XFER_PARTYFULL_MAIL_L1 ""
#define PDNA_XFER_PARTYFULL_MAIL_L2 ""
static uint8_t g_save[G3_SAVE_FILE_SIZE], g_pc[G3_PC_BYTES + 64], g_sb1[4 * 3968], g_sb2[3968], card[G3_SAVE_FILE_SIZE];
static struct { bool valid; int slot; } g_vinfo; static ImgFlags g_img; static ImgRec g_rec; static bool g_frlg = false, g_have_pc = true, g_arena_held = false; static int g_game = PK_EMERALD;
static PkMon g_party[6]; static int g_nparty, g_pc_last_box = 0, g_pickup_box = -1, g_pickup_slot = -1; static uint64_t g_xd_key; static uint8_t g_xd_chunk; static int16_t g_xd_idx; static bool g_xd_g3home, s_xd_landed;
static struct { uint8_t rec[100]; int8_t idx, box, slot; bool valid; } s_dep;
void log_line(const char* f, ...) { (void)f; } void rmbl_pause(void) {} void rmbl_resume(void) {}
static void snd_deny(void) {} static void snd_ok(void) {} static void snd_save(void) {} static void snd_error(void) {} static void boxoam_suspend(void) {}
static const char* said = ""; static char box1[96], box2[96], q1[128]; static int answer = 1;
static void msg_wait(const char* a, int c, const char* b, const char* d) { said = a; snprintf(box1, sizeof box1, "%s", b ? b : ""); snprintf(box2, sizeof box2, "%s", d ? d : ""); }
static bool app_arena_held(void) { return false; } static bool app_can_edit(void) { return true; } static const char* app_readonly_why(void) { return ""; }
static bool app_confirm(const char* a, const char* b) { snprintf(q1, sizeof q1, "%s", b); return answer != 0; }
static bool app_confirm_discard(const char* a, const char* b) { return app_confirm(a, b); }
static void app_discard_staged(void) {} static void gb_discard_staged(void) {}
static bool pdna_gen12_resident(void) { return false; } static void gb_relatch(void) {} static void pdna_daycare(void) {} static bool app_undo_live(void) { return true; } static bool app_undo_stopped(void) { return false; }
static bool app_bank_defer_full(void) { return false; } static bool xg_inject_refuse(bool a, bool v) { return a || !v; }
static int pick_slot; static int app_pick_party_slot(const char* title) { (void)title; return pick_slot; }
static u16 keys[4]; static int key_at; static u16 wait_keys(u16 mask) { (void)mask; return keys[key_at++]; }
static bool dc_grow_ask(uint32_t b, uint32_t s, const uint8_t* rec, int physi, DcGrow** grow, bool* mv) { *grow = 0; *mv = false; return true; }
static int nq; static void pdna_bank_defer_delete(int b, int s, const uint8_t* r) { nq++; }
static void app_xfer_pending_set(uint64_t, unsigned, int); static uint8_t donor[80]; static int ledger, down_refuses;
static BankDownResult bank_down_dispatch(BoxSource* s, int db, int ds, const uint8_t* h, const uint8_t* dst, uint8_t* out, int bb, int bs) {
  if (down_refuses) return BANK_DOWN_REFUSED;
  memcpy(out, donor, 80); if (ledger) app_xfer_pending_set(1, 0, 0); return BANK_DOWN_CONVERTED;
}
static void box_to_party(const uint8_t* box80, uint8_t out100[100]);
typedef bool (*AppCommitFn)(void); static int reverts; static void pdna_bank_next_commit_reverts(void) { reverts++; }
static uint16_t g_item_clip; static uint8_t g_item_held;
static void app_stage_sections(int lo, int hi, const uint8_t* block); static bool app_commit_all(void);
static int box_free_slot(const uint8_t* pc, int box);
int app_party_n(void);
static bool s_holding, s_ch_hold, s_oam_reload; static uint8_t s_item_held; static void boxoam_resume(void) {} static bool app_undo_gap(void) { return false; }
#include "cut.inc"
/* The staging half of the real app_commit_all (SB2, SB1, PC, then the finalize's flush of the open scope). */
static bool app_commit_all(void) { app_stage_sections(0, 0, g_sb2); app_stage_sections(1, 4, g_sb1); app_stage_sections(5, 13, g_pc); (void)img_scope_flush(&g_img, &g_rec, g_save, g_vinfo.slot); return true; }

enum { NOWHERE = 0, DC = 1, PARTY = 10, PC = 100 };
static int has(void) {   /* how many places hold the donor: pc*100 + party*10 + daycare */
  int n = 0, p = 0, d = 0; for (int b = 0; b < 14; b++) for (int s = 0; s < 30; s++) n += !memcmp(pk_box_slot(g_pc, b, s), donor, 8);
  int pc = party_count(g_sb1, g_frlg); for (int i = 0; i < pc; i++) p += !memcmp(g_sb1 + 0x238 + i * 100, donor, 8);
  uint32_t base, st; dc_layout(&base, &st); for (int i = 0; i < 2; i++) d += !memcmp(g_sb1 + base + i * st, donor, 8);
  return n * PC + p * PARTY + d * DC;
}
static uint8_t seed[G3_SAVE_FILE_SIZE];
static uint8_t* sec(int id) { int s = gen3_find_section(g_save, g_vinfo.slot, id); return g_save + g_vinfo.slot * G3_SLOT_BYTES + s * G3_SECTOR_SIZE; }
static int nchecks, bad;
#define OK(c, ...) do { nchecks++; if (!(c)) { bad++; printf("FAIL %s (%s species): ", what, known ? "known" : "new"); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int ob, os;                       /* the donor's PC home, when it starts in the PC */
static int ob2 = -1, os2 = -1;           /* a second PC mon, for the item rows */
static int item_a, item_b;               /* the items the two PC mons hold when the journal opens */
static int as_egg;                       /* seed_card: the donor is an Egg */
static void set_item(uint8_t* rec, uint16_t it) { EditMon e; gen3_edit_load(rec, false, &e); em_set_item(&e, it); uint8_t out[100]; gen3_edit_commit(&e, out); memcpy(rec, out, 80); }
static uint16_t item_of(const uint8_t* rec) { EditMon e; gen3_edit_load(rec, false, &e); PkMon m; em_preview(&e, &m); return m.heldItem; }
static int pc_full;                      /* seed_card: no free PC cell anywhere */
typedef struct { uint8_t sb1[sizeof g_sb1], sb2[sizeof g_sb2], pc[G3_PC_BYTES]; } Image;
static Image before, after;
static void snap(Image* im) { memcpy(im->sb1, g_sb1, sizeof im->sb1); memcpy(im->sb2, g_sb2, sizeof im->sb2); memcpy(im->pc, g_pc, G3_PC_BYTES); }
static bool same(const Image* im) { return !memcmp(im->sb1, g_sb1, sizeof im->sb1) && !memcmp(im->sb2, g_sb2, sizeof im->sb2) && !memcmp(im->pc, g_pc, G3_PC_BYTES); }

/* A fresh save with the donor in `where`, `npty` party members in all, the species known or new; the journal open. */
static void seed_card(int where, int npty, int known) {
  memcpy(g_save, seed, sizeof seed); g_vinfo.valid = true; imgf_clear(&g_img); imgf_partial_clear(&g_img); nq = 0; g_xd_key = 0; ledger = down_refuses = 0; said = ""; s_dep.valid = false; memset(&g_rec, 0, sizeof g_rec);
  gen3_read_saveblock1(g_save, g_vinfo.slot, g_sb1); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); memcpy(g_sb2, sec(0), 3968);
  while (party_count(g_sb1, false) > 4) party_release(g_sb1, false, party_count(g_sb1, false) - 1);
  uint32_t base, st; dc_layout(&base, &st); memset(g_sb1 + base, 0, 2 * st);
  PkMon m; ob = os = -1;
  for (int b = 0; b < 14 && ob < 0; b++) for (int s = 0; s < 30; s++) if (pk_decode_mon(pk_box_slot(g_pc, b, s), false, &m) && !m.isEgg && !m.isBadEgg && m.heldItem == 0) { ob = b; os = s; break; }
  if (ob < 0) { printf("no donor\n"); exit(3); }
  memcpy(donor, pk_box_slot(g_pc, ob, os), 80);
  if (where != PC) memset(pk_box_slot(g_pc, ob, os), 0, 80);
  uint8_t rec[100], filler[100]; memcpy(filler, g_sb1 + 0x238, 100); box_to_party(donor, rec);
  int want = npty - (where == PARTY);
  while (party_count(g_sb1, false) > want) party_release(g_sb1, false, party_count(g_sb1, false) - 1);
  while (party_count(g_sb1, false) < want) party_append(g_sb1, false, filler);
  if (where == PARTY) party_append(g_sb1, false, rec);
  if (where == DC) memcpy(g_sb1 + base, donor, 80);
  uint16_t nat = pk_national_no(m.species); pk_dex_set_seen(g_sb1, g_sb2, g_game, nat, known); pk_dex_set_owned(g_sb2, nat, known);
  if (pc_full) for (int b = 0; b < 14; b++) for (int s = 0; s < 30; s++) if (g3_cell_writable(pk_box_slot(g_pc, b, s))) memset(pk_box_slot(g_pc, b, s), 0x33, 80);
  if (item_a || item_b) {
    ob2 = -1;
    for (int b = 0; b < 14 && ob2 < 0; b++) for (int s = 0; s < 30; s++) if ((b != ob || s != os) && pk_decode_mon(pk_box_slot(g_pc, b, s), false, &m) && !m.isEgg && !m.isBadEgg) { ob2 = b; os2 = s; break; }
    set_item(pk_box_slot(g_pc, ob, os), (uint16_t)item_a); set_item(pk_box_slot(g_pc, ob2, os2), (uint16_t)item_b);
  }
  if (as_egg) { EditMon e; gen3_edit_load(pk_box_slot(g_pc, ob, os), false, &e); em_set_egg(&e, true); uint8_t out[100]; gen3_edit_commit(&e, out); memcpy(pk_box_slot(g_pc, ob, os), out, 80); memcpy(donor, out, 80); }
  img_stage_sections(&g_img, 0, g_save, g_vinfo.slot, 0, 0, g_sb2); img_stage_sections(&g_img, 0, g_save, g_vinfo.slot, 1, 4, g_sb1); img_stage_sections(&g_img, 0, g_save, g_vinfo.slot, 5, 13, g_pc);
  imgf_clear(&g_img); memcpy(card, g_save, sizeof card); reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc);
  card_fresh(FM_FAT); rd_fattime_hook = jrn_fattime_filter;
  jrnapp_open(&g_rec, g_save, g_vinfo.slot, g_sb2, false, true, "/Emerald.sav");
  if (jrnapp_state(&g_rec) != JA_OK) { printf("journal not ok %d\n", jrnapp_state(&g_rec)); exit(4); }
  snap(&before);
}

/* A move inside the save: exactly one step, named `name`; `was`/`now` = where the donor is before and after. */
static void one_step(const char* what, int known, bool moved, const char* name, int was, int now) {
  OK(moved, "the move was refused (%s)", said);
  if (!moved) { jrnapp_close(&g_rec); return; }
  OK(g_rec.depth == 0, "a scope was left open (depth %d)", g_rec.depth);
  OK(has() == now, "after the move the donor is at %03d, want %03d", has(), now);
  snap(&after);
  char nm[25] = ""; int rc = app_undo_redo(-1, nm);
  OK(rc == AUR_DONE, "undo returned %d", rc);
  OK(!strcmp(nm, name), "the step is named '%s', want '%s'", nm, name);
  OK(has() == was, "after ONE undo the donor is at %03d, want %03d", has(), was);
  OK(same(&before), "one undo does not give back the SaveBlocks and the PC of before the move");
  rc = app_undo_redo(1, nm);
  OK(rc == AUR_DONE && same(&after), "one redo does not put the whole move back (rc %d, donor at %03d)", rc, has());
  (void)app_undo_redo(-1, nm);
  rc = app_undo_redo(-1, nm);
  OK(rc == AUR_NOTHING, "a second step '%s' lies under the move (rc %d)", nm, rc);
  jrnapp_close(&g_rec);
}
/* A move that deletes a Bank original at the save: a floor. Undo refuses and nothing changes. */
static void bank_floor(const char* what, int known, bool moved, int now) {
  OK(moved, "the move was refused (%s)", said);
  if (!moved) { jrnapp_close(&g_rec); return; }
  OK(g_rec.depth == 0, "a scope was left open (depth %d)", g_rec.depth);
  OK(has() == now && nq == 1, "after the move: donor at %03d, %d Bank deletions queued", has(), nq);
  snap(&after);
  char nm[25] = ""; int rc = app_undo_redo(-1, nm);
  OK(rc != AUR_DONE && same(&after), "undo went past the Bank deletion: rc %d '%s', donor at %03d with the original queued", rc, nm, has());
  jrnapp_close(&g_rec);
}
/* ---- TAKE ITEM / GIVE ITEM (B567 f7): the item is at every moment on exactly one mon or in the hand. ---- */
static bool pc_commit(void) { app_stage_sections(5, 13, g_pc); return true; }
static uint8_t* mon_a(void) { return pk_box_slot(g_pc, ob, os); }
static uint8_t* mon_b(void) { return pk_box_slot(g_pc, ob2, os2); }
#define ITEMS_ARE(a, b, h, why) OK(item_of(mon_a()) == (a) && item_of(mon_b()) == (b) && (g_item_held ? g_item_clip : 0) == (h), "%s: A holds %d, B %d, hand %d; want %d %d %d", why, item_of(mon_a()), item_of(mon_b()), g_item_held ? g_item_clip : 0, (a), (b), (h))
static void item_seed(int a, int b, int known) { item_a = a; item_b = b; g_item_held = 0; g_item_clip = 0; seed_card(PC, 4, known); item_a = item_b = 0; }
static void carried(const char* what, int known) {   /* with an item in the hand: undo and jump refuse, nothing moves */
  snap(&after); uint16_t h = g_item_clip; char nm[25] = ""; int moved = 7;
  int rc = app_undo_redo(-1, nm); OK(rc == AUR_ITEM && same(&after) && g_item_clip == h, "undo while carried: rc %d '%s'", rc, nm);
  rc = app_undo_redo(1, nm); OK(rc == AUR_ITEM && same(&after), "redo while carried: rc %d", rc);
  rc = app_history_jump(0, nm, &moved); OK(rc == AUR_ITEM && moved == 0 && same(&after), "History jump while carried: rc %d, %d moved", rc, moved);
}
/* one undo gives back the start, one redo the end, and nothing lies under it */
static void item_step(const char* what, int known, int a, int b, int a2, int b2) {
  char nm[25] = ""; snap(&after);
  int rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE, "undo returned %d", rc);
  ITEMS_ARE(a, b, 0, "after ONE undo"); OK(same(&before), "one undo does not give back the image");
  rc = app_undo_redo(1, nm); ITEMS_ARE(a2, b2, 0, "after ONE redo"); OK(rc == AUR_DONE && same(&after), "one redo does not give back the end (rc %d)", rc);
  (void)app_undo_redo(-1, nm);
  rc = app_undo_redo(-1, nm); OK(rc == AUR_NOTHING, "a second step '%s' lies under (rc %d)", nm, rc);
}
static void item_rows(int known) {
  const char* what = "Take A, Give B (B empty)";
  item_seed(13, 0, known); OK(app_take_item(mon_a(), false, false, pc_commit), "take refused"); ITEMS_ARE(0, 0, 13, "taken"); carried(what, known);
  OK(app_give_item(mon_b(), false, false, pc_commit), "give refused"); ITEMS_ARE(0, 13, 0, "given"); item_step(what, known, 13, 0, 0, 13); jrnapp_close(&g_rec);
  what = "Take A, Give B (swap), Give A";
  item_seed(13, 25, known); app_take_item(mon_a(), false, false, pc_commit); app_give_item(mon_b(), false, false, pc_commit); ITEMS_ARE(0, 13, 25, "swapped"); carried(what, known);
  app_give_item(mon_a(), false, false, pc_commit); ITEMS_ARE(25, 13, 0, "re-homed"); item_step(what, known, 13, 25, 25, 13); jrnapp_close(&g_rec);
  what = "Take A, Give B (swap), hand lost at the close";
  item_seed(13, 25, known); app_take_item(mon_a(), false, false, pc_commit); app_give_item(mon_b(), false, false, pc_commit); g_item_held = false; g_item_clip = 0;
  { char nm[25] = ""; int rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE, "undo returned %d", rc); ITEMS_ARE(13, 25, 0, "after one undo"); } jrnapp_close(&g_rec);
  what = "two Take/Give rounds";
  item_seed(13, 0, known); app_take_item(mon_a(), false, false, pc_commit); app_give_item(mon_b(), false, false, pc_commit); app_take_item(mon_b(), false, false, pc_commit); app_give_item(mon_a(), false, false, pc_commit);
  { char nm[25] = ""; int rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE, "undo returned %d", rc); ITEMS_ARE(0, 13, 0, "one press takes back the LAST round only");
    rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE, "undo returned %d", rc); ITEMS_ARE(13, 0, 0, "the second press the first round"); } jrnapp_close(&g_rec);
}


static void reopen(void);
/* B570: one undo never leaves an item nowhere. An "edit" is one recorded step that moves no item (a PC cell no row looks at). */
static int edit_v;
static void edit_slot(int slot, int cells) {
  app_step_begin("Release"); memset(pk_box_slot(g_pc, 13, slot), 1 + ++edit_v % 100, 80 * cells); app_stage_sections(5, 13, g_pc); app_step_end();
}
static void edit(void) { edit_slot(29, 1); }
static void transfer(void) { app_journal_cross(); edit_slot(28, 1); }   /* what a transfer does: the next recorded step is a floor */
static void take_a(void) { (void)app_take_item(mon_a(), false, false, pc_commit); }
static void give_b(void) { (void)app_give_item(mon_b(), false, false, pc_commit); }
/* one press is refused with words and nothing at all moves */
static void span_refused(const char* what, int known) {
  char nm[25] = ""; uint32_t c = jrnapp_cursor(); snap(&after);
  int rc = app_undo_redo(-1, nm);
  OK(rc == AUR_FLOOR && !strcmp(nm, "Give item"), "want a refusal, got rc %d '%s'", rc, nm);
  OK(same(&after) && jrnapp_cursor() == c, "the refused press moved something (A %d B %d)", item_of(mon_a()), item_of(mon_b()));
}
/* one press takes the whole span back to the start, one redo brings it all again */
static void span_undone(const char* what, int known, const char* name) {
  char nm[25] = ""; snap(&after);
  int rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE && !strcmp(nm, name), "undo rc %d '%s', want '%s'", rc, nm, name);
  OK(same(&before), "one undo does not give back the start (A %d B %d)", item_of(mon_a()), item_of(mon_b()));
  nm[0] = 0; rc = app_undo_redo(1, nm); OK(rc == AUR_DONE && same(&after) && !strcmp(nm, name), "one redo: rc %d '%s'", rc, nm);
}
static void span_rows(int known) {
  char nm[25] = ""; int rc;
  const char* what = "an edit between Take and Give";
  item_seed(13, 0, known); take_a(); edit(); give_b(); span_undone(what, known, "Give item +1"); jrnapp_close(&g_rec);
  what = "a Bank transfer between Take and Give";
  item_seed(13, 0, known); take_a(); OK(party_place_held(donor, 4, 3, 7, true, false, NULL), "transfer refused"); give_b(); ITEMS_ARE(0, 13, 0, "given"); span_refused(what, known);
  (void)jrnapp_flush(); memcpy(card, g_save, sizeof card); reopen(); ITEMS_ARE(0, 13, 0, "reopened"); span_refused(what, known); jrnapp_close(&g_rec);
  what = "Take, transfer, 3 edits, Give";
  item_seed(13, 0, known); take_a(); transfer(); edit(); edit(); edit(); give_b(); span_refused(what, known); jrnapp_close(&g_rec);
  what = "a chain between Take and Give";
  item_seed(13, 0, known); take_a(); edit_slot(0, 20); give_b(); span_refused(what, known); jrnapp_close(&g_rec);
  what = "a step lost between Take and Give (the numbers skip)";        /* the engine's own undo: the app's refuses while a hand holds */
  item_seed(13, 0, known); take_a(); edit(); OK(jrnapp_step(-1, nm) == 0, "engine undo"); reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); give_b(); span_refused(what, known); jrnapp_close(&g_rec);
  what = "two hands, one inside the other";
  { BoxSource pc = { 0, app_mark_pc_dirty };
    item_seed(13, 25, known); take_a(); item_put(&pc, mon_b(), 0, 0, "Take item"); item_put(&pc, mon_a(), 0, 25, "Give item"); give_b(); ITEMS_ARE(25, 13, 0, "crossed over");
    span_undone(what, known, "Give item"); jrnapp_close(&g_rec); }
  what = "a span of 64 steps";
  item_seed(13, 0, known); take_a(); for (int i = 0; i < 62; i++) edit(); give_b(); span_undone(what, known, "Give item +62"); jrnapp_close(&g_rec);
  what = "a span of 65 steps";
  item_seed(13, 0, known); take_a(); for (int i = 0; i < 63; i++) edit(); give_b(); span_refused(what, known); jrnapp_close(&g_rec);
  what = "a Give with no Take on the card";
  { BoxSource pc = { 0, app_mark_pc_dirty };
    item_seed(13, 0, known); edit(); item_put(&pc, mon_b(), 0, 13, "Give item"); span_refused(what, known); jrnapp_close(&g_rec); }
  what = "an empty history";
  item_seed(13, 0, known); snap(&after); rc = app_undo_redo(-1, nm); OK(rc == AUR_NOTHING && same(&after), "rc %d", rc); jrnapp_close(&g_rec);
  what = "the steps before the Take and after the Give are not taken along";
  item_seed(13, 0, known); edit(); take_a(); give_b(); edit_slot(27, 1);
  rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE && !strcmp(nm, "Release"), "rc %d '%s'", rc, nm); ITEMS_ARE(0, 13, 0, "only the step after");
  rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE && !strcmp(nm, "Give item") && pk_box_slot(g_pc, 13, 29)[0] == 1 + (edit_v - 1) % 100, "rc %d '%s'", rc, nm); ITEMS_ARE(13, 0, 0, "the span");
  rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE && same(&before), "rc %d", rc); jrnapp_close(&g_rec);
  what = "a step in the middle refuses";
  item_seed(13, 0, known); take_a(); edit(); give_b();
  { uint32_t p = 4 + (13 * 30 + 29) * 80; sec(5 + (int)(p / 3968))[p % 3968] ^= 0x40; }   /* the edit no longer matches its record */
  reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); snap(&after);
  rc = app_undo_redo(-1, nm); reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc);
  OK(rc == AUR_DIVERGED && same(&after), "rc %d, the applied Give was not rolled back (B %d)", rc, item_of(mon_b())); jrnapp_close(&g_rec);
  what = "one card read fails in the walk";
  { int refused = 0, done = 0; long k;
    for (k = 0; k < 400 && done < 3; k++) {
      item_seed(13, 0, known); take_a(); edit(); give_b(); (void)jrnapp_flush(); snap(&after);
      rd_fail_read_at = k; rc = app_undo_redo(-1, nm); done += rd_fail_read_at >= 0; rd_fail_read_at = -1;   /* still armed = the press needed fewer reads */
      if (rc == AUR_DONE) OK(same(&before), "read %ld: a press that 'worked' left A %d B %d", k, item_of(mon_a()), item_of(mon_b()));
      else if (rc != AUR_HALF) { refused++; OK(same(&after), "read %ld: refused (rc %d) but moved", k, rc); }   /* HALF = the fault hit a step's own cursor marker while APPLYING (the engine's limit for every group, warned on screen); not the walk */
      jrnapp_close(&g_rec);
    }
    OK(refused >= 3 && k < 400, "the sweep: %d refused, %ld reads", refused, k); }
}

/* B570: a History jump may not END inside a span either. c0 = an edit, c1 = the Take, c2 = an edit, c3 = the Give, c4 = an edit (the tip). */
static void jump_no(const char* what, int known, uint32_t to) {
  char nm[25] = ""; int moved = 7; uint32_t c = jrnapp_cursor(); snap(&after);
  int rc = app_history_jump(to, nm, &moved);
  OK(rc == AUR_FLOOR && moved == 0 && !strcmp(nm, "Give item"), "jump to %u: rc %d, %d moved, '%s'; want a refusal", (unsigned)to, rc, moved, nm);
  OK(same(&after) && jrnapp_cursor() == c, "jump to %u moved something (A %d B %d)", (unsigned)to, item_of(mon_a()), item_of(mon_b()));
}
static void jump_ok(const char* what, int known, uint32_t to, int n, int a, int b) {
  char nm[25] = ""; int moved = 7;
  int rc = app_history_jump(to, nm, &moved);
  OK(rc == AUR_DONE && moved == n && jrnapp_cursor() == to, "jump to %u: rc %d, %d moved (want %d), cursor %u", (unsigned)to, rc, moved, n, (unsigned)jrnapp_cursor());
  ITEMS_ARE(a, b, 0, "after the jump");
}
static void jump_rows(int known) {
  uint32_t c0, c1, c2, c3, c4;
  const char* what = "History jumps around a span";
  item_seed(13, 0, known); edit(); c0 = jrnapp_cursor(); take_a(); c1 = jrnapp_cursor(); edit(); c2 = jrnapp_cursor(); give_b(); c3 = jrnapp_cursor(); edit_slot(27, 1); c4 = jrnapp_cursor();
  jump_no(what, known, c2); jump_no(what, known, c1);          /* one row below the Give; onto the Take */
  jump_ok(what, known, c3, 1, 0, 13);                          /* control: only the step above the Give */
  jump_no(what, known, c2);
  jump_ok(what, known, c0, 3, 13, 0);                          /* past the whole span */
  jump_no(what, known, c1); jump_no(what, known, c2);          /* redo: ends inside */
  jump_ok(what, known, c3, 3, 0, 13);
  jump_ok(what, known, c0, 3, 13, 0); jump_ok(what, known, c4, 4, 0, 13);   /* to the tip */
  jump_ok(what, known, 0, 5, 13, 0);
  jrnapp_close(&g_rec);
  what = "a History jump below a transfer inside a span";
  item_seed(13, 0, known); edit(); c0 = jrnapp_cursor(); take_a(); transfer(); c2 = jrnapp_cursor(); give_b(); edit_slot(27, 1); c4 = jrnapp_cursor();
  jump_no(what, known, c2); jump_no(what, known, c0); jump_no(what, known, 0); OK(jrnapp_cursor() == c4, "cursor %u", (unsigned)jrnapp_cursor()); jrnapp_close(&g_rec);
  what = "History jumps around a swap whose hand was lost";
  item_seed(13, 25, known); edit(); c0 = jrnapp_cursor(); take_a(); c1 = jrnapp_cursor(); give_b(); g_item_held = 0; g_item_clip = 0;
  jump_no(what, known, c1); jump_ok(what, known, c0, 2, 13, 25);
  { char nm[25] = ""; int moved = 7; snap(&after); int rc = app_history_jump(c1, nm, &moved);   /* redo onto the Take: the lone tail is cut anyway, nothing moves */
    OK(rc != AUR_DONE && moved == 0 && same(&after), "rc %d, %d moved", rc, moved); }
  jrnapp_close(&g_rec);
  what = "History jumps in nested spans";
  { BoxSource pc = { 0, app_mark_pc_dirty };
    item_seed(13, 25, known); edit(); c0 = jrnapp_cursor(); take_a(); item_put(&pc, mon_b(), 0, 0, "Take item"); c2 = jrnapp_cursor(); item_put(&pc, mon_a(), 0, 25, "Give item"); c3 = jrnapp_cursor(); give_b();
    jump_no(what, known, c3); jump_no(what, known, c2); jump_ok(what, known, c0, 4, 13, 25); jump_no(what, known, c3); jrnapp_close(&g_rec); }
}

/* B573: a History jump may not rest between the halves of a monster swap. X sits in slot A, Y in slot B: "Swap" puts X on Y's slot (Y in the hand),
 * "Box move" puts Y down in A. A chain has two "Swap" steps before its "Box move". */
static void reread(void);
#define SW_A (13 * 30 + 27)
static void sw_step(const char* name, int to, int v, int clr) {
  app_step_begin(name);
  memset(pk_box_slot(g_pc, to / 30, to % 30), v, 80);
  if (clr >= 0) memset(pk_box_slot(g_pc, clr / 30, clr % 30), 0, 80);
  app_stage_sections(5, 13, g_pc); app_step_end(); reread();
}
static void jump_half(const char* what, int known, uint32_t to) {
  char nm[25] = ""; int moved = 7; uint32_t c = jrnapp_cursor(); static uint8_t was[sizeof g_save]; memcpy(was, g_save, sizeof was);
  int rc = app_history_jump(to, nm, &moved); reread();
  OK(rc == AUR_FLOOR && moved == 0 && !strcmp(nm, "half a swap"), "jump to %u: rc %d, %d moved, '%s'; want a refusal", (unsigned)to, rc, moved, nm);
  OK(!memcmp(was, g_save, sizeof was) && jrnapp_cursor() == c, "jump to %u moved something (cursor %u)", (unsigned)to, (unsigned)jrnapp_cursor());
}
static void jump_whole(const char* what, int known, uint32_t to, int n, const uint8_t* want) {
  char nm[25] = ""; int moved = 7; int rc = app_history_jump(to, nm, &moved); reread();
  OK(rc == AUR_DONE && moved == n && jrnapp_cursor() == to && !memcmp(want, g_save, sizeof g_save), "jump to %u: rc %d, %d moved (want %d), cursor %u", (unsigned)to, rc, moved, n, (unsigned)jrnapp_cursor());
}
static void swap_rows(int known) {
  static uint8_t i0[sizeof g_save], i2[sizeof g_save], i3[sizeof g_save];
  uint32_t c0, h, c2, c3;
  const char* what = "B573: jumps around a swap";
  item_seed(13, 0, known); sw_step("Setup", SW_A, 3, -1); sw_step("Setup", SW_A + 1, 7, -1); c0 = jrnapp_cursor(); memcpy(i0, g_save, sizeof i0);
  sw_step("Swap", SW_A + 1, 3, SW_A); h = jrnapp_cursor(); sw_step("Box move", SW_A, 7, -1); c2 = jrnapp_cursor(); memcpy(i2, g_save, sizeof i2);
  edit(); c3 = jrnapp_cursor(); memcpy(i3, g_save, sizeof i3);
  jump_half(what, known, h);                             /* down to it */
  jump_whole(what, known, c2, 1, i2);                    /* the neighbour above */
  jump_whole(what, known, c0, 2, i0);                    /* the neighbour below, across the whole swap */
  jump_half(what, known, h);                             /* up to it */
  jump_whole(what, known, c3, 3, i3);
  what = "B573: one card read fails in a jump onto the older half";
  { long k; int refused = 0; static uint8_t was[sizeof g_save]; (void)jrnapp_flush(); memcpy(was, g_save, sizeof was);
    for (k = 0; k < 60; k++) {
      char nm[25] = ""; int moved = 7, rc;
      rd_fail_read_at = k; rc = app_history_jump(h, nm, &moved); rd_fail_read_at = -1; reread();
      OK(rc != AUR_DONE && moved == 0 && jrnapp_cursor() == c3 && !memcmp(was, g_save, sizeof was), "read %ld: rc %d, %d moved, cursor %u", k, rc, moved, (unsigned)jrnapp_cursor());
      refused += rc != AUR_DONE;
    }
    OK(refused == 60, "%d refused", refused); }
  jrnapp_close(&g_rec);
  what = "B573: jumps around a chained swap";
  item_seed(13, 0, known); sw_step("Setup", SW_A, 3, -1); sw_step("Setup", SW_A + 1, 7, -1); sw_step("Setup", SW_A + 2, 9, -1); c0 = jrnapp_cursor(); memcpy(i0, g_save, sizeof i0);
  sw_step("Swap", SW_A + 1, 3, SW_A); h = jrnapp_cursor(); sw_step("Swap", SW_A + 2, 7, -1); c2 = jrnapp_cursor(); sw_step("Box move", SW_A, 9, -1); c3 = jrnapp_cursor(); memcpy(i3, g_save, sizeof i3);
  jump_half(what, known, c2); jump_half(what, known, h);
  jump_whole(what, known, c0, 3, i0);
  jump_half(what, known, h); jump_half(what, known, c2);
  jump_whole(what, known, c3, 3, i3);
  jrnapp_close(&g_rec);
}

/* B570 fix round: what the redo's look-ahead must and must not take. */
static void take_b(void) { (void)app_take_item(mon_b(), false, false, pc_commit); }
static void give_a(void) { (void)app_give_item(mon_a(), false, false, pc_commit); }
static void reread(void) { reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); }
static void ahead_rows(int known) {
  char nm[25] = ""; int rc; uint32_t tip;
  const char* what = "Take, chain, Give: jump down, then redo";
  item_seed(13, 0, known); take_a(); edit_slot(0, 20); give_b(); tip = jrnapp_cursor();
  jump_ok(what, known, 0, 3, 13, 0); snap(&after);
  rc = app_undo_redo(1, nm); reread();
  OK(rc == AUR_FLOOR && !strcmp(nm, "Give item") && same(&after) && jrnapp_cursor() == 0, "rc %d '%s', cursor %u, A %d B %d", rc, nm, (unsigned)jrnapp_cursor(), item_of(mon_a()), item_of(mon_b()));
  jump_ok(what, known, tip, 3, 0, 13); jrnapp_close(&g_rec);
  what = "a span that cannot be one press lies above";
  item_seed(13, 0, known); take_a(); give_b(); take_b(); edit_slot(0, 20); give_a();
  jump_ok(what, known, 0, 5, 13, 0);
  rc = app_undo_redo(1, nm); OK(rc == AUR_DONE && !strcmp(nm, "Give item"), "rc %d '%s'", rc, nm); ITEMS_ARE(0, 13, 0, "the lower span only"); jrnapp_close(&g_rec);
  what = "a longer span lies above";
  item_seed(13, 0, known); take_a(); give_b(); take_b(); edit(); give_a();
  jump_ok(what, known, 0, 5, 13, 0);
  rc = app_undo_redo(1, nm); OK(rc == AUR_DONE && !strcmp(nm, "Give item") && jrnapp_cursor() == 2, "rc %d '%s', cursor %u", rc, nm, (unsigned)jrnapp_cursor()); ITEMS_ARE(0, 13, 0, "the lower span only");
  jrnapp_close(&g_rec);
  what = "a Swap inside a span is not counted by +N";
  item_seed(13, 25, known); take_a(); edit(); give_b(); give_a(); ITEMS_ARE(25, 13, 0, "crossed over"); span_undone(what, known, "Give item +1"); jrnapp_close(&g_rec);
  what = "a Take with no Give can be redone";
  item_seed(13, 0, known); take_a(); g_item_held = 0; g_item_clip = 0;
  rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE, "undo rc %d", rc);
  rc = app_undo_redo(1, nm); OK(rc == AUR_DONE && !strcmp(nm, "Take item"), "redo rc %d '%s'", rc, nm); ITEMS_ARE(0, 0, 0, "taken again"); jrnapp_close(&g_rec);
  what = "the load re-applies what lies below a transfer inside a span";   /* the span test is the History jump's, never the load's */
  { uint32_t av = 0;
    item_seed(13, 0, known); edit(); take_a(); transfer(); give_b(); reopen();
    uint32_t n = jrnapp_offer(&av, nm); rc = jrnapp_reapply(); reread();
    OK(n && rc == 1 && jrnapp_cursor() == 1, "offered %u, re-applied %d, cursor %u", (unsigned)n, rc, (unsigned)jrnapp_cursor()); ITEMS_ARE(13, 0, 0, "the edit only"); jrnapp_close(&g_rec); }
}
/* B570: ONE failed card read (or write) anywhere in a press: it works whole, or nothing moves; History stays on; a card fault is never called a floor. */
static void fault_sweep(const char* what, int known, int dir, int steps, int write, int cells) {
  long k; int done = 0, refused = 0; char nm[25] = "";
  for (k = 0; k < 2000; k++) {
    Image start, end;
    item_seed(13, 0, known); snap(&start); take_a(); for (int i = 2; i < steps; i++) edit_slot(20, cells); give_b(); snap(&end); (void)jrnapp_flush();
    if (dir > 0) { OK(app_undo_redo(-1, nm) == AUR_DONE, "the undo before"); (void)jrnapp_flush(); }
    long* at = write ? &rd_fail_at : &rd_fail_read_at;
    *at = k; int rc = app_undo_redo(dir, nm); bool hit = *at < 0; *at = -1; reread();
    const Image* from = dir < 0 ? &end : &start; const Image* to = dir < 0 ? &start : &end;
    if (!hit) { OK(rc == AUR_DONE && same(to), "unfaulted press: rc %d", rc); jrnapp_close(&g_rec); break; }
    OK(rc == AUR_DONE ? same(to) : same(from) && rc != AUR_FLOOR, "fault %ld: rc %d '%s' left A %d B %d", k, rc, nm, item_of(mon_a()), item_of(mon_b()));
    if (rc == AUR_DONE) done++;
    else {
      refused++;
      OK(jrnapp_state(&g_rec) == JA_OK, "fault %ld: History is off (state %d)", k, jrnapp_state(&g_rec));
      rc = app_undo_redo(dir, nm); reread(); OK(rc == AUR_DONE && same(to), "fault %ld: the next press: rc %d '%s'", k, rc, nm);
    }
    jrnapp_close(&g_rec);
  }
  OK(k < 2000 && (write || refused >= 3), "the sweep: %d refused, %d done, %ld faults", refused, done, k);
}
static void fault_rows(int known) {
  fault_sweep("one failed read, redo of 2 steps", known, 1, 2, 0, 1);
  fault_sweep("one failed read, redo of 3 steps", known, 1, 3, 0, 1);
  fault_sweep("one failed read, undo of 3 steps", known, -1, 3, 0, 1);
  fault_sweep("one failed write, undo of 3 steps", known, -1, 3, 1, 1);
  fault_sweep("one failed read, redo of a span over several sectors", known, 1, 10, 0, 2);
  fault_sweep("one failed read, undo of a span over several sectors", known, -1, 10, 0, 2);
  fault_sweep("one failed write, redo of 3 steps", known, 1, 3, 1, 1);
}

/* B572: the newest step (the Give) is still only in RAM when the undo begins. A card fault must never throw it away: the jump or the press
 * either moves (and the tip stays 3) or refuses. sticky = every read from the k-th on fails; else exactly one. */
static void pending_sweep(const char* what, int known, int press, int sticky) {
  long k; int refused = 0, moved_ok = 0;
  for (k = 0; k < 100; k++) {
    char nm[25] = ""; int moved = 0, rc;
    item_seed(13, 0, known); edit(); uint32_t c0 = jrnapp_cursor(); take_a(); (void)jrnapp_flush(); give_a();
    OK(jrnapp_tip() == 3 && jrnapp_cursor() == 3, "the setup: cursor %u tip %u", (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
    long* at = sticky ? &rd_fail_reads_after : &rd_fail_read_at;
    *at = k; rc = press ? app_undo_redo(-1, nm) : app_history_jump(c0, nm, &moved); *at = -1; reread();
    OK(jrnapp_tip() == 3, "read %ld: the Give is gone from the history (rc %d, cursor %u tip %u)", k, rc, (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
    if (rc == AUR_DONE) moved_ok++; else refused++;
    jrnapp_close(&g_rec);
  }
  OK(refused >= 3 && (sticky || moved_ok >= 3), "the sweep: %d refused, %d moved", refused, moved_ok);
}
static void pending_rows(int known) {
  pending_sweep("B572: History jump, one failed read", known, 0, 0);
  pending_sweep("B572: History jump, the card stops answering", known, 0, 1);
  pending_sweep("B572: undo press, one failed read", known, 1, 0);
  pending_sweep("B572: undo press, the card stops answering", known, 1, 1);
}

/* B570: a step that was only PARTLY applied ends the press at once (the caller latches the image); no further step is taken. */
static void torn_press(const char* what, int known, int dir, int a, int b, int c, int calls) {
  char nm[25] = "";
  item_seed(13, 0, known); take_a(); edit(); give_b();
  if (dir > 0) { OK(app_undo_redo(-1, nm) == AUR_DONE, "the undo before"); }
  inj[0] = a; inj[1] = b; inj[2] = c; inj[3] = 0; inj_n = 0; engine_calls = 0;
  int rc = app_undo_redo(dir, nm);
  OK(rc == AUR_PARTIAL && engine_calls == calls, "rc %d '%s' after %d engine calls, want partial after %d", rc, nm, engine_calls, calls);
  inj[0] = inj[1] = inj[2] = 0; jrnapp_close(&g_rec);
}
static void torn_rows(int known) {
  torn_press("torn: the first step of an undo", known, -1, JRN_E_TORN, 0, 0, 1);
  torn_press("torn: a later step of an undo", known, -1, 0, JRN_E_TORN, 0, 2);
  torn_press("torn: the first step of a redo", known, 1, JRN_E_TORN, 0, 0, 1);
  torn_press("torn: a later step of a redo", known, 1, 0, JRN_E_TORN, 0, 2);
  torn_press("torn: the roll back of a refused step", known, -1, 0, JRN_E_DIVERGED, JRN_E_TORN, 3);
}
/* B570: the redo chord looks 64 steps ahead for the Give. Past that it must not leave the Take applied alone. */
static void cap_rows(int known) {
  for (int extra = 62; extra <= 70; extra += extra == 62 ? 1 : 7) {   /* the tip is 64, 65 and 72 steps above the cursor */
    uint32_t c0, tip; char nm[25] = ""; int rc;
    const char* what = "redo at the hop cap";
    item_seed(13, 0, known); edit(); c0 = jrnapp_cursor(); take_a(); give_b(); for (int i = 0; i < extra; i++) edit(); tip = jrnapp_cursor();
    jump_ok(what, known, c0, extra + 2, 13, 0); snap(&after);
    rc = app_undo_redo(1, nm);
    if (extra == 62) { OK(rc == AUR_DONE && !strcmp(nm, "Give item"), "at 64: rc %d '%s'", rc, nm); ITEMS_ARE(0, 13, 0, "at 64"); }
    else {
      OK(rc == AUR_FLOOR && !strcmp(nm, "Take item"), "past the cap: rc %d '%s'", rc, nm);
      OK(same(&after) && jrnapp_cursor() == c0, "past the cap the press moved something (A %d B %d)", item_of(mon_a()), item_of(mon_b()));
      jump_ok(what, known, tip, extra + 2, 0, 13);
    }
    jrnapp_close(&g_rec);
  }
}

/* An item stays on the side it was taken from: a Bank write is made at once and records no step, so a give across the two could not be undone. */
static uint8_t bank_mon[80], bank_card[80];
static bool bank_commit(void) { memcpy(bank_card, bank_mon, 80); return true; }
static void bank_rows(int known) {
  char nm[25] = ""; int rc;
  const char* what = "Take in the save, Give in the Bank";
  item_seed(13, 0, known); memcpy(bank_mon, mon_b(), 80); bank_commit(); said = "";
  app_take_item(mon_a(), false, false, pc_commit);
  OK(!app_give_item(bank_mon, false, true, bank_commit) && *said, "the give across was not refused with words"); ITEMS_ARE(0, 0, 13, "still in the hand");
  OK(item_of(bank_card) == 0, "the Bank mon holds %d", item_of(bank_card));
  app_give_item(mon_a(), false, false, pc_commit); rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE && item_of(bank_card) == 0, "undo rc %d", rc); ITEMS_ARE(13, 0, 0, "after one undo"); jrnapp_close(&g_rec);
  what = "Take in the Bank, Give in the save";
  item_seed(0, 0, known); memcpy(bank_mon, mon_b(), 80); set_item(bank_mon, 13); bank_commit(); said = "";
  app_take_item(bank_mon, false, true, bank_commit);
  OK(!app_give_item(mon_b(), false, false, pc_commit) && *said, "the give across was not refused with words"); ITEMS_ARE(0, 0, 13, "still in the hand"); OK(same(&before), "the refused give changed the save");
  what = "Bank to Bank";
  OK(app_give_item(bank_mon, false, true, bank_commit) && item_of(bank_card) == 13 && !g_item_held, "Bank to Bank: card %d", item_of(bank_card));
  rc = app_undo_redo(-1, nm); OK(rc == AUR_NOTHING && same(&before), "a Bank give recorded a step '%s' (rc %d)", nm, rc); jrnapp_close(&g_rec);
}
/* The box's own item cursor: pick up + place, and pick up + swap + place, are one undo too. */
static void cursor_rows(int known) {
  const char* what = "item cursor: pick A, place B"; BoxSource pc = { 0, app_mark_pc_dirty };
  item_seed(13, 0, known); item_put(&pc, mon_a(), 0, 0, "Take item"); item_put(&pc, mon_b(), 0, 13, "Give item"); item_step(what, known, 13, 0, 0, 13); jrnapp_close(&g_rec);
  what = "item cursor: pick A, swap B, place A";
  item_seed(13, 25, known); item_put(&pc, mon_a(), 0, 0, "Take item"); item_put(&pc, mon_b(), 0, 13, "Swap item"); item_put(&pc, mon_a(), 0, 25, "Give item"); item_step(what, known, 13, 25, 25, 13); jrnapp_close(&g_rec);
}

/* B567 f8: a Bank write the card refused: the record and the hand are as before, and it is said. */
static bool bank_fail(void) { return false; }
static void bank_fail_rows(int known) {
  const char* what = "Bank TAKE, the write fails"; uint8_t was[80];
  item_seed(0, 0, known); memcpy(bank_mon, mon_b(), 80); set_item(bank_mon, 13); memcpy(was, bank_mon, 80); said = ""; reverts = 0;
  OK(!app_take_item(bank_mon, false, true, bank_fail) && !strcmp(said, "NOT SAVED") && reverts == 1, "not refused with words");
  OK(!memcmp(was, bank_mon, 80) && !g_item_held, "item %d, hand %d", item_of(bank_mon), g_item_held);
  what = "Bank GIVE, the write fails";
  OK(app_take_item(bank_mon, false, true, bank_commit) && g_item_held == 2, "the take did not land"); set_item(bank_mon, 25); memcpy(was, bank_mon, 80); said = "";
  OK(!app_give_item(bank_mon, false, true, bank_fail) && !strcmp(said, "NOT SAVED"), "not refused with words");
  OK(!memcmp(was, bank_mon, 80) && g_item_held == 2 && g_item_clip == 13, "item %d, hand %d of side %d", item_of(bank_mon), g_item_clip, g_item_held);
  jrnapp_close(&g_rec);
}
/* B567 f8: the power goes with only the take on the card: the load never offers it (the item would be on no Pokemon). */
static bool cut_commit(void) { app_stage_sections(5, 13, g_pc); return false; }   /* the step is staged; the .sav write never happens */
static void reopen(void) {
  (void)jrnapp_flush(); jrnapp_close(&g_rec); memcpy(g_save, card, sizeof card); g_item_held = 0; g_item_clip = 0; reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); imgf_clear(&g_img);
  jrnapp_open(&g_rec, g_save, g_vinfo.slot, g_sb2, false, true, "/Emerald.sav");
}
static void cut_rows(int known) {
  const char* what = "menu TAKE cut before the .sav write"; uint32_t av = 0; char nm[25] = ""; BoxSource pc = { 0, app_mark_pc_dirty };
  item_seed(13, 0, known); app_take_item(mon_a(), false, false, cut_commit); reopen();
  OK(jrnapp_offer(&av, nm) == 0 && jrnapp_cutoff() == 1, "offered %d, cut %d", (int)av, (int)jrnapp_cutoff()); ITEMS_ARE(13, 0, 0, "after the load"); jrnapp_close(&g_rec);
  what = "item cursor pick, place, undo, power off in the box";
  item_seed(13, 0, known); item_put(&pc, mon_a(), 0, 0, "Take item"); item_put(&pc, mon_b(), 0, 13, "Give item"); (void)app_undo_redo(-1, nm);
  jrnapp_close(&g_rec); memcpy(g_save, card, sizeof card); reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); imgf_clear(&g_img); jrnapp_open(&g_rec, g_save, g_vinfo.slot, g_sb2, false, true, "/Emerald.sav");
  { uint32_t n = jrnapp_offer(&av, nm); if (n) { (void)jrnapp_reapply(); reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); } }
  OK(item_of(mon_a()) + item_of(mon_b()) == 13, "after the load A %d B %d", item_of(mon_a()), item_of(mon_b())); jrnapp_close(&g_rec);
  what = "a whole take + give, not saved, power off";                 /* control: a whole run is still offered */
  item_seed(13, 0, known); item_put(&pc, mon_a(), 0, 0, "Take item"); item_put(&pc, mon_b(), 0, 13, "Give item"); reopen();
  OK(jrnapp_offer(&av, nm) == 2 && jrnapp_reapply() >= 0, "offered %d", (int)av); reload_saveblocks(); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); ITEMS_ARE(0, 13, 0, "re-applied"); jrnapp_close(&g_rec);
}

/* B570-D: the load after a power cut, through the real app_journal_offer / app_journal_cutoff_note (app_journal_load's two calls). */
static uint32_t ld_n, ld_av;
static void load(void) {
  char stop[25]; uint32_t av = 0; q1[0] = box1[0] = box2[0] = 0; said = "";
  ld_n = jrnapp_offer(&av, stop); ld_av = av;
  if (ld_n) app_journal_offer(ld_n, av, stop); else app_journal_cutoff_note();
  reread();
}
static void save_now(void) { memcpy(card, g_save, sizeof card); (void)jrnapp_flush(); jrnapp_mark_saved(); }
static void swap_mon(void) { app_step_begin("Swap"); memset(pk_box_slot(g_pc, 13, 27), 7, 80); app_stage_sections(5, 13, g_pc); app_step_end(); }
static void kept_refuses(const char* what, int known) {   /* the chord twice and the History jump to the tip: nothing moves, not one byte */
  static uint8_t was[sizeof g_save]; char nm[25] = ""; int moved = 7; uint32_t c = jrnapp_cursor(), tip = jrnapp_tip();
  memcpy(was, g_save, sizeof was); snap(&after);
  for (int i = 0; i < 2; i++) { int rc = app_undo_redo(1, nm); reread(); OK(rc != AUR_DONE && same(&after) && !memcmp(was, g_save, sizeof was) && jrnapp_cursor() == c, "redo chord %d: rc %d '%s', cursor %u, A %d B %d", i + 1, rc, nm, (unsigned)jrnapp_cursor(), item_of(mon_a()), item_of(mon_b())); }
  int rc = app_history_jump(tip, nm, &moved); reread();
  OK(rc != AUR_DONE && moved == 0 && same(&after) && !memcmp(was, g_save, sizeof was), "History jump to the tip: rc %d, %d moved, A %d B %d", rc, moved, item_of(mon_a()), item_of(mon_b()));
}
#define SAYS(buf, want) OK(!strcmp(buf, want), "says '%s', want '%s'", buf, want)
static void load_rows(int known) {
  uint32_t c1; char nm[25] = ""; int rc;
  const char* what = "1: edit, Take, edit, cut";
  item_seed(13, 0, known); edit(); c1 = jrnapp_cursor(); take_a(); edit(); reopen(); answer = 1; load();
  OK(ld_n == 1 && ld_av == 1 && jrnapp_cursor() == c1, "offered %u (%u now), cursor %u", (unsigned)ld_n, (unsigned)ld_av, (unsigned)jrnapp_cursor()); ITEMS_ARE(13, 0, 0, "after the load");
  SAYS(q1, "Re-apply 1 step? 2 left out: a move was cut off."); SAYS(box1, "1 step is back in the save."); SAYS(box2, "Save on exit to keep them.");
  reopen(); load(); OK(ld_n == 0 || ld_av == 1, "the next load: %u/%u", (unsigned)ld_n, (unsigned)ld_av); ITEMS_ARE(13, 0, 0, "the next load"); jrnapp_close(&g_rec);
  what = "2: Take, edit, cut";
  item_seed(13, 0, known); take_a(); edit(); reopen(); snap(&after);
  { uint32_t av = 9; OK(jrnapp_offer(&av, nm) == 0 && av == 0 && jrnapp_cutoff() == 2, "avail %u cutoff %u", (unsigned)av, (unsigned)jrnapp_cutoff()); }
  load(); SAYS(said, "LAST MOVE CUT OFF"); SAYS(box1, "A move was cut off half way."); SAYS(box2, "Nothing to re-apply."); OK(same(&after), "the note changed the save"); ITEMS_ARE(13, 0, 0, "after the note");
  reopen(); load(); OK(ld_n == 0 && !*said, "offered again: %u '%s'", (unsigned)ld_n, said); jrnapp_close(&g_rec);
  what = "3: Take, edit, Give, cut";
  item_seed(13, 0, known); take_a(); edit(); give_b(); reopen(); answer = 1; load();
  OK(ld_n == 3 && ld_av == 3, "offered %u/%u", (unsigned)ld_n, (unsigned)ld_av); ITEMS_ARE(0, 13, 0, "re-applied"); SAYS(q1, "3 recorded steps are not in this save - re-apply? B = discard them."); SAYS(box2, "Save on exit to keep them."); jrnapp_close(&g_rec);
  what = "4: Take, edit, Swap item, edit, cut";
  item_seed(13, 25, known); take_a(); edit(); give_b(); jrnapp_step_name(jrnapp_cursor(), nm); OK(!strcmp(nm, "Swap item"), "the step is '%s'", nm); edit(); reopen(); snap(&after);
  OK(jrnapp_offer(0, nm) == 0 && jrnapp_cutoff() == 4, "cutoff %u", (unsigned)jrnapp_cutoff()); load(); OK(same(&after), "moved"); ITEMS_ARE(13, 25, 0, "after the load"); jrnapp_close(&g_rec);
  what = "5: two hands, only the inner Give on the card";
  { BoxSource pc = { 0, app_mark_pc_dirty };
    item_seed(13, 25, known); edit(); c1 = jrnapp_cursor(); take_a(); item_put(&pc, mon_b(), 0, 0, "Take item"); item_put(&pc, mon_a(), 0, 25, "Give item"); reopen(); answer = 1; load();
    OK(ld_n == 1 && ld_av == 1 && jrnapp_cursor() == c1, "offered %u/%u, cursor %u", (unsigned)ld_n, (unsigned)ld_av, (unsigned)jrnapp_cursor()); ITEMS_ARE(13, 25, 0, "after the load"); jrnapp_close(&g_rec); }
  what = "6: a mon Swap just below the open Take";
  item_seed(13, 0, known); edit(); c1 = jrnapp_cursor(); swap_mon(); take_a(); edit(); reopen(); answer = 1; load();
  OK(ld_n == 1 && ld_av == 1 && jrnapp_cursor() == c1, "offered %u/%u, cursor %u", (unsigned)ld_n, (unsigned)ld_av, (unsigned)jrnapp_cursor()); ITEMS_ARE(13, 0, 0, "after the load"); SAYS(q1, "Re-apply 1 step? 3 left out: a move was cut off."); jrnapp_close(&g_rec);
  what = "7: one failed read at each read of the load";
  for (int xfer = 0; xfer < 2; xfer++) {
    long k; int refused = 0;
    for (k = 0; k < 600; k++) {
      item_seed(13, 0, known); if (!xfer) edit(); take_a(); edit(); if (xfer) transfer(); reopen(); snap(&after); answer = !xfer; const uint32_t c = jrnapp_cursor();
      rd_fail_read_at = k; load(); bool hit = rd_fail_read_at < 0; rd_fail_read_at = -1;
      ITEMS_ARE(13, 0, 0, "after a faulted load");
      if (same(&after)) {   /* nothing applied: then nothing was discarded either, the next load finds what this one did */
        refused += hit; OK(jrnapp_cursor() == c, "read %ld: cursor %u", k, (unsigned)jrnapp_cursor()); reopen(); uint32_t av = 9, n = jrnapp_offer(&av, nm); OK(n == 1 && av == (uint32_t)!xfer, "read %ld: the next load offers %u/%u", k, (unsigned)n, (unsigned)av);
      }
      jrnapp_close(&g_rec);
      if (!hit) break;
    }
    OK(k < 600 && refused >= 3, "sweep %d: %d refused, %ld reads", xfer, refused, k);
  }
  answer = 1;
  what = "8: in one session undo and redo are as before";
  { uint32_t tip; item_seed(13, 0, known); take_a(); g_item_held = 0; g_item_clip = 0; edit(); tip = jrnapp_cursor(); snap(&after);
    for (int i = 0; i < 4; i++) { rc = app_undo_redo(i < 2 ? -1 : 1, nm); OK(rc == AUR_DONE, "press %d: rc %d '%s'", i, rc, nm); }
    OK(same(&after) && jrnapp_cursor() == tip, "not back at the tip");
    jump_ok(what, known, 0, 2, 13, 0); jump_ok(what, known, tip, 2, 0, 0); jrnapp_close(&g_rec); }
  what = "9: no power cut, the hand given up, undone and saved";
  item_seed(13, 0, known); take_a(); g_item_held = 0; g_item_clip = 0; edit(); edit(); save_now(); reopen(); load();
  for (int i = 0; i < 3; i++) { rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE, "undo %d: rc %d '%s'", i, rc, nm); }
  save_now(); reopen(); answer = 1; load(); OK(ld_n == 3 && ld_av == 3 && !strstr(q1, "left out"), "offered %u/%u '%s'", (unsigned)ld_n, (unsigned)ld_av, q1); SAYS(box1, "3 steps are back in the save."); jrnapp_close(&g_rec);
  what = "10: Take, edit, transfer, cut, kept, then redo";
  item_seed(13, 0, known); take_a(); edit(); transfer(); reopen(); answer = 0; load(); kept_refuses(what, known); ITEMS_ARE(13, 0, 0, "kept");
  reopen(); load(); OK(ld_n == 1 && ld_av == 0, "the next load offers %u/%u", (unsigned)ld_n, (unsigned)ld_av); jrnapp_close(&g_rec);
  what = "10b: Take, edit, Swap item, transfer, cut, kept";
  item_seed(13, 25, known); take_a(); edit(); give_b(); transfer(); reopen(); answer = 0; load(); kept_refuses(what, known); ITEMS_ARE(13, 25, 0, "kept"); jrnapp_close(&g_rec);
  what = "10c: a whole run below the cut, then the open Take";
  item_seed(13, 0, known); take_a(); edit(); give_b(); c1 = jrnapp_cursor(); take_b(); edit(); transfer(); reopen();
  { uint32_t av = 0; OK(jrnapp_offer(&av, nm) && av == 3, "avail %u", (unsigned)av); }   /* offered and not answered */
  rc = app_undo_redo(1, nm); reread(); OK(rc == AUR_DONE && jrnapp_cursor() == c1, "the run: rc %d '%s', cursor %u", rc, nm, (unsigned)jrnapp_cursor()); ITEMS_ARE(0, 13, 0, "the run");
  kept_refuses(what, known); jrnapp_close(&g_rec);
  what = "11: Take, edit, transfer, cut: the dialog";
  item_seed(13, 0, known); take_a(); edit(); transfer(); reopen(); answer = 0; load();
  OK(ld_n == 1 && ld_av == 0, "%u/%u", (unsigned)ld_n, (unsigned)ld_av); SAYS(q1, "A move was cut off before Release. A forgets the steps.");
  answer = 1; load(); reopen(); load(); OK(ld_n == 0 && !*said, "A did not forget: %u", (unsigned)ld_n); ITEMS_ARE(13, 0, 0, "after A"); jrnapp_close(&g_rec);
  what = "11b: edit, Take, edit, transfer, edit, cut";
  item_seed(13, 0, known); edit(); c1 = jrnapp_cursor(); take_a(); edit(); transfer(); edit(); reopen(); answer = 1; load();
  OK(ld_n == 3 && ld_av == 1 && jrnapp_cursor() == c1, "%u/%u, cursor %u", (unsigned)ld_n, (unsigned)ld_av, (unsigned)jrnapp_cursor()); ITEMS_ARE(13, 0, 0, "after the load");
  SAYS(q1, "Re-apply 1 step? 2 left out: a move was cut off."); SAYS(box2, "Save on exit to keep them.");
  kept_refuses(what, known);
  /* nothing is discarded: once a SAVE puts the card on this point the transfer is still ahead, and the open Take stays held on that load too */
  save_now(); reopen(); load(); OK(ld_n == 2 && ld_av == 0, "after a SAVE: %u/%u", (unsigned)ld_n, (unsigned)ld_av); SAYS(q1, "A move was cut off before Release. A forgets the steps."); ITEMS_ARE(13, 0, 0, "after a SAVE");
  jrnapp_close(&g_rec);
  what = "12: saved edit, Take, edit, transfer, cut, kept, then undo, redo, redo";
  item_seed(13, 0, known); edit(); c1 = jrnapp_cursor(); save_now(); take_a(); edit(); transfer(); reopen(); answer = 0; load(); OK(ld_n == 1 && ld_av == 0, "%u/%u", (unsigned)ld_n, (unsigned)ld_av);
  for (int i = 0; i < 2; i++) { rc = app_undo_redo(i ? 1 : -1, nm); reread(); OK(rc == AUR_DONE, "press %d: rc %d '%s'", i, rc, nm); }
  OK(jrnapp_cursor() == c1, "cursor %u", (unsigned)jrnapp_cursor()); kept_refuses(what, known); ITEMS_ARE(13, 0, 0, "kept");
  what = "13: the same after a SAVE and a second load";
  save_now(); reopen(); load(); OK(ld_n == 1 && ld_av == 0, "%u/%u", (unsigned)ld_n, (unsigned)ld_av); kept_refuses(what, known);
  for (int i = 0; i < 2; i++) { rc = app_undo_redo(i ? 1 : -1, nm); reread(); OK(rc == AUR_DONE, "press %d: rc %d '%s'", i, rc, nm); }
  kept_refuses(what, known); ITEMS_ARE(13, 0, 0, "kept"); jrnapp_close(&g_rec);
  what = "14: a read fault left the load without a question, then undo, redo, redo";
  { long k; int left = 0;
    for (k = 0; k < 600; k++) {
      item_seed(13, 0, known); edit(); c1 = jrnapp_cursor(); save_now(); take_a(); edit(); reopen(); answer = 1; rd_fail_read_at = k; load(); bool hit = rd_fail_read_at < 0; rd_fail_read_at = -1;
      if (jrnapp_tip() != c1) { left++; (void)app_undo_redo(-1, nm); (void)app_undo_redo(1, nm); (void)app_undo_redo(1, nm); reread(); OK(jrnapp_cursor() == c1, "read %ld: cursor %u", k, (unsigned)jrnapp_cursor()); }
      ITEMS_ARE(13, 0, 0, "after the presses"); jrnapp_close(&g_rec);
      if (!hit) break;
    }
    OK(k < 600 && left >= 2, "%d loads left the steps, %ld reads", left, k); }
  what = "15: no power cut: Take, edit, Swap item, the hand given up, undone and saved";
  item_seed(13, 25, known); edit(); c1 = jrnapp_cursor(); take_a(); edit(); give_b(); g_item_held = 0; g_item_clip = 0; { const uint32_t tip = jrnapp_cursor(); int moved = 7;
    rc = app_undo_redo(-1, nm); reread(); OK(rc == AUR_DONE && jrnapp_cursor() == c1, "undo: rc %d '%s', cursor %u", rc, nm, (unsigned)jrnapp_cursor()); snap(&after);
    rc = app_history_jump(tip, nm, &moved); reread(); OK(rc != AUR_DONE && !moved && same(&after), "jump: rc %d, %d moved", rc, moved); ITEMS_ARE(13, 25, 0, "after the jump"); }
  save_now(); reopen(); answer = 1; load(); OK(same(&after), "the load moved something"); ITEMS_ARE(13, 25, 0, "after the load"); SAYS(said, "LAST MOVE CUT OFF"); jrnapp_close(&g_rec);
  what = "15b: the cut stops at the Take of that Swap item: an older given-up Take below it is offered";
  { BoxSource pc = { 0, app_mark_pc_dirty };
    item_seed(13, 25, known); take_b(); g_item_held = 0; g_item_clip = 0; edit(); item_put(&pc, mon_b(), 0, 25, "Held item"); take_a(); give_b(); g_item_held = 0; g_item_clip = 0;
    for (int i = 0; i < 4; i++) { rc = app_undo_redo(-1, nm); OK(rc == AUR_DONE, "undo %d: rc %d '%s'", i, rc, nm); }
    OK(jrnapp_cursor() == 0, "cursor %u", (unsigned)jrnapp_cursor()); save_now(); reopen(); answer = 1; load(); OK(ld_n == 3 && ld_av == 3, "offered %u/%u", (unsigned)ld_n, (unsigned)ld_av); ITEMS_ARE(13, 25, 0, "after the load"); jrnapp_close(&g_rec); }
  what = "1b: row 1, then a SAVE and a second load: the held steps were discarded";
  item_seed(13, 0, known); edit(); c1 = jrnapp_cursor(); take_a(); edit(); reopen(); answer = 1; load(); OK(jrnapp_tip() == c1, "tip %u, want %u", (unsigned)jrnapp_tip(), (unsigned)c1);
  save_now(); reopen(); load(); OK(ld_n == 0 && !*said, "offered %u '%s'", (unsigned)ld_n, said); ITEMS_ARE(13, 0, 0, "after a SAVE"); jrnapp_close(&g_rec);
  what = "16: in one session a lone given-up Take is redone as before";
  item_seed(13, 0, known); take_a(); g_item_held = 0; g_item_clip = 0;
  for (int i = 0; i < 2; i++) { rc = app_undo_redo(i ? 1 : -1, nm); reread(); OK(rc == AUR_DONE, "press %d: rc %d '%s'", i, rc, nm); }
  ITEMS_ARE(0, 0, 0, "redone"); jrnapp_close(&g_rec);
  answer = 1;
}

/* Hatch of a new and of a known species: ONE step called "Hatch", the dex bits with it. */
static void hatch_row(int known) {
  const char* what = "Hatch"; char nm[25] = ""; int steps = 0, rc;
  as_egg = 1; seed_card(PC, 4, known); as_egg = 0;
  OK(app_hatch(pk_box_slot(g_pc, ob, os), false, pc_commit, g_pc), "hatch refused");
  OK(g_rec.depth == 0, "a scope was left open"); snap(&after);
  while ((rc = app_undo_redo(-1, nm)) == AUR_DONE) { steps++; OK(!strcmp(nm, "Hatch"), "step '%s'", nm); }
  OK(steps == 1, "%d steps in History", steps); OK(same(&before), "undo does not give back the Egg and the dex");
  rc = app_undo_redo(1, nm); OK(rc == AUR_DONE && same(&after), "redo rc %d", rc);
  jrnapp_close(&g_rec);
}

/* A refusal: nothing changed, no step, no scope left open. */
static void refused(const char* what, int known, bool moved) {
  OK(!moved, "the move was NOT refused");
  OK(g_rec.depth == 0, "a scope was left open (depth %d)", g_rec.depth);
  OK(same(&before), "the refused move changed a buffer");
  char nm[25] = ""; int rc = app_undo_redo(-1, nm);
  OK(rc == AUR_NOTHING, "the refused move recorded a step '%s' (rc %d)", nm, rc);
  jrnapp_close(&g_rec);
}

/* ---- B574 re-check finding 1: a failed card read never leaves half a move staged. The History screen's jump (down and up) and the load's re-apply are run
 * across a swap, across a Take + Give and across a longer chain (two moves and an edit), with a read fault at every k. One failed read: the image rests on a
 * whole point, always. Reads that stay dead: every point that stays inside a move shows the HALF A MOVE notice, and no whole point shows it. */
enum { HM_SWAP = 0, HM_ITEM, HM_CHAIN, HM_DROPS, HM_N };   /* DROPS = one chained swap of 4 drops: more than one group of the undo key (B575) */
enum { HM_DOWN = 0, HM_UP, HM_LOAD, HM_PRESS, HM_REDO, HM_OPS };   /* PRESS / REDO = one undo / redo press of the box chord (B575) */
static Image whole[8];
static int nwhole;
static uint32_t hm_from, hm_to;
static void reread(void);
static void reopen(void);
static void edit(void);
static void take_a(void);
static void give_b(void);
static void sw_step(const char* name, int to, int v, int clr);
static void save_now(void);
#define SW_A (13 * 30 + 27)
static void mark_whole(void) { snap(&whole[nwhole++]); }
static void hm_build(int what_i, int known) {
  item_seed(13, 0, known); nwhole = 0;
  if (what_i == HM_DROPS) {
    const int a = SW_A - 3;   /* four mons in a row: each drop puts the held one on the next, the last goes to the first cell */
    for (int i = 0; i < 4; i++) sw_step("Setup", a + i, 3 + i, -1);
    save_now(); hm_from = jrnapp_cursor(); mark_whole();
    sw_step("Swap", a + 1, 3, a); sw_step("Swap", a + 2, 4, -1); sw_step("Swap", a + 3, 5, -1); sw_step("Box move", a, 6, -1);
    mark_whole(); hm_to = jrnapp_cursor(); (void)jrnapp_flush();
    return;
  }
  sw_step("Setup", SW_A, 3, -1); sw_step("Setup", SW_A + 1, 7, -1); edit(); save_now(); hm_from = jrnapp_cursor(); mark_whole();
  if (what_i == HM_CHAIN) { edit(); mark_whole(); }
  if (what_i != HM_ITEM) { sw_step("Swap", SW_A + 1, 3, SW_A); sw_step("Box move", SW_A, 7, -1); mark_whole(); }
  if (what_i == HM_CHAIN) { edit(); mark_whole(); }
  if (what_i != HM_SWAP) { take_a(); if (what_i == HM_CHAIN) edit(); give_b(); mark_whole(); }
  if (what_i == HM_CHAIN) { edit(); mark_whole(); }
  hm_to = jrnapp_cursor(); (void)jrnapp_flush();
}
static int hm_at(void) { for (int i = 0; i < nwhole; i++) if (same(&whole[i])) return i; return -1; }
static void half_sweep(int what_i, int op, int dead, int known) {
  static const char* const names[HM_N] = { "swap", "Take + Give", "a longer chain", "a swap of 4 drops" };
  static const char* const ops[HM_OPS] = { "jump down", "jump up", "load re-apply", "undo press", "redo press" };
  char what[96]; long k; int hit_n = 0, half_n = 0, bad_half = 0, unsaid = 0, open_half = 0, shut_whole = 0, false_said = 0, first = -1;
  snprintf(what, sizeof what, "half move: %s over %s, %s", ops[op], names[what_i], dead ? "reads dead" : "one read");
  for (k = 0; k < 1500; k++) {
    char nm[25] = "", stop[25] = ""; int moved = 0, rc; uint32_t av = 0, n = 0;
    hm_build(what_i, known);
    if (op == HM_UP) { OK(app_history_jump(hm_from, nm, &moved) == AUR_DONE, "the jump down before"); reread(); }
    if (op == HM_REDO) { char t[26] = ""; bool full = false; (void)box_chord_action(CHORD_UNDO, t, &full); reread(); OK(hm_at() == 0, "the undo press before: '%s'", t); }
    if (op == HM_LOAD) { reopen(); n = jrnapp_offer(&av, stop); OK(n != 0, "nothing offered"); }
    said = ""; box1[0] = box2[0] = 0; answer = 1;
    const unsigned long f0 = rd_read_fails;
    long* at = dead ? &rd_fail_reads_after : &rd_fail_read_at;
    *at = k;
    if (op == HM_LOAD) { app_journal_offer(n, av, stop); rc = -1; }
    else if (op >= HM_PRESS) {
      char toast[26] = ""; bool full = false; (void)box_chord_action(op == HM_REDO ? CHORD_REDO : CHORD_UNDO, toast, &full); rc = -1;
      if (rd_read_fails == f0) {   /* a healthy card: one press takes the whole move */
        reread();
        OK(hm_at() == (op == HM_REDO ? nwhole - 1 : 0), "healthy press rests at %d: '%s'", hm_at(), toast);
        if (what_i == HM_DROPS) OK(!strcmp(toast, op == HM_REDO ? "Redid: Swap" : "Undid: Swap"), "healthy press says '%s'", toast);
      }
    }
    else rc = app_history_jump(op == HM_UP ? hm_to : hm_from, nm, &moved);
    *at = -1; reread();
    const bool hit = rd_read_fails != f0;
    if (op == HM_DOWN || op == HM_UP) h_say(rc, moved, nm);
    const bool told = !strcmp(said, "HALF A MOVE");
    const bool half = hm_at() < 0;
    if (hit) hit_n++;
    if (half) { half_n++; if (first < 0) first = (int)k; if (!dead && op < HM_PRESS) bad_half++; else if (!told) unsaid++; if (!imgf_partial(&g_img)) open_half++; }
    else { if (told) false_said++; if (imgf_partial(&g_img)) shut_whole++; }   /* B575: half = no save may write it; whole = saving stays open */
    if (told) OK(!strcmp(box1, "Do NOT save: half a move.") && !strcmp(box2, "Close unsaved: card is kept."), "read %ld: the notice says '%s' / '%s'", k, box1, box2);
    jrnapp_close(&g_rec);
    if (!hit) break;
  }
  if (getenv("SHOW_HALF")) printf("HALF %s (%s): %d faults, %d rest half, %d of them unsaid, %d false notices, first k %d\n", what, known ? "known" : "new", hit_n, half_n, unsaid, false_said, first);
  OK(!bad_half, "%d fault points rest inside a move (first k %d)", bad_half, first);
  OK(!unsaid, "%d points stay half with no notice (first k %d)", unsaid, first);
  OK(!false_said, "%d whole points say HALF A MOVE", false_said);
  OK(!open_half && !shut_whole, "%d half points can be saved, %d whole points cannot", open_half, shut_whole);
  OK(k < 1500 && hit_n >= 3 && (!dead || half_n >= 1), "the sweep: %d faults, %d half", hit_n, half_n);
}
static void half_rows(int known) {
  for (int w = 0; w < HM_N; w++) for (int op = 0; op < HM_OPS; op++) for (int dead = 0; dead < 2; dead++) if (op < HM_PRESS || (w != HM_CHAIN && (op == HM_PRESS || w == HM_DROPS))) half_sweep(w, op, dead, known);
}

/* ---- B578 row 5: the jump onto the undone branch over a failing card. Two lines leave `base`, each with a swap; line A is undone, B is current.
 * A read fault at every k (once / from k on): the save rests on a whole step, or says HALF A MOVE and may not be written; the journal reopens with
 * the cursor on a line the list shows; the screen never claims the start is gone or a floor; the same choice again arrives. */
static uint32_t br_base, br_a, br_b1;
static int br_ia, br_ib;
static void br_build(int known) {
  item_seed(13, 0, known); nwhole = 0;
  sw_step("Setup", SW_A, 3, -1); sw_step("Setup", SW_A + 1, 7, -1); save_now(); br_base = jrnapp_cursor(); mark_whole();
  sw_step("Swap", SW_A + 1, 3, SW_A); sw_step("Box move", SW_A, 7, -1); mark_whole(); edit_slot(10, 1); br_a = jrnapp_cursor(); br_ia = nwhole; mark_whole();
  { char nm[25] = ""; int moved = 0; int rc = app_history_jump(br_base, nm, &moved); reread(); if (rc != AUR_DONE) { printf("branch setup: rc %d\n", rc); exit(5); } }
  edit_slot(11, 1); br_b1 = jrnapp_cursor(); mark_whole(); sw_step("Swap", SW_A + 1, 3, SW_A); sw_step("Box move", SW_A, 7, -1); br_ib = nwhole; mark_whole();
  (void)jrnapp_flush();
}
static int br_open(JaView* v) {
  static uint32_t starts[16]; uint32_t steps = 0;
  memset(v, 0, sizeof *v); v->starts = starts; v->cap = 16;
  return jrnapp_branch_open(v, br_base, br_b1, 0, &steps);
}
/* The current branch's list: *found_a = it holds line A's newest step; returns 1 when it holds the cursor (0: the root line). */
static int br_list(int* found_a) {
  static uint32_t starts[16]; static JaHist rows[64]; JaView v; int more = 0, fl = 0, found = 0; const uint32_t c = jrnapp_cursor();
  memset(&v, 0, sizeof v); v.starts = starts; v.cap = 16; *found_a = 0;
  const int n = jrnapp_view_rows(&v, rows, 64, &more, &fl);
  for (int i = 0; i < n; i++) {
    if (rows[i].kind != JH_STEP) continue;
    if (rows[i].seq == br_a) *found_a = 1;
    if (c && rows[i].seq == c && rows[i].at_cursor) found = 1;
  }
  return c ? found : !more && !fl;
}
static int br_press(uint32_t w, int* moved, bool* kept) {
  char nm[25] = ""; said = ""; box1[0] = box2[0] = 0;
  const int rc = app_history_branch(w, w, nm, moved, kept);
  reread(); if (rc != AUR_STAY) h_say(rc, *moved, nm);
  return rc;
}
static void branch_sweep(int dead, int known) {
  char what[64]; long k; int hit_n = 0, half_n = 0, done_n = 0;
  snprintf(what, sizeof what, "B578 branch jump, %s", dead ? "reads dead" : "one read");
  for (k = 0; k < 3000; k++) {
    JaView v; int moved = 0; bool kept = false; int rc;
    br_build(known); no_drop = 1;
    OK(br_open(&v) == 0 && v.w == br_a, "read %ld: the branch opens at %u, want %u", k, (unsigned)v.w, (unsigned)br_a);
    const unsigned long f0 = rd_read_fails;
    long* at = dead ? &rd_fail_reads_after : &rd_fail_read_at;
    answer = 1; q1[0] = 0;
    *at = k; rc = br_press(v.w, &moved, &kept); *at = -1; reread();
    const bool hit = rd_read_fails != f0;
    if (!hit) { OK(rc == AUR_DONE && !q1[0] && hm_at() == br_ia && kept && jrnapp_cursor() == br_a, "unfaulted: rc %d, at %d, cursor %u, kept %d, asked '%s'", rc, hm_at(), (unsigned)jrnapp_cursor(), kept, q1); jrnapp_close(&g_rec); break; }
    hit_n++;
    const int rest = hm_at();
    const bool told = !strcmp(said, "HALF A MOVE");
    OK(rest >= 0 ? !told && !imgf_partial(&g_img) : told && imgf_partial(&g_img), "read %ld: rc %d rests at %d, told %d, partial %d", k, rc, rest, told, imgf_partial(&g_img));
    OK(strcmp(box1, PDNA_HIST_GONE) && strcmp(said, "STOPPED AT A FLOOR"), "read %ld: rc %d says '%s' / '%s'", k, rc, said, box1);
    if (rc == AUR_DONE) { done_n++; OK(rest == br_ia, "read %ld: done but rests at %d", k, rest); }
    else if (!told) OK(!strcmp(box1, "Could not move there."), "read %ld: rc %d says '%s' / '%s'", k, rc, said, box1);
    if (rest < 0) half_n++; else save_now();
    reopen();
    { int fa = 0; OK(br_list(&fa), "read %ld: reopened, the list does not show the cursor %u (tip %u)", k, (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
      if (rest >= 0 && rc != AUR_DONE) {                       /* the same choice again */
        char nm[25] = "";
        if (fa) { rc = app_history_jump(br_a, nm, &moved); reread(); }
        else { OK(br_open(&v) == 0 && v.w == br_a, "read %ld: again opens at %u", k, (unsigned)v.w); rc = br_press(v.w, &moved, &kept); }
        OK(rc == AUR_DONE && hm_at() == br_ia && jrnapp_cursor() == br_a, "read %ld: again: rc %d '%s', at %d, cursor %u", k, rc, box1, hm_at(), (unsigned)jrnapp_cursor());
      } }
    jrnapp_close(&g_rec);
  }
  if (getenv("SHOW_BRANCH")) printf("BRANCH %s: %d faults, %d half, %d done, %ld last k\n", what, hit_n, half_n, done_n, k);
  OK(k < 3000 && hit_n >= 3 && (!dead || half_n >= 1), "the sweep: %d faults, %d half", hit_n, half_n);
}
static void branch_ask(int known) {
  JaView v; int moved = 7; bool kept = true; int rc;
  const char* what = "B578 the drop question";
  br_build(known); OK(br_open(&v) == 0, "open"); no_drop = 0; q1[0] = 0;
  { const uint32_t c = jrnapp_cursor(), tip = jrnapp_tip();
    answer = 0; rc = br_press(v.w, &moved, &kept);
    OK(!strcmp(q1, PDNA_HIST_ASK_L) && rc == AUR_STAY && moved == 0 && hm_at() == br_ib && jrnapp_cursor() == c && jrnapp_tip() == tip && !said[0], "B: rc %d, %d moved, at %d, says '%s'", rc, moved, hm_at(), said); }
  answer = 1; q1[0] = 0; rc = br_press(v.w, &moved, &kept);
  OK(q1[0] && rc == AUR_DONE && hm_at() == br_ia && !kept && jrnapp_cursor() == br_a, "A: rc %d, at %d, kept %d", rc, hm_at(), kept);
  jrnapp_close(&g_rec);
}
static void branch_rows(int known) { branch_sweep(0, known); branch_sweep(1, known); branch_ask(known); }

/* B570: what the redo chord says, and what a load with much on the card costs. */
static void chord_says(const char* what, int known, int ev, const char* want) {
  char toast[26] = ""; bool full = false; (void)box_chord_action(ev, toast, &full); reread();
  OK(!strcmp(toast, want), "toast '%s', want '%s' (cursor %u, tip %u)", toast, want, (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
}
static void held_rows(int known) {
  const char* what = "B570: redo above held steps";
  item_seed(13, 0, known); take_a(); g_item_held = 0; g_item_clip = 0; edit(); edit(); save_now(); transfer(); reopen(); answer = 0; load();   /* given up, saved, then a transfer and a cut */
  while (app_undo_redo(-1, (char[25]){0}) == AUR_DONE) reread();
  OK(jrnapp_cursor() < jrnapp_tip(), "cursor %u, tip %u", (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
  chord_says(what, known, CHORD_UNDO, "Nothing to undo");          /* steps above the cursor, and still not the redo line */
  chord_says(what, known, CHORD_REDO, "Redo: held back");
  jrnapp_close(&g_rec);
  what = "B570: redo at the tip";
  item_seed(13, 0, known); edit();
  chord_says(what, known, CHORD_REDO, "Nothing to redo");
  jrnapp_close(&g_rec);
  what = "B570: the held number belongs to the last offer";
  item_seed(13, 0, known); edit(); take_a(); edit(); reopen(); answer = 0; load(); jrnapp_close(&g_rec);
  item_seed(13, 0, known); edit();
  { uint32_t av = 0; char st[25]; (void)jrnapp_offer(&av, st); OK(jrnapp_held() == 0, "held %u on a save with nothing held", (unsigned)jrnapp_held()); }
  jrnapp_close(&g_rec);
  what = "B570: reads of a load with 100 unsaved steps";
  item_seed(13, 0, known); take_a(); give_a(); for (int i = 0; i < 100; i++) { edit(); if (i % 20 == 19) (void)jrnapp_flush(); }
  reopen(); answer = 1;
  { long left; rd_fail_read_at = 1000000000L; load(); left = rd_fail_read_at; rd_fail_read_at = -1;
    OK(1000000000L - left <= 9000, "%ld sector reads", 1000000000L - left); if (getenv("SHOW_READS")) printf("reads %ld\n", 1000000000L - left); }
  jrnapp_close(&g_rec);
}

/* B576: the history is full, so its oldest steps are gone, and the cut lies at any place inside a chain of drops: undo presses down to it never rest
 * on a half, never latch a healthy image (HALF A MOVE), and the refused last press moves nothing. `len` = the drops of one chain, `lead` = where the cut falls. */
#define FL_A (13 * 30 + 20)
static uint8_t* fl_cell(int c) { return pk_box_slot(g_pc, c / 30, c % 30); }
static void fl_chain(int len) {
  int v = fl_cell(FL_A)[0], w;
  for (int i = 1; i < len; i++) { w = fl_cell(FL_A + i)[0]; sw_step("Swap", FL_A + i, v, i == 1 ? FL_A : -1); v = w; }
  sw_step("Box move", FL_A, v, -1);
}
static int fl_whole(int len) { int seen = 0; for (int i = 0; i < len; i++) { int v = fl_cell(FL_A + i)[0]; if (v >= 3 && v < 3 + len) seen |= 1 << (v - 3); } return seen == (1 << len) - 1; }
static void floor_rows(int known) {
  static uint8_t was[sizeof g_save];
  for (int len = 2; len <= 5; len++) {   /* 5 = the cut one and two steps past a group of 3 */
    int floors = 0;
    for (int lead = 0; lead < len; lead++) {
      char what[64], nm[25] = ""; int rc = AUR_DONE, n = 0, bad_rest = 0; uint32_t c = 0;
      snprintf(what, sizeof what, "full history: chains of %d drops, %d steps before", len, lead);
      item_seed(13, 0, known); OK(jrnapp_clear(&g_rec, 1) >= 0 && jrnapp_state(&g_rec) == JA_OK, "a one-segment history"); (void)jrnapp_prepare(&g_rec, g_sb2, false);
      for (int i = 0; i < len; i++) sw_step("Setup", FL_A + i, 3 + i, -1);
      for (int i = 0; i < lead; i++) edit();
      for (int i = 0; i < 560 / len; i++) { fl_chain(len); (void)jrnapp_flush(); (void)jrnapp_prepare(&g_rec, g_sb2, false); }
      while (n < 2000) {
        c = jrnapp_cursor(); memcpy(was, g_save, sizeof was);
        rc = app_undo_redo(-1, nm); reread();
        if (rc != AUR_DONE) break;
        n++; if (!fl_whole(len)) bad_rest++;
      }
      OK(n >= 10 && c > (uint32_t)len, "%d presses, cursor %u: the cut was not reached", n, (unsigned)c);
      OK(!bad_rest, "%d presses rest on a half", bad_rest);
      OK(rc == AUR_FLOOR, "the last press: rc %d '%s', want the floor", rc, nm);
      OK(!imgf_partial(&g_img), "a healthy image is latched: no save");
      OK(!memcmp(was, g_save, sizeof was) && jrnapp_cursor() == c && fl_whole(len), "the refused press moved something (cursor %u, was %u)", (unsigned)jrnapp_cursor(), (unsigned)c);
      if (rc == AUR_FLOOR) { floors++; rc = app_undo_redo(1, nm); reread(); OK(rc == AUR_DONE && fl_whole(len) && !imgf_partial(&g_img), "the redo after it: rc %d '%s'", rc, nm); }
      jrnapp_close(&g_rec);
    }
    if (getenv("SHOW_HALF")) printf("FLOOR chains of %d: %d of %d refused cleanly\n", len, floors, len);
  }
}

int main(void) {
  FILE* f = fopen("tests/fixtures/POKEMON_EMER_BPEE00.sav", "rb"); if (!f || fread(seed, 1, sizeof seed, f) != sizeof seed) return 2; fclose(f);
  memcpy(g_save, seed, sizeof seed);
  for (g_vinfo.slot = 0; g_vinfo.slot < 2; g_vinfo.slot++) if (gen3_find_section(g_save, g_vinfo.slot, 0) >= 0 && gen3_find_section(g_save, g_vinfo.slot, 13) >= 0) break;
  uint8_t cell[80]; memset(cell, 0x5A, 80); memcpy(cell, "GBC1", 4);
  uint32_t base, st;
  for (int known = 1; known >= 0; known--) {
    bool ok;
    item_rows(known); span_rows(known); jump_rows(known); ahead_rows(known); fault_rows(known); torn_rows(known); pending_rows(known); swap_rows(known); if (known) floor_rows(known); cap_rows(known); bank_rows(known); cursor_rows(known); bank_fail_rows(known); cut_rows(known); load_rows(known); held_rows(known); half_rows(known); branch_rows(known); hatch_row(known);
    seed_card(PC, 4, known); ok = party_place_held(donor, 4, ob, os, false, true, NULL);
    one_step("PC -> party", known, ok, "To party", PC, PARTY);
    seed_card(PC, 4, known); ok = party_place_held(donor, 1, ob, os, false, true, NULL);
    one_step("PC <-> party swap", known, ok, "Party swap", PC, PARTY);
    seed_card(NOWHERE, 4, known); ok = party_place_held(donor, 4, -1, -1, false, false, NULL);
    one_step("held mon lands in the party", known, ok, "Party add", NOWHERE, PARTY);
    seed_card(PC, 4, known); ok = app_to_daycare(pk_box_slot(g_pc, ob, os), false, g_pc, ob, os);
    one_step("PC -> Day Care", known, ok, "Day Care", PC, DC);
    seed_card(PARTY, 4, known); ok = app_to_daycare(g_sb1 + 0x238 + 3 * 100, true, g_sb1, 0, 3);
    one_step("party -> Day Care", known, ok, "Save block 1", PARTY, DC);
    seed_card(DC, 4, known); dc_layout(&base, &st); keys[0] = KEY_A; key_at = 0; ok = dc_withdraw(base, st, g_sb1 + base, 0);
    one_step("Day Care -> party", known, ok, "Save block 1", DC, PARTY);
    seed_card(DC, 4, known); dc_layout(&base, &st); keys[0] = KEY_DOWN; keys[1] = KEY_A; key_at = 0; ok = dc_withdraw(base, st, g_sb1 + base, 0);
    one_step("Day Care -> PC", known, ok, "Day Care", DC, PC);
    seed_card(PARTY, 6, known); pick_slot = 5; { int b = -1, s = -1; ok = app_party_full_deposit_offer(&b, &s); }
    one_step("full party -> PC deposit", known, ok, "Party to PC", PARTY, PC);
    seed_card(PARTY, 6, known); pick_slot = 5;                /* the rollback is its own move: the PC -> back into the party */
    { int b = -1, s = -1; ok = app_party_full_deposit_offer(&b, &s);
      jrnapp_close(&g_rec); card_fresh(FM_FAT); rd_fattime_hook = jrn_fattime_filter;
      jrnapp_open(&g_rec, g_save, g_vinfo.slot, g_sb2, false, true, "/Emerald.sav"); snap(&before);
      if (ok) app_party_deposit_undo(b, s); }
    one_step("deposit rolled back", known, ok, "Deposit undone", PC, PARTY);
    seed_card(PARTY, 4, known);
    app_step_begin("Box move"); memcpy(pk_box_slot(g_pc, ob, os), donor, 80); app_mark_pc_dirty(); app_party_remove_at(3); app_step_end();
    one_step("party -> PC carry", known, true, "Box move", PARTY, PC);
    seed_card(NOWHERE, 4, known); ok = party_place_held(donor, 4, 3, 7, true, false, NULL);
    bank_floor("Bank -> party", known, ok, PARTY);
    seed_card(NOWHERE, 4, known); ledger = 1; ok = app_bank_togame_native(3, 7, cell);
    bank_floor("GB Bank cell -> TO GAME (ledger)", known, ok, PC);
    seed_card(NOWHERE, 4, known); ok = app_bank_togame_native(3, 7, cell);
    bank_floor("GB Bank cell -> TO GAME (copy)", known, ok, PC);

    seed_card(PC, 6, known); ok = party_place_held(donor, 6, ob, os, false, true, NULL);
    refused("refused: party full", known, ok);
    seed_card(PC, 4, known); ok = party_place_held(donor, 1, ob, os, false, false, NULL);
    refused("refused: no swap", known, ok);
    seed_card(NOWHERE, 4, known); down_refuses = 1; ok = app_bank_togame_native(3, 7, cell);
    refused("refused: TO GAME said no", known, ok);
    seed_card(PARTY, 1, known); ok = app_to_daycare(g_sb1 + 0x238, true, g_sb1, 0, 0);
    refused("refused: last party member to Day Care", known, ok);
    seed_card(DC, 6, known); dc_layout(&base, &st); keys[0] = KEY_A; key_at = 0; ok = dc_withdraw(base, st, g_sb1 + base, 0);
    refused("refused: Day Care -> full party", known, ok);
    pc_full = 1;
    seed_card(PARTY, 6, known); pick_slot = 5; { int b = -1, s = -1; ok = app_party_full_deposit_offer(&b, &s); }
    refused("refused: deposit into a full PC", known, ok);
    seed_card(DC, 4, known); dc_layout(&base, &st); keys[0] = KEY_DOWN; keys[1] = KEY_A; key_at = 0; ok = dc_withdraw(base, st, g_sb1 + base, 0);
    refused("refused: Day Care -> full PC", known, ok);
    pc_full = 0;
  }
  printf("undo half move: %d checks, %d failed\n", nchecks, bad);
  return bad != 0;
}
