#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_paste_sweep_test.py -- lane p470-paste: a REAL host sweep of the Gen-3 -> Game Boy paste writer.

Text-slices gb_ledger_absent_heal, gb_paste_sidecar_undo, gb_paste_settle and gb_paste_write out of source/pdna_gen12.c (the
way tests/host_romhint_cfg_test.py slices the CFG block), compiles them with a C driver and runs the matrix

  {Gen 1 (Red.sav), Gen 2 (Gold.sav)} x {bag ok, pocket full after the room check, bad item id, bag write fault}
  x {no fault, a POWER CUT at every sector write k, ONE transient write failure at every k}

Per run it checks: the mon lands or nothing changes; the whole resident image equals pristine on every refusal; the item
stays behind (bag bytes == pristine) when the bag refused cleanly; the card's save file is old or new, never torn; the
ledger entry (state/kind/original80) matches the card (a mon on the card always has an entry; an entry never reads
"landed" (NONE) for a mon that is not on the card); a clean success ends NONE (G3_HOME's landed state, the "claim"); a
double failure ends PENDING and is never collectable and its retry names the leftover; a single failure's retry lands.

REAL (linked or sliced from the shipped source): gb_paste_write, gb_paste_sidecar_undo, gb_paste_settle,
gb_ledger_absent_heal (sliced); gb_bag.c (gbb_insert_and_write, one call-site seam below), gb_session.c, gb_edit.c,
gb_sidecar.c, xfer_rec.c, xfer_io.c, xfer_heal.c, savefile.c (sf_write_verified, sf_read_full), lib/fatfs on
tests/hostfat/ramdisk.c, the Gen-1/2 save codecs.
STUBBED: the UI (msg_wait records its title; snd_*; rmbl_*), log_line (captured), the RTC, app_can_edit, gb_rollback (a
memcpy pristine -> img, as the real one restores). gb_persist itself is the REAL sliced body (P470 D2; both #ifdef halves: the
sweep compiles without PDNA_DELTA, the delta driver with it); its callees are stubbed, sf_backup_rolling with a fault mode.
D1: every run that ends card-new + entry PENDING also evaluates the REAL restore gate (gb_g3home_restore_up) and promote
consume condition (app_xfer_promote), extracted from source, and must RESTORE / CONSUME. SEAM: gb_bag.c is compiled from a scratch copy in which
gbb_insert_and_write's one `gbb_write(s, &bag)` call goes through gbb_write_seam(), which can write the pocket (a PARTLY
written image) and then report failure -- the only way to reach GBB_ERR_WRITE.

