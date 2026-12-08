#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p471h_sites_test.py -- P471 H2: the item delivery crosses the journal first and drops a parcel entry only after proof.

Text-level structural check (pdna_deliver.c / pdna_box.c / pdna_main.c need tonc). Checks:
  1. put_bag / put_pc: app_journal_cross() precedes app_commit_sb1(); neither touches the parcel (no ip_remove / pcl_*);
     a failed commit restores the one slot and returns false.
  2. ip_remove and pcl_write appear exactly once in pdna_deliver.c (inside drop_entry); deliver_waiting calls drop_entry
     only after `if (!done)` returned, and `done` is set only by put_bag / put_pc / a true pdna_box_item_hand_result.
  3. view_save calls deliver_waiting under app_can_edit(), after pc_box_source and before the first pdna_box.
  4. pdna_box.c hand_give: app_journal_cross() precedes src->commit().
Pure stdlib; the self-mutation harness at the bottom proves each check still has teeth on every run.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from host_p471h1_sites_test import body, read, strip_comments  # noqa: E402


def check_all(dlv, box, main):
    bad = []

    def need(cond, msg):
        if not cond:
            bad.append(msg)

    for fn in ("put_bag", "put_pc"):
        b = body(dlv, fn)
        c, k = b.find("app_journal_cross()"), b.find("app_commit_sb1()")
        need(0 <= c < k, fn + ": app_journal_cross() does not precede app_commit_sb1()")
        need("ip_remove" not in b and "pcl_" not in b, fn + " touches the parcel before delivery is proven")
        need(b.rfind("return false;") > k, fn + " has no failure return after the commit")
    need("pk_bag_set(sb1, sb2, g, pocket, slot, oi, oq)" in body(dlv, "put_bag"), "put_bag does not restore the slot on a failed commit")
    need("pk_pc_set(sb1, g, slot, 0, 0)" in body(dlv, "put_pc"), "put_pc does not undo an append on a failed commit")

    need(dlv.count("ip_remove(") == 1 and dlv.count("pcl_write(") == 1, "ip_remove / pcl_write must each appear once (drop_entry)")
    need("ip_remove(" in body(dlv, "drop_entry") and "pcl_write(" in body(dlv, "drop_entry"), "drop_entry lost ip_remove / pcl_write")
    dw = body(dlv, "deliver_waiting")
    need(dw.count("drop_entry(") == 1, "deliver_waiting must call drop_entry exactly once")
    fail = dw.find("if (!done)")
    need(fail > 0 and dw.find("return;", fail) > fail and dw.find("drop_entry(") > dw.find("return;", fail),
         "drop_entry is not after the `if (!done)` return")
    for tok in ("done = put_bag(", "done = put_pc(", "pdna_box_item_hand_result(&idx)"):
        need(dw.find(tok) > 0 and dw.find(tok) < dw.find("drop_entry("), tok + " does not precede drop_entry")
    need(dw.count("done = true;") == 1 and dw.find("done = true;") > dw.find("pdna_box_item_hand_result("),
         "done = true is set outside the hand-result branch")

    # P471 BFIX-A F4: R/S/E Bag pockets cap at 99 (only Berries and FRLG reach 999); bag_target passes the game
    sc = body(dlv, "slot_cap")
    need("g == PK_FRLG || pocket == POCKET_BERRIES) ? 999 : 99" in sc, "slot_cap: only FRLG / Berries may reach 999, every other pocket is 99")
    need("slot_cap(g, pocket)" in body(dlv, "bag_target"), "bag_target does not pass the game to slot_cap")

    need("if (rrc < 0)" in dw and "PDNA_P471_PCL_READ_L1" in dw and dw.find("PDNA_P471_PCL_READ_L1") < dw.find("pcl_write(") if "pcl_write(" in dw else "PDNA_P471_PCL_READ_L1" in dw,
         "deliver_waiting does not say so when the parcel is unreadable (F2)")

    vs = body(main, "view_save")
    d = vs.find("deliver_waiting(")
    need(d > 0, "view_save does not call deliver_waiting")
    need("if (app_can_edit()) { hb_pause(); deliver_waiting(" in vs, "deliver_waiting is not under app_can_edit() with the load heartbeat paused")
    need("deliver_waiting(&pcs, g_sb1, g_sb2, g_game, g_have_pc); hb_resume(); }" in vs, "the load heartbeat is not resumed after deliver_waiting")
    need(vs.find("BoxSource pcs = pc_box_source();") < d < vs.find("pdna_box(&pcs)"), "deliver_waiting is not between pcs and the first pdna_box")

    hg = body(box, "hand_give")
    c, k = hg.find("app_journal_cross()"), hg.find("src->commit()")
    need(0 <= c < k, "hand_give: app_journal_cross() does not precede src->commit()")
    return bad


