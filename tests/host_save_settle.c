// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Guy Shtainer
/* B567 L2 harness, built and run by host_save_settle_test.py. The card is `card` (the .sav) and `bank[]` (the Bank's box
 * files); the Bank has one box buffer, as the app does. Only the ledger rewrite (xr_chain_promote) and the flash write are
 * stand-ins that can be told to fail. */
#define g_img harness_img
#include "jrn_harness.h"
#undef g_img
#include "gen3_save.h"
#include "gen3_box.h"
#include "gen3_mon.h"
#include "gen3_edit.h"
#include "gen3_clip.h"
#include "img_stage.h"
#include "jrn_app.h"
#include "savefile.h"
#undef EWRAM_BSS
#define EWRAM_BSS
#define G3_SECT 3968u
enum { AUR_DONE = 0, AUR_OFF, AUR_ARENA, AUR_NOTHING, AUR_FLOOR, AUR_DIVERGED, AUR_ERR, AUR_PARTIAL, AUR_HALF, AUR_ITEM };
typedef enum { XRP_READ_FAIL, XRP_MISMATCH, XRP_FAIL, XRP_CONSUMED, XRP_CLAIMED } XrPromote;
#define GBSC_FILE_MAX 1042
#define UI_WARN 0
#define UI_OK 0
#define CW_KEEP 1
#define RCUE_SAVE 0
#define SECOND_TORN 1
#define SECOND_HEALED 2
#define PDNA_XFER_LEDGER_TITLE "LEDGER"
#define PDNA_XFER_LEDGER_L1 ""
#define PDNA_XFER_LEDGER_L2 ""
#define PDNA_XFER_NOTSAVED_TITLE "NOTSAVED"
#define PDNA_XFER_NOTSAVED_L1 ""
#define PDNA_XFER_NOTSAVED_L2 ""
static uint8_t g_save[G3_SAVE_FILE_SIZE], g_pc[G3_PC_BYTES + 64], g_sb1[4 * 3968], g_sb2[3968], card[G3_SAVE_FILE_SIZE];
static struct { bool valid; int slot; } g_vinfo; static ImgFlags g_img; static ImgRec g_rec; static bool g_have_pc = true; static int g_boot_csum = -1, g_second_flags;
static const bool g_arena_held = false, g_frlg = false; static PkMon g_party[6]; static int g_nparty;
static uint64_t g_xd_key; static uint8_t g_xd_chunk; static int16_t g_xd_idx; static bool g_xd_g3home; static bool s_jrn_prepare_owed; static bool s_settle_missed, s_xd_landed; static uint8_t s_settle_kept;
void log_line(const char* f, ...) { (void)f; } void rmbl_pause(void) {} void rmbl_resume(void) {}
static void rmbl_fire(int x) {} static void snd_save(void) {} static void snd_error(void) {} static void grow_in(int x) {} static void busy_panel(const char* s) {}
static int ledger_msgs, flushfail_msgs, copy_msgs, copy_count;
static void app_bankcopy_msg(int k) { copy_msgs++; copy_count = k; }
static void msg_wait(const char* a, int c, const char* b, const char* d) { ledger_msgs += !strcmp(a, "LEDGER"); }
static void app_commit_note(int x) {} static void app_flushfail_msg(int k) { flushfail_msgs++; } static void app_journal_rest(void) {}
static bool app_arena_held(void) { return false; } static bool app_can_edit(void) { return true; } static bool app_partial_refuse(void) { return false; }
static uint8_t g_item_held; static bool app_item_close_ok(void) { return true; }   /* the hand is empty here: host_undo_half_move runs it full */
static bool pdna_gen12_resident(void) { return false; } static void gb_relatch(void) {} static bool app_undo_live(void) { return true; } static bool app_undo_stopped(void) { return false; }
static int answer; static bool app_confirm(const char* a, const char* b) { return answer; }
static void app_xv_cache_invalidate(void) {}
static int flash_fails; static bool flashsave_write(const uint8_t* p, uint32_t n) { if (flash_fails) return false; memcpy(card, p, n); return true; }
static XrPromote promote_says; static int promotes, undos;
static XrPromote xr_chain_promote(uint64_t k, unsigned c, int i, uint8_t* buf, uint32_t cap) { promotes++; return promote_says; }
static void app_xfer_pending_drop(void);
static bool app_xfer_pending_is_g3home(void) { return false; }
static void app_xfer_pending_undo(void) { if (g_xd_key) undos++; app_xfer_pending_drop(); }
static void app_discard_staged(void) { memcpy(g_save, card, sizeof card); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); imgf_clear(&g_img); }

