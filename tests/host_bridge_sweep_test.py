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

FORGOT_LINE = "if (forgot) pp = false;   /* the real line: if (forgot) prior_pending = false; (pinned against the real source in run_all) */"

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
  %FRESHCLR%   /* the real mount clears the flag (pdna_gen12.c; pinned in run_all) */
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
  int idx = xfer_down_write(g_key, g_cellA, &g_mon, XR_DIR_ABROAD_GB, NULL, g_ed->sidecar, path, &wlen, NULL, NULL);
  if (idx >= 0) xfer_down_claim_now(g_ed->sidecar, wlen, idx, path);
  int nm; (void)ledger_scan(g_cellA, &g_entA, &nm);
}

/* the tail of gb_bank_down_bridge, in the real function's own order */
static int do_bridge(bool copy) {
  g_ndlg = 0; g_log[0] = 0; g_oam = 1;
  char path[GBSC_PATH_MAX]; uint32_t wlen = 0; int idx = -1; bool pp = false; bool forgot = false;
  /* B478 F3: a copy cell leaves `path` unread-by-design; poison it with a LIVE ledger path (the stale-frame case) so a settle that
   * undoes on a copy would delete the seeded older entry. The real bridge now initialises path[0] = 0 as defence in depth. */
  if (copy) (void)xr_path_for_key(path, g_key); else path[0] = 0;
  if (gbs_load_list(&g_ed->s, g_box, g_ed->list) != GBS_OK) { g_oam--; return BANK_DOWN_REFUSED; }
  if (!copy) {
    int uf = gb_bridge_unfinished(g_key, g_cellB, g_box, &forgot);   /* P470-GBRET B485: the REAL step, in the real function's order */
    if (uf == 0) { g_oam--; return BANK_DOWN_REFUSED; }
    if (uf == 2) { g_oam--; return BANK_DOWN_LANDED; }
    idx = xfer_down_write(g_key, g_cellB, &g_mon, XR_DIR_ABROAD_GB, NULL, g_ed->sidecar, path, &wlen, &pp, NULL);
    if (idx < 0) { g_oam--; return BANK_DOWN_REFUSED; }
    %FORGOT%
  }
  int newslot = -1;   /* the real bridge loads the destination list ONCE, before the key; only gb_unfinished_ask's own reload keeps it valid after the walk (B8) */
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
    bool open_new = memcmp(g_ed->img, g_ref, g_n) == 0; int pre_nb = 0, pre_st = -1; { GbscEntry bb; (void)ledger_scan(g_cellB, &bb, &pre_nb); pre_st = pre_nb ? bb.state : -1; }
    int r2 = do_bridge(copy);
    snprintf(g_cur, sizeof g_cur, "gen%d %s seed%d mode%d k=%ld wf%d RETRY", gen, copy ? "copy" : "move", g_seed, mode, k, wf);
    CHK(g_oam == 0, "retry: boxoam count %d", g_oam);
    uint8_t c2[65536]; uint32_t n2 = read_file(SAVEPATH, c2, sizeof c2);
    if (!copy && open_new) {   /* P470-GBRET fix F2: the first attempt already put the mon on the card; the re-drop must NOT put a second one there (the ALREADY ON THIS SAVE page, nothing written). B491: a NATIVE entry binds by entry, so this holds for the seeded run too */
      CHK(ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1 && n2 == g_n && memcmp(c2, g_ref, g_n) == 0 && memcmp(g_ed->img, g_ref, g_n) == 0, "retry after a landed first attempt: here-page %d, card==one landing %d (a second copy landed?) ret %d pre-nb %d pre-state %d dlg0=%s log=%.200s", ndlg_eq(PDNA_SIDECAR_HERE_TITLE), n2 == g_n && memcmp(c2, g_ref, g_n) == 0, r2, pre_nb, pre_st, g_ndlg ? g_dlg[0] : "-", g_log);
      GbscEntry b3; int nb3 = 0; (void)ledger_scan(g_cellB, &b3, &nb3); CHK(nb3 == 1, "retry after a landed first attempt: %d entries (want 1)", nb3);
      return fired;
    }
    CHK(r2 == BANK_DOWN_LANDED, "retry did not land (ret %d log=%.900s dlg0=%s)", r2, g_log, g_ndlg ? g_dlg[0] : "");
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


/* ===== P470-GBRET part 2 (B485, M2, L2): the bridge site's re-send checks the OPEN save ===== */
static uint8_t g_ufimg[65536]; static int g_ufreach[8], g_virgin[3];
static bool uf_rd(void* ctx, uint32_t off, void* buf, uint32_t n) { (void)ctx; if (off + n > g_n) return false; memcpy(buf, g_ufimg + off, n); return true; }
static uint32_t ledger_bytes(uint8_t* out) { char p[GBSC_PATH_MAX]; (void)xr_path_for_key(p, g_key); return read_file(p, out, GBSC_FILE_MAX); }
static int g_uf_skips, g_uf_cutruns, g_uf_orphnew, g_f2runs;
static uint8_t g_ufb[65536], g_ufc0[65536], g_ufc1[65536], g_ufl0[GBSC_FILE_MAX], g_ufl1[GBSC_FILE_MAX];

/* P470-GBRET part 4: after a TMP_ONLY (wf 2) or UNKNOWN (wf 5 landed, wf 4 not landed) write in THIS session the open image no longer matches the
 * card: the next walk must say CANNOT CHECK (the PENDING page), ask nothing, write nothing. Reopening the save (fresh_session = the mount) clears it. */
static uint8_t g_e3c0[65536], g_e3c1[65536], g_e3l0[GBSC_FILE_MAX], g_e3l1[GBSC_FILE_MAX];
static int g_e3runs, g_e3reopen;
static void e3(int gen, int wf, bool reopen) {
  rd_restore(); g_seed = 0; g_wfault = 0; g_whereunk = 0; g_bakfail = 0; g_nbackup = 0;
  snprintf(g_cur, sizeof g_cur, "E3 gen%d wf%d %s", gen, wf, reopen ? "reopen" : "same session");
  if (!fresh_session()) { CHK(0, "e3 open"); return; }
  g_wfault = wf; (void)do_bridge(false); g_wfault = 0; g_whereunk = 0;
  if (reopen) { remount(); if (!fresh_session()) { CHK(0, "e3 reopen"); return; } }
  uint32_t cn0 = read_file(SAVEPATH, g_e3c0, sizeof g_e3c0), ln0 = ledger_bytes(g_e3l0);
  memcpy(g_ufb, g_ed->img, g_n);
  g_confirm = 0; g_nconfirm = 0;
  int r = do_bridge(false);
  uint32_t cn1 = read_file(SAVEPATH, g_e3c1, sizeof g_e3c1), ln1 = ledger_bytes(g_e3l1);
  if (!reopen) {
    CHK(r == BANK_DOWN_REFUSED && g_nconfirm == 0 && ndlg_eq(PDNA_SIDECAR_PENDING_TITLE) == 1 && ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 0,
        "same session after wf%d: ret %d conf %d pending-page %d notdone %d (want CANNOT CHECK)", wf, r, g_nconfirm, ndlg_eq(PDNA_SIDECAR_PENDING_TITLE), ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE));
    CHK(ln1 == ln0 && memcmp(g_e3l1, g_e3l0, ln0) == 0 && cn1 == cn0 && memcmp(g_e3c1, g_e3c0, cn0) == 0 && memcmp(g_ed->img, g_ufb, g_n) == 0, "same session wrote something");
    g_e3runs++;
  } else {   /* a true ABSENT (wf 4: the old save is on the card) is ABSENT again once the save is reloaded */
    CHK(g_nconfirm == 1 && ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 1 && ndlg_eq(PDNA_SIDECAR_PENDING_TITLE) == 0, "after reopen: conf %d notdone %d pending %d (want ABSENT)", g_nconfirm, ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE), ndlg_eq(PDNA_SIDECAR_PENDING_TITLE));
    CHK(r == BANK_DOWN_REFUSED && ln1 == ln0 && cn1 == cn0, "ABSENT+no after reopen wrote something");
    g_e3reopen++;
  }
}


