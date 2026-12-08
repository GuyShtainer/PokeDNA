#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p471a_sites_test.py -- P471 A (2880): every placement site tests "writable" (all 80 bytes zero), never
"species == 0", and a Bad Egg / damaged slot is refused before any destination write.

pdna_box.c / pdna_main.c / pdna_gen12.c need tonc and do not compile on the host, so this is a text-level
structural check (comment-stripped function bodies, line-order checks), like host_escape_gate_sites_test.py.
Pure stdlib. The self-mutation harness at the bottom proves the checks still have teeth on every run.

Checks:
  1. Each placement site calls g3_cell_writable: box_occupancy, drop_held (`occupied`), the homeless cancel
     loop in pdna_box(), box_free_slot (pdna_main.c), gen12's bank_down_convert_gen3 16(h) (`dstrec`).
  2. No species-only emptiness test remains at a placement site: box_occupancy has no `g_box[s].species`, the drop's
     `occupied` has no `g_box[cur].species`, the homeless loop has no `!g_box[s].species`, gen12 has no
     `dstrec[0] | dstrec[1]`.
  3. drop_held calls box_refuse_protected( BEFORE its first 80-byte memcpy (so before the swap, the GEN3 arm
     dispatch and the Bank arms); the CM_MOVE pick and the tap-grab refuse a protected cell before start_carry.
  4. release-all, select and item-give skip every protected cell via box_rec_protected / box_cell_protected,
     including a Bad Egg with a non-zero garbage species: it is deleted only from its own menu.
  5. app_mon_menu classifies with g3_cell_class and whitelists RELEASE/CANCEL for a protected cell; app_release
     asks the Bad Egg / damaged-slot question.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(name):
    with open(os.path.join(ROOT, "source", name), encoding="utf-8", errors="replace") as fh:
        return fh.read()


def strip_comments(text):
    """Blank /* */ and // comments and string-free line comments, keeping every newline (line numbers survive)."""
    out = []
    i, n = 0, len(text)
    while i < n:
        two = text[i:i + 2]
        if two == "/*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif two == "//":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif text[i] == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def body(text, name):
    """Return the brace-matched body text of the first definition `name(...) {` (never a prototype)."""
    for m in re.finditer(r"\b" + re.escape(name) + r"\s*\(", text):
        j = m.end()
        depth = 1
        while j < len(text) and depth:
            depth += {"(": 1, ")": -1}.get(text[j], 0)
            j += 1
        k = j
        while k < len(text) and text[k] in " \t\r\n":
            k += 1
        if k < len(text) and text[k] == "{":
            depth, e = 0, k
            while e < len(text):
                depth += {"{": 1, "}": -1}.get(text[e], 0)
                e += 1
                if depth == 0:
                    return text[k:e]
    raise AssertionError("function not found: " + name)


def check_all(box, main, gen12):
    """Return a list of failure strings for the given (comment-stripped) sources."""
    bad = []

    def need(cond, msg):
        if not cond:
            bad.append(msg)

    occ = body(box, "box_occupancy")
    need("g3_cell_writable(" in occ, "box_occupancy does not call g3_cell_writable")
    need(not re.search(r"g_box\[\s*s\s*\]\s*\.species", occ), "box_occupancy still tests g_box[s].species")

    dh = body(box, "drop_held")
    m = re.search(r"bool\s+occupied\s*=([^;]*);", dh)
    need(m is not None and "g3_cell_writable(" in m.group(1), "drop_held `occupied` does not use g3_cell_writable")
    need(m is not None and "g_box[cur].species" not in m.group(1), "drop_held `occupied` still tests g_box[cur].species")
    first_memcpy = re.search(r"memcpy\(\s*recs\s*\+", dh)
    ref = dh.find("box_refuse_protected(")
    need(ref >= 0, "drop_held never calls box_refuse_protected")
    need(ref >= 0 and first_memcpy is not None and ref < first_memcpy.start(),
         "box_refuse_protected( must precede drop_held's first destination memcpy (the swap and every arm)")
    need(ref >= 0 and ref < dh.find("bank_down_dispatch("), "the refusal must precede the GEN3/Bank dispatch arm")

    pb = body(box, "pdna_box")
    hl = re.search(r"int\s+fs\s*=\s*-1;([^\n]*)", pb)
    need(hl is not None and "g3_cell_writable(" in hl.group(1), "homeless cancel loop does not use g3_cell_writable")
    need(hl is not None and "!g_box[s].species" not in hl.group(1), "homeless cancel loop still tests !g_box[s].species")
    cm = re.search(r"s_cur_mode\s*==\s*CM_MOVE\s*&&\s*g_box\[gcur\]\.species\s*&&\s*box_cell_protected\(gcur\)", box)
    need(cm is not None, "the CM_MOVE pick does not refuse a protected cell")
    bs = body(box, "begin_select")
    need(re.search(r"box_cell_protected\(anchor\)", bs) is not None and
         bs.find("box_cell_protected(anchor)") < bs.find("start_carry("), "begin_select tap-grab does not refuse a protected cell first")

    bf = body(main, "box_free_slot")
    need("g3_cell_writable(" in bf, "box_free_slot does not call g3_cell_writable")
    need("pk_decode_mon(" not in bf, "box_free_slot still decodes (species-only emptiness)")

    g12 = re.search(r"bool\s+occ\s*=([^;]*);", gen12)
    need(g12 is not None and "g3_cell_writable(dstrec)" in g12.group(1), "gen12 16(h) does not use g3_cell_writable(dstrec)")
    need("dstrec[0] | dstrec[1]" not in gen12, "gen12 still has the species-only `dstrec[0] | dstrec[1]` test")

    # release-all, select and item-give skip every protected cell (a Bad Egg is deleted only when the user chooses it)
    need(re.search(r"if\s*\(list\[s\]\.species\s*&&\s*!box_rec_protected\(recs[^;]*?\)\)\s*total\+\+", box) is not None, "release-all counts a protected cell")
    need(re.search(r"if\s*\(list\[s\]\.species\s*&&\s*!box_rec_protected\(recs[^;]*?\)\)\s*memset\(recs", box) is not None, "release-all clears a protected cell")
    need(re.search(r"g_box\[g3_slot\(r,\s*c\)\]\.species\s*&&\s*!box_cell_protected\(g3_slot\(r,\s*c\)\)\)\s*\{\s*sel\[", box) is not None, "select takes a protected cell")
    ih = body(box, "item_home")
    need(ih.count("box_cell_protected(") >= 2, "item-give can pick a protected cell")
    need(re.search(r"g_box\[cur\]\.species\s*&&\s*!box_cell_protected\(cur\)\)\s*\{\s*uint16_t\s+old\s*=", box) is not None,
         "CM_ITEM give/swap writes a protected cell (needs !box_cell_protected(cur))")
    need(re.search(r"g_box\[cur\]\.heldItem\s*&&\s*!box_cell_protected\(cur\)\)", box) is not None,
         "CM_ITEM take reads a protected cell (needs !box_cell_protected(cur))")
    need(re.search(r"occ\[s\]\s*=\s*\(!box_cell_protected\(s\)\s*&&\s*g_box\[s\]\.species\)", body(box, "begin_select")) is not None,
         "begin_select chunk occ[] lifts a protected cell (needs !box_cell_protected(s) first)")
    need("box_rec_protected" in box and "g3_cell_class(rec)" in body(box, "box_rec_protected"), "box_rec_protected is not the shared g3_cell_class predicate")

    mm = body(main, "app_mon_menu")
    need("g3_cell_class(rec)" in mm, "app_mon_menu does not classify with g3_cell_class")
    need(re.search(r"prot\s*&&\s*act\[sel\]\s*!=\s*A_RELEASE\s*&&\s*act\[sel\]\s*!=\s*A_CANCEL", mm) is not None,
         "app_mon_menu lacks the RELEASE/CANCEL whitelist for a protected cell")
    ar = body(main, "app_release")
    need("PDNA_P471_BAD_DELQ" in ar and "PDNA_P471_DMG_DELQ" in ar, "app_release lacks the Bad Egg / damaged-slot questions")

    # no species-only emptiness test remains at a placement site (whole-file grep of the site shapes)
    need("occ[s] = (g_box[s].species" not in box, "a species-only occ[s] test remains")
    need("occupied = g_box[cur].species" not in box, "a species-only `occupied` test remains")
    return bad


def main():
    box = strip_comments(read("pdna_box.c"))
    mn = strip_comments(read("pdna_main.c"))
    g12 = strip_comments(read("pdna_gen12.c"))
    bad = check_all(box, mn, g12)

    # self-mutation: each mutant must be reported
    mutants = [
        ("release-all sweeps a protected cell",
         lambda b, m, g: (b.replace("if (list[s].species && !box_rec_protected(recs + (uint32_t)s * 80)) memset(", "if (list[s].species) memset(", 1), m, g)),
        ("select takes a protected cell",
         lambda b, m, g: (b.replace(" && !box_cell_protected(g3_slot(r, c))", "", 1), m, g)),
        ("item-give picks a protected cell",
         lambda b, m, g: (b.replace(" && !box_cell_protected(s) && !bc_is_native(", " && !bc_is_native(", 1), m, g)),
        ("box_occupancy reverted to species ||",
         lambda b, m, g: (b.replace("occ[s] = (!g3_cell_writable(recs + (uint32_t)s * 80) ||",
                                    "occ[s] = (g_box[s].species ||", 1), m, g)),
        ("refusal moved after the swap memcpy",
         lambda b, m, g: (b.replace("if (box_refuse_protected(recs, cur)) return recs;", "", 1)
                          .replace("memcpy(s_held, occ, 80);", "memcpy(s_held, occ, 80); if (box_refuse_protected(recs, cur)) return recs;", 1), m, g)),
        ("box_free_slot back to decode-only",
         lambda b, m, g: (b, m.replace("if (g3_cell_writable(pk_box_slot((uint8_t*)pc, box, s))) return s;",
                                       "PkMon mm; if (!pk_decode_mon(pk_box_slot((uint8_t*)pc, box, s), false, &mm)) return s;", 1), g)),
        ("item give drops the protected guard",
         lambda b, m, g: (b.replace("g_box[cur].species && !box_cell_protected(cur)) {", "g_box[cur].species) {", 1), m, g)),
        ("item take drops the protected guard",
         lambda b, m, g: (b.replace("g_box[cur].heldItem && !box_cell_protected(cur)) {", "g_box[cur].heldItem) {", 1), m, g)),
        ("chunk occ drops the protected guard",
         lambda b, m, g: (b.replace("occ[s] = (!box_cell_protected(s) && g_box[s].species)", "occ[s] = (g_box[s].species)", 1), m, g)),
        ("gen12 16(h) reverted",
         lambda b, m, g: (b, m, g.replace("!g3_cell_writable(dstrec) ||", "(dstrec[0] | dstrec[1] | dstrec[2] | dstrec[3]) != 0 ||", 1))),
    ]
    for name, fn in mutants:
        mb, mm_, mg = fn(box, mn, g12)
        if (mb, mm_, mg) == (box, mn, g12):
            bad.append("mutant did not apply: " + name)
        elif not check_all(mb, mm_, mg):
            bad.append("mutant SURVIVED: " + name)
        else:
            print("mutant RED (good): " + name)

    if bad:
        for b in bad:
            print("FAIL: " + b)
        return 1
    print("host_p471a_sites_test: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