P470-ENDFIX-A: gb_persist's one card write goes through a seam (hs_write_verified) so the sweep also reaches the rename outcomes
SF_WHERE_TMP_AND_OLD / TMP_ONLY / NEITHER, and app_can_edit / app_partial_refuse are knobs, so those refusal arms run too (one run each per
generation, every one asserting: false, image at pristine, no ledger entry, its own dialog, the card as that state says). M13-M16 prove them.
MUTANTS of the shipped slices (each must be RED): M1 (P471 B2-2) a FULL bag no longer rolls the transfer back; M2 GBB_ERR_WRITE no longer rolls back; M3 the settle call skipped; M4 NONE at birth (PENDING never stamped); M5 the settle keyed on `ok` instead of
`persisted` (-DPDNA_DELTA build); M6 the PENDING-leftover refusal replaced by the old AMBIG one; M7 the settle before persist; M8/M9 the old NONE-only restore / promote gates (D1); M10-M12 the real gb_persist
returning true on a failed write / failed backup, or skipping the backup (D2).
Skips (exit 0) when no C compiler or the GB corpus saves are absent.
"""
import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
GEN12 = SRC / "pdna_gen12.c"
CORPUS = pdna_paths.roms_dir() / "gb"
WORK = Path("/nonexistent")                    # set in main(): a private tempfile.mkdtemp, so two lanes (or two runs) never share binaries
CC = shutil.which("cc")

LIBS = ["xfer_io", "xfer_chain", "xfer_reconcile", "gen3_clip", "gen12_convert", "xfer_heal", "xfer_rec", "savefile", "gb_sidecar", "gb_session", "gb_edit", "gb_fields",
        "gen1_save", "gen1_write", "gen2_save", "gen2_write", "data_tables", "item_map_g2g3", "item_map_g1g2",
        "gb_item_names", "gen3_to_gb", "bank_cell", "gen3_edit", "gen3_mon", "gen3_box", "gen3_save", "gen3_daycare"]
FF = ["lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c"]
CFLAGS = ["-std=gnu11", "-O1", "-w", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf",
          "-I", str(ROOT / "tests/hostfat"), "-I", str(ROOT / "lib/fatfs"), "-I", str(SRC)]

checks = 0
fails: list[str] = []


def check(cond: bool, msg: str) -> None:
    global checks
    checks += 1
    if not cond:
        fails.append(msg)


# ---- slicing ---------------------------------------------------------------------------------
def _skip_lit(t: str, i: int) -> int:
    """Index just past the comment / string / char literal starting at t[i] (i itself when none)."""
    if t.startswith("/*", i):
        j = t.find("*/", i + 2)
        return len(t) if j < 0 else j + 2
    if t.startswith("//", i):
        j = t.find("\n", i)
        return len(t) if j < 0 else j
    if t[i] in "\"'":
        q, j = t[i], i + 1
        while j < len(t) and t[j] != q:
            j += 2 if t[j] == "\\" else 1
        return j + 1
    return i


def slice_fn(text: str, name: str) -> str:
    m = re.search(r"^(?:(?:static|bool)[^\n(]*\b)?" + re.escape(name) + r"\s*\([^;{]*\)\s*\{", text, re.M)
    assert m, f"slice: {name} not found"
    start = m.start()
    if not text[start:].startswith(("static", "bool")):     # signature on the line after `static ... noinline`
        start = text.rfind("\n", 0, start - 1) + 1
        assert text[start:m.start()].startswith("static"), name
    i = text.index("{", m.end() - 1)
    depth, j = 0, i
    while j < len(text):
        k = _skip_lit(text, j)
        if k != j:
            j = k
            continue
        depth += (text[j] == "{") - (text[j] == "}")
        j += 1
        if depth == 0:
            break
    return text[start:j] + "\n"


def mutate(body: str, old: str, new: str) -> str:
    assert body.count(old) == 1, f"mutation anchor not unique/found: {old!r} ({body.count(old)})"
    return body.replace(old, new, 1)


# ---- the C harness ---------------------------------------------------------------------------
PRE = r'''
#define sf_backup_rolling hs_backup_rolling   /* the harness stub below; savefile.o keeps the real one for nobody to call */
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "ramdisk.h"
#include "savefile.h"
#include "xfer_io.h"
#include "xfer_heal.h"
#include "xfer_chain.h"
#include "xfer_rec.h"
#include "gb_sidecar.h"
#include "gb_session.h"
#include "gb_edit.h"
#include "gb_bag.h"
#include "gba_rtc.h"
#include "gen3_to_gb.h"
#include "gen3_mon.h"
#include "bank_cell.h"
#include "pdna_layout.h"

/* P470-ENDFIX-A (paste re-check LOW 3): gb_persist's ONE card write goes through this seam, so a run can fault the final swap the way
 * a card does (see hs_write_verified below); the sidecar's own writes are untouched (the seam passes any other path through). */
SfStatus hs_write_verified(const char* path, const uint8_t* buf, uint32_t len);
#define sf_write_verified hs_write_verified
/* P470-LEDGER B469: the card's answer to "where are the bytes" can be forced to UNKNOWN (g_whereunk), the one arm the card files alone cannot reach */
SfWhere hs_where(const char* path, const uint8_t* buf, uint32_t len);
#define sf_where_are_the_bytes hs_where

#define UI_WARN 0
#define UI_OK 0
#define PDNA_DIR "/PokeDNA"
#define PDNA_XFER_DIR PDNA_DIR "/xfer"
typedef struct {
  GbSession s;
  uint8_t   list[GBS_LIST_BYTES];
  uint8_t   scratch[GBS_SCRATCH_BYTES];
  uint8_t*  img;
  uint8_t*  pristine;
  uint32_t  len;
  const char* path;
  uint8_t   sidecar[GBSC_FILE_MAX];
} Ed;
static Ed  g_edv;
static Ed* g_ed = &g_edv;

static FATFS s_fs; static BYTE s_work[FF_MAX_SS * 2];
/* recorders */
static char  g_dlg[16][48]; static int g_ndlg;
static char  g_log[4096];
void log_line(const char* fmt, ...) { va_list ap; va_start(ap, fmt); size_t n = strlen(g_log);
  if (n < sizeof g_log - 200) vsnprintf(g_log + n, sizeof g_log - n - 1, fmt, ap); va_end(ap);
  n = strlen(g_log); if (n < sizeof g_log - 2) { g_log[n] = '\n'; g_log[n+1] = 0; } }
static void  msg_wait(const char* t, unsigned c, const char* a, const char* b) { (void)c; (void)a; (void)b;
  if (g_ndlg < 16) { strncpy(g_dlg[g_ndlg], t, 47); g_dlg[g_ndlg][47] = 0; g_ndlg++; } }
static void snd_error(void) {} static void snd_deny(void) {}
static int g_confirm = 1, g_nconfirm = 0;   /* P470-GBRET: the scripted app_confirm answer, its call count, the box-list load seam */
bool app_confirm(const char* t, const char* l1) { (void)t; (void)l1; g_nconfirm++; return g_confirm != 0; }
static void rmbl_pause(void) {} static void rmbl_resume(void) {}
static int g_canedit = 1, g_partial = 0, g_wfault = 0, g_whereunk = 0;   /* run knobs: app_can_edit, app_partial_refuse, the rename fault (1 TMP_AND_OLD, 2 TMP_ONLY, 3 NEITHER) */
bool app_can_edit(void) { return g_canedit != 0; }
void app_xv_cache_invalidate(void) {}
bool gba_rtc_get(GbaRtcTime* t) { memset(t, 0, sizeof *t); t->year = 2026; t->month = 12; t->day = 1; t->hour = 20; return true; }
static const char* sf_status_str_(SfStatus s) { return s == SF_OK ? "ok" : "fail"; }

/* the seam: gb_bag.c's gbb_insert_and_write calls this instead of gbb_write (see the module docstring) */
static int g_seam_partial = 0;
GbsStatus gbb_write_seam(GbSession* s, const GbBag* in) {
  GbsStatus st = gbb_write(s, in);
  if (g_seam_partial) return GBS_ERR_ARG;     /* the pocket bytes ARE in the image; the call reports failure */
  return st;
}

static void gb_rollback(void) { memcpy(g_ed->img, g_ed->pristine, g_ed->len); }
static bool g_gb_card_unsure = false;   /* P470-GBRET part 4: the real flag is a file static in pdna_gen12.c; the mount clears it (fresh_session mirrors that) */
'''

MID = r'''
/* the rename-fault seam. The card ends in one of the three states sf_where_are_the_bytes tells apart, and the call reports SF_ERR_RENAME:
 *   1 TMP_AND_OLD: .tmp holds the new bytes, the save still holds the OLD ones     (the unlink never landed)
 *   2 TMP_ONLY   : .tmp holds the new bytes, the save is GONE                       (the unlink landed, the rename did not)
 *   3 NEITHER    : the save holds the OLD ones, .tmp holds something else (a torn copy)
 *   4 UNKNOWN    : the card state of 1, but the card's answer to "where are the bytes" is forced to SF_WHERE_UNKNOWN (B469) */
#undef sf_write_verified
int g_nled;   /* P470-GBRET part 3: how many ledger (.pds) writes went through the seam */
SfStatus hs_write_verified(const char* path, const uint8_t* buf, uint32_t len) {
  size_t pl = strlen(path);
  if (pl >= 4 && strcmp(path + pl - 4, ".pds") == 0) g_nled++;
  if (!g_wfault || pl < 8 || strcmp(path + pl - 8, "test.sav") != 0) return sf_write_verified(path, buf, len);
  char tmp[160]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FIL f; UINT bw = 0; static uint8_t torn[65536];
  const uint8_t* put = buf;
  if (g_wfault == 3) { memcpy(torn, buf, len); torn[0] ^= 0xFF; torn[len / 2] ^= 0x5A; put = torn; }
  if (f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return SF_ERR_OPEN;
  f_write(&f, put, len, &bw); f_close(&f);
  if (g_wfault == 2) f_unlink(path);
  g_whereunk = (g_wfault == 4);
  return SF_ERR_RENAME;
}
#define sf_write_verified hs_write_verified

#undef sf_where_are_the_bytes
SfWhere hs_where(const char* path, const uint8_t* buf, uint32_t len) { return g_whereunk ? SF_WHERE_UNKNOWN : sf_where_are_the_bytes(path, buf, len); }
#define sf_where_are_the_bytes hs_where

/* stubs for gb_persist's callees (the real gb_persist is SLICED in after this block) */
/* B559 C1: the second copy is not this sweep's subject (its own suites cut the writer): the begin succeeds and the in-place put
 * answers "write the file whole", so the one card write is still the seam above, with all its faults. */
enum { SECOND_TORN = 1 };
static uint8_t g_second_flags;
static bool app_second_begin(const char* path, uint8_t* img, uint32_t len, int slot, SfStatus* why) {
  (void)path; (void)img; (void)len; (void)slot; (void)why; return true; }
static SfStatus sf_put_in_place(const char* path, const uint8_t* img, uint32_t len) {
  (void)path; (void)img; (void)len; return SF_ERR_SIZE; }
typedef struct { int loaded; } Gb12Mount;
static Gb12Mount* g_m = NULL;
static int g_bakfail = 0, g_nbackup = 0;     /* backup-fault mode: sf_backup_rolling reports a failure, writes nothing */
static bool app_partial_refuse(void) { return g_partial != 0; }
static const char* app_readonly_why(void) { return "ro"; }
static const char* app_gb_readonly_why(void) { return "ro"; }
SfStatus sf_backup_rolling(const char* src, char* out, unsigned cap) { (void)src; (void)cap; g_nbackup++; out[0] = 0;
  return g_bakfail ? SF_ERR_BACKUP : SF_OK; }
static void s_busy(const char* l) { (void)l; }
static void app_log_flush(void) {}
static void app_look_after_refusal(void) {}   /* 5740: proven by host_refused_save_test */
static bool app_gb_hold_live(void) { return false; }
static bool app_gb_stage(const uint8_t* a, const uint8_t* b, const char* n, bool x) { (void)a; (void)b; (void)n; (void)x; return true; }
static void app_gb_saved(void) {}
static void gb_census(Gb12Mount* m) { (void)m; }
static const char* gb_step_name(const char* w) { return w; }
static void snd_save(void) {}
%UNK%
%PERSIST%
%GATES%
'''

DRIVER = r'''
#ifndef PDNA_DELTA
/* ======================= the sweep driver =======================*/
#define SAVEPATH "/PokeDNA/test.sav"
#define ROMS "%CORPUS%"
static uint8_t g_b4[65536], g_buf[65536], g_a[65536], g_b[65536], g_ref[65536], g_card0[65536];
static uint32_t g_n;
static int g_checks, g_failn;
static int g_quiet = 1;
static char g_cur[160];
#define CHK(c, ...) do { g_checks++; if (!(c)) { g_failn++; if (g_failn <= 12) { printf("  FAIL [%s] ", g_cur); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static GbEditMon g_mon; static int g_box; static uint8_t g_orig80[80];
static int g_gen;

static bool gb_session_open_on(Ed* e, uint8_t* img, uint32_t len) {
  e->img = img; e->len = len; e->path = SAVEPATH;
  return gbs_open(&e->s, img, len, e->scratch, sizeof e->scratch) == GBS_OK;
}
static int ndlg_eq(const char* t) { int c = 0; for (int i = 0; i < g_ndlg; i++) if (!strcmp(g_dlg[i], t)) c++; return c; }

static uint32_t read_file(const char* p, uint8_t* out, uint32_t cap) {
  uint32_t n = 0; SfStatus st = sf_read_full(p, out, cap, &n);
  if (st != SF_OK) { char t[160]; snprintf(t, sizeof t, "%s.tmp", p); n = 0; st = sf_read_full(t, out, cap, &n); }   /* a cut in the swap window: the verified .tmp is what the next boot restores */
  return st == SF_OK ? n : 0xFFFFFFFFu;
}
static void remount(void) { f_mount(0, "", 0); f_mount(&s_fs, "", 1); }

/* the ledger the paste wrote, read back off the card: -1 absent, else the entry count; fills e */
static int ledger(GbscEntry* e, char* pathout) {
  uint64_t key = gbsc_key(g_mon.gen, gb_get_otid(&g_mon),
      (uint8_t[]){gb_get_dv(&g_mon, GB_ATK), gb_get_dv(&g_mon, GB_DEF), gb_get_dv(&g_mon, GB_SPE), gb_get_dv(&g_mon, GB_SPC)}, g_mon.otname);
  char path[GBSC_PATH_MAX]; (void)xr_path_for_key(path, key); if (pathout) strcpy(pathout, path);
  static uint8_t lb[GBSC_FILE_MAX]; uint32_t ln = 0;
  { uint32_t r = read_file(path, lb, sizeof lb); if (r == 0xFFFFFFFFu) return -1; ln = r; }
  int n = gbsc_count(lb, ln); if (n < 0) return -2;
  if (n > 0 && e) gbsc_get(lb, ln, 0, e);
  return n;
}

static int g_pending_landed, g_retry_skipped;
static int g_item_mode; static uint8_t g_item_id;
typedef struct { bool ret, stayed; int ndlg; } Run;

static int g_outcome = G3GB_ITEM_BAG;
static Run do_paste(void) {
  Run r; g_ndlg = 0; g_log[0] = 0; bool stayed = false;
  G3GbItemOutcome out = (G3GbItemOutcome)g_outcome;
  r.ret = gb_paste_write(&g_mon, g_box, g_orig80, out, g_item_id, &stayed, NULL);
  r.stayed = stayed; r.ndlg = g_ndlg; return r;
}

/* open the card's save into g_ed, set up pristine, pick up the mon */
static bool fresh_session(void) {
  uint32_t n = read_file(SAVEPATH, g_a, sizeof g_a); if (n == 0xFFFFFFFFu) return false;
  g_gb_card_unsure = false;   /* the real mount clears the flag */
  memcpy(g_b, g_a, n); g_ed->pristine = g_b;
  return gb_session_open_on(g_ed, g_a, n);
}

static bool bag_bytes_eq(const uint8_t* x, const uint8_t* y) {
  GbSession sx, sy; uint8_t scx[GBS_SCRATCH_BYTES], scy[GBS_SCRATCH_BYTES]; static uint8_t ix[65536], iy[65536];
  memcpy(ix, x, g_n); memcpy(iy, y, g_n);
  if (gbs_open(&sx, ix, g_n, scx, sizeof scx) != GBS_OK || gbs_open(&sy, iy, g_n, scy, sizeof scy) != GBS_OK) return false;
  GbBag bx, by; if (!gbb_read(&sx, &bx) || !gbb_read(&sy, &by)) return false;
  return memcmp(&bx, &by, sizeof bx) == 0;
}

/* One run. mode: 0 none, 1 cut@k, 2 failat@k. Returns whether the injected fault fired. */
static bool one(int gen, int bagmode, int mode, long k, const uint8_t* refimg, bool ref_ret, bool ref_stay, bool want_retry) {
  rd_restore();
  rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0;
  if (!fresh_session()) { CHK(0, "session open"); return false; }
  g_seam_partial = (bagmode == 3);
  g_nbackup = 0; g_bakfail = (mode == 3);
  if (mode == 1) rd_cut_sectors = k; if (mode == 2) rd_fail_at = k;
  Run r = do_paste();
  g_bakfail = 0;
  bool fired = (mode == 1) ? (rd_cut_fired != 0) : (mode == 2) ? (rd_fail_at < 0) : false;
  rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0;
  remount();
  snprintf(g_cur, sizeof g_cur, "gen%d bag%d mode%d k=%ld", gen, bagmode, mode, k);
  uint8_t card[65536]; uint32_t cn = read_file(SAVEPATH, card, sizeof card);
  bool card_old = (cn == g_n && memcmp(card, g_card0, g_n) == 0);
  bool card_new = (cn == g_n && ref_ret && memcmp(card, refimg, g_n) == 0);
  GbscEntry le; memset(&le, 0, sizeof le); int ln = ledger(&le, NULL);

  CHK(cn != 0xFFFFFFFFu || fired, "the save file vanished with no fault");
  if (cn != 0xFFFFFFFFu) CHK(card_old || card_new, "the card save is neither old nor new (torn/lost)");
  if (r.ret) {
    CHK(r.stayed == ref_stay, "stayed=%d expected %d", r.stayed, ref_stay);
    if (r.stayed) CHK(bag_bytes_eq(g_ed->img, g_card0), "item stayed behind but the bag bytes changed (torn bag in the image)");
    if (bagmode == 0) { GbSession s2; uint8_t sc[GBS_SCRATCH_BYTES]; static uint8_t im[65536]; memcpy(im, g_ed->img, g_n);
      GbBag bg; bool has = false;
      if (gbs_open(&s2, im, g_n, sc, sizeof sc) == GBS_OK && gbb_read(&s2, &bg))
        for (int i = 0; i < bg.pockets[GBB_POCKET_ITEMS].count; i++) if (bg.pockets[GBB_POCKET_ITEMS].entries[i].id == g_item_id) has = true;
      CHK(has, "bag ok: the item is not in the image");
    }
  } else {
    CHK(memcmp(g_ed->img, g_card0, g_n) == 0, "refused but the resident image differs from pristine");
    CHK(bag_bytes_eq(g_ed->img, g_card0), "refused but the bag bytes differ from pristine");
  }
  /* ledger vs card */
  if (card_new) CHK(ln >= 1, "the mon is on the card but the ledger has NO entry (loss)");
  if (ln >= 1) {
    CHK(le.kind == XR_KIND_G3_HOME, "entry kind %d", le.kind);
    CHK(memcmp(le.original80, g_orig80, 80) == 0, "entry original80 differs from the Gen-3 original");
    if (!card_new) CHK(le.state == XR_STATE_PENDING, "entry reads state %d for a mon that is NOT on the card (must stay PENDING)", le.state);
    if (card_new && r.ret && strstr(g_log, "paste settle: rewrite failed") == NULL && !strstr(g_log, "settle: entry") && mode == 0)
      CHK(le.state == XR_STATE_NONE, "a clean success must end NONE (landed), got %d", le.state);
    if (card_new && r.ret) CHK(le.state == XR_STATE_NONE || le.state == XR_STATE_PENDING, "success state %d", le.state);
    if (card_new && le.state == XR_STATE_PENDING) {   /* P470 D1: the mon IS on the card; bringing it back up must RESTORE the Gen-3 original */
      static uint8_t lb2[GBSC_FILE_MAX]; uint32_t l2 = 0; char lp2[GBSC_PATH_MAX]; (void)ledger(NULL, lp2);
      uint32_t rr = read_file(lp2, lb2, sizeof lb2); l2 = (rr == 0xFFFFFFFFu) ? 0 : rr;
      int found = xr_resolve_home(lb2, l2, &g_mon, XR_KIND_G3_HOME, gb_get_species_dex(&g_mon));
      g_pending_landed++;
      CHK(found >= 0, "landed+PENDING: bring-back-up finds no G3_HOME entry");
      if (found >= 0) {
        CHK(restore_gate(lb2, l2, found) == 1, "landed+PENDING: the bring-back-up decision REFUSES to restore (the Gen-3 original, incl. a held item, is stranded)");
        CHK(promote_gate(lb2, l2, found) == 1, "landed+PENDING: the promote does not consume the entry");
      }
    }
  }
  if (mode == 2 && !r.ret && ln >= 1 && strstr(g_log, "gb bank-down: write "))   /* ONE transient fault is never a double failure: a kept entry must be the unproven rename */
    CHK(strstr(g_log, "rename unconfirmed, bytes are at 1 ") || strstr(g_log, "rename unconfirmed, bytes are at 4 "),
        "single fault: a provably-not-landed paste kept its ledger entry (log=%.300s)", g_log);
  if (mode == 3 && ref_ret) {   /* a backup fault: nothing written, the paste fails, its undo clears the entry */
    CHK(g_nbackup == 1, "backup-fault: gb_persist called sf_backup_rolling %d times", g_nbackup);
    CHK(!r.ret, "backup-fault: the paste reported success with no backup");
    CHK(card_old, "backup-fault: the card changed");
    CHK(ln <= 0, "backup-fault: the ledger kept %d entries", ln);
  }
  if (mode == 0 && ref_ret) CHK(g_nbackup == 1, "a clean paste must take exactly one backup, got %d", g_nbackup);
  if (mode == 0) {
    CHK(r.ret == ref_ret, "ret %d expected %d", r.ret, ref_ret);
    if (ref_ret) { CHK(ln == 1, "ledger count %d", ln); CHK(card_new, "card does not hold the ref image"); }
    else         { CHK(ln <= 0, "a refused clean paste left %d ledger entries", ln); CHK(card_old, "a refused clean paste changed the card"); }
  }
  /* the retry on a healed card */
  if (want_retry && !r.ret && !(bagmode == 3 && 0)) {
    bool leftover = (ln >= 1);
    if (!fresh_session()) { CHK(0, "retry open"); return fired; }
    g_seam_partial = 0;
    uint8_t before[GBSC_FILE_MAX]; uint32_t bl = 0; bool had; char lp[GBSC_PATH_MAX]; (void)ledger(NULL, lp);
    { uint32_t r = read_file(lp, before, sizeof before); had = (r != 0xFFFFFFFFu); bl = had ? r : 0; }
    memcpy(g_b4, g_ed->img, g_n);
    bool here = memcmp(g_ed->img, g_card0, g_n) != 0;   /* the reopened save already holds the mon (also a .tmp-only restore) */
    g_confirm = leftover ? 0 : 1; g_nconfirm = 0;   /* a leftover retry first answers NO to the confirm, so the refusal is what is checked */
    Run r2 = do_paste();
    uint32_t dn = 0; static uint8_t dtmp[GBSC_FILE_MAX];
    bool ledger_intact = (sf_read_full(lp, dtmp, sizeof dtmp, &dn) == SF_OK);   /* a cut inside the LEDGER's own swap window leaves only a .tmp: the heal path owns that (not this retry) */
    if (leftover && !ledger_intact) g_retry_skipped++;
    else if (leftover) {   /* P470-GBRET: the retry of a PENDING leftover checks the open save instead of refusing blind */
      bool hereDlg = ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1, notDlg = ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 1;
      CHK(hereDlg != notDlg, "leftover retry: exactly one of ALREADY-HERE / NOT-FINISHED must show (here %d notdone %d d0 '%s')", hereDlg, notDlg, g_ndlg ? g_dlg[0] : "");
      CHK(!here || hereDlg, "the open save holds the mon but the retry did not say so");
      if (hereDlg) {   /* PRESENT (the reopened save differs from pristine: the mon is in it, incl. a .tmp-only restore): it IS on this save -> settled NONE, the Bank copy cleared (ret true), NO second mon */
        Run rn = r2;   /* the user declined to clear the Bank copy: settled, refused, nothing else written */
        CHK(!rn.ret && ndlg_eq(PDNA_SIDECAR_HERE_TITLE) == 1 && g_nconfirm == 1, "PRESENT+no: refused after the settle (ret %d dlg %d conf %d)", rn.ret, ndlg_eq(PDNA_SIDECAR_HERE_TITLE), g_nconfirm);
        { GbscEntry en; int nn = ledger(&en, NULL); CHK(nn == 1 && en.state == XR_STATE_NONE, "PRESENT+no: entry not settled NONE (n=%d st=%d)", nn, nn == 1 ? en.state : -1);
          CHK(nn == 1 && en.item_out == 0, "INFO-4: a PRESENT settle must leave item_out 0 (the bag item may come home twice there: a duplicate, never a loss), got %d", nn == 1 ? en.item_out : -1); }
        CHK(memcmp(g_ed->img, g_b4, g_n) == 0, "PRESENT+no changed the image");
        g_confirm = 1; g_nconfirm = 0;
        memcpy(g_b4, g_ed->img, g_n);
        Run ry = do_paste();   /* the entry is NONE now and the same species collides: today's AMBIG wall, nothing lands */
        CHK(!ry.ret && memcmp(g_ed->img, g_b4, g_n) == 0, "PRESENT settled then re-sent: a second mon landed (ret %d)", ry.ret);
      } else {          /* ABSENT: NOT FINISHED -> forget + send (yes) lands once; no refuses with the ledger bytes unchanged */
        Run rn = r2;
        uint8_t aft[GBSC_FILE_MAX]; uint32_t al = read_file(lp, aft, sizeof aft);
        CHK(!rn.ret && ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 1 && g_nconfirm == 1, "ABSENT+no: refused (ret %d dlg %d conf %d d0 %s lestate %d log %.200s)", rn.ret, ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE), g_nconfirm, g_ndlg ? g_dlg[0] : "-", le.state, g_log);
        CHK(had && al == bl && memcmp(before, aft, bl) == 0, "ABSENT+no rewrote the ledger");
        CHK(memcmp(g_ed->img, g_b4, g_n) == 0, "ABSENT+no changed the image");
        g_loadfail = 1; g_confirm = 1; g_nconfirm = 0;   /* CANNOT CHECK: a box list that will not load -> the PENDING page, nothing written */
        Run rc = do_paste(); g_loadfail = 0;
        al = read_file(lp, aft, sizeof aft);
        CHK(!rc.ret && g_nconfirm == 0 && had && al == bl && memcmp(before, aft, bl) == 0 && memcmp(g_ed->img, g_b4, g_n) == 0, "CANNOT CHECK wrote something or landed (ret %d conf %d)", rc.ret, g_nconfirm);
        g_confirm = 1; g_nconfirm = 0;
        Run ry = do_paste();
        GbscEntry en; int nn = ledger(&en, NULL);
        if (bagmode == 1 || bagmode == 2) CHK(!ry.ret && nn == -1 && memcmp(g_ed->img, g_b4, g_n) == 0, "ABSENT+yes on a full bag: the retry must roll back too (ret %d n %d)", ry.ret, nn);   /* P471 B2-2 */
        else CHK(ry.ret && nn == 1 && en.state == XR_STATE_NONE && memcmp(g_ed->img, g_b4, g_n) != 0, "ABSENT+yes: ret %d n %d (the retry must land once, entry NONE)", ry.ret, nn);
      }
    } else {
      bool want = (bagmode != 1 && bagmode != 2);   /* P471 B2-2: a full bag/PC refuses the retry too; else the fault was transient: a healed card + bag lands on retry */
      CHK(r2.ret == want, "retry of a clean refusal: ret %d expected %d (ln=%d dlg0='%s' log=%.300s)", r2.ret, want, ln, g_ndlg ? g_dlg[0] : "", g_log);
      if (want) { GbscEntry e2; int n2 = ledger(&e2, NULL); CHK(n2 == 1 && e2.state == XR_STATE_NONE, "retry did not land NONE (n=%d)", n2); }
    }
  }
  return fired;
}

/* P470-ENDFIX-A (paste re-check LOW 3): the refusal arms the random-fault sweep cannot reach. fm: 1 TMP_AND_OLD, 2 TMP_ONLY, 3 NEITHER
 * (the rename fault seam), 4 app_can_edit false, 5 app_partial_refuse true. Every one must: return false, leave the image at pristine,
 * leave NO ledger entry (the paste's own undo ran), name itself in its dialog, and leave the card as that state says. */
static int g_reach[7];
static void one_fault(int gen, int fm) {
  static const char* const nm[7] = { "", "TMP_AND_OLD", "TMP_ONLY", "NEITHER", "NO_CAN_EDIT", "PARTIAL_REFUSE", "WHERE_UNKNOWN" };
  rd_restore(); rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0;
  if (!fresh_session()) { CHK(0, "fault session open"); return; }
  g_seam_partial = 0; g_nbackup = 0; g_wfault = 0; g_canedit = 1; g_partial = 0;
  if (fm == 4) g_canedit = 0; else if (fm == 5) g_partial = 1; else g_wfault = (fm == 6) ? 4 : fm;
  Run r = do_paste();
  g_wfault = 0; g_canedit = 1; g_partial = 0; g_whereunk = 0;
  remount();
  snprintf(g_cur, sizeof g_cur, "gen%d fault %s", gen, nm[fm]);
  static uint8_t cardb[65536], tmpb[65536]; uint32_t cn = 0, tn = 0;
  SfStatus cs = sf_read_full(SAVEPATH, cardb, sizeof cardb, &cn);
  SfStatus ts = sf_read_full(SAVEPATH ".tmp", tmpb, sizeof tmpb, &tn);
  GbscEntry le; memset(&le, 0, sizeof le); int ln = ledger(&le, NULL);
  CHK(!r.ret, "the paste reported success (%s)", nm[fm]);
  CHK(memcmp(g_ed->img, g_card0, g_n) == 0, "the resident image is not back at pristine (%s)", nm[fm]);
  if (fm == 2 || fm == 6) {   /* B469: the destination is unproven (TMP_ONLY / UNKNOWN): the entry stays, PENDING, the Gen-3 original kept */
    CHK(ln == 1, "%s: the unproven paste must keep exactly one ledger entry, found %d (the undo ran)", nm[fm], ln);
    if (ln == 1) { CHK(le.state == XR_STATE_PENDING, "%s: entry state %d, must stay PENDING", nm[fm], le.state);
                   CHK(le.kind == XR_KIND_G3_HOME && memcmp(le.original80, g_orig80, 80) == 0, "%s: the kept entry lost its Gen-3 original", nm[fm]); }
  } else CHK(ln <= 0, "the failed paste left %d ledger entries (%s)", ln, nm[fm]);
  if (fm == 1 || fm == 3 || fm == 6) CHK(cs == SF_OK && cn == g_n && memcmp(cardb, g_card0, g_n) == 0, "the save is not the OLD one (%s)", nm[fm]);
  if (fm == 2) CHK(cs != SF_OK, "TMP_ONLY: the save is not gone");
  if (fm == 1 || fm == 2 || fm == 6) CHK(ts == SF_OK && tn == g_n && memcmp(tmpb, g_card0, g_n) != 0, "%s: .tmp does not hold the new bytes", nm[fm]);
  if (fm == 4 || fm == 5) { CHK(cs == SF_OK && cn == g_n && memcmp(cardb, g_card0, g_n) == 0, "refused but the card changed (%s)", nm[fm]); CHK(g_nbackup == 0, "a refusal took a backup (%s)", nm[fm]); }
  const char* want = fm == 1 ? PDNA_GBEDIT_TMPANDOLD_TITLE : fm == 2 ? PDNA_GBEDIT_TMPONLY_TITLE : fm == 3 ? PDNA_GBEDIT_SAVELOST_TITLE
                   : fm == 4 ? PDNA_GBEDIT_READONLY_TITLE : fm == 6 ? PDNA_SAVE_UNKNOWN_TITLE : (const char*)0;
  if (want) { int hit = ndlg_eq(want); CHK(hit == 1, "%s: expected its dialog '%s' once, got %d (the run did not reach the arm)", nm[fm], want, hit); if (hit == 1) g_reach[fm]++; }
  else { CHK(g_ndlg == 0 || ndlg_eq(PDNA_GBEDIT_READONLY_TITLE) == 0, "PARTIAL_REFUSE: a read-only dialog (wrong arm)"); if (!r.ret && g_nbackup == 0) g_reach[fm]++; }
  if (fm == 6 && ln == 1) {   /* the retry of the same mon names the PENDING leftover and changes nothing */
    if (!fresh_session()) { CHK(0, "WHERE_UNKNOWN retry open"); return; }
    g_confirm = 1; g_nconfirm = 0;   /* P470-GBRET: not landed -> ABSENT -> NOT FINISHED -> yes: forget + send, lands once, entry NONE */
    Run r2 = do_paste();
    { GbscEntry en; int nn = ledger(&en, NULL);
      CHK(r2.ret && ndlg_eq(PDNA_SIDECAR_NOTDONE_TITLE) == 1 && g_nconfirm == 1 && nn == 1 && en.state == XR_STATE_NONE,
          "WHERE_UNKNOWN: the retry must forget the ABSENT entry and land (ret %d, dlg0 '%s', n %d)", r2.ret, g_ndlg ? g_dlg[0] : "", nn); }
  }
}

static bool setup(int gen, int bagmode) {
  char p[256]; snprintf(p, sizeof p, "%s/%s", ROMS, gen == 1 ? "Red.sav" : "Gold.sav");
  FILE* f = fopen(p, "rb"); if (!f) return false;
  g_n = (uint32_t)fread(g_buf, 1, sizeof g_buf, f); fclose(f);
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 0 };
  f_mount(0, "", 0); rd_init(8192);
  if (f_mkfs("", &opt, s_work, sizeof s_work) != FR_OK || f_mount(&s_fs, "", 1) != FR_OK) return false;
  f_mkdir("/PokeDNA"); f_mkdir("/PokeDNA/xfer");
  Ed* e = g_ed; memcpy(g_a, g_buf, g_n); memcpy(g_b, g_buf, g_n); e->pristine = g_b;
  if (!gb_session_open_on(e, g_a, g_n)) return false;
  GbGame game = (e->s.gen == GB_GEN1) ? GBF_G_RED : GBF_G_GS;
  g_item_id = (bagmode == 2) ? 0xFF : 0x14;
  if (bagmode == 1) {   /* fill Items to its cap with distinct ids, none of them the one we will paste */
    GbBag bag; if (!gbb_read(&e->s, &bag)) return false;
    int cap = gbb_pocket_cap(game, GBB_POCKET_ITEMS);
    for (uint8_t id = 0x01; id < 0xB0 && bag.pockets[GBB_POCKET_ITEMS].count < cap; id++)
      if (id != g_item_id) (void)gbb_insert(game, &bag, GBB_POCKET_ITEMS, id, 1);
    if (bag.pockets[GBB_POCKET_ITEMS].count < cap) return false;
    if (gbb_write(&e->s, &bag) != GBS_OK) return false;
  } else if (bagmode == 0) {   /* make sure there is room */
    GbBag bag; if (!gbb_read(&e->s, &bag)) return false;
    if (gbb_insert(game, &bag, GBB_POCKET_ITEMS, g_item_id, 1) != GBB_OK) { printf("  (gen%d bag ok: Items pocket cannot take id %02X -- skipped)\n", gen, g_item_id); return false; }
  }
  /* the mon to paste + a target box: the first box the real gbs_insert accepts on a scratch copy */
  bool got = false;
  for (int b = 0; b < gbs_nboxes(&e->s) && !got; b++) {
    uint8_t list[GBS_LIST_BYTES];
    if (gbs_load_list(&e->s, b, list) != GBS_OK) continue;
    for (int sl = 0; sl < gb_list_size(e->s.gen, b); sl++) if (gb_load(&g_mon, e->s.gen, list, b, sl)) { got = true; break; }
  }
  if (!got) return false;
  { uint8_t nb[GB_NAME_BYTES]; memset(nb, 0x50, sizeof nb); nb[0] = 0x99; nb[1] = 0x99; nb[2] = 0x99;   /* P470-GBRET: the pasted mon came from a Gen-3 save, so it is NOT already in this save: a distinct nickname */
    gb_set_nickname_raw(&g_mon, nb); gb_set_otid(&g_mon, (uint16_t)(gb_get_otid(&g_mon) ^ 0x5A5A)); }   /* and a distinct key (OT id) */
  g_box = -1;
  for (int b = 0; b < gbs_nboxes(&e->s) && g_box < 0; b++) {
    if (gb_box_is_party(e->s.gen, b)) continue;
    static uint8_t im[65536]; GbSession s2; uint8_t sc[GBS_SCRATCH_BYTES]; uint8_t lst[GBS_LIST_BYTES]; int slot = -1;
    memcpy(im, e->img, g_n);
    if (gbs_open(&s2, im, g_n, sc, sizeof sc) == GBS_OK && gbs_insert(&s2, b, &g_mon, &slot, lst) == GBS_OK) g_box = b;
  }
  if (g_box < 0) return false;
  for (int i = 0; i < 80; i++) g_orig80[i] = (uint8_t)(0xA0 + i);
  /* the card's file = the (possibly prefilled) image */
  if (sf_write_verified(SAVEPATH, e->img, g_n) != SF_OK) return false;
  memcpy(g_card0, e->img, g_n);
  rd_snapshot();
  return true;
}

#ifndef LIFT_MAIN
int main(void) {
  int total_runs = 0;
  for (int gen = 1; gen <= 2; gen++) for (int bagmode = 0; bagmode <= 3; bagmode++) {
    g_gen = gen;
    if (!setup(gen, bagmode)) { printf("  SKIP gen%d bag%d (setup)\n", gen, bagmode); continue; }
    /* reference: no fault */
    snprintf(g_cur, sizeof g_cur, "gen%d bag%d ref", gen, bagmode);
    rd_restore(); if (!fresh_session()) { CHK(0, "ref open"); continue; }
    g_seam_partial = (bagmode == 3);
    Run ref = do_paste();
    static uint8_t refimg[65536]; memcpy(refimg, g_ed->img, g_n);
    bool want_ret = (bagmode == 0), want_stay = false;   /* P471 B2-2: a full/bad-id bag or PC rolls the transfer back (was: mon lands, item stays) */
    CHK(ref.ret == want_ret, "ref ret %d expected %d", ref.ret, want_ret);
    CHK(ref.stayed == want_stay, "ref stayed %d expected %d", ref.stayed, want_stay);
    (void)one(gen, bagmode, 0, 0, refimg, ref.ret, ref.stayed, true); total_runs++;
    for (int mode = 1; mode <= 2; mode++)
      for (long k = 0; k < 400; k++) { bool fired = one(gen, bagmode, mode, k, refimg, ref.ret, ref.stayed, true); total_runs++; if (!fired) break; }
    (void)one(gen, bagmode, 3, 0, refimg, ref.ret, ref.stayed, true); total_runs++;
    if (bagmode == 0) for (int fm = 1; fm <= 6; fm++) { one_fault(gen, fm); total_runs++; }
  }
  for (int fm = 1; fm <= 6; fm++) CHK(g_reach[fm] == 2, "fault arm %d reached %d times, expected once per generation", fm, g_reach[fm]);
  printf("fault arms reached (TMP_AND_OLD, TMP_ONLY, NEITHER, NO_CAN_EDIT, PARTIAL_REFUSE, WHERE_UNKNOWN): %d %d %d %d %d %d\n", g_reach[1], g_reach[2], g_reach[3], g_reach[4], g_reach[5], g_reach[6]);
  CHK(g_pending_landed > 0, "no landed+PENDING run was enumerated (the D1 check never ran)");
  printf("landed+PENDING runs checked for restore: %d\n", g_pending_landed);
  printf("  per-gen runs done; ");
  printf("paste sweep: %d runs, %d checks, %d failed\n", total_runs, g_checks, g_failn);
  return g_failn ? 1 : 0;
}
#endif
#else
/* ======================= the PDNA_DELTA build: settle must key on gb_persist's REAL verdict =======================*/
#define SAVEPATH "/PokeDNA/test.sav"
#define ROMS "%CORPUS%"
static uint8_t g_a[65536], g_b[65536];
int main(void) {
  char p[256]; snprintf(p, sizeof p, "%s/Red.sav", ROMS);
  FILE* f = fopen(p, "rb"); if (!f) { printf("SKIP no corpus\n"); return 0; }
  uint32_t n = (uint32_t)fread(g_a, 1, sizeof g_a, f); fclose(f); memcpy(g_b, g_a, n);
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 0 };
  f_mount(0, "", 0); rd_init(8192);
  if (f_mkfs("", &opt, s_work, sizeof s_work) != FR_OK || f_mount(&s_fs, "", 1) != FR_OK) return 2;
  f_mkdir("/PokeDNA"); f_mkdir("/PokeDNA/xfer");
  g_ed->img = g_a; g_ed->pristine = g_b; g_ed->len = n; g_ed->path = SAVEPATH;
  if (gbs_open(&g_ed->s, g_a, n, g_ed->scratch, sizeof g_ed->scratch) != GBS_OK) return 2;
  GbEditMon mon; int box = -1; bool got = false;
  for (int b = 0; b < gbs_nboxes(&g_ed->s) && !got; b++) {
    uint8_t list[GBS_LIST_BYTES]; if (gbs_load_list(&g_ed->s, b, list) != GBS_OK) continue;
    for (int sl = 0; sl < gb_list_size(1, b); sl++) if (gb_load(&mon, 1, list, b, sl)) { got = true; break; }
  }
  for (int b = 0; b < gbs_nboxes(&g_ed->s) && box < 0; b++) {
    if (gb_box_is_party(1, b)) continue;
    static uint8_t im[65536]; GbSession s2; uint8_t sc[GBS_SCRATCH_BYTES]; uint8_t lst[GBS_LIST_BYTES]; int slot = -1;
    memcpy(im, g_a, n);
    if (gbs_open(&s2, im, n, sc, sizeof sc) == GBS_OK && gbs_insert(&s2, b, &mon, &slot, lst) == GBS_OK) box = b;
  }
  if (!got || box < 0) { printf("SKIP no mon\n"); return 0; }
  uint8_t orig80[80]; for (int i = 0; i < 80; i++) orig80[i] = (uint8_t)(0xA0 + i);
  bool stayed = false;
  bool ret = gb_paste_write(&mon, box, orig80, G3GB_ITEM_NONE, 0, &stayed, NULL);
  uint64_t key = gbsc_key(mon.gen, gb_get_otid(&mon),
      (uint8_t[]){gb_get_dv(&mon, GB_ATK), gb_get_dv(&mon, GB_DEF), gb_get_dv(&mon, GB_SPE), gb_get_dv(&mon, GB_SPC)}, mon.otname);
  char path[GBSC_PATH_MAX]; (void)xr_path_for_key(path, key);
  static uint8_t lb[GBSC_FILE_MAX]; uint32_t ln = 0; GbscEntry e; memset(&e, 0xEE, sizeof e);
  int cnt = (sf_read_full(path, lb, sizeof lb, &ln) == SF_OK) ? gbsc_count(lb, ln) : -1;
  if (cnt >= 1) gbsc_get(lb, ln, 0, &e);
  int bad = 0;
  if (!ret) { printf("  FAIL delta: the forced ok must make gb_paste_write return true\n"); bad++; }
  if (cnt != 1) { printf("  FAIL delta: ledger count %d\n", cnt); bad++; }
  else if (e.state != XR_STATE_PENDING) { printf("  FAIL delta: the entry reads state %d; with no card write it must stay PENDING (settle only on the real persist verdict)\n", e.state); bad++; }
  if (!ret) printf("  log: %s\n", g_log);
  printf("paste sweep (PDNA_DELTA): ret=%d count=%d state=%d, %d failed\n", ret, cnt, cnt >= 1 ? e.state : -1, bad);
  return bad ? 1 : 0;
}
#endif
'''

LIFT_CODE = r"""
#ifdef LIFT_MAIN
/* ===== P470-GBRET (B477): the LIFT sweep over the REAL gb_release_up_hook + gb_lift_ledger + gb_bag.c's gbb_take_one_and_write ===== */
#include "gen3_edit.h"
static int bagn(const uint8_t* img, GbBagPocket pk, uint8_t id) {
  static uint8_t im[65536]; GbSession s2; uint8_t sc[GBS_SCRATCH_BYTES]; GbBag bg; memcpy(im, img, g_n);
  if (gbs_open(&s2, im, g_n, sc, sizeof sc) != GBS_OK || !gbb_read(&s2, &bg)) return -1000;
  int n = 0; for (int i = 0; i < bg.pockets[pk].count; i++) if (bg.pockets[pk].entries[i].id == id) n += bg.pockets[pk].entries[i].qty;
  return n;
}
static int boxcount(const uint8_t* img) {   /* how many slots of g_box hold g_mon's exact bytes */
  static uint8_t im[65536]; GbSession s2; uint8_t sc[GBS_SCRATCH_BYTES]; uint8_t lst[GBS_LIST_BYTES]; memcpy(im, img, g_n);
  if (gbs_open(&s2, im, g_n, sc, sizeof sc) != GBS_OK || gbs_load_list(&s2, g_box, lst) != GBS_OK) return -1;
  int c = 0, cnt = gb_list_count(s2.gen, lst, g_box);
  for (int sl = 0; sl < cnt; sl++) { GbEditMon m; if (gb_load(&m, s2.gen, lst, g_box, sl) && m.rec_len == g_mon.rec_len && memcmp(m.rec, g_mon.rec, m.rec_len) == 0) c++; }
  return c;
}
static int lastslot(void) {
  int last = -1, cnt = gb_list_count(g_ed->s.gen, g_ed->list, g_box);
  for (int sl = 0; sl < cnt; sl++) { GbEditMon m; if (gb_load(&m, g_ed->s.gen, g_ed->list, g_box, sl) && m.rec_len == g_mon.rec_len && memcmp(m.rec, g_mon.rec, m.rec_len) == 0) last = sl; }
  return last;
}
static void build_orig(uint8_t out[80], int item) {
  uint8_t rec[80]; memset(rec, 0, sizeof rec); EditMon em; gen3_edit_load(rec, false, &em);
  em_set_species(&em, 25); em_set_level(&em, 20); em_set_item(&em, (uint16_t)item); gen3_edit_commit(&em, out);
}
/* the restored mon's held item (0/1), as the restore path computes it: merge the ledger entry back up */
static int restored_held(int* item_out) {
  GbscEntry le; memset(&le, 0, sizeof le); if (ledger(&le, NULL) < 1) return -1;
  if (item_out) *item_out = le.item_out;
  uint8_t o[80]; PkMon pk;
  if (!gbsc_merge_up_sel(&le, &g_mon, 0, o, NULL) || !pk_decode_mon(o, false, &pk)) return -1;
  return pk.heldItem != 0;
}
static int g_var;   /* 0 bag item, 1 qty 3, 2 used, 3 moved to the Item PC, 4 PC placement, 5 Gen 2 */
static int g_pre_boxn;
static uint8_t g_cell[80];