/* ---- the Bank: three box files of 30 cells and the one buffer ---- */
#define REC_BYTES 80
#define BOX_RECS 30
#define BANK_DEL_IDLEN 8
#define BANK_BOXES 3
#define BANK_DEL_MAX 64
static uint8_t bank[3][BOX_RECS * REC_BYTES], g_bankbuf[BOX_RECS * REC_BYTES];
static int g_loaded = -1, box_saves, save_fails, save_tries, read_fails = -1; static bool g_dirty, g_box_unread; static int g_box_unsaved_box = -1;
static struct { uint8_t box, slot; uint8_t id[8]; } g_bank_del[64]; static int g_bank_ndel, g_bank_nlanded;
static uint8_t* box_recs(void) { return g_bankbuf; }
static bool box_load(int b) { memset(g_bankbuf, 0, sizeof g_bankbuf); g_box_unread = (b == read_fails);   /* as box_load: a card error leaves zeros */
  if (!g_box_unread) memcpy(g_bankbuf, bank[b], sizeof g_bankbuf); g_loaded = b; g_dirty = false; return !g_box_unread; }
static bool box_save(void) { save_tries++; if (save_fails) { g_dirty = true; g_box_unsaved_box = g_loaded; return false; }   /* as box_save_ex */
  memcpy(bank[g_loaded], g_bankbuf, sizeof g_bankbuf); box_saves++; g_dirty = false; g_box_unsaved_box = -1; return true; }
static bool box_save_or_keep_dirty(void) { return box_save(); }
static bool app_commit_pc(void);
#include "cut.inc"
static bool app_commit_pc(void) { return app_commit_block(5, 13, g_pc); }

static uint8_t seed[G3_SAVE_FILE_SIZE], donor[80];
static int ob, os, nchecks, bad; static const char* what = "";
#define OK(c, ...) do { nchecks++; if (!(c)) { bad++; printf("FAIL %s: ", what); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint8_t* sec(int id) { int s = gen3_find_section(g_save, g_vinfo.slot, id); return g_save + g_vinfo.slot * G3_SLOT_BYTES + s * G3_SECTOR_SIZE; }
static bool in_bank(void) { return !memcmp(bank[2] + 7 * REC_BYTES, donor, 8); }
static bool on_card(void) { static uint8_t pc2[G3_PC_BYTES + 64]; gen3_read_pc_storage(card, g_vinfo.slot, pc2); return !memcmp(pk_box_slot(pc2, ob, os), donor, 80); }
/* The donor sits in Bank box 3 cell 8; box 1 is the box on screen. Then it is dropped into its PC cell, as the box screen does. */
static void seed_move(const char* name, int conv) {
  what = name; read_fails = -1;
  memcpy(g_save, seed, sizeof seed); g_vinfo.valid = true; imgf_clear(&g_img); g_xd_key = 0; g_xd_idx = -1; memset(&g_rec, 0, sizeof g_rec);
  promotes = undos = box_saves = save_fails = save_tries = flash_fails = ledger_msgs = flushfail_msgs = copy_msgs = copy_count = 0; promote_says = XRP_CLAIMED; g_bank_ndel = g_bank_nlanded = 0; s_settle_missed = s_xd_landed = false;
  gen3_read_saveblock1(g_save, g_vinfo.slot, g_sb1); gen3_read_pc_storage(g_save, g_vinfo.slot, g_pc); memcpy(g_sb2, sec(0), 3968);
  PkMon m; ob = os = -1; for (int b = 0; b < 14 && ob < 0; b++) for (int s = 0; s < 30; s++) if (pk_decode_mon(pk_box_slot(g_pc, b, s), false, &m) && !m.isEgg) { ob = b; os = s; break; }
  memcpy(donor, pk_box_slot(g_pc, ob, os), 80); memset(pk_box_slot(g_pc, ob, os), 0, 80);
  img_stage_sections(&g_img, 0, g_save, g_vinfo.slot, 5, 13, g_pc); imgf_clear(&g_img); memcpy(card, g_save, sizeof card);
  memset(bank, 0, sizeof bank); memcpy(bank[2] + 7 * REC_BYTES, donor, 80); memset(bank[0], 0x11, 80); box_load(0);
  card_fresh(FM_FAT); rd_fattime_hook = jrn_fattime_filter; jrnapp_open(&g_rec, g_save, g_vinfo.slot, g_sb2, false, true, "/Emerald.sav");
  if (conv) app_xfer_pending_set(1, 0, 0);
  app_step_begin("Box move"); memcpy(pk_box_slot(g_pc, ob, os), donor, 80); app_mark_pc_dirty(); app_bank_defer_delete(2, 7, donor); app_step_end();
}
static void later_edit_then_no(void) { g_sb1[0x490] ^= 1; app_stage_sb1(); answer = 0; flush_on_exit(); }

