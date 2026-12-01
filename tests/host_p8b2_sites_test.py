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

# --- 4450 pins are appended below ---

if fails:
    print("FAIL host_p8b2_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_p8b2_sites_test: all pins green and every mutant red")