/* wf 5 = a really-landed UNKNOWN (card holds the mon, entry PENDING); wf 4 = a not-landed UNKNOWN (card old, entry PENDING) */
static bool make_pending(int wf) {
  rd_restore(); rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; g_seed = 0; g_wfault = 0; g_whereunk = 0; g_nbackup = 0;
  if (!fresh_session()) return false;
  g_wfault = wf; int r = do_bridge(false); g_wfault = 0; g_whereunk = 0;
  remount();
  GbscEntry b; int nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
  return r == BANK_DOWN_REFUSED && nb == 1 && b.state == XR_STATE_PENDING;
}

static void uf_scen(int gen) {
  GbscEntry b; int nb;
  for (int wf = 4; wf <= 5; wf++) for (int yes = 0; yes <= 1; yes++) {
    snprintf(g_cur, sizeof g_cur, "UF gen%d wf%d yes%d", gen, wf, yes);
    if (!make_pending(wf)) { CHK(0, "make_pending wf%d", wf); continue; }
    uint32_t cn0 = read_file(SAVEPATH, g_ufc0, sizeof g_ufc0), ln0 = ledger_bytes(g_ufl0);
    if (!fresh_session()) { CHK(0, "reopen"); continue; }
    memcpy(g_ufb, g_ed->img, g_n);
    g_confirm = yes; g_nconfirm = 0;
    int r = do_bridge(false);
    uint32_t cn1 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1), ln1 = ledger_bytes(g_ufl1);
    nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
    CHK(g_oam == 0, "boxoam count %d", g_oam);
    if (wf == 5) {   /* PRESENT: the mon is on the reopened save */
      CHK(ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1 && ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 0 && g_nconfirm == 1, "PRESENT: dialogs here %d notdone %d conf %d", ndlg_eq(PDNA_SIDECAR_HERE_TITLE), ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE), g_nconfirm);
      CHK(cn1 == cn0 && memcmp(g_ufc1, g_ufc0, cn0) == 0, "PRESENT wrote the Game Boy save");
      CHK(memcmp(g_ed->img, g_ufb, g_n) == 0 && memcmp(g_ed->img, g_ref, g_n) == 0, "PRESENT: the open save is not the one-landing image (a second mon was inserted)");
      CHK(nb == 1 && b.state == XR_STATE_CLAIMED, "PRESENT: entry n=%d state %d (want one CLAIMED)", nb, nb ? b.state : -1);
      CHK(r == (yes ? BANK_DOWN_LANDED : BANK_DOWN_REFUSED), "PRESENT yes%d: ret %d", yes, r);
      g_ufreach[0 + yes]++;
    } else {         /* ABSENT: the mon is not on the save */
      CHK(ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 1 && ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 0 && g_nconfirm == 1, "ABSENT: dialogs notdone %d here %d conf %d", ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE), ndlg_eq(PDNA_SIDECAR_HERE_TITLE), g_nconfirm);
      if (yes) {
        CHK(r == BANK_DOWN_LANDED, "ABSENT+yes: ret %d", r);
        CHK(cn1 == g_n && memcmp(g_ufc1, g_ref, g_n) == 0 && memcmp(g_ed->img, g_ref, g_n) == 0, "ABSENT+yes: the card does not hold exactly one landing");
        CHK(nb == 1 && b.state == XR_STATE_CLAIMED && ln1 != 0xFFFFFFFFu, "ABSENT+yes: entry n=%d state %d (want one CLAIMED)", nb, nb ? b.state : -1);
        g_ufreach[2]++;
      } else {
        CHK(r == BANK_DOWN_REFUSED, "ABSENT+no: ret %d", r);
        CHK(ln1 == ln0 && memcmp(g_ufl1, g_ufl0, ln0) == 0 && cn1 == cn0 && memcmp(g_ufc1, g_ufc0, cn0) == 0 && memcmp(g_ed->img, g_ufb, g_n) == 0, "ABSENT+no wrote something");
        g_ufreach[3]++;
      }
    }
  }
  /* ABSENT + yes, the new attempt provably fails (TMP_AND_OLD): it undoes cleanly -- no entry left (B6: prior_pending forced false) */
  snprintf(g_cur, sizeof g_cur, "UF gen%d ABSENT+yes then a provable failure", gen);
  if (make_pending(4) && fresh_session()) {
    g_confirm = 1; g_nconfirm = 0; g_wfault = 1; int r = do_bridge(false); g_wfault = 0;
    remount(); nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
    CHK(r == BANK_DOWN_REFUSED && nb == 0, "ABSENT+yes+provable failure: ret %d, %d entries left (want none: the earlier PENDING was proven not on the save)", r, nb);
    g_ufreach[4]++;
  } else CHK(0, "make_pending for B6");
  /* CANNOT CHECK: a box list that will not load -> the PENDING page, nothing written, no confirm */
  snprintf(g_cur, sizeof g_cur, "UF gen%d CANNOT CHECK", gen);
  if (make_pending(4) && fresh_session()) {
    uint32_t cn0 = read_file(SAVEPATH, g_ufc0, sizeof g_ufc0), ln0 = ledger_bytes(g_ufl0); memcpy(g_ufb, g_ed->img, g_n);
    g_confirm = 1; g_nconfirm = 0; g_loadfail = 1; int r = do_bridge(false); g_loadfail = 0;
    uint32_t cn1 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1), ln1 = ledger_bytes(g_ufl1);
    CHK(r == BANK_DOWN_REFUSED && g_nconfirm == 0 && ndlg_eq(PDNA_SIDECAR_PENDING_TITLE) == 1, "CANNOT CHECK: ret %d conf %d pending-page %d", r, g_nconfirm, ndlg_eq(PDNA_SIDECAR_PENDING_TITLE));
    CHK(ln1 == ln0 && memcmp(g_ufl1, g_ufl0, ln0) == 0 && cn1 == cn0 && memcmp(g_ufc1, g_ufc0, cn0) == 0 && memcmp(g_ed->img, g_ufb, g_n) == 0, "CANNOT CHECK wrote something");
    g_ufreach[5]++;
  } else CHK(0, "make_pending for CANNOT CHECK");
  /* M2: a slot with the SAME key but another nickname / lower EXP is not the entry's mon: UNSURE = CANNOT CHECK, nothing written */
  for (int v = 0; v < 2; v++) {
    snprintf(g_cur, sizeof g_cur, "UF gen%d M2 lookalike v%d", gen, v);
    if (!make_pending(4) || !fresh_session()) { CHK(0, "make_pending for M2"); continue; }
    GbEditMon look = g_mon;
    if (v == 0) { uint8_t nbuf[GB_NAME_BYTES]; memset(nbuf, 0x50, sizeof nbuf); nbuf[0] = 0x98; gb_set_nickname_raw(&look, nbuf); }
    else { uint32_t x = gb_get_exp(&look); if (x == 0) { CHK(0, "M2 exp variant needs EXP > 0"); continue; } gb_set_exp(&look, x - 1); }
    int sl = -1; GbsStatus st = gbs_insert(&g_ed->s, g_box, &look, &sl, g_ed->list);
    CHK(st == GBS_OK, "M2: lookalike insert %d", (int)st); if (st != GBS_OK) continue;
    uint32_t cn0 = read_file(SAVEPATH, g_ufc0, sizeof g_ufc0), ln0 = ledger_bytes(g_ufl0); memcpy(g_ufb, g_ed->img, g_n);
    g_confirm = 1; g_nconfirm = 0; int r = do_bridge(false);
    uint32_t cn1 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1), ln1 = ledger_bytes(g_ufl1);
    CHK(r == BANK_DOWN_REFUSED && g_nconfirm == 0 && ndlg_eq(PDNA_SIDECAR_PENDING_TITLE) == 1, "M2 v%d: ret %d conf %d pending-page %d (a lookalike must be CANNOT CHECK)", v, r, g_nconfirm, ndlg_eq(PDNA_SIDECAR_PENDING_TITLE));
    CHK(ln1 == ln0 && memcmp(g_ufl1, g_ufl0, ln0) == 0 && cn1 == cn0 && memcmp(g_ufc1, g_ufc0, cn0) == 0 && memcmp(g_ed->img, g_ufb, g_n) == 0, "M2 v%d wrote something", v);
    g_ufreach[6]++;
  }
}