int main(void) {
  FILE* f = fopen("tests/fixtures/POKEMON_EMER_BPEE00.sav", "rb"); if (!f || fread(seed, 1, sizeof seed, f) != sizeof seed) return 2; fclose(f);
  memcpy(g_save, seed, sizeof seed);
  for (g_vinfo.slot = 0; g_vinfo.slot < 2; g_vinfo.slot++) if (gen3_find_section(g_save, g_vinfo.slot, 0) >= 0 && gen3_find_section(g_save, g_vinfo.slot, 13) >= 0) break;

  for (int conv = 0; conv < 2; conv++) {
    seed_move(conv ? "Game Boy mon, a save then no" : "Gen 3 mon, a save then no", conv);
    OK(app_commit_block(0, 0, g_sb2), "the save failed");
    OK(on_card() && !in_bank(), "after the save: on the card %d, still in the Bank %d", on_card(), in_bank());
    OK(g_loaded == 0 && g_bankbuf[0] == 0x11, "the Bank screen's box was not given back (loaded %d)", g_loaded);
    OK(!conv || (promotes == 1 && !app_xfer_pending()), "the transfer record was not promoted by the save");
    char nm[25] = ""; int rc = app_undo_redo(-1, nm);
    OK(rc != AUR_DONE && !memcmp(pk_box_slot(g_pc, ob, os), donor, 80), "undo went past the Bank deletion (rc %d '%s')", rc, nm);
    later_edit_then_no();
    OK(on_card() && !in_bank() && !undos, "after 'no': on the card %d, in the Bank %d, record removed %d", on_card(), in_bank(), undos);
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, no save then no" : "Gen 3 mon, no save then no", conv);
    later_edit_then_no();
    OK(!on_card() && in_bank() && !g_bank_ndel && box_saves == 0 && undos == conv && promotes == 0,
       "card %d bank %d queued %d saves %d undos %d promotes %d", on_card(), in_bank(), g_bank_ndel, box_saves, undos, promotes);
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, the save FAILS" : "Gen 3 mon, the save FAILS", conv);
    flash_fails = 1;
    OK(!app_commit_block(0, 0, g_sb2), "a failed flash write reported success");
    OK(in_bank() && box_saves == 0 && g_bank_ndel == 1 && promotes == 0 && (!conv || app_xfer_pending()),
       "the Bank original or the record was touched: bank %d saves %d queued %d promotes %d", in_bank(), box_saves, g_bank_ndel, promotes);
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, plain exit save" : "Gen 3 mon, plain exit save", conv);
    answer = 1; flush_on_exit(); flush_on_exit();                  /* "yes", then a later clean exit */
    OK(on_card() && !in_bank() && box_saves == 1 && g_bank_ndel == 0, "card %d bank %d box saves %d queued %d", on_card(), in_bank(), box_saves, g_bank_ndel);
    OK(promotes == conv && !ledger_msgs && !flushfail_msgs, "promotes %d, ledger messages %d", promotes, ledger_msgs);
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, the Bank write fails" : "Gen 3 mon, the Bank write fails", conv);
    save_fails = 1;
    OK(app_commit_block(0, 0, g_sb2) && in_bank() && g_bank_ndel == 1, "a failed deletion was not kept queued (%d)", g_bank_ndel);
    save_fails = 0; flush_on_exit();
    OK(!in_bank() && g_bank_ndel == 0, "the exit did not retry the kept deletion");
    jrnapp_close(&g_rec);

    /* SAVE & finish: the save's own settle fails, then save-now flushes a second time, then the exit */
    seed_move(conv ? "Game Boy mon, save-now with a failing Bank write" : "Gen 3 mon, save-now with a failing Bank write", conv);
    save_fails = 1;
    OK(app_xfer_save_now() && in_bank() && g_bank_ndel == 1 && flushfail_msgs == 1,
       "kept %d, told %d, in the Bank %d: the second flush took the failed one for done", g_bank_ndel, flushfail_msgs, in_bank());
    OK(g_loaded == 0 && g_bankbuf[0] == 0x11 && !g_dirty, "the Bank screen's box was not given back (loaded %d)", g_loaded);
    OK(save_tries == 1, "the failing Bank write was tried %d times in one save: its message would show again", save_tries);
    save_fails = 0; flush_on_exit();
    OK(!in_bank() && g_bank_ndel == 0, "the exit did not retry the kept deletion");
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, the box on screen has unsaved edits" : "Gen 3 mon, the box on screen has unsaved edits", conv);
    g_bankbuf[1] = 0x77; g_dirty = true; save_fails = 1;
    OK(app_commit_block(0, 0, g_sb2) && g_loaded == 0 && g_bankbuf[1] == 0x77 && g_dirty && g_bank_ndel == 1 && in_bank(),
       "an unsaved edit was lost: loaded %d byte %02x dirty %d queued %d", g_loaded, g_bankbuf[1], g_dirty, g_bank_ndel);
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, unsaved edits in the deletion's own box" : "Gen 3 mon, unsaved edits in the deletion's own box", conv);
    box_load(2); g_bankbuf[1] = 0x77; g_dirty = true; save_fails = 1;
    OK(app_commit_block(0, 0, g_sb2) && g_loaded == 2 && g_bankbuf[1] == 0x77 && g_dirty && g_bank_ndel == 1 && in_bank(),
       "an unsaved edit was lost: loaded %d byte %02x dirty %d queued %d", g_loaded, g_bankbuf[1], g_dirty, g_bank_ndel);
    jrnapp_close(&g_rec);
  }
  for (int conv = 0; conv < 2; conv++) {
    /* M1: the save lands, the settle's Bank write fails, then one more edit and "no": the landed move stays a move */
    seed_move(conv ? "Game Boy mon, settle's Bank write fails, then no" : "Gen 3 mon, settle's Bank write fails, then no", conv);
    save_fails = 1; if (conv) promote_says = XRP_FAIL;           /* the same bad card refuses the record's rewrite */
    OK(app_commit_block(0, 0, g_sb2) && in_bank() && g_bank_ndel == 1, "a failed deletion was not kept queued (%d)", g_bank_ndel);
    save_fails = 0; promote_says = XRP_CLAIMED; later_edit_then_no();
    OK(on_card() && !in_bank() && !undos && !g_bank_ndel && !app_xfer_pending() && promotes == 2 * conv,
       "on the card %d, in the Bank %d, record removed %d, queued %d, promotes %d", on_card(), in_bank(), undos, g_bank_ndel, promotes);
    OK(!copy_msgs, "a deletion that worked at 'no' showed the Bank-copy message");
    jrnapp_close(&g_rec);

    /* ... and the deletion fails a second time at "no": said once, with the count, and the original stays queued */
    seed_move(conv ? "Game Boy mon, the Bank write fails twice, then no" : "Gen 3 mon, the Bank write fails twice, then no", conv);
    save_fails = 1;
    OK(app_commit_block(0, 0, g_sb2) && g_bank_ndel == 1 && !copy_msgs, "queued %d, messages %d", g_bank_ndel, copy_msgs);
    later_edit_then_no();
    OK(copy_msgs == 1 && copy_count == 1 && in_bank() && on_card() && g_bank_ndel == 1 && !undos,
       "messages %d count %d in the Bank %d on the card %d queued %d", copy_msgs, copy_count, in_bank(), on_card(), g_bank_ndel);
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, a landed move, then an unsaved one, then no" : "Gen 3 mon, a landed move, then an unsaved one, then no", conv);
    save_fails = 1;
    OK(app_commit_block(0, 0, g_sb2) && g_bank_ndel == 1, "a failed deletion was not kept queued (%d)", g_bank_ndel);
    memset(bank[1], 0x22, 80); pdna_bank_defer_delete(1, 0, bank[1]);           /* a second move, not saved */
    save_fails = 0; later_edit_then_no();
    OK(!in_bank() && bank[1][0] == 0x22 && !g_bank_ndel, "landed original %d, unsaved one's original %02x, queued %d", in_bank(), bank[1][0], g_bank_ndel);
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, a refused move after a kept deletion" : "Gen 3 mon, a refused move after a kept deletion", conv);
    save_fails = 1;
    OK(app_commit_block(0, 0, g_sb2) && g_bank_ndel == 1, "a failed deletion was not kept queued (%d)", g_bank_ndel);
    pdna_bank_defer_pop(1); memset(bank[1], 0x22, 80); pdna_bank_defer_delete(1, 0, bank[1]);
    save_fails = 0; later_edit_then_no();
    OK(bank[1][0] == 0x22, "a move that was never saved lost its Bank original");
    jrnapp_close(&g_rec);

    /* a card error while paging the deletion's box in: nothing is deleted, nothing is forgotten */
    seed_move(conv ? "Game Boy mon, the Bank box cannot be read" : "Gen 3 mon, the Bank box cannot be read", conv);
    read_fails = 2;
    OK(app_commit_block(0, 0, g_sb2) && in_bank() && g_bank_ndel == 1 && box_saves == 0, "in the Bank %d, queued %d, box writes %d", in_bank(), g_bank_ndel, box_saves);
    OK(g_loaded == 0 && g_bankbuf[0] == 0x11 && !g_box_unread, "the Bank screen's box was not given back (loaded %d)", g_loaded);
    read_fails = -1; flush_on_exit();
    OK(!in_bank() && g_bank_ndel == 0, "the exit did not retry the kept deletion");
    jrnapp_close(&g_rec);

    seed_move(conv ? "Game Boy mon, the box on screen cannot be read back" : "Gen 3 mon, the box on screen cannot be read back", conv);
    read_fails = 0;
    OK(app_commit_block(0, 0, g_sb2) && !in_bank(), "the deletion did not happen");
    OK(g_loaded == -1, "the screen is left on an empty, write-refused box (loaded %d unread %d)", g_loaded, g_box_unread);
    jrnapp_close(&g_rec);
  }
  /* M1: the settle's promotion fails: "no" later claims the record, it does not undo it */
  seed_move("Game Boy mon, settle's ledger write fails, then no", 1); promote_says = XRP_FAIL;
  OK(app_commit_block(0, 0, g_sb2) && app_xfer_pending(), "the record is not pending after a failed promotion");
  promote_says = XRP_CLAIMED; later_edit_then_no();
  OK(!undos && !app_xfer_pending() && promotes == 2, "record removed %d, pending %d, promotes %d", undos, app_xfer_pending(), promotes);
  jrnapp_close(&g_rec);
  /* ... and a NEW transfer after that one is not treated as landed */
  seed_move("Game Boy mon, a new transfer after a landed one, then no", 1); promote_says = XRP_FAIL;
  OK(app_commit_block(0, 0, g_sb2), "the save failed");
  app_xfer_pending_set(2, 0, 0); promote_says = XRP_CLAIMED; later_edit_then_no();
  OK(undos == 1, "the unsaved transfer's record was not undone (%d)", undos);
  jrnapp_close(&g_rec);

  static const XrPromote P[] = { XRP_CLAIMED, XRP_FAIL, XRP_READ_FAIL, XRP_MISMATCH };
  static const char* const N[] = { "save-now, promoted", "save-now, ledger write fails", "save-now, ledger unreadable", "save-now, ledger entry changed" };
  for (int i = 0; i < 4; i++) {
    seed_move(N[i], 1); promote_says = P[i];
    bool r = app_xfer_save_now();
    OK(r == (i == 0) && ledger_msgs == (i != 0), "returned %d with %d LEDGER messages", r, ledger_msgs);
    OK(!in_bank() && box_saves == 1, "Bank original: still there %d, box saves %d", in_bank(), box_saves);
    OK(app_xfer_pending() == (i == 1 || i == 2), "pending %d", app_xfer_pending());
    jrnapp_close(&g_rec);
  }
  printf("save settle: %d checks, %d failed\n", nchecks, bad);
  return bad != 0;
}