static bool lift_setup(int var) {
  g_var = var; int gen = (var == 5 || var == 7) ? 2 : 1;
  if (!setup(gen, 0)) return false;
  g_outcome = (var == 4) ? G3GB_ITEM_PC : (var == 5 || var == 7) ? G3GB_ITEM_NONE : G3GB_ITEM_BAG;
  if (gen == 1) g_item_id = g3gb_item_to_gb1(13);
  build_orig(g_orig80, gen == 1 ? 13 : 0);
  rd_restore(); if (!fresh_session()) return false;
  g_ndlg = 0; bool st = false;
  if (!gb_paste_write(&g_mon, g_box, g_orig80, (G3GbItemOutcome)g_outcome, g_item_id, &st, NULL)) return false;
  /* the image on the card now is the post-paste image; adjust the bag for the variant, write it to the card, snapshot the volume */
  if (!fresh_session()) return false;
  GbBag bg; if (!gbb_read(&g_ed->s, &bg)) return false;
  GbGame game = (g_ed->s.gen == GB_GEN1) ? GBF_G_RED : GBF_G_GS;
  if (var == 1) { if (gbb_insert(game, &bg, GBB_POCKET_ITEMS, g_item_id, 2) != GBB_OK) return false; }
  if (var == 2 || var == 3) {
    GbBagList* l = &bg.pockets[GBB_POCKET_ITEMS]; int at = -1;
    for (int i = 0; i < l->count; i++) if (l->entries[i].id == g_item_id) at = i;
    if (at < 0 || gbb_remove(game, &bg, GBB_POCKET_ITEMS, at) != GBB_OK) return false;
    if (var == 3 && gbb_insert(game, &bg, GBB_POCKET_PC, g_item_id, 1) != GBB_OK) return false;
  }
  if (var >= 1 && var <= 3) { if (gbb_write(&g_ed->s, &bg) != GBS_OK) return false; if (sf_write_verified(SAVEPATH, g_ed->img, g_n) != SF_OK) return false; }
  memcpy(g_card0, g_ed->img, g_n);
  rd_snapshot();
  return true;
}
static int total_now(const uint8_t* card, int* io, int* heldp) {   /* Items + Item PC + the restored mon's item */
  int h = restored_held(io); if (heldp) *heldp = h;
  return bagn(card, GBB_POCKET_ITEMS, g_item_id) + bagn(card, GBB_POCKET_PC, g_item_id) + (h > 0 ? h : 0);
}
/* mode: 0 none, 1 cut@k, 2 failat@k, 3 wfault (k = 1..4) */
static bool lift_once(int mode, long k, int exp_total, bool want_clean, bool* ret_out) {
  rd_restore(); rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; g_wfault = 0; g_whereunk = 0; g_nbackup = 0; g_bakfail = 0; g_canedit = 1;
  if (!fresh_session()) { CHK(0, "lift: session open"); return false; }
  if (gbs_load_list(&g_ed->s, g_box, g_ed->list) != GBS_OK) { CHK(0, "lift: load list"); return false; }
  int slot = lastslot(); GbEditMon have;
  if (slot < 0 || !gb_load(&have, g_ed->s.gen, g_ed->list, g_box, slot)) { CHK(0, "lift: the pasted mon is not on the card"); return false; }
  if (bc_pack(&have, 0, 1, 0, 1, g_cell) != 0) { CHK(0, "lift: bc_pack"); return false; }
  int before = boxcount(g_card0);
  if (mode == 1) rd_cut_sectors = k; if (mode == 2) rd_fail_at = k; if (mode == 3) g_wfault = (int)k;
  g_log[0] = 0; g_ndlg = 0;
  bool ret = gb_release_up_hook(g_box, slot, g_cell);
  bool fired = (mode == 1) ? (rd_cut_fired != 0) : (mode == 2) ? (rd_fail_at < 0) : (mode == 3);
  rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; g_wfault = 0; g_whereunk = 0;
  remount();
  snprintf(g_cur, sizeof g_cur, "lift var%d mode%d k=%ld", g_var, mode, k);
  static uint8_t card[65536]; uint32_t cn = read_file(SAVEPATH, card, sizeof card);
  bool card_old = (cn == g_n && memcmp(card, g_card0, g_n) == 0);
  CHK(cn != 0xFFFFFFFFu, "the save vanished");
  if (cn == 0xFFFFFFFFu) return fired;
  int after = boxcount(card);
  int io = -1, held = -1; int total = total_now(card, &io, &held);
  CHK(after == before || after == before - 1, "the mon count in the box went %d -> %d", before, after);
  if (ret) CHK(after == before - 1, "the lift reported success but the mon is still on the card (%d -> %d)", before, after);
  if (!ret && card_old) CHK(after == before, "card old but the box changed");
  CHK(held >= 0, "the ledger entry is unreadable after the lift (held=%d)", held);
  CHK(total >= exp_total && total <= exp_total + 1, "item count %d, expected %d or %d (bag %d+%d, held %d, item_out %d)", total, exp_total, exp_total + 1,
      bagn(card, GBB_POCKET_ITEMS, g_item_id), bagn(card, GBB_POCKET_PC, g_item_id), held, io);
  /* A4: a lift that PROVABLY did not land (the card still holds the old save, the fault is not the UNKNOWN rename) must leave the item
   * counted once: the bag item taken is put back by item_out = 1 (the rewrite), so no duplicate. */
  if (!ret && card_old && mode != 1 && !(mode == 3 && k == 4)) CHK(total == exp_total, "not-landed lift left a duplicate: count %d, expected exactly %d (item_out %d)", total, exp_total, io);
  if (mode == 0 && want_clean) {
    CHK(ret, "the clean lift was refused (log=%.200s)", g_log);
    CHK(total == exp_total, "clean lift: item count %d, expected exactly %d", total, exp_total);
    if (g_var == 0 || g_var == 1) {
      /* P471 B2-1: the take-back is retired: the item stays in the Game Boy bag, the mon returns holding nothing */
      CHK(io == 1, "clean lift of a bag item: item_out %d (must stay 1: the item is not taken back)", io);
      CHK(held == 0, "clean lift of a bag item: the mon returns holding an item (%d): it would be twice", held);
      CHK(bagn(card, GBB_POCKET_ITEMS, g_item_id) == (g_var == 0 ? 1 : 3), "clean lift: the bag must keep its copy, count %d", bagn(card, GBB_POCKET_ITEMS, g_item_id));
    }
    if (g_var >= 2 && g_var <= 4) {
      CHK(io == 1, "item gone from the Items pocket: item_out %d must stay 1", io);
      CHK(held == 0, "item gone from the Items pocket: the mon must come home WITHOUT it (%d)", held);
      CHK(bagn(card, GBB_POCKET_ITEMS, g_item_id) == bagn(g_card0, GBB_POCKET_ITEMS, g_item_id), "the Items pocket changed");
      CHK(bagn(card, GBB_POCKET_PC, g_item_id) == bagn(g_card0, GBB_POCKET_PC, g_item_id), "the Item PC changed (a PC stack must never be touched)");
    }
    if (g_var == 5) { CHK(io == 0 && held == 0, "gen 2: ledger/bag unchanged (io %d held %d)", io, held); CHK(bag_bytes_eq(card, g_card0), "gen 2: the bag changed"); }
  }
  if (ret_out) *ret_out = ret;
  return fired;
}

