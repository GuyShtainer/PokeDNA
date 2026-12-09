#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p471g_sites_test.py -- P471 G2-2 (5080, 5070): Decor from the Bag, PC items on the no-ROM Bag tab.

pdna_main.c / pdna_bag.c need tonc and do not compile on the host, so this is a text-level structural check
(comment-stripped function bodies), like host_p471a_sites_test.py. Pure stdlib. A self-mutation harness at the bottom
proves each pin still has teeth on every run.

Pins:
  1. bag_entry reaches decor_screen only under dc_cat_count(g_game) > 0 (RSE), and the Decor path ends in app_hold_sb1.
  2. data_editor_tab's tab-1 pocket cycle is POCKET_COUNT + 1 views (the PC view), bg_pc_edit handles the PC view and
     refuses key items with PDNA_P471_PCITEMS_KEY, and "none" on an empty slot returns false.
  3. pc_edit (ROM-art Bag) returns false on empty + none and starts a qty over 999 at 999.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))
from host_p471a_sites_test import strip_comments, body  # noqa: E402


def read(name):
    with open(os.path.join(ROOT, "source", name), encoding="utf-8", errors="replace") as fh:
        return strip_comments(fh.read())


def check_all(main, bag):
    bad = []

    def need(cond, msg):
        if not cond:
            bad.append(msg)

    be = body(main, "bag_entry")
    d = be.find("decor_screen(")
    g = re.search(r"if\s*\(\s*dc_cat_count\(\s*g_game\s*\)\s*>\s*0\s*\)\s*\{", be)
    need(d >= 0, "bag_entry never calls decor_screen")
    need(g is not None, "bag_entry has no dc_cat_count(g_game) > 0 guard")
    need(d >= 0 and g is not None and g.end() < d, "decor_screen is not reached under the dc_cat_count guard")
    need(re.search(r"decor_screen\([^;]*\)\s*\)\s*return\s+app_hold_sb1\(\s*\"Decor\"\s*\)", be) is not None,
         "the Decor path does not end in app_hold_sb1(\"Decor\")")
    need("PDNA_P471_DECOR_NAV" in body(main, "bag_choice"), "the popup lacks the Decor row")

    de = body(main, "data_editor_tab")
    need(re.search(r"pocket\s*=\s*\(pocket\s*\+\s*1\)\s*%\s*\(POCKET_COUNT\s*\+\s*1\)", de) is not None,
         "the tab-1 pocket cycle does not include the PC view (POCKET_COUNT + 1)")
    need(re.search(r"pocket\s*==\s*POCKET_COUNT\)\s*\{[^}]*bg_pc_edit\(sel\)", de) is not None,
         "the PC view does not edit through bg_pc_edit")
    pe = body(main, "bg_pc_edit")
    need("PDNA_P471_PCITEMS_KEY" in pe and "POCKET_KEY" in pe, "bg_pc_edit does not refuse key items")
    need(re.search(r"id\s*==\s*0\)\s*return\s+pk_pc_item\([^;]*\)\s*\?\s*pk_pc_set\([^;]*\)\s*:\s*false", pe) is not None,
         "bg_pc_edit: none on an empty slot does not return false")
    need("cq > PK_PC_MAX_QTY ? PK_PC_MAX_QTY" in pe, "bg_pc_edit: a qty over 999 does not start at 999")

    pc = body(bag, "pc_edit")
    need(re.search(r"id\s*==\s*0\)\s*return\s+pk_pc_item\([^;]*\)\s*\?\s*pk_pc_set\([^;]*\)\s*:\s*false", pc) is not None,
         "pc_edit: none on an empty slot does not return false")
    need("cq > PK_PC_MAX_QTY ? PK_PC_MAX_QTY" in pc, "pc_edit: a qty over 999 does not start at 999")
    return bad


def main():
    mn, bag = read("pdna_main.c"), read("pdna_bag.c")
    bad = check_all(mn, bag)
    mutants = [
        ("drop the RSE guard",
         lambda m, b: (m.replace("if (dc_cat_count(g_game) > 0) {", "if (1) {", 1), b)),
        ("drop the PC view from the cycle",
         lambda m, b: (m.replace("% (POCKET_COUNT + 1); sel = top = 0;", "% POCKET_COUNT; sel = top = 0;"), b)),   # all cycle lines (P472-G3BAG added the L/LEFT one)
        ("Decor path loses the save hold",
         lambda m, b: (m.replace('return app_hold_sb1("Decor");', "return true;", 1), b)),
        ("pc_edit saves a none on an empty slot",
         lambda m, b: (m, b.replace("return pk_pc_item(sb1, game, sel) ? pk_pc_set(sb1, game, sel, 0, 0) : false;",
                                    "return pk_pc_set(sb1, game, sel, 0, 0);", 1))),
        ("pc_edit starts >999 at 1",
         lambda m, b: (m, b.replace("cq == 0 ? 1 : (cq > PK_PC_MAX_QTY ? PK_PC_MAX_QTY : cq)", "(cq >= 1 && cq <= PK_PC_MAX_QTY) ? cq : 1", 1))),
    ]
    for name, fn in mutants:
        mm, mb = fn(mn, bag)
        if (mm, mb) == (mn, bag):
            bad.append("mutant did not apply: " + name)
        elif not check_all(mm, mb):
            bad.append("mutant SURVIVED: " + name)
        else:
            print("mutant RED (good): " + name)
    if bad:
        for b in bad:
            print("FAIL: " + b)
        return 1
    print("host_p471g_sites_test: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