/* the walk itself: every box and the party, virgin boxes (L2), a streamed session (L2) */
static void uf_walk(int gen) {
  rd_restore(); g_seed = 0; snprintf(g_cur, sizeof g_cur, "UF gen%d walk", gen);
  if (!fresh_session()) { CHK(0, "walk open"); return; }
  GbSession* s = &g_ed->s; int nbx = gbs_nboxes(s), pb = gbs_party_box(s); int virgin = 0, probes = 0, party_hit = 0, late_hit = 0;
  for (int b = -1; b < nbx; b++) {
    int bx = b < 0 ? pb : b;
    if (gbs_box_writable(s, bx) == GBS_ERR_UNWRITABLE) { virgin++; continue; }
    static uint8_t lst[GBS_LIST_BYTES]; if (gbs_load_list(s, bx, lst) != GBS_OK) continue;
    int cnt = gb_list_count(s->gen, lst, bx); if (cnt <= 0) continue;
    for (int pick = 0; pick < 2; pick++) {
      int sl = pick ? cnt - 1 : 0; GbEditMon m; if (!gb_load(&m, s->gen, lst, bx, sl)) continue;
      uint8_t dv[4] = { gb_get_dv(&m, GB_ATK), gb_get_dv(&m, GB_DEF), gb_get_dv(&m, GB_SPE), gb_get_dv(&m, GB_SPC) };
      uint64_t key = gbsc_key(m.gen, gb_get_otid(&m), dv, m.otname);
      char path[GBSC_PATH_MAX]; uint32_t wl = 0;
      int idx = xfer_down_write(key, g_cellB, &m, XR_DIR_ABROAD_GB, NULL, g_ed->sidecar, path, &wl, NULL, NULL);
      if (idx < 0) continue;
      int bb = -1, ss = -1; int w = gb_unfinished_where(key, idx, XR_KIND_NATIVE_HOME, wl, &bb, &ss);
      GbEditMon f; bool same = false;
      if (w == 1 && gbs_load_list(s, bb, lst) == GBS_OK && gb_load(&f, s->gen, lst, bb, ss)) same = memcmp(f.nick, m.nick, GB_NAME_BYTES) == 0 && gb_get_otid(&f) == gb_get_otid(&m);
      CHK(w == 1 && same, "walk probe box %d slot %d: answer %d at box %d slot %d (want PRESENT on the mon)", bx, sl, w, bb, ss);
      if (w == 1 && same) { probes++; if (bx == pb && bb == pb) party_hit++; if (bx > 0 && bx != pb && bb > 0) late_hit++; }
      if (gbs_load_list(s, bx, lst) != GBS_OK) break;
    }
  }
  CHK(probes >= 2 && party_hit >= 1, "walk: %d probes, %d in the party (the party must be walked)", probes, party_hit);
  CHK(nbx < 2 || late_hit >= 1, "walk: no probe in a box after the first (%d)", late_hit);
  { static GbEditMon ghost; GbEditMon m0; static uint8_t lst2[GBS_LIST_BYTES];   /* ABSENT: a mon that is nowhere on the open save */
    ghost = g_mon; (void)m0; (void)lst2;
    uint8_t dv[4] = { gb_get_dv(&ghost, GB_ATK), gb_get_dv(&ghost, GB_DEF), gb_get_dv(&ghost, GB_SPE), gb_get_dv(&ghost, GB_SPC) };
    uint64_t key = gbsc_key(ghost.gen, gb_get_otid(&ghost), dv, ghost.otname); char path[GBSC_PATH_MAX]; uint32_t wl = 0;
    int idx = xfer_down_write(key, g_cellB, &ghost, XR_DIR_ABROAD_GB, NULL, g_ed->sidecar, path, &wl, NULL, NULL);
    int bb = -1, ss = -1; int w = idx >= 0 ? gb_unfinished_where(key, idx, XR_KIND_NATIVE_HOME, wl, &bb, &ss) : -9;
    CHK(w == 0, "walk L2: a mon that is not on the save answered %d (want ABSENT 0; %d virgin boxes skipped)", w, virgin);
    if (gen == 1) {   /* L2: a resident session whose banked boxes were never initialised (bit 7 of 0x284C clear): virgin boxes are skipped as empty -> ABSENT, not CANNOT CHECK */
      static uint8_t vimg[65536]; static uint8_t vscr[GBS_SCRATCH_BYTES]; GbSession vs; memcpy(vimg, g_ed->img, g_n); vimg[0x284C] &= 0x7F;
      uint8_t sum = 0; for (uint32_t i = 0x2598; i <= 0x3522; i++) sum = (uint8_t)(sum + vimg[i]); vimg[0x3523] = (uint8_t)~sum;
      if (idx >= 0 && gbs_open(&vs, vimg, g_n, vscr, sizeof vscr) == GBS_OK) {
        GbSession keep2 = g_ed->s; g_ed->s = vs; int nv = 0; for (int b2 = 0; b2 < gbs_nboxes(&g_ed->s); b2++) if (gbs_box_writable(&g_ed->s, b2) == GBS_ERR_UNWRITABLE) nv++;
        int w3 = gb_unfinished_where(key, idx, XR_KIND_NATIVE_HOME, wl, &bb, &ss); g_ed->s = keep2;
        CHK(nv >= 1 && w3 == 0, "L2: a resident session with %d virgin boxes answered %d (want ABSENT 0)", nv, w3); g_virgin[1] = nv;
      } else CHK(0, "L2: the virgin-box image did not open");
    }
    /* L2: a streamed (read-only) session cannot prove a box empty: CANNOT CHECK even for a mon that is not there */
    GbSession keep = *s; static uint8_t sscr[GBS_SCRATCH_BYTES]; GbSession st2; memcpy(g_ufimg, g_ed->img, g_n);
    if (idx >= 0 && gbs_open_streamed(&st2, uf_rd, NULL, g_n, sscr, sizeof sscr) == GBS_OK) {
      g_ed->s = st2; int w2 = gb_unfinished_where(key, idx, XR_KIND_NATIVE_HOME, wl, &bb, &ss); g_ed->s = keep;
      CHK(w2 == -1, "L2: a streamed session answered %d (want CANNOT CHECK -1)", w2); g_ufreach[7]++;
    } else CHK(0, "L2: gbs_open_streamed failed"); }
}

