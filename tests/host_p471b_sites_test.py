#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p471b_sites_test.py -- P471 B2-2 structural pins (pure text, brace-scanned). Each pin is checked on the real
source and on an in-memory MUTANT; a pin that stays green on its mutant is a defect.

Pins: the home write precedes gb_paste_write; the home revert runs only on `!wok && !maybe_on_card`; a GB bag/PC
FULL/BADID at commit rolls the whole transfer back; the give request and any parsed parcel entry are validated; the
ITEM_RETURN row exists (both merge directions) and the report carries item_taken_off."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []


def rd(n):
    return (ROOT / "source" / n).read_text(encoding="utf-8")


def blank(t):
    """Comments and string/char literals replaced by spaces (length kept) so braces in them do not count."""
    out = list(t)
    i, n = 0, len(t)
    while i < n:
        c = t[i]
        if t.startswith("/*", i):
            j = t.find("*/", i + 2)
            j = n if j < 0 else j + 2
        elif t.startswith("//", i):
            j = t.find("\n", i)
            j = n if j < 0 else j
        elif c in "\"'":
            j = i + 1
            while j < n and t[j] != c:
                j += 2 if t[j] == "\\" else 1
            j += 1
        else:
            i += 1
            continue
        for k in range(i, min(j, n)):
            if out[k] != "\n":
                out[k] = " "
        i = j
    return "".join(out)


def body(t, marker):
    """(start, end) of the function body whose definition begins at `marker` (brace-scan on the blanked text)."""
    b = blank(t)
    at = t.find(marker)
    if at < 0:
        return None
    o = b.find("{", at)
    depth, i = 0, o
    while i < len(b):
        depth += b[i] == "{"
        depth -= b[i] == "}"
        if depth == 0:
            return (o, i + 1)
        i += 1
    return None


def fbody(t, marker):
    r = body(t, marker)
    return None if r is None else t[r[0]:r[1]]


def pin(name, text, pred, mutate):
    if not pred(text):
        fails.append("RED on real source: " + name)
    m = mutate(text)
    if m == text:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


g12 = rd("pdna_gen12.c")
pcl = rd("pdna_parcel.c")   # P471 H1: the parcel reader moved here
main = rd("pdna_main.c")
bank = rd("pdna_bank.c")
boxc = rd("pdna_box.c")
gbsc = rd("gb_sidecar.c")
xrc = rd("xfer_rec.c")
xrh = rd("xfer_rec.h")
BD = "BankDownResult gb_bank_down_g3(int dst_box"
PW = "gb_paste_write(const GbEditMon* mon, int box"
PICK = "gb_item_home_pick(uint16_t item, uint8_t* dest"


def home_before_write(t):
    b = fbody(t, BD)
    if b is None:
        return False
    c = blank(b)
    h = c.find("gb_item_home_apply(true")
    w = c.find("gb_paste_write(&mon")
    return 0 <= h < w and c.count("gb_item_home_apply(true") == 1 and c.count("gb_paste_write(&mon") == 1


def swap_order(t):
    r = body(t, BD)
    b = t[r[0]:r[1]]
    i = b.index("  if (home && !gb_item_home_apply(true")
    j = b.index("  bool item_stayed = false, maybe_on_card = false;")
    k = b.index("  if (home && !wok && !maybe_on_card")
    home_blk, write_blk = b[i:j], b[j:k]
    return t[:r[0]] + b[:i] + write_blk + home_blk + b[k:] + t[r[1]:]


pin("home write precedes gb_paste_write inside gb_bank_down_g3", g12, home_before_write, swap_order)


def revert_only_unwritten(t):
    b = blank(fbody(t, BD) or "")
    m = re.findall(r"if \(home && !wok && !maybe_on_card && !gb_item_home_apply\(false,", b)
    return len(m) == 1 and b.count("gb_item_home_apply(false") == 1


