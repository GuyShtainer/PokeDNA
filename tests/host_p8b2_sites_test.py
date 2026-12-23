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
    i = t.find("static bool box_save_ex(bool quiet) {")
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
    lambda t: "gbdel" not in body(t, "pdna_bank_clear_deletions") and "g_bank_ndel = g_bank_nlanded = 0" in body(t, "pdna_bank_clear_deletions")
    and "gbdel" not in body(t, "pdna_bank_cancel_deletions"),
    lambda t: t.replace("void pdna_bank_clear_deletions(void) { g_bank_ndel = g_bank_nlanded = 0; }", "void pdna_bank_clear_deletions(void) { g_bank_ndel = g_bank_nlanded = 0; g_bank_gbdel.n = 0; }", 1))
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

# P8-F B460 (end-review finding 1): a pending (hidden) Bank slot opens NO action menu. The raw cell still holds the mon
# that already moved to the Game Boy save, and app_mon_menu decodes the raw cell, so MOVE / TO GAME / DUPLICATE would clone it.
G_MAIN = "if (src->is_bank && app_bank_slot_pending(box, cur)) { snd_deny(); continue; }   /* B460"
G_POP = "} else if (src->is_bank && app_bank_slot_pending(box, gcur)) {\n          snd_deny();"


def before(t, guard, menu):
    g = t.find(guard)
    m = t.find(menu)
    return 0 <= g < m and t.count(guard) == 1


pin("B460: the grid A press refuses a pending Bank slot before app_mon_menu opens", box,
    lambda t: before(t, G_MAIN, "app_mon_menu(rec, false, src->is_bank"),
    lambda t: t.replace(G_MAIN, "", 1))
pin("B460: the grid refusal tests the real pending queue, not a constant", box,
    lambda t: G_MAIN in t,
    lambda t: t.replace("app_bank_slot_pending(box, cur)) { snd_deny(); continue; }", "false) { snd_deny(); continue; }", 1))
pin("B460: the grid refusal beeps and skips the menu (continue)", box,
    lambda t: G_MAIN in t,
    lambda t: t.replace("{ snd_deny(); continue; }", "{ snd_deny(); }", 1))
pin("B460: the party-strip popup refuses a pending Bank slot before its app_mon_menu", box,
    lambda t: before(t, G_POP, "app_mon_menu(recs + (uint32_t)gcur * 80"),
    lambda t: t.replace(G_POP, "} else if (0) {\n          snd_deny();", 1))
# every other key path reads the BLANKED g_box (hide_pending zeroes .species), so a pending slot is empty to it:
pin("B460: hide_pending blanks the species the grab / item / multi-select gates read", bank,
    lambda t: "g[g_bank_del[i].slot].species = 0;" in body(t, "pdna_bank_hide_pending"),
    lambda t: t.replace("g[g_bank_del[i].slot].species = 0;", ";", 1))
pin("B460: the single-tap grab still needs a displayed species", box,
    lambda t: "if (g_box[anchor].species && start_carry(src, recs, box, anchor))" in t,
    lambda t: t.replace("if (g_box[anchor].species && start_carry(", "if (start_carry(", 1))
pin("B460: the item pick-up and give need a displayed species", box,
    lambda t: "else if (g_box[cur].species && g_box[cur].heldItem && !box_cell_protected(cur)) {" in t and "if (g_box[cur].species && !box_cell_protected(cur)) {\n          uint16_t old = g_box[cur].heldItem;" in t,
    lambda t: t.replace("else if (g_box[cur].species && g_box[cur].heldItem && !box_cell_protected(cur)) {", "else if (g_box[cur].heldItem) {", 1))

# P8-F B460 (finding 2): exact-line pins for two sweep mutants the substring pin let through.
pin("B460: the sweep loads gbdrop.pnd once per session (M7: drop the bgd_load call)", bank,
    lambda t: "    (void)bgd_load(q, GBDROP_PATH);\n" in body(t, "gbdrop_sweep"),
    lambda t: t.replace("    (void)bgd_load(q, GBDROP_PATH);\n", "", 1))
