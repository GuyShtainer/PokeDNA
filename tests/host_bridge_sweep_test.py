#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_bridge_sweep_test.py -- lane p470-bridge (B478): a REAL host sweep of the native Bank -> Game Boy bridge's settle tail.

Reuses tests/host_paste_sweep_test.py (imported as a module: slice_fn, mutate, the C prelude PRE/MID with the hs_write_verified
rename seam and the g_whereunk seam, build_libs, the lib list). Slices the REAL bridge_settle, xfer_down_write, xfer_down_undo,
xfer_down_claim_now, gb_persist_ex (+ gb_ledger_absent_heal, gb_unknown_rolls_back) out of source/pdna_gen12.c and the PENDING
(SAVE FIRST) branch of the REAL gb_bridge_restore_up, and drives the tail of gb_bank_down_bridge the way the real function does
(ledger write, insert, bridge_settle).

Matrix per generation (Red.sav, Gold.sav): {copy cell, non-copy cell} x {no older entry, an older CLAIMED entry for the same key}
x {no fault, rename outcome 1 TMP_AND_OLD / 2 TMP_ONLY / 3 NEITHER, 4 UNKNOWN, a power cut at every sector k, ONE refused write at
every k}. Per run it checks (the card is the oracle; a cut's return value is not trusted):
  LANDED => the card holds the new save and the entry is CLAIMED;
  REFUSED, non-copy: TMP_ONLY / UNKNOWN => the entry exists and is PENDING; save intact on the card => no new entry;
  the card holds the new mon => an entry exists (any run); a PENDING entry is never CLAIMED for a mon not on the card;
  a copy cell never writes an entry; an older entry for the same key is unchanged on a provably-not-landed run;
  a retry after any single fault lands with exactly ONE CLAIMED entry for the key; boxoam_resume ran exactly once;
  a PENDING bridge entry is refused by the REAL gb_bridge_restore_up PENDING branch, never restored.
MUTANTS (each must be RED): M1 undo on every !ok (= main), M2 never undo, M3 claim-now also on !ok, M4 plain gb_persist (no
maybe_on_card), M5 drop !copy from the undo guard (no RED expected, recorded), M6 the SAVE FIRST wall removed, M7/M8 gb_persist_ex loses maybe_on_card for TMP_ONLY / UNKNOWN.
Skips (exit 0) when no C compiler or the GB corpus saves are absent.
"""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_paste_sweep_test as ps  # noqa: E402  (the shared slicer / harness prelude)
import host_y12_togame_gb_sites_test as y12  # noqa: E402  (the real-call-site pins, shared with B478 F2)

# wf 5 (B478 F4): the real write LANDS at the save path, then the where-check answers UNKNOWN (the card did not say).
# The harness's wf 4 leaves the card in the TMP_AND_OLD state, so no run had a really-landed UNKNOWN.
_SEAM = '  if (!g_wfault || pl < 8 || strcmp(path + pl - 8, "test.sav") != 0) return sf_write_verified(path, buf, len);'
assert _SEAM in ps.MID, "the paste sweep's write seam moved"
ps.MID = ps.MID.replace(_SEAM, _SEAM + '\n  if (g_wfault == 5) { SfStatus s5 = sf_write_verified(path, buf, len); g_whereunk = 1; return s5 == SF_OK ? SF_ERR_RENAME : s5; }')

ROOT = ps.ROOT
GEN12 = ps.GEN12
CORPUS = ps.CORPUS
CC = ps.CC

checks = 0
fails: list[str] = []


def check(cond: bool, msg: str) -> None:
    global checks
    checks += 1
    if not cond:
        fails.append(msg)


EXTRA = r'''
typedef enum { BANK_DOWN_REFUSED = 0, BANK_DOWN_LANDED = 1, BANK_DOWN_CONVERTED = 2 } BankDownResult;
static int g_oam;   /* 1 = suspended by the caller; bridge_settle must resume exactly once */
static void boxoam_suspend(void) { g_oam++; }
static void boxoam_resume(void) { g_oam--; }
'''

DRIVER = r'''
#define SAVEPATH "/PokeDNA/test.sav"
#define ROMS "%CORPUS%"
static uint8_t g_a[65536], g_b[65536], g_buf[65536], g_card0[65536], g_ref[65536];
static uint32_t g_n;
static int g_checks, g_failn;
static char g_cur[160];
#define CHK(c, ...) do { g_checks++; if (!(c)) { g_failn++; if (g_failn <= 14) { printf("  FAIL [%s] ", g_cur); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static GbEditMon g_mon; static int g_box; static uint64_t g_key;
static uint8_t g_cellA[80], g_cellB[80];
static GbscEntry g_entA;               /* the older entry as seeded */
static int g_seed;

static int ndlg_eq(const char* t) { int c = 0; for (int i = 0; i < g_ndlg; i++) if (!strcmp(g_dlg[i], t)) c++; return c; }
static uint32_t read_file(const char* p, uint8_t* out, uint32_t cap) {
  uint32_t n = 0; SfStatus st = sf_read_full(p, out, cap, &n);
  if (st != SF_OK) { char t[160]; snprintf(t, sizeof t, "%s.tmp", p); n = 0; st = sf_read_full(t, out, cap, &n); }
  return st == SF_OK ? n : 0xFFFFFFFFu;
}
static void remount(void) { f_mount(0, "", 0); f_mount(&s_fs, "", 1); }
static bool gb_session_open_on(Ed* e, uint8_t* img, uint32_t len) {
  e->img = img; e->len = len; e->path = SAVEPATH;
  return gbs_open(&e->s, img, len, e->scratch, sizeof e->scratch) == GBS_OK;
}
static bool fresh_session(void) {
  uint32_t n = read_file(SAVEPATH, g_a, sizeof g_a); if (n == 0xFFFFFFFFu) return false;
  memcpy(g_b, g_a, n); g_ed->pristine = g_b;
  return gb_session_open_on(g_ed, g_a, n);
}

/* the REAL SAVE FIRST wall of gb_bridge_restore_up, as a function of the entry: -2 refused, 0 the restore goes on */
%BRIDGEGATE%

/* the ledger for g_key as the card holds it. Fills n_total and the entries whose original80 == cell (nmatch, first match in *m). */
static int ledger_scan(const uint8_t* cell, GbscEntry* m, int* nmatch) {
  char path[GBSC_PATH_MAX]; (void)xr_path_for_key(path, g_key);
  static uint8_t lb[GBSC_FILE_MAX]; uint32_t r = read_file(path, lb, sizeof lb);
  *nmatch = 0; if (r == 0xFFFFFFFFu) return -1;
  int n = gbsc_count(lb, r); if (n < 0) return -2;
  for (int i = 0; i < n; i++) { GbscEntry e; if (!gbsc_get(lb, r, i, &e)) continue;
    if (memcmp(e.original80, cell, 80) == 0) { if (*nmatch == 0 && m) *m = e; (*nmatch)++; } }
  return n;
}
static bool same_entry(const GbscEntry* x, const GbscEntry* y) {
  return memcmp(x->original80, y->original80, 80) == 0 && x->state == y->state && x->kind == y->kind && x->direction == y->direction;
}

static void seed_older(void) {   /* an older CLAIMED entry (cell A) for the same key, written BEFORE any fault is armed */
  char path[GBSC_PATH_MAX]; uint32_t wlen = 0;
  int idx = xfer_down_write(g_key, g_cellA, &g_mon, XR_DIR_ABROAD_GB, NULL, g_ed->sidecar, path, &wlen, NULL);
  if (idx >= 0) xfer_down_claim_now(g_ed->sidecar, wlen, idx, path);
  int nm; (void)ledger_scan(g_cellA, &g_entA, &nm);
}

/* the tail of gb_bank_down_bridge, in the real function's own order */
static int do_bridge(bool copy) {
  g_ndlg = 0; g_log[0] = 0; g_oam = 1;
  char path[GBSC_PATH_MAX]; uint32_t wlen = 0; int idx = -1; bool pp = false;
  /* B478 F3: a copy cell leaves `path` unread-by-design; poison it with a LIVE ledger path (the stale-frame case) so a settle that
   * undoes on a copy would delete the seeded older entry. The real bridge now initialises path[0] = 0 as defence in depth. */
  if (copy) (void)xr_path_for_key(path, g_key); else path[0] = 0;
  if (!copy) {
    idx = xfer_down_write(g_key, g_cellB, &g_mon, XR_DIR_ABROAD_GB, NULL, g_ed->sidecar, path, &wlen, &pp);
    if (idx < 0) { g_oam--; return BANK_DOWN_REFUSED; }
  }
  int newslot = -1;
  if (gbs_load_list(&g_ed->s, g_box, g_ed->list) != GBS_OK) { g_oam--; return BANK_DOWN_REFUSED; }
  GbsStatus ist = gbs_insert(&g_ed->s, g_box, &g_mon, &newslot, g_ed->list);
  if (ist != GBS_OK) { gb_rollback(); if (!copy && !pp) xfer_down_undo(path, g_ed->sidecar); g_oam--; return BANK_DOWN_REFUSED; }
  return (int)bridge_settle(copy, pp, path, wlen, idx, g_box, newslot);
}

/* arms: 0 landed+claimed, 1 TMP_AND_OLD, 2 TMP_ONLY, 3 NEITHER, 4 UNKNOWN, 5 power cut, 6 refused write, 7 SAVE FIRST wall refusal */
static int g_reach[9];
static int g_e2runs;
static const char* const ARM[8] = { "LANDED_CLAIMED", "TMP_AND_OLD", "TMP_ONLY", "NEITHER", "UNKNOWN", "POWER_CUT", "WRITE_REFUSED", "SAVEFIRST_WALL" };

/* mode 0 none (wf = rename outcome 0..4), 1 cut@k, 2 one refused write@k. Returns whether the injected fault fired. */
static bool one(int gen, bool copy, int mode, long k, int wf, const uint8_t* refimg, bool want_retry) {
  rd_restore(); rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0;
  g_wfault = 0; g_whereunk = 0; g_nbackup = 0;
  if (!fresh_session()) { CHK(0, "session open"); return false; }
  if (g_seed) seed_older();
  if (mode == 1) rd_cut_sectors = k; if (mode == 2) rd_fail_at = k; g_wfault = wf;
  int ret = do_bridge(copy);
  bool fired = (mode == 1) ? (rd_cut_fired != 0) : (mode == 2) ? (rd_fail_at < 0) : (wf != 0);
  rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; g_wfault = 0; g_whereunk = 0;
  remount();
  snprintf(g_cur, sizeof g_cur, "gen%d %s seed%d mode%d k=%ld wf%d", gen, copy ? "copy" : "move", g_seed, mode, k, wf);
  uint8_t card[65536]; uint32_t cn = read_file(SAVEPATH, card, sizeof card);
  static uint8_t main_only[65536]; uint32_t mn = 0; SfStatus ms = sf_read_full(SAVEPATH, main_only, sizeof main_only, &mn);
  bool main_old = (ms == SF_OK && mn == g_n && memcmp(main_only, g_card0, g_n) == 0);
  bool card_new = (cn == g_n && memcmp(card, refimg, g_n) == 0);     /* main or the verified .tmp the next boot restores */
  GbscEntry b; memset(&b, 0, sizeof b); int nb = 0; int ntot = ledger_scan(g_cellB, &b, &nb);
  CHK(g_oam == 0, "boxoam_resume count off: %d (must resume exactly once)", g_oam);
  CHK(cn != 0xFFFFFFFFu || fired, "the save file vanished with no fault");
  if (cn != 0xFFFFFFFFu) CHK(main_old || card_new, "the card save is neither old nor new (torn/lost)");
  if (copy) { CHK(nb == 0, "a copy cell wrote %d ledger entries (decision 9)", nb); CHK(ntot == (g_seed ? 1 : -1) || (g_seed == 0 && ntot <= 0), "copy: ledger entries %d", ntot); }
  else      CHK(nb <= 1, "%d entries for the one cell (REPLACE-by-key broken)", nb);
  if (!copy && card_new) CHK(nb == 1, "the card holds the new mon but there is NO ledger entry (loss)");
  if (!copy && nb == 1 && !card_new) CHK(b.state == XR_STATE_PENDING, "entry state %d for a mon NOT on the card (must be PENDING)", b.state);
  if (!copy && nb == 1 && b.state == XR_STATE_CLAIMED) CHK(card_new, "CLAIMED but the card does not hold the new save");
  if (g_seed && !copy && !card_new && mode != 1) {           /* provably not landed: the older entry stays, byte for byte */
    GbscEntry a; int na; (void)ledger_scan(g_cellA, &a, &na);
    CHK(na == 1 && same_entry(&a, &g_entA), "the older entry for the same key changed or vanished (na=%d)", na);
  }
  if (g_seed) { GbscEntry a; int na; (void)ledger_scan(g_cellA, &a, &na);
    if (mode != 1) CHK(na == 1 && same_entry(&a, &g_entA), "the older entry changed (na=%d)", na); else CHK(na <= 1, "older entry duplicated"); }
  if (mode != 1) {   /* the return value is trustworthy */
    if (ret == BANK_DOWN_LANDED) {
      CHK(card_new && cn == g_n && memcmp(card, g_ed->img, g_n) == 0, "LANDED but the card does not hold the new save");
      if (!copy) { CHK(nb == 1, "LANDED but no entry (%d)", nb);
        if (nb == 1) { bool claim_failed = strstr(g_log, "xfer_down claim: ") != NULL;   /* the pre-existing exception: LANDED + PENDING only when the claim write itself failed (I4/B468) */
          CHK(b.state == XR_STATE_CLAIMED || (claim_failed && b.state == XR_STATE_PENDING), "LANDED, entry state %d is not CLAIMED", b.state); } }
      if (mode == 0 && wf == 0 && !copy) g_reach[0]++;
    } else if (!copy) {
      bool want_pending = (wf == 2 || wf == 4 || wf == 5) || (mode == 2 && ms != SF_OK && card_new);   /* TMP_ONLY / UNKNOWN */
      bool persist_ran = strstr(g_log, "gb xferdown: write") != NULL;   /* a refusal inside xfer_down_write's own ledger write never reached the settle */
      if (main_old && wf != 4 && persist_ran) CHK(nb == 0, "REFUSED with the old save intact left %d entries (must be none: not landed) log=%.500s dlg0=%s", nb, g_log, g_ndlg ? g_dlg[0] : "");
      if (want_pending) { CHK(nb == 1 && b.state == XR_STATE_PENDING, "unproven refusal: entry must stay PENDING (nb=%d state=%d)", nb, nb ? b.state : -1);
        CHK(strstr(g_log, "down->bridge not confirmed") != NULL, "unproven refusal did not log the PENDING keep"); }
      else if (wf != 0 || mode == 2) CHK(strstr(g_log, "down->bridge not confirmed") == NULL || nb == 1, "keep-PENDING log with no entry");
      if (wf >= 1 && wf <= 5) { int arm = wf == 5 ? 4 : wf;   /* wf 5 (really landed, UNKNOWN answer) shows the UNKNOWN dialog too */
        const char* t = arm == 1 ? PDNA_GBEDIT_TMPANDOLD_TITLE : arm == 2 ? PDNA_GBEDIT_TMPONLY_TITLE : arm == 3 ? PDNA_GBEDIT_SAVELOST_TITLE : PDNA_SAVE_UNKNOWN_TITLE;
        int hit = ndlg_eq(t); CHK(hit == 1, "arm %s: dialog expected once, got %d", ARM[arm], hit); if (hit == 1) g_reach[arm]++; }
      if (wf == 5) { CHK(card_new, "wf 5 must leave the new save on the card (the seam did not land it)"); CHK(nb == 1 && b.state == XR_STATE_PENDING, "wf 5: a really-landed UNKNOWN must keep its entry PENDING (nb=%d)", nb); g_reach[8]++; }
      if (mode == 2 && ret == BANK_DOWN_REFUSED && main_old && nb == 0) g_reach[6]++;
    } else {
      CHK(ret == BANK_DOWN_REFUSED, "copy ret %d", ret);
    }
    /* F4: a provably-not-landed refusal (old save intact on the card, no unknown seam) rolled the in-RAM image back (gb_rollback) */
    if (ret == BANK_DOWN_REFUSED && !copy && main_old && wf != 4 && wf != 5) CHK(memcmp(g_ed->img, g_card0, g_n) == 0, "REFUSED on a provably-not-landed run but the RAM image is not rolled back");
  } else if (fired && !copy) g_reach[5]++;
  /* the SAVE FIRST wall: a PENDING bridge entry is refused by the REAL gate, a CLAIMED one passes it */
  if (!copy && nb == 1) {
    int g = bridge_gate(b);
    if (b.state == XR_STATE_PENDING) { CHK(g == -2, "a PENDING bridge entry was not refused by the SAVE FIRST wall (gate %d)", g); if (g == -2) g_reach[7]++; }
    else CHK(g == 0, "a %d entry hit the SAVE FIRST wall (gate %d)", b.state, g);
  }
  /* the retry on a healed card: exactly one CLAIMED entry for the key, the older one untouched */
  if (want_retry && (mode == 1 || mode == 2 || wf != 0) && fired) {
    if (!fresh_session()) { CHK(0, "retry open"); return fired; }
    int r2 = do_bridge(copy);
    snprintf(g_cur, sizeof g_cur, "gen%d %s seed%d mode%d k=%ld wf%d RETRY", gen, copy ? "copy" : "move", g_seed, mode, k, wf);
    CHK(g_oam == 0, "retry: boxoam count %d", g_oam);
    CHK(r2 == BANK_DOWN_LANDED, "retry did not land (ret %d log=%.900s dlg0=%s)", r2, g_log, g_ndlg ? g_dlg[0] : "");
    uint8_t c2[65536]; uint32_t n2 = read_file(SAVEPATH, c2, sizeof c2);
    CHK(n2 == g_n && memcmp(c2, g_ed->img, g_n) == 0, "retry: card does not hold the retried image");
    GbscEntry b2; int nb2 = 0; int nt2 = ledger_scan(g_cellB, &b2, &nb2);
    if (copy) CHK(nb2 == 0, "retry: copy wrote an entry"); else CHK(nb2 == 1 && b2.state == XR_STATE_CLAIMED, "retry: %d entries, state %d (want exactly 1 CLAIMED)", nb2, nb2 ? b2.state : -1);
    CHK(nt2 == (copy ? g_seed : 1 + g_seed) || (copy && !g_seed && nt2 <= 0), "retry: ledger holds %d entries", nt2);
    if (g_seed) { GbscEntry a; int na; (void)ledger_scan(g_cellA, &a, &na); CHK(na == 1 && same_entry(&a, &g_entA), "retry: older entry changed"); }
  }
  return fired;
}

/* E2 (B478 F1): attempt 1 leaves the mon maybe-on-card (PENDING kept: wf1 2 TMP_ONLY, 5 landed+UNKNOWN); attempt 2 of the SAME cell in the
 * SAME session fails provably (how2 1 = the rolling backup refused, 2 = TMP_AND_OLD). The card may hold the mon => the entry must survive. */
static void e2(int gen, int wf1, int how2) {
  rd_restore(); g_seed = 0; g_wfault = 0; g_whereunk = 0; g_bakfail = 0;
  if (!fresh_session()) { CHK(0, "e2 open"); return; }
  g_wfault = wf1; (void)do_bridge(false); g_wfault = 0; g_whereunk = 0;
  if (how2 == 1) g_bakfail = 1; else g_wfault = 1;
  (void)do_bridge(false); g_bakfail = 0; g_wfault = 0; g_whereunk = 0;
  remount();
  uint8_t card[65536]; uint32_t cn = read_file(SAVEPATH, card, sizeof card);
  bool card_new = (cn == g_n && memcmp(card, g_ref, g_n) == 0);
  GbscEntry b; int nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
  snprintf(g_cur, sizeof g_cur, "E2 gen%d wf1=%d how2=%d", gen, wf1, how2);
  CHK(!card_new || nb == 1, "retry after PENDING: the card holds the mon but the ledger entry is GONE (nb=%d)", nb);
  CHK(nb == 1 && b.state == XR_STATE_PENDING, "retry after PENDING: the entry must stay PENDING (nb=%d)", nb);
  g_e2runs++;
}

static bool setup(int gen) {
  char p[256]; snprintf(p, sizeof p, "%s/%s", ROMS, gen == 1 ? "Red.sav" : "Gold.sav");
  FILE* f = fopen(p, "rb"); if (!f) return false;
  g_n = (uint32_t)fread(g_buf, 1, sizeof g_buf, f); fclose(f);
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 0 };
  f_mount(0, "", 0); rd_init(8192);
  if (f_mkfs("", &opt, s_work, sizeof s_work) != FR_OK || f_mount(&s_fs, "", 1) != FR_OK) return false;
  f_mkdir("/PokeDNA"); f_mkdir("/PokeDNA/xfer");
  Ed* e = g_ed; memcpy(g_a, g_buf, g_n); memcpy(g_b, g_buf, g_n); e->pristine = g_b;
  if (!gb_session_open_on(e, g_a, g_n)) return false;
  bool got = false;
  for (int b = 0; b < gbs_nboxes(&e->s) && !got; b++) {
    uint8_t list[GBS_LIST_BYTES];
    if (gbs_load_list(&e->s, b, list) != GBS_OK) continue;
    for (int sl = 0; sl < gb_list_size(e->s.gen, b); sl++) if (gb_load(&g_mon, e->s.gen, list, b, sl)) { got = true; break; }
  }
  if (!got) return false;
  g_box = -1;
  for (int b = 0; b < gbs_nboxes(&e->s) && g_box < 0; b++) {
    if (gb_box_is_party(e->s.gen, b)) continue;
    static uint8_t im[65536]; GbSession s2; uint8_t sc[GBS_SCRATCH_BYTES]; uint8_t lst[GBS_LIST_BYTES]; int slot = -1;
    memcpy(im, e->img, g_n);
    if (gbs_open(&s2, im, g_n, sc, sizeof sc) == GBS_OK && gbs_insert(&s2, b, &g_mon, &slot, lst) == GBS_OK &&
        gbs_insert(&s2, b, &g_mon, &slot, lst) == GBS_OK) g_box = b;   /* room for TWO: a retry on an image that already holds the first landing */
  }
  if (g_box < 0) return false;
  uint8_t dv4[4] = { gb_get_dv(&g_mon, GB_ATK), gb_get_dv(&g_mon, GB_DEF), gb_get_dv(&g_mon, GB_SPE), gb_get_dv(&g_mon, GB_SPC) };
  g_key = gbsc_key(g_mon.gen, gb_get_otid(&g_mon), dv4, g_mon.otname);
  for (int i = 0; i < 80; i++) { g_cellA[i] = (uint8_t)(0x30 + i); g_cellB[i] = (uint8_t)(0xA0 + i); }
  if (sf_write_verified(SAVEPATH, e->img, g_n) != SF_OK) return false;
  memcpy(g_card0, e->img, g_n);
  rd_snapshot();
  return true;
}

int main(void) {
  int total_runs = 0;
  for (int gen = 1; gen <= 2; gen++) {
    if (!setup(gen)) { printf("  SKIP gen%d (setup)\n", gen); continue; }
    snprintf(g_cur, sizeof g_cur, "gen%d ref", gen);
    rd_restore(); g_seed = 0; if (!fresh_session()) { CHK(0, "ref open"); continue; }
    int rr = do_bridge(false); CHK(rr == BANK_DOWN_LANDED, "ref did not land");
    memcpy(g_ref, g_ed->img, g_n);
    e2(gen, 2, 1); e2(gen, 5, 1); e2(gen, 5, 2);
    for (int copy = 0; copy <= 1; copy++) for (g_seed = 0; g_seed <= 1; g_seed++) {
      (void)one(gen, copy, 0, 0, 0, g_ref, true); total_runs++;
      for (int wf = 1; wf <= 5; wf++) { (void)one(gen, copy, 0, 0, wf, g_ref, true); total_runs++; }
      for (int mode = 1; mode <= 2; mode++)
        for (long k = 0; k < 400; k++) { bool fired = one(gen, copy, mode, k, 0, g_ref, true); total_runs++; if (!fired) break; }
    }
  }
  for (int i = 0; i < 8; i++) CHK(g_reach[i] > 0, "fault arm %s never reached", ARM[i]);
  CHK(g_reach[8] > 0, "the really-landed UNKNOWN arm (wf 5) never reached");
  printf("fault arms reached (%s %s %s %s %s %s %s %s LANDED_UNKNOWN): %d %d %d %d %d %d %d %d %d\n", ARM[0], ARM[1], ARM[2], ARM[3], ARM[4], ARM[5], ARM[6], ARM[7],
         g_reach[0], g_reach[1], g_reach[2], g_reach[3], g_reach[4], g_reach[5], g_reach[6], g_reach[7], g_reach[8]);
  CHK(g_e2runs == 6, "E2 ran %d cases (want 6)", g_e2runs);
  printf("bridge sweep: %d runs, %d checks, %d failed\n", total_runs, g_checks, g_failn);
  return g_failn ? 1 : 0;
}
'''


def bridge_gate_src(text: str, mutate_wall: bool = False) -> str:
    """The REAL SAVE FIRST branch of gb_bridge_restore_up, wrapped as a function of the entry (-2 refused, 0 passes)."""
    start = text.index("gb_bridge_restore_up(int dst_box, const uint8_t cell80[80]) {")
    end = text.index("\n}\n", start)
    body = text[start:end]
    m = re.search(r"  if \(e\.state == XR_STATE_PENDING\) \{[^\n]*\n.*?\n  \}\n", body, re.S)
    assert m, "bridge gate: the PENDING branch of gb_bridge_restore_up moved"
    branch = m.group(0)
    assert "return -2;" in branch, "bridge gate: the PENDING branch no longer refuses"
    if mutate_wall:
        branch = ps.mutate(branch, "if (e.state == XR_STATE_PENDING) {", "if (e.state == 99) {")
    return "static int bridge_gate(GbscEntry e) {\n" + branch + "  return 0;\n}\n"


def build(variant: str, sl: dict, wall_mutant: bool = False) -> Path:
    d = ps.WORK / variant
    d.mkdir(parents=True, exist_ok=True)
    gates = ps.gate_funcs("if (0) return 0;", "if (0)")           # unused here; MID wants the slot filled
    mid = (ps.MID.replace("%UNK%", sl["unk"]).replace("%PERSIST%", sl["persist"]).replace("%GATES%", gates))
    gate = bridge_gate_src(GEN12.read_text(), wall_mutant)
    body = (ps.PRE + sl["heal"] + sl["undo"] + sl["claim"] + EXTRA + mid + sl["write"] + sl["settle"] +
            DRIVER.replace("%CORPUS%", str(CORPUS)).replace("%BRIDGEGATE%", gate))
    c = d / "harness.c"
    c.write_text(body)
    obj = d / "harness.o"
    r = subprocess.run([CC, *ps.CFLAGS, "-c", str(c), "-o", str(obj)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("harness compile failed (" + variant + "):\n" + r.stderr[-3000:])
    exe = d / "run"
    r = subprocess.run([CC, str(obj), *[str(ps.WORK / "obj" / f"{n}.o") for n in ps.LIBS], str(ps.WORK / "obj/gb_bag_seam.o"),
                        *[str(ps.WORK / "obj" / (Path(p).stem + ".o")) for p in ps.FF], "-o", str(exe)],
                       capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("harness link failed (" + variant + "):\n" + r.stderr[-3000:])
    return exe


def run(exe: Path) -> tuple[int, str]:
    r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=900)
    return r.returncode, r.stdout + r.stderr


def mutants(sl: dict) -> list[tuple[str, str, str, bool, bool]]:
    """(label, slice key, mutated body, wall mutant, red expected)."""
    s, p = sl["settle"], sl["persist"]
    undo_guard = "if (!copy && !maybe_on_card && !prior_pending) xfer_down_undo(path, g_ed->sidecar);"
    claim = "xfer_down_claim_now(g_ed->sidecar, wlen, idx, path);"
    return [
        ("M1 undo unconditionally on !ok (= main)", "settle", ps.mutate(s, undo_guard, "if (!copy) xfer_down_undo(path, g_ed->sidecar);"), False, True),
        ("M9 undo ignores a replaced earlier PENDING entry (drop && !prior_pending; = the c516c60e lane code)", "settle",
         ps.mutate(s, undo_guard, "if (!copy && !maybe_on_card) xfer_down_undo(path, g_ed->sidecar);"), False, True),
        ("M2 never undo", "settle", ps.mutate(s, undo_guard, "if (0) xfer_down_undo(path, g_ed->sidecar);"), False, True),
        ("M3 claim-now also on !ok", "settle",
         ps.mutate(s, "  if (!ok) {\n", "  if (!ok) {\n    if (!copy) " + claim + "\n"), False, True),
        ("M4 plain gb_persist (maybe_on_card always false)", "settle",
         ps.mutate(s, 'gb_persist_ex("xferdown", &maybe_on_card)', 'gb_persist_ex("xferdown", NULL)'), False, True),
        ("M5 drop !copy from the undo guard (a copy's stale path would delete a live ledger entry)", "settle",
         ps.mutate(s, undo_guard, "if (!maybe_on_card && !prior_pending) xfer_down_undo(path, g_ed->sidecar);"), False, True),
        ("M6 the SAVE FIRST wall removed from the restore gate", "settle", s, True, True),
        ("M7 gb_persist_ex loses TMP_ONLY's maybe_on_card", "persist",
         ps.mutate(p, "          if (maybe_on_card) *maybe_on_card = true;   /* B469: the verified bytes are in .tmp; the user may rename it */\n", ""), False, True),
        ("M8 gb_persist_ex loses UNKNOWN's maybe_on_card", "persist",
         ps.mutate(p, "      if (maybe_on_card) *maybe_on_card = true;   /* B469: the card did not answer, the bytes may be on it */\n", ""), False, True),
    ]


def main() -> int:
    if not CC:
        print("host_bridge_sweep_test: no C compiler, skipped")
        return 0
    if not (CORPUS / "Red.sav").exists() or not (CORPUS / "Gold.sav").exists():
        print("host_bridge_sweep_test: GB corpus saves absent, skipped")
        return 0
    ps.WORK = Path(tempfile.mkdtemp(prefix="hp470-bridge-sweep-"))
    try:
        return run_all()
    finally:
        shutil.rmtree(ps.WORK, ignore_errors=True)


def run_all() -> int:
    ps.build_libs()
    text = GEN12.read_text()
    sl = {k: ps.slice_fn(text, n) for k, n in (
        ("heal", "gb_ledger_absent_heal"), ("undo", "xfer_down_undo"), ("claim", "xfer_down_claim_now"),
        ("write", "xfer_down_write"), ("settle", "bridge_settle"), ("unk", "gb_unknown_rolls_back"),
        ("persist", "gb_persist_ex"))}
    rc, out = run(build("real", sl))
    print(out.rstrip().splitlines()[-1] if out.strip() else "(no output)")
    for line in out.splitlines():
        if line.startswith(("  FAIL", "  SKIP", "fault arms")):
            print(line)
    check(rc == 0, "the sweep on the REAL slices must pass:\n" + out[-1500:])
    m = re.search(r"(\d+) runs, (\d+) checks", out)
    runs = int(m.group(1)) if m else 0
    check(runs > 100, f"the sweep ran only {runs} cases")
    # F2: the REAL gb_bank_down_bridge must hand its tail to bridge_settle (the harness's do_bridge is a copy and proves nothing here)
    bridge_real = y12.function_body(text, "gb_bank_down_bridge")
    ok, why = y12.bridge_settle_call_facts(bridge_real)
    check(ok, "F2 pin on the real gb_bank_down_bridge: " + why)
    inline = ps.mutate(bridge_real, y12.SETTLE_CALL, y12.MAIN_INLINE_TAIL)
    ok2, why2 = y12.bridge_settle_call_facts(inline)
    check(not ok2, "F2 mutant (main's inline tail back in the real bridge) SURVIVED the pin")
    print(f"  F2 mutant main's inline tail in gb_bank_down_bridge: {'SURVIVED' if ok2 else 'RED'} -- {why2[:140]}")
    for label, key, body, wall, red_expected in mutants(sl):
        s2 = dict(sl)
        s2[key] = body
        exe = build("mut_" + re.sub(r"\W+", "_", label.split()[0]), s2, wall_mutant=wall)
        rc2, out2 = run(exe)
        red = rc2 != 0
        first = next((ln.strip() for ln in out2.splitlines() if "FAIL" in ln), "(no FAIL line)")
        if red_expected:
            check(red, f"{label} SURVIVED (a mutant the sweep cannot see)")
        print(f"  {label}: {'RED' if red else 'SURVIVED'} -- {first[:170]}")
    print(f"host_bridge_sweep_test: {checks} checks, {len(fails)} failed; sweep runs {runs}")
    for f in fails:
        print("  FAIL:", f)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
