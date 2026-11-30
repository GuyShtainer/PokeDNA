#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_pickex_contract_test.py -- source pins for the three pick_rows_ex contract fixes of P450 S4 (review
MINOR-6/7/8), which never had a test that could go red:

  M6  a START exit key takes START from sort: `sortable` must carry `!(exitk & KEY_START)`.
  M7  key_out is "set on every return": pick_rows_ex writes *key_out = 0 BEFORE its early `return -1`.
  M8  top is clamped to [0, max(0, m - vis)]: `if (top > m - vis) top = m - vis;` sits before `if (top < 0) top = 0;`.
Each pin carries a self-mutation that must turn it red.

    python3 tests/host_pickex_contract_test.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PICK = ROOT / "source" / "pdna_pick.c"


def strip(t):
    t = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", "", m.group(0)), t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(t, name):
    m = re.search(r"\n(?:static\s+)?int\s+" + name + r"\([^{;]*\)\s*\{", t)
    if not m:
        return ""
    i = t.index("{", m.start())
    d = 0
    for j in range(i, len(t)):
        d += t[j] == "{"
        d -= t[j] == "}"
        if d == 0:
            return t[i:j + 1]
    return ""


def checks(src):
    s = strip(src)
    out = []
    rows = body(s, "pick_rows")
    ex = body(s, "pick_rows_ex")
    if not rows or not ex:
        return ["pick_rows / pick_rows_ex not found"]
    m = re.search(r"bool\s+sortable\s*=([^;]*);", rows)
    if not m or "!(exitk & KEY_START)" not in m.group(1):
        out.append("M6: `sortable` must exclude a START exit key (!(exitk & KEY_START))")
    ko = re.search(r"\*ex->key_out\s*=\s*0", ex)
    rt = ex.find("return -1")
    if not ko or rt < 0 or ko.start() > rt:
        out.append("M7: pick_rows_ex must write *ex->key_out = 0 before its early return -1")
    hi = rows.find("if (top > m - vis) top = m - vis;")
    lo = rows.find("if (top < 0) top = 0;")
    if hi < 0 or lo < 0 or hi > lo:
        out.append("M8: pick_rows must clamp top to m - vis before the `top < 0` floor")
    return out


MUTATIONS = [
    ("M6", lambda t: t.replace(" && !(exitk & KEY_START);", ";", 1)),
    ("M7", lambda t: t.replace("  if (ex && ex->key_out) *ex->key_out = 0;", "", 1)),
    ("M8", lambda t: t.replace("    if (top > m - vis) top = m - vis;", "", 1)),
]


def main():
    src = PICK.read_text()
    errs = checks(src)
    for e in errs:
        print("FAIL:", e)
    bad = 0
    if errs:                                    # a real regression: the pins above are the message, not a broken selftest
        print("host_pickex_contract_test: FAIL (a pin is red on the real source; selftest skipped)")
        return 1
    for tag, fn in MUTATIONS:
        mut = fn(src)
        if mut == src:
            print(f"SELFTEST BROKEN: {tag} mutation did not change the source")
            bad += 1
        elif not any(e.startswith(tag) for e in checks(mut)):
            print(f"SELFTEST FAIL: {tag} mutation stayed green")
            bad += 1
    print(f"host_pickex_contract_test: {'FAIL' if errs or bad else 'PASS'}")
    return 1 if errs or bad else 0


if __name__ == "__main__":
    sys.exit(main())