pin("B460: the sweep keeps entries on an unread box (M5: disable the g_box_unread check)", bank,
    lambda t: "    if (g_box_unread || g_loaded != box) continue;" in body(t, "gbdrop_sweep"),
    lambda t: t.replace("if (g_box_unread || g_loaded != box) continue;", "if (0 && g_box_unread || g_loaded != box) continue;", 1))

# P470-DETECT B473: the gb-drop clear's box save is quiet on an unconfirmed rename (D4=b); TMP_ONLY/NEITHER stay loud.
pin("B473: pdna_bank_gbdrop_clear passes quiet=true to clear_slots_ex", bank,
    lambda t: re.search(r"clear_slots_ex\(box, &s1, [^;]*, 1, true\)", body(t, "pdna_bank_gbdrop_clear")) is not None,
    lambda t: t.replace("(const uint8_t (*)[80])rec80, 1, true)", "(const uint8_t (*)[80])rec80, 1, false)", 1))
pin("B473: pdna_bank_clear_slots passes quiet=false", bank,
    lambda t: re.search(r"clear_slots_ex\(box, slots, recs80, n, false\)", body(t, "pdna_bank_clear_slots")) is not None,
    lambda t: t.replace("clear_slots_ex(box, slots, recs80, n, false)", "clear_slots_ex(box, slots, recs80, n, true)", 1))
pin("B473: clear_slots_ex saves the paged-in box with box_save_ex(quiet); the box being left stays loud", bank,
    lambda t: "return box_save_ex(quiet) ? CLR_OK : CLR_SAVEFAIL;" in body(t, "clear_slots_ex")
    and "box_save_or_keep_dirty()" in body(t, "clear_slots_ex"),
    lambda t: t.replace("return box_save_ex(quiet) ? CLR_OK", "return box_save() ? CLR_OK", 1))
pin("B473: the gbdrop sweep saves quietly (retried silently)", bank,
    lambda t: "(void)box_save_ex(true);" in body(t, "gbdrop_sweep") and "box_save()" not in body(t, "gbdrop_sweep"),
    lambda t: t.replace("(void)box_save_ex(true);", "(void)box_save();", 1))
QUIET_RE = (r"if \(quiet && !ok && \(w == SF_WHERE_TMP_AND_OLD \|\| w == SF_WHERE_UNKNOWN\)\)\s*"
            r"log_line\(\"bank: gb-drop clear not saved \(where %d\), queued\", \(int\)w\);\s*"
            r"else box_save_rename_triage\(path, w, ok, backed_up\);")
pin("B473: the quiet branch REPLACES the triage panel (if/else) for exactly TMP_AND_OLD and UNKNOWN", bank,
    lambda t: re.search(QUIET_RE, body(t, "box_save_ex")) is not None,
    lambda t: t.replace("    else box_save_rename_triage(path, w, ok, backed_up);",
                        "    box_save_rename_triage(path, w, ok, backed_up);", 1))
pin("B473: TMP_ONLY stays loud", bank,
    lambda t: re.search(QUIET_RE, body(t, "box_save_ex")) is not None,
    lambda t: t.replace("w == SF_WHERE_TMP_AND_OLD || w == SF_WHERE_UNKNOWN",
                        "w == SF_WHERE_TMP_AND_OLD || w == SF_WHERE_UNKNOWN || w == SF_WHERE_TMP_ONLY", 1))
pin("B473: the plain box_save is box_save_ex(false)", bank,
    lambda t: "static bool box_save(void) { return box_save_ex(false); }" in t,
    lambda t: t.replace("return box_save_ex(false);", "return box_save_ex(true);", 1))

if fails:
    print("FAIL host_p8b2_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_p8b2_sites_test: all pins green and every mutant red")