/* cuts and refused writes over the retry's NEW ledger writes: the PRESENT settle (wf 5) and the ABSENT remove + add (wf 4) */
static void uf_cuts(int gen) {
  for (int wf = 4; wf <= 5; wf++) for (int mode = 1; mode <= 2; mode++) for (long k = 0; k < 300; k++) {
    snprintf(g_cur, sizeof g_cur, "UF cut gen%d wf%d mode%d k=%ld", gen, wf, mode, k);
    if (!make_pending(wf)) { CHK(0, "make_pending"); return; }
    uint32_t cn0 = read_file(SAVEPATH, g_ufc0, sizeof g_ufc0); (void)cn0;
    if (!fresh_session()) { CHK(0, "reopen"); return; }
    rd_cut_sectors = mode == 1 ? k : -1; rd_fail_at = mode == 2 ? k : -1; rd_cut_fired = 0; g_confirm = 1; g_nconfirm = 0;
    int r = do_bridge(false);
    bool fired = mode == 1 ? (rd_cut_fired != 0) : (rd_fail_at < 0);
    rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; remount();
    uint32_t cn = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1);
    bool is_old = cn == g_n && memcmp(g_ufc1, g_card0, g_n) == 0, is_new = cn == g_n && memcmp(g_ufc1, g_ref, g_n) == 0;
    CHK(is_old || is_new, "the card holds neither the old save nor exactly one landing (torn, lost or two mons), cn=%u", cn);
    GbscEntry b; int nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
    CHK(nb <= 1, "%d entries", nb);
    if (nb == 1 && b.state == XR_STATE_CLAIMED) CHK(is_new, "CLAIMED but the card does not hold the mon (a lost mon)");
    if (mode == 2 && r == BANK_DOWN_LANDED) CHK(is_new, "LANDED but the card does not hold the mon");
    if (is_new && wf == 4 && mode == 2 && r == BANK_DOWN_REFUSED) CHK(nb == 1, "the card holds the mon but the entry is gone");
    /* the healed retry: exactly one mon on the card, one CLAIMED entry (a cut inside the ledger's own swap window leaves an orphan .tmp: healed, F1) */
    char lp[GBSC_PATH_MAX]; (void)xr_path_for_key(lp, g_key); static uint8_t lbuf[GBSC_FILE_MAX]; uint32_t ll = 0;
    if (is_new && nb == 1 && b.state == XR_STATE_CLAIMED) { /* landed and claimed: nothing to retry (a second send of a CLAIMED cell is a new transfer by design) */ }
    else {
      /* P470-GBRET fix F1: a ledger left only as <key>.pds.tmp (its rename lost) is NO LONGER skipped: gb_bridge_unfinished heals it first,
       * so a card that already holds the mon shows ALREADY ON THIS SAVE and stays at one copy (the old code wrote a second one, no dialog). */
      bool orphan = sf_read_full(lp, lbuf, sizeof lbuf, &ll) != SF_OK;
      if (orphan) g_uf_skips++;   /* counts the orphan-ledger retries (formerly skipped) */
      if (!fresh_session()) { CHK(0, "retry open"); return; }
      g_confirm = 1; g_nconfirm = 0; int r2 = do_bridge(false);
      if (orphan && is_new) { CHK(ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1 && ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 0, "F1 orphan-.tmp retry on a card that holds the mon: here %d notdone %d (want ALREADY ON THIS SAVE)", ndlg_eq(PDNA_SIDECAR_HERE_TITLE), ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE)); g_uf_orphnew++; }
      uint32_t c2 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1); nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
      CHK(r2 == BANK_DOWN_LANDED && c2 == g_n && memcmp(g_ufc1, g_ref, g_n) == 0, "healed retry: ret %d, the card is not exactly one landing (c2 %u, old %d, img==ref %d, first ret %d, first state old=%d new=%d, dlg0 %s)", r2, c2, memcmp(g_ufc1, g_card0, g_n) == 0, memcmp(g_ed->img, g_ref, g_n) == 0, r, is_old, is_new, g_ndlg ? g_dlg[0] : "-");
      CHK(nb == 1 && b.state == XR_STATE_CLAIMED, "healed retry: %d entries, state %d", nb, nb ? b.state : -1);
    }
    (void)r; g_uf_cutruns++;
    if (!fired) break;
  }
}

