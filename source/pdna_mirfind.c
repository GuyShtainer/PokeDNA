/* SPDX-License-Identifier: GPL-3.0-or-later
 * pdna_mirfind.c -- B512 Mirage Island day finder screen (L3a: the RAM sources: party, PC, Bank).
 *
 * R on the Mirage Island screen opens it. READ-ONLY: it never stages or commits anything. Memory: the whole state
 * (MfState, ~13.7 KB) is borrowed from g_entries through app_box_swap_acquire and released on the ONE exit, after
 * app_box_swap_canary_ok(); this file has no static data. Walk order = owner order (party, PC, Bank). A Bank with
 * unsaved edits is skipped (the peek would flush = write it). Loops are bounded: 6 + 420 + 16 * 30 records. */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_app.h"
#include "pdna_bank.h"
#include "bank_cell.h"
#include "data_tables.h"
#include "gba_rtc.h"
#include "gen3_save.h"
#include "log.h"
#include "snd.h"
#include "ui.h"
#include "pdna_mirfind.h"
#include "pdna_mirfind_sav.h"

_Static_assert(sizeof(MfState) <= APP_BOX_SWAP_ACQUIRE_BYTES, "MfState must fit the borrowed arena");

#define MF_ROW_Y0   44
#define MF_ROW_PITCH 19
#define MF_PC_RECS  420
#define MF_PC_OFF   4

enum { MF_SHOW_TABLE = 0, MF_SHOW_NOHIT = 1, MF_SHOW_NOCLOCK = 2 };

static void mf_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static u16 mf_wait(u16 mask) {
  u16 k, fresh;
  do { mf_vsync(); fresh = key_hit(mask); k = fresh | key_repeat(mask & (KEY_UP | KEY_DOWN)); } while (!k);
  if (fresh & KEY_B) snd_back(); else snd_move();
  return k;
}

/* One record. collect: set its key's bit and count it. owners: give the owner to any hit of that key with none yet. */
static void mf_see(MfState* s, int mode, const uint8_t* rec, int kind, int a, int b) {
  uint16_t key;
  if (!pk_record_key(rec, &key)) return;
  if (mode == MF_MODE_COLLECT) { (void)mirage_bm_add(s->bm, key); s->count++; return; }
  for (int i = 0; i < s->n_hit && i < MIRAGE_TOP; i++) {
    if (s->hit[i].key != key || s->own_kind[i] != MF_OWN_NONE) continue;
    s->own_kind[i] = (uint8_t)kind; s->own_a[i] = (uint8_t)a; s->own_b[i] = (uint8_t)b;
    const char* nm = "?";
    if (pk_decode_mon(rec, false, &s->mon)) nm = s->mon.nickname[0] ? s->mon.nickname : pk_species_name(s->mon.species);
    unsigned j = 0;
    while (j < MF_NAME_BYTES - 1u && nm[j]) { s->name[i][j] = nm[j]; j++; }
    s->name[i][j] = 0;
  }
}

static int mf_unowned(const MfState* s) {
  int n = 0;
  for (int i = 0; i < s->n_hit && i < MIRAGE_TOP; i++) if (s->own_kind[i] == MF_OWN_NONE) n++;
  return n;
}

static void mf_walk_party(MfState* s, const uint8_t* sb1, int mode) {
  int n = sb1[SB1_OFF_PARTY_COUNT];
  if (n > G3_PARTY_SIZE) n = G3_PARTY_SIZE;
  for (int i = 0; i < n; i++) mf_see(s, mode, sb1 + SB1_OFF_PARTY + (uint32_t)i * 100u, MF_OWN_PARTY, i + 1, 0);
}

static void mf_walk_pc(MfState* s, const uint8_t* pc, int mode) {
  for (int i = 0; i < MF_PC_RECS; i++)
    mf_see(s, mode, pc + MF_PC_OFF + (uint32_t)i * 80u, MF_OWN_PC, i / 30 + 1, i % 30 + 1);
}

