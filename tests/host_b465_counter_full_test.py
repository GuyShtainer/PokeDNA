#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b465_counter_full_test.py -- P470-ENDFIX-B (B465): a Game Boy lift with bank.meta at 0xFFFFFFFF says the Bank counter
is full, not "Could not write to the card".

pdna_bank_next_serial() returns 0 both for a failed meta write (the card) and for the exhausted counter.  The fix keeps that
contract and adds pdna_bank_counter_full(): gb_lift_pack returns XG_LIFT_FULL when it is true (XG_LIFT_CARD otherwise) and
drop_held_up shows PDNA_XFER_LIFT_CTR_L1/L2 for it.  Source-site pins (house style, like host_p460_f3_sites_test.py), each with a
mutant that must go RED; the emulator shot is docs/P470-lanes/endfix-b-shots/b465_*.
"""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "source"
fails = []


def strip_comments(t: str) -> str:
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(t: str, name: str) -> str:
    m = re.search(r"^[^\n;{}]*\b" + re.escape(name) + r"\s*\([^;{]*\)\s*\{", t, re.MULTILINE)
    if not m:
        return ""
    i = m.end()
    depth = 1
    while depth and i < len(t):
        depth += (t[i] == "{") - (t[i] == "}")
        i += 1
    return t[m.start():i]


def rd(n: str) -> str:
    return strip_comments((SRC / n).read_text())


def pin(label, text, ok, mutant):
    if not ok(text):
        fails.append(f"{label}: does not hold on the real source")
        print(f"FAIL {label}: not true on the real source")
        return
    if ok(mutant(text)):
        fails.append(f"{label}: mutant SURVIVED")
        print(f"FAIL {label}: mutant SURVIVED")
        return
    print(f"ok   {label} (mutant RED)")


bank, g12, box = rd("pdna_bank.c"), rd("pdna_gen12.c"), rd("pdna_box.c")
hdr = rd("pdna_box.h")
lp = body(g12, "gb_lift_pack")
dh = body(box, "drop_held_up")
assert lp and dh, "gb_lift_pack / drop_held_up not found"

pin("pdna_bank_counter_full reads the exhausted counter", bank,
    lambda t: "bool pdna_bank_counter_full(void) { return bank_serial_exhausted(g_bank_serial); }" in t,
    lambda t: t.replace("bank_serial_exhausted(g_bank_serial); }", "false; }", 1))
pin("gb_lift_pack: a zero serial with a full counter returns XG_LIFT_FULL, before the card verdict", lp,
    lambda t: 0 <= t.find("if (pdna_bank_counter_full()) return XG_LIFT_FULL;") < t.find("return XG_LIFT_CARD;"),
    lambda t: t.replace("if (pdna_bank_counter_full()) return XG_LIFT_FULL;", "", 1))
pin("drop_held_up: XG_LIFT_FULL shows the counter-full panel, not the card text", dh,
    lambda t: re.search(r"XG_LIFT_FULL\)\s*\{[^}]*PDNA_XFER_LIFT_CTR_L1,\s*PDNA_XFER_LIFT_CTR_L2", t) is not None,
    lambda t: t.replace("PDNA_XFER_LIFT_CTR_L1, PDNA_XFER_LIFT_CTR_L2", "PDNA_XFER_LIFT_CARD_L1, PDNA_XFER_LIFT_CARD_L2", 1))
pin("XG_LIFT_FULL is its own code (not aliased to CARD)", hdr,
    lambda t: re.search(r"#define XG_LIFT_FULL\s+\(-3\)", t) is not None and "XG_LIFT_CARD     (-2)" in t,
    lambda t: t.replace("XG_LIFT_FULL     (-3)", "XG_LIFT_FULL     (-2)", 1))

print(f"{len(fails)} failed")
sys.exit(1 if fails else 0)
