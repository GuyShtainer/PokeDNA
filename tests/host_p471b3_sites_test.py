#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p471b3_sites_test.py -- P471 B3 structural pins (pure text, brace-scanned). Each pin is checked on the real
source and on an in-memory MUTANT; a pin that stays green on its mutant is a defect.

Pins: bank_down_g3_run keeps BANK_DOWN_NEEDS_TARGET whole and both callers (drop_held_down_g3, bank_togame_gb) arm give
mode on it; give mode fills g_item_home_req and never calls pdna_box or the drop from inside; the item hand's result
flag is raised only after the verified commit; the B3 flag is on."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []


def rd(n):
    return (ROOT / n).read_text(encoding="utf-8")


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


def fbody(t, marker):
    """Text of the function body whose definition begins at `marker` (brace-scan on the blanked text); '' if absent."""
    b = blank(t)
    at = t.find(marker)
    if at < 0:
        return ""
    o = b.find("{", at)
    depth, i = 0, o
    while i < len(b):
        depth += b[i] == "{"
        depth -= b[i] == "}"
        if depth == 0:
            return t[o:i + 1]
        i += 1
    return ""


def pin(name, text, pred, mutate):
    if not pred(text):
        fails.append("RED on real source: " + name)
    m = mutate(text)
    if m == text:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


box = rd("source/pdna_box.c")
g12 = rd("source/pdna_gen12.c")

RUN = "static BankDownResult __attribute__((noinline))\nbank_down_g3_run(int box, const uint8_t held80[80], int orig_box, int orig_slot) {"
TOGAME = "static bool __attribute__((noinline)) bank_togame_gb(int orig_box, int orig_slot, const uint8_t* cell) {"
DROPG3 = "drop_held_down_g3(BoxSource* src, int box, int cur, uint8_t* recs, bool* done) {"


def run_propagates(t):
    r = blank(fbody(t, RUN))
    return ("bd = gb_bank_down_g3(box, held80);" in r and "if (bd == BANK_DOWN_NEEDS_TARGET) return bd;" in r
            and "== BANK_DOWN_LANDED;" not in r)


pin("bank_down_g3_run keeps the BankDownResult and returns NEEDS_TARGET", box, run_propagates,
    lambda t: t.replace("  if (bd == BANK_DOWN_NEEDS_TARGET) return bd;", "  if (bd == BANK_DOWN_NEEDS_TARGET) return BANK_DOWN_REFUSED;", 1))


def callers_arm(t):
    a = blank(fbody(t, TOGAME))
    b = blank(fbody(t, DROPG3))
    return ("gr == BANK_DOWN_NEEDS_TARGET" in a and "give_arm(GIVE_TOGAME" in a
            and "gr == BANK_DOWN_NEEDS_TARGET" in b and "give_arm(GIVE_DROP" in b)


pin("bank_togame_gb and drop_held_down_g3 both arm give mode on NEEDS_TARGET", box, callers_arm,
    lambda t: t.replace("give_arm(GIVE_TOGAME, held, orig_box, orig_slot)", "false", 1))
pin("drop_held_down_g3 arms give mode on NEEDS_TARGET", box, callers_arm,
    lambda t: t.replace("if (gr == BANK_DOWN_NEEDS_TARGET) {                        /* P471 B3: keep holding",
                        "if (false) {                        /* P471 B3: keep holding", 1))


def no_recursion(t):
    """The callers and give_arm never call pdna_box or the drop; give mode fills the request."""
    parts = [blank(fbody(t, m)) for m in (RUN, TOGAME, DROPG3,
             "static bool __attribute__((noinline)) give_arm(uint8_t mode, const uint8_t rec80[80], int orig_box, int orig_slot) {",
             "static bool __attribute__((noinline)) give_pick(const BoxSource* src, const uint8_t* recs, int box, int cur) {")]
    if not all(parts):
        return False
    bad = re.compile(r"\b(pdna_box|drop_held|drop_held_up|drop_held_down_g3)\s*\(")
    if any(bad.search(p) for p in parts[:2] + parts[3:]):
        return False
    if bad.search(parts[2].replace("drop_held_down_g3(BoxSource", "")):
        return False
    pick = parts[4]
    return ("g_item_home_req.dest = ITEMDST_BANKMON;" in pick and "g_item_home_req.kind = 1;" in pick
            and "item_give_target_ok" in blank(fbody(t, "static bool give_cell_ok(")))


pin("give mode fills g_item_home_req and never calls pdna_box or the drop from inside", box, no_recursion,
    lambda t: t.replace("  const BankDownResult gr = bank_down_g3_run(dbox, held, orig_box, orig_slot);",
                        "  const BankDownResult gr = bank_down_g3_run(dbox, held, orig_box, orig_slot); (void)pdna_box(0);", 1))
pin("give_pick fills the Bank Pokemon request", box, no_recursion,
    lambda t: t.replace("g_item_home_req.dest = ITEMDST_BANKMON;", "", 1))


def hand_after_commit(t):
    h = blank(fbody(t, "static bool __attribute__((noinline)) hand_give(BoxSource* src, uint8_t* recs, int box, int cur) {"))
    set_at = h.find("s_hand_given = true;")
    com_at = h.find("src->commit()")
    return set_at > 0 and com_at > 0 and set_at > com_at and "if (src->commit && src->commit()) { s_hand_given = true;" in h \
        and t.count("s_hand_given = true;") == 1


pin("the hand result is set only after the verified commit", box, hand_after_commit,
    lambda t: t.replace("  box_decode(src, recs, box);\n  src->mark_dirty();\n  if (src->commit && src->commit()) { s_hand_given = true; return true; }",
                        "  s_hand_given = true;\n  box_decode(src, recs, box);\n  src->mark_dirty();\n  if (src->commit && src->commit()) { return true; }", 1))


def flag_on(t):
    return "static const bool k_itemhome_b3_bank_give_ready = true;" in t


pin("the B3 flag is on (the Bank Pokemon row is live)", g12, flag_on,
    lambda t: t.replace("k_itemhome_b3_bank_give_ready = true;", "k_itemhome_b3_bank_give_ready = false;", 1))

if fails:
    print("host_p471b3_sites_test: %d FAILED" % len(fails))
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_p471b3_sites_test: all pins green and red on their mutants")
