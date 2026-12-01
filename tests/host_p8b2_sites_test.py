#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p8b2_sites_test.py -- P8 lane B2 structural pins (pure text). Each pin is checked on the real
source and then on an in-memory MUTANT; a pin green on its mutant is a defect.

4420/4290: app_xfer_save_now captures had_xfer before app_commit_pc and shows TRANSFER NOT SAVED only
when had_xfer || pdna_bank_has_deletions(); a control (pending transfer) still shows it.
4450/D4=b: see the pins below."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []


def rd(n):
    return (ROOT / "source" / n).read_text(encoding="utf-8")


def body(t, name):
    for m in re.finditer(r"^[^\n;]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", t, re.M):
        i = m.end(); d = 1
        while i < len(t) and d:
            d += (t[i] == "{") - (t[i] == "}"); i += 1
        return t[m.start():i]
    return ""


def pin(name, text, pred, mutate):
    if not pred(text):
        fails.append("RED on real source: " + name)
    m = mutate(text)
    if m == text:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


main = rd("pdna_main.c")
bank = rd("pdna_bank.c")


def xsn(t):
    return body(t, "app_xfer_save_now")


def panel_gated(t):
    b = xsn(t)
    i = b.find("PDNA_XFER_NOTSAVED_TITLE")
    return i > 0 and "had_xfer || pdna_bank_has_deletions()" in b[max(0, i - 120):i]


pin("NOTSAVED panel gated on had_xfer || has_deletions", main, panel_gated,
    lambda t: t.replace("if (had_xfer || pdna_bank_has_deletions())", "if (1)", 1))
pin("a pending transfer alone still shows the panel (control: had_xfer arm)", main,
    lambda t: "had_xfer ||" in xsn(t),
    lambda t: t.replace("had_xfer ||", "", 1))
pin("a queued Bank->PC deletion alone still shows the panel", main,
    lambda t: "|| pdna_bank_has_deletions()" in xsn(t),
    lambda t: t.replace("|| pdna_bank_has_deletions()", "", 1))
pin("had_xfer is captured before app_commit_pc (the failure arm drops the key)", main,
    lambda t: 0 <= xsn(t).find("bool had_xfer = app_xfer_pending();") < xsn(t).find("app_commit_pc()"),
    lambda t: t.replace("bool had_xfer = app_xfer_pending();", "bool had_xfer = 0;", 1))
pin("pdna_bank_has_deletions reads g_bank_ndel", bank,
    lambda t: "return g_bank_ndel > 0;" in body(t, "pdna_bank_has_deletions"),
    lambda t: t.replace("return g_bank_ndel > 0;", "return false;", 1))


box = rd("pdna_box.c")
gen12 = rd("pdna_gen12.c")


def bs(t):
    i = t.find("static bool box_save(void) {")
    return t[i:t.find("\n}\n", i)] if i >= 0 else ""


pin("box_save re-clears the pending slots BEFORE the native invariant and the write", bank,
    lambda t: 0 <= bs(t).find("bgd_reclear(&g_bank_gbdel, g_loaded, box_recs())") < bs(t).find("native_invariant_ok()") < bs(t).find("sf_save_rolling_ok("),
    lambda t: t.replace("bgd_reclear(&g_bank_gbdel, g_loaded, box_recs())", "0", 1))
pin("box_save drops the box's entries only after a clean write", bank,
    lambda t: re.search(r"if \(ok && g_bank_gbdel\.n\) gbdel_box_saved\(g_loaded\);", bs(t)) is not None
    and bs(t).find("sf_save_rolling_ok(") < bs(t).find("gbdel_box_saved("),
    lambda t: t.replace("if (ok && g_bank_gbdel.n) gbdel_box_saved(g_loaded);", "if (g_bank_gbdel.n) gbdel_box_saved(g_loaded);", 1))
pin("slot_pending also reads g_bank_gbdel (hidden and occupied)", bank,
    lambda t: "bgd_pending(&g_bank_gbdel, box, slot)" in body(t, "pdna_bank_slot_pending"),
    lambda t: t.replace("return bgd_pending(&g_bank_gbdel, box, slot);", "return false;", 1))
pin("hide_pending also blanks g_bank_gbdel slots", bank,
    lambda t: "g[g_bank_gbdel.e[i].slot].species = 0;" in body(t, "pdna_bank_hide_pending"),
    lambda t: t.replace("g[g_bank_gbdel.e[i].slot].species = 0;", ";", 1))
pin("a save switch (clear_deletions) leaves g_bank_gbdel alone", bank,
    lambda t: "gbdel" not in body(t, "pdna_bank_clear_deletions") and "g_bank_ndel = 0" in body(t, "pdna_bank_clear_deletions"),
    lambda t: t.replace("void pdna_bank_clear_deletions(void) { g_bank_ndel = 0; }", "void pdna_bank_clear_deletions(void) { g_bank_ndel = 0; g_bank_gbdel.n = 0; }", 1))