def main():
    dlv = strip_comments(read("pdna_deliver.c"))
    box = strip_comments(read("pdna_box.c"))
    main_c = strip_comments(read("pdna_main.c"))
    fails = check_all(dlv, box, main_c)
    for f in fails:
        print("FAIL:", f)
    if fails:
        return 1
    muts = [
        ("remove the entry before the commit", lambda d, b, m: (d.replace("    bool done = false;", "    ip_remove(&p, from); bool done = false;", 1), b, m)),
        ("drop_entry before the done check", lambda d, b, m: (d.replace("    if (!done) {", "    drop_entry(&p, from);\n    if (!done) {", 1)
                                                                .replace("    drop_entry(&p, from);                    /*", "    (void)0;                    /*", 1), b, m)),
        ("drop the app_can_edit gate", lambda d, b, m: (d, b, m.replace("if (app_can_edit()) { hb_pause(); deliver_waiting(", "{ hb_pause(); deliver_waiting(", 1))),
        ("heartbeat not paused (glyph stamps the panel)", lambda d, b, m: (d, b, m.replace("{ hb_pause(); deliver_waiting(", "{ deliver_waiting(", 1))),
        ("deliver after the first box", lambda d, b, m: (d, b, m.replace("deliver_waiting(&pcs", "pdna_box(&pcs); deliver_waiting(&pcs", 1))),
        ("put_bag skips the cross", lambda d, b, m: (d.replace("app_journal_cross();", "", 1), b, m)),
        ("put_pc skips the cross", lambda d, b, m: (d[:d.index("put_pc")] + d[d.index("put_pc"):].replace("app_journal_cross();", "", 1), b, m)),
        ("put_pc crosses after the commit", lambda d, b, m: (d[:d.index("put_pc")] + d[d.index("put_pc"):].replace("app_journal_cross();", "", 1).replace(
            "if (app_commit_sb1()) return true;\n  if (oi == 0)", "if (app_commit_sb1()) { app_journal_cross(); return true; }\n  if (oi == 0)", 1), b, m)),
        ("hand_give: delete the cross", lambda d, b, m: (d, b.replace("app_journal_cross();", "", 1), m)),
        ("hand_give: cross after the commit", lambda d, b, m: (d, b.replace("app_journal_cross();", "", 1).replace(
            "if (src->commit && src->commit()) { s_hand_given", "if (src->commit && src->commit()) { app_journal_cross(); s_hand_given", 1), m)),
        ("F2: unreadable parcel is silent", lambda d, b, m: (d.replace("PDNA_P471_PCL_READ_L1", "PDNA_P471_PCL_FAIL_L1", 1), b, m)),
        ("F4: slot_cap 999 everywhere", lambda d, b, m: (d.replace("(g == PK_FRLG || pocket == POCKET_BERRIES) ? 999 : 99", "999", 1), b, m)),
        ("F4: bag_target ignores the game", lambda d, b, m: (d.replace("slot_cap(g, pocket)", "slot_cap(PK_FRLG, pocket)", 1), b, m)),
        ("put_bag touches the parcel", lambda d, b, m: (d.replace("  if (app_commit_sb1()) return true;\n  pk_bag_set", "  if (app_commit_sb1()) { pcl_write(0, 0); return true; }\n  pk_bag_set", 1), b, m)),
    ]
    for name, fn in muts:
        d, b, m = fn(dlv, box, main_c)
        if (d, b, m) == (dlv, box, main_c):
            print("MUTANT DID NOT APPLY:", name)
            return 1
        if not check_all(d, b, m):
            print("SURVIVED mutant:", name)
            return 1
    print("host_p471h_sites_test: ok (%d mutants killed)" % len(muts))
    return 0


if __name__ == "__main__":
    sys.exit(main())