pin("the home revert runs only on `!wok && !maybe_on_card`", g12, revert_only_unwritten,
    lambda t: t.replace("home && !wok && !maybe_on_card &&", "home && !wok && maybe_on_card &&", 1))


def fullbadid_rolls_back(t):
    b = fbody(t, PW)
    if b is None:
        return False
    c = blank(b)
    m = re.search(r"if \(bst != GBB_OK\) \{(.*?)\n    \}\n    item_given = true;", c, re.S)
    if not m:
        return False
    blk = m.group(1)
    return ("gb_rollback();" in blk and "gb_paste_sidecar_undo(path);" in blk and "return false;" in blk
            and "*item_stayed = true" not in c)


pin("a GB bag/PC FULL or BADID at commit rolls the whole transfer back", g12, fullbadid_rolls_back,
    lambda t: t.replace("    if (bst != GBB_OK) {\n      /* P471 B2-2 (F4 step 4)",
                        "    if (bst != GBB_OK && bst != GBB_ERR_FULL && bst != GBB_ERR_BADID) {\n      /* P471 B2-2 (F4 step 4)", 1))


def req_validated(t):
    rq = blank(fbody(t, "static bool item_req_ok(const ItemHomeReq* r, uint16_t item)") or "")
    one = blank(fbody(t, "static bool item_dest_is_one(uint8_t dest)") or "")
    pk = blank(fbody(t, PICK) or "")
    return ("r->item == 0" in rq and "item_dest_is_one(r->dest)" in rq and "dest != 0" in one
            and "(dest & (uint8_t)(dest - 1u)) == 0" in one 
            and "!item_req_ok(rq, item)" in pk)


pin("the give request and every parsed parcel entry are validated (item != 0, one dest bit)", g12, req_validated,
    lambda t: t.replace("  if (!item_dest_is_one(r->dest)) return false;\n", "", 1))
def entries_validated(t):   # P471 H1: pcl_read (pdna_parcel.c) runs the pure ip_entry_ok on every parsed entry
    rd_ = blank(fbody(t, "int __attribute__((noinline)) pcl_read(ItemParcel* p, bool* bad)") or "")
    return "ip_entry_ok(&e)" in rd_


pin("the parsed parcel is validated entry by entry", pcl, entries_validated,
    lambda t: t.replace("if (!ip_entry_ok(&e)) ok = false;", "", 1))


def item_return_row(t):
    b = blank(fbody(t, "static int xfermerge_build_rows(const XrMergeReport* rep") or "")
    return len(re.findall(r"if \(rep->item_taken_off && n < XFERMERGE_MAX_ROWS\)", b)) == 2 \
        and t.count("PDNA_P471_ITEM_RETURN") == 2


pin("the ITEM_RETURN row exists in both merge directions", main, item_return_row,
    lambda t: t.replace("xfermerge_setrow(rows[n].text, sizeof rows[n].text, PDNA_P471_ITEM_RETURN);", "", 1))
pin("the merge report carries item_taken_off", xrc,
    lambda t: "x->item_taken_off = g->item_taken_off;" in t and "bool item_taken_off;" in xrh,
    lambda t: t.replace("x->item_taken_off = g->item_taken_off;", "", 1))

# ---- P471 BFIX-A F8: pins for the eight survivors of the as-built review (M8-M10, M12-M14; M15 = h-sites F4, M16 = host_parcel_fs) ----
SWAP = "bool pdna_bank_swap_cell(int box, int slot, const uint8_t expect80[80], const uint8_t new80[80])"


def mut_after(t, marker, a, b):
    """Replace the first `a` AFTER `marker` (so the mutant lands in the pinned function, not an earlier twin)."""
    at = t.find(marker)
    return t if at < 0 else t[:at] + t[at:].replace(a, b, 1)


def first_stmt_gate(t, marker, gate):
    b = fbody(t, marker)
    if b is None:
        return False
    c = blank(b)
    return c.lstrip("{ \n\t").startswith(gate)


