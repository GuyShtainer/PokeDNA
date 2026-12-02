#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p460_f3_sites_test.py -- lane p460-f3 structural pins (pure text, no build).

Each pin is checked on the real source and then against an in-memory MUTANT of the same text;
a pin that stays green on its mutant is reported as a defect.
  4310: drop_held_up refuses a stale-serial cell AFTER the resync block and BEFORE the clash check, returns recs.
  4340: gb_bank_down_gen3's !copy ledger write is bracketed: busy panel + suspend before, resume after.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []


def rd(n):
    return (ROOT / "source" / n).read_text(encoding="utf-8")


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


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
        fails.append("mutant is a no-op (pin cannot be proved): " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


def before(t, a, b):
    ia, ib = t.find(a), t.find(b)
    return ia >= 0 and ib >= 0 and ia < ib


box = strip_comments(rd("pdna_box.c"))
dh = body(box, "drop_held_up")
assert dh, "drop_held_up not found"
REF = "if (!bank_up_serial_ok(packed, stored_max)) {"


def ref_block(t):
    i = t.find(REF)
    if i < 0:
        return ""
    j = t.find("return ", i)
    return t[i:j + 12] if j > 0 else ""


pin("4310 refusal sits after the resync call and before `if (repacked)`",
    dh,
    lambda t: before(t, "pdna_bank_serial_resync(stored_max)", REF) and before(t, REF, "if (repacked)"),
    lambda t: t.replace(REF, "/*X*/", 1).replace("if (collided) {", REF + " return recs; }\n    if (collided) {", 1))
def hoist(t):
    s = t.index(REF); e = t.index("}\n", t.index("return recs;", s)) + 2
    u = t.index("if (unpacked) {")
    return t[:u] + t[s:e] + "    " + t[u:s] + t[e:]


pin("4310 refusal sits after the repack (a rolled-back counter is repaired, not refused)",
    dh,
    lambda t: before(t, "repacked = true;", REF),
    hoist)
pin("4310 refusal sits before `if (collided)` (not moved below the clash check)",
    dh,
    lambda t: before(t, REF, "if (collided) {"),
    lambda t: t.replace(REF, "/*X*/", 1).replace("if (pdna_bank_serial_trusted()) s_up_scan_done", REF + " return recs; }\n    if (pdna_bank_serial_trusted()) s_up_scan_done", 1))
pin("4310 refusal returns recs (still holding), resumes the sprites, flushes the log",
    dh,
    lambda t: (lambda b: "boxoam_resume();" in b and "app_log_flush();" in b and b.endswith("return recs;"))(ref_block(t)),
    lambda t: t.replace(ref_block(t), ref_block(t).replace("return recs;", "return NULL;")))
REPAGE = "recs = src->records(box);"
CLASH = "if (collided) {"


def clash_block(t):
    i = t.find(CLASH, t.find(REF))
    j = t.find("return recs;", i)
    return t[i:j + 12] if i >= 0 and j > 0 else ""


pin("4310 refusal re-pages the Bank buffer before `return recs;` (review D2)",
    dh,
    lambda t: ref_block(t).rstrip().endswith(REPAGE + "\n      return recs;") or re.search(re.escape(REPAGE) + r"[^\n]*\n\s*return recs;$", ref_block(t)) is not None,
    lambda t: t.replace(ref_block(t), ref_block(t).replace(REPAGE, "", 1), 1))
pin("clash refusal re-pages the Bank buffer before `return recs;` (review D2)",
    dh,
    lambda t: re.search(re.escape(REPAGE) + r"[^\n]*\n\s*return recs;$", clash_block(t)) is not None,
    lambda t: t.replace(clash_block(t), clash_block(t).replace(REPAGE, "", 1), 1))
pin("4310 refusal deleted",
    dh,
    lambda t: REF in t,
    lambda t: t.replace(REF, "if (0) {", 1))
pin("4310 refusal names the card for the non-packing legs and the packing text for resync-ok + unpack-failed",
    dh,
    lambda t: "resynced && !unpacked" in ref_block(t) and "PDNA_XFER_LIFT_CARD_L1" in ref_block(t) and "PDNA_XFER_LIFT_REFUSED_L1" in ref_block(t),
    lambda t: t.replace("resynced && !unpacked", "0", 1))

# P8 B459: the counter saturates; a full counter is refused and blamed on the counter, not the card.
bank = strip_comments(rd("pdna_bank.c"))
pin("B459 resync computes the next serial with the saturating helper",
    bank,
    lambda t: "bank_serial_after(stored_max)" in body(t, "pdna_bank_serial_resync") and "stored_max + 1" not in body(t, "pdna_bank_serial_resync"),
    lambda t: t.replace("bank_serial_after(stored_max)", "stored_max + 1", 1))
pin("B459 next_serial refuses (0) on an exhausted counter before it writes",
    bank,
    lambda t: 0 <= body(t, "pdna_bank_next_serial").find("if (bank_serial_exhausted(g_bank_serial)) return 0;") < body(t, "pdna_bank_next_serial").find("meta_save()"),
    lambda t: t.replace("if (bank_serial_exhausted(g_bank_serial)) return 0;", "", 1))
pin("B459 the refusal panel names the counter FIRST when stored_max is exhausted",
    dh,
    lambda t: "if (bank_serial_exhausted(stored_max)) msg_wait(PDNA_XFER_LIFT_REFUSED_TITLE, UI_WARN, PDNA_XFER_LIFT_CTR_L1, PDNA_XFER_LIFT_CTR_L2);" in ref_block(t)
    and before(ref_block(t), "bank_serial_exhausted(stored_max)", "resynced && !unpacked"),
    lambda t: t.replace(ref_block(t), ref_block(t).replace("PDNA_XFER_LIFT_CTR_L1", "PDNA_XFER_LIFT_CARD_L1", 1), 1))   # B465: the ref block, not the first CTR_L1 in the function
pin("B459 the counter panel is not shadowed by the card text",
    dh,
    lambda t: before(ref_block(t), "bank_serial_exhausted(stored_max)", "PDNA_XFER_LIFT_CARD_L1"),
    lambda t: t.replace("if (bank_serial_exhausted(stored_max)) msg_wait", "if (0) msg_wait", 1))

g12 = strip_comments(rd("pdna_gen12.c"))
g3 = body(g12, "gb_bank_down_gen3")
assert g3, "gb_bank_down_gen3 not found"
CALL = "xfer_down_write(xr_key_g3(out80)"
pin("4340 busy panel + suspend before, resume after xfer_down_write",
    g3,
    lambda t: re.search(r"s_busy\(PDNA_GBEDIT_BUSY_WRITING\);\s*boxoam_suspend\(\);\s*int idx = xfer_down_write\(xr_key_g3\(out80\)[^;]*;\s*boxoam_resume\(\);\s*if \(idx < 0\) return BANK_DOWN_REFUSED;", t) is not None,
    lambda t: t.replace("boxoam_suspend();\n    int idx", "int idx", 1))
pin("4340 mutant: resume moved before the write",
    g3,
    lambda t: before(t, CALL, "boxoam_resume();\n    if (idx < 0)"),
    lambda t: t.replace("boxoam_resume();\n    if (idx < 0)", "if (idx < 0)", 1))

if fails:
    print("host_p460_f3_sites_test: FAILED")
    for f in fails:
        print("  - " + f)
    sys.exit(1)
print("host_p460_f3_sites_test: all pins green and every mutant red")