/* P470-GBRET fix round. F1: the card holds the mon (wf 5, landed UNKNOWN) and the ledger's rename was lost (only <key>.pds.tmp exists); the
 * re-drop must heal the ledger, find the PENDING entry, show ALREADY ON THIS SAVE and write NOTHING (copies stay 1). F2: PRESENT, "No" to
 * "Clear the Bank copy?" leaves the entry CLAIMED; a re-drop of the same cell (same session, then after a reopen) must be refused, nothing written. */
static void e4(int gen) {
  GbscEntry b; int nb = 0;
  snprintf(g_cur, sizeof g_cur, "F1 gen%d orphan-.tmp ledger re-drop", gen);
  if (!make_pending(5)) { CHK(0, "F1 make_pending"); return; }
  { char lp[GBSC_PATH_MAX], tp[GBSC_PATH_MAX + 8]; (void)xr_path_for_key(lp, g_key); snprintf(tp, sizeof tp, "%s.tmp", lp);
    (void)f_unlink(tp); FRESULT fr = f_rename(lp, tp); CHK(fr == FR_OK, "F1: could not stage the orphan .tmp (%d)", (int)fr); }
  if (!fresh_session()) { CHK(0, "F1 reopen"); return; }
  uint32_t cn0 = read_file(SAVEPATH, g_ufc0, sizeof g_ufc0);
  g_confirm = 1; g_nconfirm = 0; int r = do_bridge(false);
  uint32_t cn1 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1); nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
  CHK(ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1 && ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 0 && g_nconfirm == 1, "F1: here %d notdone %d conf %d (want ALREADY ON THIS SAVE once)", ndlg_eq(PDNA_SIDECAR_HERE_TITLE), ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE), g_nconfirm);
  CHK(cn1 == cn0 && cn1 == g_n && memcmp(g_ufc1, g_ufc0, cn0) == 0 && memcmp(g_ufc1, g_ref, g_n) == 0 && memcmp(g_ed->img, g_ref, g_n) == 0, "F1: the save changed: copies are not 1 (card %u)", cn1);
  CHK(nb == 1 && b.state == XR_STATE_CLAIMED && r == BANK_DOWN_LANDED, "F1: ret %d entries %d state %d (want LANDED via clear, one CLAIMED)", r, nb, nb ? b.state : -1);
  g_uf_orphnew++;
  snprintf(g_cur, sizeof g_cur, "F2 gen%d CLAIMED re-drop", gen);
  for (int reopen = 0; reopen <= 1; reopen++) {
    if (!make_pending(5) || !fresh_session()) { CHK(0, "F2 setup"); return; }
    g_confirm = 0; g_nconfirm = 0; r = do_bridge(false);   /* PRESENT, "No" to the Bank clear: KEEP, the entry is CLAIMED */
    CHK(r == BANK_DOWN_REFUSED && g_nconfirm == 1 && ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1, "F2: the keep drop: ret %d conf %d here %d", r, g_nconfirm, ndlg_eq(PDNA_SIDECAR_HERE_TITLE));
    nb = 0; (void)ledger_scan(g_cellB, &b, &nb); CHK(nb == 1 && b.state == XR_STATE_CLAIMED, "F2: after keep: %d entries state %d (want one CLAIMED)", nb, nb ? b.state : -1);
    if (reopen) { remount(); if (!fresh_session()) { CHK(0, "F2 reopen"); return; } }
    cn0 = read_file(SAVEPATH, g_ufc0, sizeof g_ufc0); uint32_t ln0 = ledger_bytes(g_ufl0);
    g_confirm = 0; g_nconfirm = 0; r = do_bridge(false);   /* the re-drop of the same cell */
    cn1 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1); uint32_t ln1 = ledger_bytes(g_ufl1); nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
    CHK(r == BANK_DOWN_REFUSED && g_nconfirm == 0 && ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1, "F2 re-drop%s: ret %d conf %d here %d (want refused, ALREADY ON THIS SAVE)", reopen ? " after reopen" : "", r, g_nconfirm, ndlg_eq(PDNA_SIDECAR_HERE_TITLE));
    CHK(cn1 == cn0 && memcmp(g_ufc1, g_ufc0, cn0) == 0 && memcmp(g_ufc1, g_ref, g_n) == 0 && memcmp(g_ed->img, g_ref, g_n) == 0, "F2: a second copy landed (copies != 1)");
    CHK(ln1 == ln0 && memcmp(g_ufl1, g_ufl0, ln0) == 0 && nb == 1 && b.state == XR_STATE_CLAIMED, "F2: the ledger changed (%d entries)", nb);
    g_f2runs++;
  }
  g_confirm = 1; g_nconfirm = 0;   /* the sweeps after this keep the answer uf_cuts left (yes) */
}