pin("gbdrop_clear records the entry and writes gbdrop.pnd, in that order", bank,
    lambda t: 0 <= body(t, "pdna_bank_gbdrop_clear").find("bgd_add(&g_bank_gbdel") < body(t, "pdna_bank_gbdrop_clear").find("gbdel_persist()"),
    lambda t: t.replace("  if (gbdel_persist()) return PDNA_GBDROP_PENDING;", "  if (1) return PDNA_GBDROP_PENDING;", 1))
pin("the DUP panel flag is raised once, only after the file write failed", bank,
    lambda t: re.search(r"gbdel_persist\(\)\) return PDNA_GBDROP_PENDING;.*?BGD_F_PANELED\) return PDNA_GBDROP_PENDING;.*?flags \|= BGD_F_PANELED;.*?return PDNA_GBDROP_PANEL;",
                        body(t, "pdna_bank_gbdrop_clear"), re.S) is not None,
    lambda t: t.replace("if (g_bank_gbdel.flags & BGD_F_PANELED) return PDNA_GBDROP_PENDING;", "", 1))
pin("a clear with no match queues nothing (no duplicate exists)", bank,
    lambda t: re.search(r"r == CLR_NOMATCH\) \{.*?return PDNA_GBDROP_DONE;", body(t, "pdna_bank_gbdrop_clear"), re.S) is not None,
    lambda t: t.replace("if (r == CLR_NOMATCH) {", "if (r == 99) {", 1))
pin("the Bank-open sweep runs after the session reset, Omega only, identity-checked, no re-entry", bank,
    lambda t: t.find("g_box_unsaved_box = -1;", t.find("int pdna_bank_show(void) {")) < t.find("gbdrop_sweep();", t.find("int pdna_bank_show(void) {"))
    and "!app_can_edit() || (q->flags & BGD_F_BUSY)) return;" in body(t, "gbdrop_sweep")
    and "bgd_reclear(q, box, box_recs())" in body(t, "gbdrop_sweep") and "g_box_unread" in body(t, "gbdrop_sweep"),
    lambda t: t.replace("  gbdrop_sweep();   /* P8 4450", "  /* P8 4450", 1))
pin("the sweep refuses to page away from a dirty box", bank,
    lambda t: "!g_dirty" in body(t, "gbdrop_sweep"),
    lambda t: t.replace("k < BGD_MAX && !g_dirty;", "k < BGD_MAX;", 1))
pin("the sweep never deletes without the identity check (bgd_reclear, not a bare memset)", bank,
    lambda t: "memset" not in body(t, "gbdrop_sweep") and "bgd_reclear" in body(t, "gbdrop_sweep"),
    lambda t: t.replace("if (bgd_reclear(q, box, box_recs()) == 0) {", "memset(box_recs(), 0, 0); if (bgd_reclear(q, box, box_recs()) == 0) {", 1))
pin("bank_down_consume: gbdrop_clear, panel only on PDNA_GBDROP_PANEL", box,
    lambda t: "app_bank_gbdrop_clear(orig_box, orig_slot, cell80) != PDNA_GBDROP_PANEL" in body(t, "bank_down_consume")
    and "app_bank_clear_slots" not in body(t, "bank_down_consume") and "if (!ok)" in body(t, "bank_down_consume"),
    lambda t: t.replace("app_bank_gbdrop_clear(orig_box, orig_slot, cell80) != PDNA_GBDROP_PANEL", "app_bank_gbdrop_clear(orig_box, orig_slot, cell80) == PDNA_GBDROP_DONE", 1))
pin("app_bank_gbdrop_clear is the pdna_bank entry", main,
    lambda t: "pdna_bank_gbdrop_clear(box, slot, rec80)" in body(t, "app_bank_gbdrop_clear"),
    lambda t: t.replace("pdna_bank_gbdrop_clear(box, slot, rec80)", "0", 1))
# Risk 5: the GB drop's journal step is crossed (an undo refuses), so D4 never hides a copy whose only twin an undo could remove.
pin("risk 5: gb_persist stages every immediate persist as a CROSSED step", gen12,
    lambda t: len(re.findall(r'strcmp\(what_for_log, "exit"\) != 0 && app_gb_hold_live\(\)\)[^\n]*\n\s*\(void\)app_gb_stage\(g_ed->pristine, g_ed->img, gb_step_name\(what_for_log\), true\);', t)) >= 2,
    lambda t: re.sub(r'(!= 0 && app_gb_hold_live\(\)\)[^\n]*\n\s*\(void\)app_gb_stage\(g_ed->pristine, g_ed->img, gb_step_name\(what_for_log\), )true', r'\1false', t, count=1))
pin("risk 5: app_gb_stage bumps the epoch when crossed", main,
    lambda t: "if (crossed) app_journal_cross();" in body(t, "app_gb_stage"),
    lambda t: t.replace("if (crossed) app_journal_cross();", "", 1))
pin("risk 5: the bank-down landing persists through gb_persist (the crossed step), not gb_hold_commit", gen12,
    lambda t: 'return gb_persist("bank-down");' in t,
    lambda t: t.replace('return gb_persist("bank-down");', 'return gb_hold_commit("bank-down");'))

if fails:
    print("FAIL host_p8b2_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_p8b2_sites_test: all pins green and every mutant red")