pin("M9: pdna_bank_swap_cell opens with the app_can_edit gate", bank,
    lambda t: first_stmt_gate(t, SWAP, "if (!app_can_edit()) return false;"),
    lambda t: mut_after(t, SWAP, "  if (!app_can_edit()) return false;\n", ""))
pin("M10: gb_bank_down_g3 opens with the app_can_edit gate", g12,
    lambda t: first_stmt_gate(t, BD, "if (!app_can_edit() || !g_ed)"),
    lambda t: mut_after(t, BD, "if (!app_can_edit() || !g_ed)", "if (!g_ed)"))
pin("M8: hand_give opens with the app_can_edit gate", boxc,
    lambda t: first_stmt_gate(t, "static bool __attribute__((noinline)) hand_give(BoxSource* src, uint8_t* recs, int box, int cur)", "if (!app_can_edit() ||"),
    lambda t: mut_after(t, "hand_give(BoxSource* src, uint8_t* recs, int box, int cur) {", "  if (!app_can_edit() || !give_cell_ok(src, recs, box, cur, false, s_hand_item) ||", "  if (!give_cell_ok(src, recs, box, cur, false, s_hand_item) ||"))


def swap_cas(t):
    b = blank(fbody(t, SWAP) or "")
    i, j, k = b.find("memcmp(p, expect80, REC_BYTES) != 0"), b.find("memcpy(p, new80, REC_BYTES)"), b.find("box_save_ex(true)")
    return 0 < i < j < k and "return false" in b[i:j]


pin("M12: swap_cell compares the cell to expect80 before it writes", bank, swap_cas,
    lambda t: t.replace("if (memcmp(p, expect80, REC_BYTES) != 0) return false;", "", 1))


def swap_revert(t):
    b = blank(fbody(t, SWAP) or "")
    m = re.search(r"if \(!box_save_ex\(true\)\) \{\s*memcpy\(p, expect80, REC_BYTES\);\s*return false;\s*\}", b)
    return m is not None


pin("M13: a failed swap_cell save puts the old cell back", bank, swap_revert,
    lambda t: t.replace("    memcpy(p, expect80, REC_BYTES);\n    return false;\n  }\n  return true;", "    return false;\n  }\n  return true;", 1))


def never_on_gb_real(t):
    c = blank(t)
    return "const bool never_on_gb = have_orig && orig.heldItem != 0 && item_g3_to_g2(orig.heldItem) == 0;" in t \
        and "if (!never_on_gb) {" in c and "(never_on_gb || held == 0)) rep->gb_item_lost = true;" in t


pin("M14: never_on_gb is computed from the original (not forced false)", gbsc, never_on_gb_real,
    lambda t: t.replace("const bool never_on_gb = have_orig && orig.heldItem != 0 && item_g3_to_g2(orig.heldItem) == 0;", "const bool never_on_gb = false;", 1))


def f1_refusals(t):
    return t.count("rep.gb_item_lost") + t.count("rep->gb_item_lost") >= 1 and "PDNA_P471_ITEM_TAKEOFF_L1" in t


pin("F1: the restore-up probe refuses on gb_item_lost", g12, lambda t: "if (rep.gb_item_lost) {" in t and "PDNA_P471_ITEM_TAKEOFF_L1" in t and "return -2;" in t[t.find("if (rep.gb_item_lost) {"):t.find("if (rep.gb_item_lost) {") + 400],
    lambda t: t.replace("if (rep.gb_item_lost) {", "if (false) {", 1))
pin("F1: the paste-up lookup refuses on gb_item_lost", main, lambda t: "if (rep->gb_item_lost) {" in t and "PDNA_P471_ITEM_TAKEOFF_L1" in t,
    lambda t: t.replace("if (rep->gb_item_lost) {", "if (false) {", 1))

if fails:
    print("host_p471b_sites_test: %d FAILED" % len(fails))
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_p471b_sites_test: all pins green and red on their mutants")