/* P470-GBFIX B491. (1) two CLAIMED entries for one mon (cells A, B): a NATIVE entry binds by entry, so the re-drop of B finds its own landing
 * and is refused ALREADY ON THIS SAVE (copies stay 1); the old resolver bound the slot to entry A and wrote a second copy. (2) F6: the card
 * holds an EVOLVED copy that belongs to entry 1 (cell A); a PENDING re-drop of entry 0 (cell B) must read it as not-this-entry (ABSENT:
 * lands, copies right), never CANNOT CHECK. */
static void e5(int gen) {
  GbscEntry b; int nb = 0; uint32_t cn0, cn1;
  snprintf(g_cur, sizeof g_cur, "B491 gen%d two CLAIMED entries re-drop", gen);
  rd_restore(); rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; g_wfault = 0; g_whereunk = 0; g_nbackup = 0; g_seed = 0;
  if (!fresh_session()) { CHK(0, "B491 open"); return; }
  seed_older();
  g_confirm = 1; g_nconfirm = 0; int r = do_bridge(false);
  remount();
  (void)ledger_scan(g_cellB, &b, &nb);
  CHK(r == BANK_DOWN_LANDED && nb == 1 && b.state == XR_STATE_CLAIMED && ledger_scan(g_cellA, &b, &nb) == 2, "B491 setup: ret %d (want LANDED with cells A and B both CLAIMED)", r);
  if (!fresh_session()) { CHK(0, "B491 reopen"); return; }
  cn0 = read_file(SAVEPATH, g_ufc0, sizeof g_ufc0); uint32_t ln0 = ledger_bytes(g_ufl0);
  g_confirm = 0; g_nconfirm = 0; r = do_bridge(false);
  cn1 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1); uint32_t ln1 = ledger_bytes(g_ufl1);
  CHK(r == BANK_DOWN_REFUSED && g_nconfirm == 0 && ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1, "B491 re-drop: ret %d conf %d here %d (want refused, ALREADY ON THIS SAVE)", r, g_nconfirm, ndlg_eq(PDNA_SIDECAR_HERE_TITLE));
  CHK(cn1 == cn0 && memcmp(g_ufc1, g_ufc0, cn0) == 0 && memcmp(g_ufc1, g_ref, g_n) == 0 && memcmp(g_ed->img, g_ref, g_n) == 0, "B491: a second copy landed (copies != 1)");
  CHK(ln1 == ln0 && memcmp(g_ufl1, g_ufl0, ln0) == 0, "B491: the ledger changed");
  g_f2runs++;

  snprintf(g_cur, sizeof g_cur, "B491/F6 gen%d evolved copy belongs to entry 1", gen);
  if (!make_pending(4) || !fresh_session()) { CHK(0, "F6 setup"); return; }
  GbEditMon evo = g_mon; GbGen1Base b1; memset(b1.base, 50, sizeof b1.base); b1.type1 = b1.type2 = 0x14;
  uint16_t d0 = gb_get_species_dex(&g_mon);
  CHK(gb_set_species(&evo, (uint16_t)(d0 == 25 ? 26 : 25), gen == 1 ? &b1 : NULL), "F6: evolved copy species");
  char lpath[GBSC_PATH_MAX]; uint32_t wlen = 0;
  int idx = xfer_down_write(g_key, g_cellA, &evo, XR_DIR_ABROAD_GB, NULL, g_ed->sidecar, lpath, &wlen, NULL, NULL);
  CHK(idx == 1, "F6: entry 1 written at %d", idx); if (idx < 0) return;
  xfer_down_claim_now(g_ed->sidecar, wlen, idx, lpath);
  int sl = -1; CHK(gbs_insert(&g_ed->s, g_box, &evo, &sl, g_ed->list) == GBS_OK, "F6: evolved copy insert");
  CHK(sf_write_verified(SAVEPATH, g_ed->img, g_n) == SF_OK, "F6: evolved save write");
  static uint8_t expimg[65536]; GbSession s2; uint8_t sc[GBS_SCRATCH_BYTES]; uint8_t lst[GBS_LIST_BYTES]; int sl2 = -1;
  memcpy(expimg, g_ed->img, g_n);
  CHK(gbs_open(&s2, expimg, g_n, sc, sizeof sc) == GBS_OK && gbs_insert(&s2, g_box, &g_mon, &sl2, lst) == GBS_OK, "F6: expected-image build");
  remount();
  if (!fresh_session()) { CHK(0, "F6 reopen"); return; }
  g_confirm = 1; g_nconfirm = 0; r = do_bridge(false);
  cn1 = read_file(SAVEPATH, g_ufc1, sizeof g_ufc1); nb = 0; (void)ledger_scan(g_cellB, &b, &nb);
  CHK(ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 1 && ndlg_eq(PDNA_SIDECAR_PENDING_TITLE) == 0 && ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 0 && g_nconfirm == 1, "F6: notdone %d pending-page %d here %d conf %d (want ABSENT, never CANNOT CHECK)", ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE), ndlg_eq(PDNA_SIDECAR_PENDING_TITLE), ndlg_eq(PDNA_SIDECAR_HERE_TITLE), g_nconfirm);
  CHK(r == BANK_DOWN_LANDED && cn1 == g_n && memcmp(g_ufc1, expimg, g_n) == 0, "F6: ret %d, the card is not the evolved copy plus exactly one landing", r);
  CHK(nb == 1 && b.state == XR_STATE_CLAIMED, "F6: entry n=%d state %d (want one CLAIMED)", nb, nb ? b.state : -1);
  g_f2runs++;
  g_confirm = 1; g_nconfirm = 0;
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
  { uint8_t nb[GB_NAME_BYTES]; memset(nb, 0x50, sizeof nb); nb[0] = 0x99; nb[1] = 0x99; nb[2] = 0x99;   /* P470-GBRET: the bridged cell came from another save, so it is NOT already in this one */
    gb_set_nickname_raw(&g_mon, nb); gb_set_otid(&g_mon, (uint16_t)(gb_get_otid(&g_mon) ^ 0x5A5A)); }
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
    e3(gen, 2, false); e3(gen, 5, false); e3(gen, 4, true);
    uf_walk(gen); uf_scen(gen); uf_cuts(gen); e4(gen); e5(gen);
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
  for (int i = 0; i < 8; i++) CHK(g_ufreach[i] > 0, "B485 arm %d never reached", i);
  printf("B485 arms (PRESENT+no PRESENT+yes ABSENT+yes ABSENT+no B6 CANNOT M2 streamed): %d %d %d %d %d %d %d %d; virgin boxes red %d gold %d; cut runs %d (skipped %d)\n",
         g_ufreach[0], g_ufreach[1], g_ufreach[2], g_ufreach[3], g_ufreach[4], g_ufreach[5], g_ufreach[6], g_ufreach[7], g_virgin[1], g_virgin[2], g_uf_cutruns, g_uf_skips);
  CHK(g_uf_orphnew > 0, "F1: the orphan-.tmp retry on a card that holds the mon never ran");
  printf("F1 orphan-ledger retries (orphan %d, of which the card held the mon %d)\n", g_uf_skips, g_uf_orphnew);
  CHK(g_f2runs == 8, "F2/B491 ran %d re-drops (want 8)", g_f2runs);
  CHK(g_e2runs == 6, "E2 ran %d cases (want 6)", g_e2runs);
  CHK(g_e3runs == 4 && g_e3reopen == 2, "E3 ran %d same-session / %d reopen cases (want 4 / 2)", g_e3runs, g_e3reopen);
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
    body = (ps.PRE + sl["heal"] + sl["undo"] + sl["claim"] + EXTRA + mid + sl["write"] + sl["settle"] + sl["unf"] + sl["bunf"] +
            DRIVER.replace("%CORPUS%", str(CORPUS)).replace("%BRIDGEGATE%", gate).replace("%FORGOT%", sl.get("forgot", FORGOT_LINE)).replace("%FRESHCLR%", sl.get("freshclr", "g_gb_card_unsure = false;")))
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
        *uf_mutants(sl),
        ("M9 undo ignores a replaced earlier PENDING entry (drop && !prior_pending; = the c516c60e lane code)", "settle",
         ps.mutate(s, undo_guard, "if (!copy && !maybe_on_card) xfer_down_undo(path, g_ed->sidecar);"), False, False),   # EQUIVALENT (part 4, and again after fix F1): prior_pending is true only for a PENDING entry the unfinished check already settled/refused/forgot, and F1 (ledger healed from its orphan .tmp first) closed the one path that reached xfer_down_write with a PENDING entry it had not walked. On the lane code (before F1) it was NOT equivalent: orphan ledger + a re-drop whose save write provably fails deleted the entry; F1m below is that lane code and is RED
        ("D1 flag never set (TMP_ONLY / UNKNOWN leave the walk trusting the rolled-back image)", "persist",
         ps.mutate(ps.mutate(p, "      g_gb_card_unsure = true;                    /* part 4: the open image may differ from the card until the save is reloaded */\n", ""),
                   "          g_gb_card_unsure = true;                    /* part 4: RAM was rolled back, the card may hold the edit */\n", ""), False, True),
        ("D2 flag never cleared on reopen", "freshclr", "(void)0;", False, True),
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