static void mf_walk_bank(MfState* s, int mode) {
  for (int b = 0; b < PDNA_BANK_BOXES; b++) {
    if (mode == MF_MODE_OWNERS && mf_unowned(s) == 0) break;
    bool unread = false;
    const uint8_t* r = pdna_bank_peek_box_ex(b, &unread);
    if (!r) continue;
    for (int c = 0; c < 30; c++) {
      const uint8_t* rec = r + (uint32_t)c * 80u;
      if (bc_is_native(rec)) continue;                 /* a Game Boy cell: no Gen-3 personality */
      mf_see(s, mode, rec, MF_OWN_BANK, b + 1, c + 1);
    }
  }
}

/* Today's three sources (the table, then the owners of its hits). */
static void mf_collect(MfState* s, const uint8_t* sb1, const uint8_t* pc) {
  memset(s->bm, 0, sizeof s->bm);
  s->count = 0;
  mf_walk_party(s, sb1, MF_MODE_COLLECT);
  mf_walk_pc(s, pc, MF_MODE_COLLECT);
  s->bank_on = pdna_bank_has_dirty() ? 0u : 1u;      /* D3: a dirty Bank is skipped, never peeked */
  if (s->bank_on) mf_walk_bank(s, MF_MODE_COLLECT);
}

static void mf_table(MfState* s, const uint8_t* sb1, const uint8_t* pc) {
  s->n_hit = mirage_find(s->bm, s->hi, s->lo, s->var_days, true, s->today, mirage_horizon(s->today - 1), s->hit);
  memset(s->own_kind, 0, sizeof s->own_kind);
  memset(s->name, 0, sizeof s->name);
  memset(s->sav_owner, 0, sizeof s->sav_owner);
  mf_walk_party(s, sb1, MF_MODE_OWNERS);
  if (mf_unowned(s)) mf_walk_pc(s, pc, MF_MODE_OWNERS);
  if (mf_unowned(s) && s->bank_on) mf_walk_bank(s, MF_MODE_OWNERS);
  if (mf_unowned(s) && s->sav_n > 0) (void)mf_sav_walk(s, MF_MODE_OWNERS);
}

static void mf_owner_text(const MfState* s, int i, char* b) {
  switch (s->own_kind[i]) {
    case MF_OWN_PARTY: siprintf(b, "Party %d", s->own_a[i]); break;
    case MF_OWN_PC:    siprintf(b, "Box %d slot %d", s->own_a[i], s->own_b[i]); break;
    case MF_OWN_BANK:  siprintf(b, "Bank %d slot %d", s->own_a[i], s->own_b[i]); break;
    case MF_OWN_SAV:   /* own_a 0 = that save's party */
      if (s->own_a[i]) siprintf(b, "%.14s box %d", s->sav_owner[i], s->own_a[i]); else siprintf(b, "%.14s party", s->sav_owner[i]);
      break;
    default:           b[0] = 0; break;
  }
}

static void mf_draw_row(const MfState* s, int i, bool cur) {
  char b[40];
  int y, mo, d;
  int y0 = MF_ROW_Y0 + i * MF_ROW_PITCH;
  gen3_days_to_date(s->hit[i].game_day - 1, &y, &mo, &d);
  if (s->hit[i].t == 0) siprintf(b, "%c today %04d-%02d-%02d %-10.10s", cur ? '>' : ' ', y, mo, d, s->name[i]);
  else siprintf(b, "%c%5ldd %04d-%02d-%02d %-10.10s", cur ? '>' : ' ', (long)s->hit[i].t, y, mo, d, s->name[i]);
  ui_text(6, y0, cur ? UI_TEXT : UI_DIM, b);
  mf_owner_text(s, i, b);
  ui_text(6 + 6 * 8, y0 + 9, UI_DIM, b);
}

static void mf_draw_head(const MfState* s, const uint8_t* sb2) {
  char b[44];
  int y, mo, d;
  gen3_days_to_date(s->today - 1, &y, &mo, &d);
  (void)sb2;
  ui_text(4, 4, UI_TITLE, "MIRAGE ISLAND: FIND A DAY");
  ui_hline(0, 14, UI_SCR_W, UI_BORDER);
  siprintf(b, "%ld Pokemon  Bank %s  +%ld sav", (long)s->count, s->bank_on ? "on" : "off", (long)s->sav_n);
  if (strlen(b) > 29u) siprintf(b, "%ld Pokemon Bank %s +%ld sav", (long)s->count, s->bank_on ? "on" : "off", (long)s->sav_n);
  ui_text(6, 20, UI_DIM, b);
  siprintf(b, "Game day %04d-%02d-%02d dice %04X", y, mo, d, s->hi);
  ui_text(6, 30, UI_DIM, b);
}