/* ===== P470-GBRET part 3 (bridge review I4): a lift of a mon whose ledger entry is still PENDING settles it in the SAME single write ===== */
/* var 6: Gen 1 G3_HOME entry forced PENDING (item in the bag); var 7: Gen 2 G3_HOME PENDING; var 8: Gen 1 NATIVE_HOME/ABROAD_GB PENDING (the bridge twin) */
static int settle_prep(int var) {
  char path[GBSC_PATH_MAX]; GbscEntry le; if (ledger(&le, path) < 1) return -1;
  static uint8_t lb[GBSC_FILE_MAX]; uint32_t ln = read_file(path, lb, sizeof lb); if (ln == 0xFFFFFFFFu) return -1;
  if (var == 8) { le.kind = XR_KIND_NATIVE_HOME; le.state = XR_STATE_PENDING; le.direction = XR_DIR_ABROAD_GB;
    gbsc_remove(lb, &ln, 0); if (gbsc_add(lb, &ln, sizeof lb, &le) < 0) return -1; }
  else if (gbsc_set_state(lb, ln, 0, XR_STATE_PENDING) != 0) return -1;
  if (sf_write_verified(path, lb, ln) != SF_OK) return -1;
  rd_snapshot();
  return 0;
}
static bool settle_once(int var, int mode, long k, bool bystander, bool* ret_out) {
  rd_restore(); rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; g_wfault = 0; g_whereunk = 0; g_nbackup = 0; g_bakfail = 0; g_canedit = 1;
  if (!fresh_session()) { CHK(0, "settle: session open"); return false; }
  if (gbs_load_list(&g_ed->s, g_box, g_ed->list) != GBS_OK) { CHK(0, "settle: load list"); return false; }
  int slot = lastslot(); GbEditMon have;
  if (slot < 0 || !gb_load(&have, g_ed->s.gen, g_ed->list, g_box, slot)) { CHK(0, "settle: the pasted mon is not on the card"); return false; }
  if (bc_pack(&have, 0, 1, 0, 1, g_cell) != 0) { CHK(0, "settle: bc_pack"); return false; }
  if (bystander) { g_cell[0] ^= 0xFF; g_cell[1] ^= 0x5A; }
  if (mode == 1) rd_cut_sectors = k; if (mode == 2) rd_fail_at = k; if (mode == 3) g_wfault = (int)k;
  g_log[0] = 0; g_ndlg = 0; g_nled = 0;
  bool ret = gb_release_up_hook(g_box, slot, g_cell);
  bool fired = (mode == 1) ? (rd_cut_fired != 0) : (mode == 2) ? (rd_fail_at < 0) : (mode == 3);
  int nled = g_nled;
  rd_cut_sectors = -1; rd_fail_at = -1; rd_cut_fired = 0; g_wfault = 0; g_whereunk = 0;
  remount();
  snprintf(g_cur, sizeof g_cur, "settle var%d mode%d k=%ld%s", var, mode, k, bystander ? " bystander" : "");
  static uint8_t card[65536]; uint32_t cn = read_file(SAVEPATH, card, sizeof card);
  bool card_old = (cn == g_n && memcmp(card, g_card0, g_n) == 0);
  char lp[GBSC_PATH_MAX]; GbscEntry le; memset(&le, 0, sizeof le);
  int n = ledger(&le, lp);
  uint8_t target = (var == 8) ? XR_STATE_CLAIMED : XR_STATE_NONE;
  CHK(n == 1, "settle: ledger holds %d entries", n);
  if (n != 1) return fired;
  CHK(le.state == XR_STATE_PENDING || le.state == target, "settle: state %d is neither PENDING nor the target %d", le.state, target);
  CHK(nled <= (var == 6 ? 2 : 1), "settle: %d ledger writes in one lift (the settle and item_out are ONE write; 2 only for the item_out rewrite after a not-landed lift)", nled);
  if (bystander) {
    CHK(!ret, "bystander: the lift was not refused");
    CHK(nled == 0, "bystander: %d ledger writes (a refused lift writes nothing)", nled);
    CHK(le.state == XR_STATE_PENDING, "bystander: the entry changed to %d", le.state);
    CHK(card_old, "bystander: the card changed");
  }
  if (!bystander && mode == 0) {
    CHK(ret, "settle: the clean lift was refused (log=%.200s)", g_log);
    CHK(nled == 1, "settle: the clean lift made %d ledger writes, must be exactly 1", nled);
    CHK(le.state == target, "settle: the clean lift left the entry %d, must be %d (the bridge restore wall is state PENDING)", le.state, target);
    if (var == 6) CHK(le.item_out == 1 && bagn(card, GBB_POCKET_ITEMS, g_item_id) == bagn(g_card0, GBB_POCKET_ITEMS, g_item_id), "settle var6: item_out %d bag %d (P471 B2-1: the item stays in the bag, the mon returns without it)", le.item_out, bagn(card, GBB_POCKET_ITEMS, g_item_id));
    if (var == 8) CHK(bagn(card, GBB_POCKET_ITEMS, g_item_id) == bagn(g_card0, GBB_POCKET_ITEMS, g_item_id), "settle var8: a bridge entry touched the bag");
  }
  /* the GB write provably fails after the ledger write landed (TMP_AND_OLD, the old save intact): the settle STAYS */
  if (!bystander && mode == 3 && k == 1) {
    CHK(!ret && card_old, "settle: TMP_AND_OLD lift ret %d card_old %d", ret, card_old);
    CHK(le.state == target, "settle: the GB write failed and the settle did not stay (state %d, want %d)", le.state, target);
  }
  if (ret_out) *ret_out = ret;
  return fired;
}
int main(void) {
  int total_runs = 0; long reds = 0;
  for (int var = 0; var <= 5; var++) {
    if (!lift_setup(var)) { printf("  SKIP lift var%d (setup)\n", var); continue; }
    int io0 = -1, h0 = -1; int exp_total = total_now(g_card0, &io0, &h0);
    snprintf(g_cur, sizeof g_cur, "lift var%d pre", var);
    CHK(h0 >= 0 && ((var == 5) ? io0 == 0 : io0 == 1), "var %d: item_out %d after the paste (b477 settle)", var, io0);
    (void)lift_once(0, 0, exp_total, true, NULL); total_runs++;
    for (int mode = 1; mode <= 2; mode++)
      for (long k = 0; k < 600; k++) { bool f = lift_once(mode, k, exp_total, false, NULL); total_runs++; if (!f) break; reds++; }
    for (int fm = 1; fm <= 4; fm++) { (void)lift_once(3, fm, exp_total, false, NULL); total_runs++; }
    rd_restore(); g_canedit = 1;
  }
  for (int var = 6; var <= 8; var++) {
    if (!lift_setup(var) || settle_prep(var) != 0) { printf("  SKIP settle var%d (setup)\n", var); CHK(0, "settle var%d setup", var); continue; }
    (void)settle_once(var, 0, 0, false, NULL); total_runs++;
    (void)settle_once(var, 0, 0, true, NULL); total_runs++;
    for (int mode = 1; mode <= 2; mode++)
      for (long k = 0; k < 600; k++) { bool f = settle_once(var, mode, k, false, NULL); total_runs++; if (!f) break; reds++; }
    for (int fm = 1; fm <= 4; fm++) { (void)settle_once(var, 3, fm, false, NULL); total_runs++; }
    rd_restore(); g_canedit = 1;
  }
  printf("lift sweep: %d runs, %ld faulted runs, %d checks, %d failed\n", total_runs, reds, g_checks, g_failn);
  return g_failn ? 1 : 0;
}
#endif
"""


def gate_funcs(restore_if: str, promote_if: str) -> str:
    """The two REAL bring-back-up decisions, as C functions: 1 = the entry is restored / consumed."""
    return ("static int restore_gate(const uint8_t* buf, uint32_t len, int found) { GbscEntry e; "
            + restore_if + " return 1; }\n"
            "static int promote_gate(const uint8_t* s_promote_buf, uint32_t len, int g_xd_idx) { GbscEntry e; "
            + promote_if + " return 1; return 0; }\n")


def real_gates() -> tuple[str, str]:
    """Extract (from the shipped source) the G3_HOME state gate of gb_g3home_restore_up and the promote consume condition."""
    body = GEN12.read_text()
    assert body.count("if (!gbsc_get(buf, len, found, &e) ||") == 1, "restore gate anchor not unique"
    m = re.search(r"if \(!gbsc_get\(buf, len, found, &e\) \|\|.*?return 0;", body)
    assert m, "restore gate not found"
    # B547 L1b: the consume condition lives in xr_chain_promote (xfer_chain.c); its names are mapped to the harness's.
    mm = re.search(r"(if \(gbsc_get\(buf, len, idx, &e\) && e\.kind == XR_KIND_G3_HOME &&.*?\))\s*\{\n\s*if \(gbsc_remove",
                   (SRC / "xfer_chain.c").read_text(), re.S)
    assert mm, "promote consume condition not found"
    return m.group(0), mm.group(1).replace("gbsc_get(buf, len, idx, &e)", "gbsc_get(s_promote_buf, len, g_xd_idx, &e)")


def unf_slices(text: str) -> str:
    """P470-GBRET: put_uint/put_str, the UF_ enum, gb_unfinished_where/ask (REAL source) behind a box-list load seam."""
    en = re.search(r"enum \{ UF_CANNOT = 0[^}]*\};", text).group(0)
    pre = ("static int g_loadfail;\nstatic GbsStatus seam_load(GbSession* s, int b, uint8_t* l) { return (g_loadfail && b == gbs_party_box(s)) ? GBS_ERR_BOX : gbs_load_list(s, b, l); }\n"
           "#define gbs_load_list seam_load\n")
    return (slice_fn(text, "put_uint") + slice_fn(text, "put_str") + pre + slice_fn(text, "gb_unfinished_where") + en + "\n" + slice_fn(text, "gb_here_page") +
            slice_fn(text, "gb_unfinished_ask") + "#undef gbs_load_list\n")

def build(variant: str, slices: dict, delta: bool = False, lift: bool = False, libmut: dict | None = None) -> Path:
    """Compile the harness around the (possibly mutated) slices; returns the binary path."""
    d = WORK / variant
    d.mkdir(parents=True, exist_ok=True)
    mid = (MID.replace("%UNK%", slices["unk"]).replace("%PERSIST%", slices["persist"])
           .replace("%GATES%", gate_funcs(slices["gate_restore"], slices["gate_promote"])))
    body = (PRE + slices["heal"] + slices["undo"] + slices["settle"] + mid + slices["unf"] +
            slices["write"] + (slices["lift"] if lift else "") + DRIVER.replace("%CORPUS%", str(CORPUS)) + (LIFT_CODE if lift else ""))
    c = d / "harness.c"
    c.write_text(body)
    obj = d / "harness.o"
    flags = CFLAGS + (["-DPDNA_DELTA"] if delta else []) + (["-DLIFT_MAIN"] if lift else [])
    r = subprocess.run([CC, *flags, "-c", str(c), "-o", str(obj)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("harness compile failed (" + variant + "):\n" + r.stderr[-3000:])
    exe = d / "run"
    libobj = {n: str(WORK / "obj" / f"{n}.o") for n in LIBS}
    bagobj = str(WORK / "obj/gb_bag_seam.o")
    for name, text in (libmut or {}).items():   # a mutated LIBRARY source (gb_sidecar.c / gb_bag.c), compiled privately
        src = d / (name + "_mut.c"); src.write_text(text); out = d / (name + "_mut.o")
        rr = subprocess.run([CC, *CFLAGS, "-c", str(src), "-o", str(out)], capture_output=True, text=True)
        if rr.returncode:
            raise SystemExit("mutant lib compile failed (" + name + "):\n" + rr.stderr[-2000:])
        if name == "gb_bag": bagobj = str(out)
        else: libobj[name] = str(out)
    r = subprocess.run([CC, str(obj), *libobj.values(), bagobj,
                        *[str(WORK / "obj" / (Path(p).stem + ".o")) for p in FF], "-o", str(exe)],
                       capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("harness link failed (" + variant + "):\n" + r.stderr[-3000:])
    return exe


def build_libs() -> None:
    o = WORK / "obj"
    o.mkdir(parents=True, exist_ok=True)
    seam = (SRC / "gb_bag.c").read_text()
    call = "return (gbb_write(s, &bag) == GBS_OK) ? GBB_OK : GBB_ERR_WRITE;"
    assert seam.count(call) == 1, "gbb_insert_and_write's write call moved: re-anchor the seam"
    seam = seam.replace(call, "return (gbb_write_seam(s, &bag) == GBS_OK) ? GBB_OK : GBB_ERR_WRITE;")
    seam = seam.replace("GbBagOpStatus gbb_insert_and_write(", "extern GbsStatus gbb_write_seam(GbSession* s, const GbBag* in);\nGbBagOpStatus gbb_insert_and_write(", 1)
    (o / "gb_bag_seam.c").write_text(seam)
    jobs = [(o / "gb_bag_seam.c", o / "gb_bag_seam.o")]
    jobs += [(SRC / f"{n}.c", o / f"{n}.o") for n in LIBS]
    jobs += [(ROOT / p, o / (Path(p).stem + ".o")) for p in FF]
    for src, out in jobs:
        r = subprocess.run([CC, *CFLAGS, "-c", str(src), "-o", str(out)], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(f"lib compile failed: {src}\n" + r.stderr[-2000:])


def run(exe: Path) -> tuple[int, str]:
    r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=900)
    return r.returncode, r.stdout + r.stderr


def lift_phase(sl: dict) -> None:
    """B477: the lift sweep + its mutants (A1..A7)."""
    rc, out = run(build("lift_real", sl, lift=True))
    last = out.strip().splitlines()[-1] if out.strip() else "(no output)"
    print(last)
    for line in out.splitlines():
        if line.startswith(("  FAIL", "  SKIP")):
            print(line)
    check(rc == 0, "the lift sweep on the REAL slices must pass:\n" + out[-1500:])
    check("SKIP" not in out, "a lift variant skipped (setup)")
    m = re.search(r"(\d+) runs, (\d+) faulted", out)
    check(bool(m) and int(m.group(1)) > 100 and int(m.group(2)) > 50, "the lift sweep ran too few cases: " + last)
    gl, ho = sl["lift"], sl["lift"]
    scsrc = (SRC / "gb_sidecar.c").read_text()
    def lift_with(old, new):
        s2 = dict(sl); s2["lift"] = mutate(sl["lift"], old, new); return dict(s=s2)
    muts = [
        ("A1 the merge ignores item_out (= main's behaviour: the item comes home twice)", None, {"gb_sidecar": mutate(scsrc, "if (e->item_out) em_set_item(&em, 0);", "")}),
        ("C1 the PENDING settle removed (the entry is never settled by a lift)", sl["lift"],
         {"__lift": (("const bool settle = (e.state == XR_STATE_PENDING);", "const bool settle = false;"))}),
        ("C2 the settle is a SECOND ledger write", sl["lift"],
         {"__lift": (("  if (wst != SF_OK) { log_line(\"gen12: lift: ledger write failed for %s\", path); return true; }",
                      "  if (settle) (void)sf_write_verified(path, g_ed->sidecar, len);\n  if (wst != SF_OK) { log_line(\"gen12: lift: ledger write failed for %s\", path); return true; }"))}),
        ("T1 P471 B2-1: the take-back arm restored (the lift takes the item out of the Game Boy bag again)", sl["lift"],
         {"__lift": (("  const bool settle = (e.state == XR_STATE_PENDING);\n  if (!settle) return true;",
                      "  const bool settle = (e.state == XR_STATE_PENDING);\n"
                      "  { PkMon orig; if (kind == XR_KIND_G3_HOME && have->gen == GB_GEN1 && e.item_out && pk_decode_mon(e.original80, false, &orig) && orig.heldItem != 0) {\n"
                      "      uint8_t id = g3gb_item_to_gb1(orig.heldItem); bool had = false;\n"
                      "      if (id && gbb_take_one_and_write(&g_ed->s, GBB_POCKET_ITEMS, id, &had) == GBB_OK && had) { (void)gbsc_set_item_out(g_ed->sidecar, len, idx, false); (void)sf_write_verified(path, g_ed->sidecar, len); } } }\n"
                      "  if (!settle) return true;"))}),
    ]
    for label, _, spec in muts:
        s2 = dict(sl); lm = {}
        for k, v in spec.items():
            if k == "__lift": s2["lift"] = mutate(sl["lift"], v[0], v[1])
            elif k == "__lift2": s2["lift"] = mutate(s2["lift"], v[0], v[1])
            else: lm[k] = v
        tag = re.sub(r"\W+", "_", label.split()[0])
        rc2, out2 = run(build("lmut_" + tag, s2, lift=True, libmut=lm or None))
        first = next((ln.strip() for ln in out2.splitlines() if "FAIL" in ln), "(no FAIL line)")
        check(rc2 != 0, f"{label} SURVIVED")
        print(f"  {label}: {'RED' if rc2 else 'SURVIVED'} -- {first[:170]}")


def main() -> int:
    global WORK
    if not CC:
        print("host_paste_sweep_test: no C compiler, skipped")
        return 0
    if not (CORPUS / "Red.sav").exists() or not (CORPUS / "Gold.sav").exists():
        print("host_paste_sweep_test: GB corpus saves absent, skipped")
        return 0
    WORK = Path(tempfile.mkdtemp(prefix="hp470-paste-sweep-"))
    try:
        return _run_all()
    finally:
        shutil.rmtree(WORK, ignore_errors=True)


def _run_all() -> int:
    build_libs()
    text = GEN12.read_text()
    sl = {k: slice_fn(text, n) for k, n in (("heal", "gb_ledger_absent_heal"), ("undo", "gb_paste_sidecar_undo"),
                                            ("settle", "gb_paste_settle"), ("write", "gb_paste_write"),
                                            ("unk", "gb_unknown_rolls_back"), ("persist", "gb_persist_ex"))}
    sl["write"] = slice_fn(text, "gb_item_game") + slice_fn(text, "gb_item_pocket") + slice_fn(text, "gb_paste_collide") + sl["write"]   # B547: the collision block moved into gb_paste_collide   # P471 B2-2: gb_paste_write now picks its pocket through these
    sl["persist"] = slice_fn(text, "gb_save_torn") + sl["persist"]          # B559 C1: gb_persist_ex calls it
    sl["gate_restore"], sl["gate_promote"] = real_gates()
    sl["unf"] = unf_slices(text)
    sl["lift"] = "".join(slice_fn(text, n) for n in ("gb_lift_open", "gb_lift_set_item_out", "gb_lift_ledger", "gb_release_up_hook"))
    rc, out = run(build("real", sl))
    print(out.rstrip().splitlines()[-1] if out.strip() else "(no output)")
    for line in out.splitlines():
        if line.startswith(("  FAIL", "  SKIP", "  (", "landed+PENDING", "fault arms")):
            print(line)
    check(rc == 0, "the sweep on the REAL slices must pass:\n" + out[-1500:])
    m = re.search(r"(\d+) runs, (\d+) checks", out)
    runs = int(m.group(1)) if m else 0
    check(runs > 100, f"the sweep ran only {runs} cases")
    w, s = sl["write"], sl["settle"]
    muts = [
        ("M1 P471 B2-2: FULL no longer rolls the transfer back", "write",
         mutate(w, "if (bst != GBB_OK) {", "if (bst != GBB_OK && bst != GBB_ERR_FULL) {"), False),
        ("M2 P471 B2-2: GBB_ERR_WRITE no longer rolls the transfer back", "write",
         mutate(w, "if (bst != GBB_OK) {", "if (bst != GBB_OK && bst != GBB_ERR_WRITE) {"), False),
        ("M3 the settle call skipped", "write",
         mutate(w, "if (persisted) gb_paste_settle(g_ed->sidecar, len, idx, path, item_given);", ""), False),
        ("M4 NONE at birth (PENDING never stamped)", "write",
         mutate(w, "e.state = XR_STATE_PENDING;", ""), False),
        ("M5 the settle keyed on ok, not persisted (PDNA_DELTA build)", "write",
         mutate(w, "if (persisted) gb_paste_settle(", "if (ok) gb_paste_settle("), True),
        ("U1 B468: a box list that will not load is skipped as empty (not CANNOT CHECK)", "unf",
         mutate(sl["unf"], "if (gbs_load_list(s, bx, g_ed->list) != GBS_OK) return -1;", "if (gbs_load_list(s, bx, g_ed->list) != GBS_OK) continue;"), False),
        ("U2 B468: a present Pokemon is never recognised (always ABSENT)", "unf",
         mutate(sl["unf"], "if (r == XR_SLOT_PRESENT) {", "if (r == XR_SLOT_PRESENT && 0) {"), False),
        ("U3 B468: PRESENT does not settle the ledger entry", "unf",
         mutate(sl["unf"], "if (gbsc_set_state(g_ed->sidecar, len, idx, (uint8_t)settle_to) != 0) return UF_KEEP;", ""), False),
        ("U4 B468: ABSENT sends without asking", "unf",
         mutate(sl["unf"], "return app_confirm(PDNA_SIDECAR_NOTDONE_TITLE, PDNA_SIDECAR_NOTDONE_CONFIRM) ? UF_SEND : UF_NO;", "return UF_SEND;"), False),
        ("M6 the PENDING-leftover refusal replaced by the old AMBIG one", "write",
         mutate(w, "if (cand.state == XR_STATE_PENDING) {", "if (0) {"), False),
        ("M7 the settle before persist", "write",
         mutate(mutate(w, "if (persisted) gb_paste_settle(g_ed->sidecar, len, idx, path, item_given);", ""),
                "bool persisted = gb_persist_ex(\"bank-down\", &maybe_on_card);",
                "gb_paste_settle(g_ed->sidecar, len, idx, path, item_given);\n  bool persisted = gb_persist_ex(\"bank-down\", &maybe_on_card);"), False),
        ("M8 D1: the old NONE-only restore gate", "gate_restore",
         mutate(sl["gate_restore"], "(e.state != XR_STATE_NONE && e.state != XR_STATE_PENDING)", "e.state != XR_STATE_NONE"), False),
        ("M9 D1: the old NONE-only promote consume", "gate_promote",
         mutate(sl["gate_promote"], "(e.state == XR_STATE_NONE || e.state == XR_STATE_PENDING)", "e.state == XR_STATE_NONE"), False),
        ("M10 D2: the REAL gb_persist returns true on a failed write", "persist",
         mutate(sl["persist"], "sf_status_str(wst), PDNA_GBEDIT_DISCARDED_L2);\n    return false;",
                "sf_status_str(wst), PDNA_GBEDIT_DISCARDED_L2);\n    return true;"), False),
        ("M11 D2: the REAL gb_persist returns true on a failed backup", "persist",
         mutate(sl["persist"], "sf_status_str(bst), PDNA_GBEDIT_DISCARDED_L2);\n    return false;",
                "sf_status_str(bst), PDNA_GBEDIT_DISCARDED_L2);\n    return true;"), False),
        ("M12 D2: the REAL gb_persist skips the backup", "persist",
         mutate(sl["persist"], "SfStatus bst = sf_backup_rolling(g_ed->path, bak, sizeof bak);", "SfStatus bst = SF_OK;"), False),
        # P470-ENDFIX-A (paste re-check LOW 3): the refusal arms the fault runs now reach (each must be RED)
        # P470-LEDGER (B469): an unproven destination keeps its PENDING entry; a provably-not-landed one still undoes
        ("M17 B469: the paste ALWAYS undoes its ledger entry (the old behaviour)", "write",
         mutate(w, "if (!ok && !maybe_on_card) gb_paste_sidecar_undo(path);", "if (!ok) gb_paste_sidecar_undo(path);"), False),
        ("M18 B469: TMP_ONLY is not reported as maybe-on-card", "persist",
         mutate(sl["persist"], "          if (maybe_on_card) *maybe_on_card = true;   /* B469: the verified bytes are in .tmp; the user may rename it */\n", ""), False),
        ("M19 B469: WHERE_UNKNOWN is not reported as maybe-on-card", "persist",
         mutate(sl["persist"], "      if (maybe_on_card) *maybe_on_card = true;   /* B469: the card did not answer, the bytes may be on it */\n", ""), False),
        ("M20 B469: TMP_AND_OLD (old save intact, provably not landed) also reported as maybe-on-card", "persist",
         mutate(sl["persist"], "        case SF_WHERE_TMP_AND_OLD: {                /* old save intact; edit not applied */\n",
                "        case SF_WHERE_TMP_AND_OLD: {                /* old save intact; edit not applied */\n          if (maybe_on_card) *maybe_on_card = true;\n"), False),
        ("M21 F4/R3: a plain non-RENAME write failure is reported as maybe-on-card", "persist",
         mutate(sl["persist"], "  } else if (wst != SF_OK) {\n", "  } else if (wst != SF_OK) {\n    if (maybe_on_card) *maybe_on_card = true;\n"), False),
        ("M13 F: the rename-fault switch (TMP_ONLY / TMP_AND_OLD / NEITHER) returns true", "persist",
         mutate(sl["persist"], "      }\n      return false;\n    }\n  } else if (wst != SF_OK) {",
                "      }\n      return true;\n    }\n  } else if (wst != SF_OK) {"), False),
        ("M14 F2: the rename-fault arms skip the rollback", "persist",
         mutate(sl["persist"], "    } else {\n      gb_rollback();\n      snd_error();\n      switch (w) {",
                "    } else {\n      snd_error();\n      switch (w) {"), False),
        ("M15 G2: the app_can_edit refusal in gb_persist returns true", "persist",
         mutate(sl["persist"], "msg_wait(PDNA_GBEDIT_READONLY_TITLE, UI_WARN, app_gb_readonly_why(), 0);\n    return false;",
                "msg_wait(PDNA_GBEDIT_READONLY_TITLE, UI_WARN, app_gb_readonly_why(), 0);\n    return true;"), False),
        ("M16 G3: the app_partial_refuse refusal in gb_persist returns true", "persist",
         mutate(sl["persist"], "    gb_rollback();\n    return false;\n  }\n  if (!app_can_edit()) {",
                "    gb_rollback();\n    return true;\n  }\n  if (!app_can_edit()) {"), False),
    ]
    for label, key, body, delta in muts:
        s2 = dict(sl)
        s2[key] = body
        tag = re.sub(r"\W+", "_", label.split()[0])
        exe = build("mut_" + tag, s2, delta=delta)
        rc2, out2 = run(exe)
        red = rc2 != 0
        first = next((ln.strip() for ln in out2.splitlines() if "FAIL" in ln), "(no FAIL line)")
        check(red, f"{label} SURVIVED (a mutant the sweep cannot see)")
        print(f"  {label}: {'RED' if red else 'SURVIVED'} -- {first[:170]}")
    lift_phase(sl)
    # the delta-build GREEN control: the real slices must pass the delta driver too
    exe = build("delta_real", sl, delta=True)
    rc3, out3 = run(exe)
    check(rc3 == 0, "the REAL slices must pass the PDNA_DELTA driver:\n" + out3[-800:])
    print("  delta control:", out3.strip().splitlines()[-1] if out3.strip() else "(none)")
    print(f"host_paste_sweep_test: {checks} checks, {len(fails)} failed; sweep runs {runs}")
    for f in fails:
        print("  FAIL:", f)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