def uf_mutants(sl: dict) -> list[tuple[str, str, str, bool, bool]]:
    """P470-GBRET part 2 mutants B1, B2, B4-B8, B10 (B3/B9 live in host_xrslot_test.c). Each mutates the REAL slice text."""
    u, bu = sl["unf"], sl["bunf"]
    return [
        ("B1 walk skips the party", "unf", ps.mutate(u, "for (int b = -1; b < nb; b++) {", "for (int b = 0; b < nb; b++) {"), False, True),
        ("B2 walk stops at the first box", "unf", ps.mutate(u, "for (int b = -1; b < nb; b++) {", "for (int b = -1; b < 1; b++) {"), False, True),
        ("B4 PRESENT+yes still inserts (bridge returns 1)", "bunf", ps.mutate(bu, "return uf == UF_CLEAR ? 2 : 0;", "return uf == UF_CLEAR ? 1 : 0;"), False, True),
        ("B5 ABSENT forgets without the yes", "unf", ps.mutate(u, "return app_confirm(PDNA_SIDECAR_NOTDONE_TITLE, PDNA_SIDECAR_NOTDONE_CONFIRM) ? UF_SEND : UF_NO;", "return UF_SEND;"), False, True),
        ("B6 bridge keeps prior_pending after ABSENT", "forgot", "(void)forgot;", False, True),
        ("B7 settles on CANNOT CHECK", "unf", ps.mutate(u, "if (w < 0 || (w > 0 && !gbsc_get(g_ed->sidecar, len, idx, &e))) {", "if (w > 0 && !gbsc_get(g_ed->sidecar, len, idx, &e)) {"), False, True),
        ("F1m the bridge check skips the ledger heal on SF_ERR_OPEN (= the lane code before the fix round)", "bunf", ps.mutate(bu, "if (!xr_chunk_present(key, 0)) {", "if (0) {"), False, True),
        ("F2m a CLAIMED entry's re-drop skips the walk (= the lane code before the fix round)", "bunf", ps.mutate(bu, "if (e.state == XR_STATE_CLAIMED) {", "if (e.state == 99) {"), False, True),
        # B8 is EQUIVALENT today and no test can see it: gbs_insert reloads its own list (gb_session.c gbs_insert loads before it writes) and nothing after the walk reads g_ed->list. N1: there is NO grep pin for this (the earlier comment claimed one); the claim rests on the Opus review's read of gbs_insert.
        ("B8 destination list not reloaded after the walk (equivalent: gbs_insert reloads its list)", "unf", ps.mutate(u, "if (gbs_load_list(&g_ed->s, dst_box, g_ed->list) != GBS_OK) {", "if (0) {"), False, False),
        ("B10 every UNWRITABLE box counts as empty", "unf", ps.mutate(u, "if (resident) continue;\n      return -1;", "continue;"), False, True),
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
        ("persist", "gb_persist_ex"), ("bunf", "gb_bridge_unfinished"))}
    sl["persist"] = ps.slice_fn(text, "gb_save_torn") + sl["persist"]   # B559 C1: gb_persist_ex calls it
    sl["unf"] = ps.unf_slices(text)
    rc, out = run(build("real", sl))
    print(out.rstrip().splitlines()[-1] if out.strip() else "(no output)")
    for line in out.splitlines():
        if line.startswith(("  FAIL", "  SKIP", "fault arms")):
            print(line)
    base_fails = {ln.strip() for ln in out.splitlines() if ln.startswith("  FAIL")}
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
    ok3 = "if (forgot) prior_pending = false;" in bridge_real and bridge_real.index("gb_bridge_unfinished(key, cell80, dst_box, &forgot)") < bridge_real.index("xfer_down_write(key, cell80")
    check(ok3, "B485 pin: the real bridge must run gb_bridge_unfinished before xfer_down_write and force prior_pending = false after an ABSENT yes")
    noforget = ps.mutate(bridge_real, "if (forgot) prior_pending = false;", "(void)forgot;")
    check("if (forgot) prior_pending = false;" not in noforget, "B6 pin mutant did not change the real bridge")
    # part 4 pins on the REAL source: the walk answers CANNOT CHECK on the flag; the flag is set at both persist sites and in the torn-save arm (B559 C1) and cleared at the mount and the discard re-read
    check(re.search(r"gb_unfinished_where\([^)]*\) \{\n  GbSession\* s = &g_ed->s;\n  if \(g_gb_card_unsure\) return -1;", text) is not None, "part 4 pin: gb_unfinished_where must return -1 first on the flag")
    check(text.count("g_gb_card_unsure = true;") == 3 and text.count("g_gb_card_unsure = false;") == 3, "part 4 pin: set/clear sites moved (want 3 set, 3 false incl. the declaration)")
    check("g_gb_card_unsure = true;" in ps.slice_fn(text, "gb_save_torn"), "part 4 pin: the torn-save arm must mark the card unsure")
    for label, key, body, wall, red_expected in mutants(sl):
        s2 = dict(sl)
        if key == "forgot":
            body = FORGOT_LINE.replace("if (forgot) pp = false;", "(void)forgot;")
        s2[key] = body
        exe = build("mut_" + re.sub(r"\W+", "_", label.split()[0]), s2, wall_mutant=wall)
        rc2, out2 = run(exe)
        # a mutant counts RED only by a FAIL line that the unmutated sweep did not print (base_fails is empty since part 4).
        own = [ln.strip() for ln in out2.splitlines() if ln.startswith("  FAIL") and ln.strip() not in base_fails]
        red = rc2 != 0 and bool(own)
        first = own[0] if own else "(no FAIL line outside the E2 baseline)"
        if red_expected:
            check(red, f"{label} SURVIVED (a mutant the sweep cannot see)")
        print(f"  {label}: {'RED' if red else 'SURVIVED'} -- {first[:170]}")
    print(f"host_bridge_sweep_test: {checks} checks, {len(fails)} failed; sweep runs {runs}")
    for f in fails:
        print("  FAIL:", f)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