static void __attribute__((noinline)) mf_draw(const MfState* s, const uint8_t* sb2, int mode, int sel) {
  ui_clear();
  mf_draw_head(s, sb2);
  if (mode == MF_SHOW_TABLE) {
    for (int i = 0; i < s->n_hit && i < MIRAGE_TOP; i++) mf_draw_row(s, i, i == sel);
  } else if (mode == MF_SHOW_NOHIT) {
    ui_text(6, 48, UI_WARN, "No day before 2080 for");
    ui_text(6, 58, UI_WARN, "these Pokemon.");
  } else {
    ui_text(6, 48, UI_WARN, "Set the clock in the game");
    ui_text(6, 58, UI_WARN, "first: the island dice");
    ui_text(6, 68, UI_WARN, "never roll.");
  }
  if (!s->bank_on) ui_text(6, 141, UI_DIM, "Bank skipped: unsaved edits");
  ui_text(4, 152, UI_DIM, "SEL +saves  B back");
  if (s->sav_skip) { char b[16]; siprintf(b, "%d skipped", (int)s->sav_skip); ui_text(160, 152, UI_DIM, b); }
}

static int mf_mode(const MfState* s, bool clock_on) {
  if (!clock_on) return MF_SHOW_NOCLOCK;
  return s->n_hit > 0 ? MF_SHOW_TABLE : MF_SHOW_NOHIT;
}

/* The screen proper: everything between acquire and release. */
static void __attribute__((noinline)) mf_run(MfState* s, const uint8_t* sb1, const uint8_t* sb2, const uint8_t* pc,
                                              PkGame game, int rtc_days, int rtc_sec) {
  bool clock_on = mirage_clock_on(sb1, game);
  int sel = 0;
  memset(s, 0, sizeof *s);
  s->today = gen3_clock_game_day(sb2, rtc_days, rtc_sec);
  s->var_days = gen3_daily_day_get(sb1, game);
  (void)mirage_get(sb1, game, &s->hi, &s->lo);
  ui_clear();
  ui_text(6, 60, UI_DIM, "Reading Pokemon...");
  mf_collect(s, sb1, pc);
  if (clock_on) mf_table(s, sb1, pc);
  for (;;) {
    mf_draw(s, sb2, mf_mode(s, clock_on), sel);
    u16 k = mf_wait(KEY_UP | KEY_DOWN | KEY_SELECT | KEY_B);
    if (k & KEY_B) return;
    if (k & KEY_SELECT) {
      s->sav_n = mf_sav_walk(s, MF_MODE_COLLECT);
      if (clock_on) mf_table(s, sb1, pc);
      sel = 0;
    } else if (s->n_hit > 0 && mf_mode(s, clock_on) == MF_SHOW_TABLE) {
      if (k & KEY_UP)   sel = (sel > 0) ? sel - 1 : s->n_hit - 1;
      if (k & KEY_DOWN) sel = (sel + 1) % s->n_hit;
    }
  }
}

void __attribute__((noinline)) pdna_mirfind(const uint8_t* sb1, const uint8_t* sb2, const uint8_t* pc, PkGame game) {
  GbaRtcTime live;
  if (!sb1 || !sb2 || !pc) return;
  if (!gba_rtc_get(&live)) {                           /* D11: no cart clock, no table */
    msg_wait("NO CART CLOCK", UI_WARN, "Turn on GAME RTC and", "set the cart TIME.");
    return;
  }
  MfState* s = (MfState*)app_box_swap_acquire(sizeof(MfState));
  if (!s) { msg_wait("MIRAGE FINDER", UI_WARN, "BUSY - try again", 0); return; }
  mf_run(s, sb1, sb2, pc, game, gen3_rtc_days(live.year, live.month, live.day),
         live.hour * 3600 + live.minute * 60 + live.second);
  if (!app_box_swap_canary_ok()) log_line("mirfind: arena canary tripped");
  app_box_swap_release();
}
