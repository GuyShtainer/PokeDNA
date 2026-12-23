#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p471bfixb_sites_test.py -- P471 BFIX-B: text-level pins for the fix round (source needs tonc; nothing compiles on the host).

  F3  the parcel file image and the map's NPC line share ONE EWRAM scratch (pdna_scratch.c/.h); the two never overlap
      because neither module can call the other (no pcl_*/parcel include in pdna_map.c, no map call in pdna_parcel.c), both
      fill the buffer and finish with it inside one call, and the scratch is >= IP_FILE_MAX + 1 (static-asserted).
  F7  every give/hand static in pdna_box.c is EWRAM_BSS and zero-initialised (no `= -1`, no IWRAM static).
  F5  hand_give suspends the box OAM before the verified commit and resumes on BOTH exits.
  F6  the PC hand mode draws the same PDNA_P471_GIVE_TITLE banner as the Bank give mode (one string).
  L-b the item-PC / no-ROM Bag row prints the name in 16 columns and the quantity right-aligned at one x (B567-F3 f3-5).
Pure stdlib; the self-mutation harness at the bottom proves every pin still has teeth.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(name):
    with open(os.path.join(ROOT, "source", name), encoding="utf-8", errors="replace") as fh:
        return fh.read()


def strip_comments(text):
    out, i, n = [], 0, len(text)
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
    """Brace-scan the first definition `name(...) {` (tolerates __attribute__ before the name)."""
    for m in re.finditer(r"\b" + re.escape(name) + r"\s*\(", text):
        j, depth = m.end(), 1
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



GIVE_STATICS = ("s_give", "s_give_go", "s_give_item", "s_give_obox", "s_give_oslot", "s_give_tbox", "s_give_tcur",
                "s_hand_armed", "s_hand_active", "s_hand_given", "s_hand_item", "s_hand_parcel")


def check_all(box, parcel, mapc, scratch_c, scratch_h, main_c):
    bad = []

    def need(cond, msg):
        if not cond:
            bad.append(msg)

    # F3
    need(re.search(r"uint8_t\s+EWRAM_BSS\s+__attribute__\(\(aligned\(4\)\)\)\s+g_pdna_scratch\s*\[\s*PDNA_SCRATCH_SZ\s*\]", scratch_c)
         is not None, "pdna_scratch.c: g_pdna_scratch is not an EWRAM_BSS aligned(4) PDNA_SCRATCH_SZ array")
    m = re.search(r"#define\s+PDNA_SCRATCH_SZ\s+(\d+)", scratch_h)
    need(m is not None and int(m.group(1)) >= 512, "pdna_scratch.h: PDNA_SCRATCH_SZ < 512 (the map line needs 512)")
    need(re.search(r"_Static_assert\(\s*sizeof\s+g_pdna_scratch\s*>=\s*IP_FILE_MAX\s*\+\s*1", parcel) is not None,
         "pdna_parcel.c: no static assert that the scratch holds IP_FILE_MAX + 1")
    need(not re.search(r"\bs_pcl_buf\b|static\s+uint8_t[^;]*\[\s*IP_FILE_MAX", parcel), "pdna_parcel.c has its own file buffer again")
    need("text[512]" not in mapc and "g_pdna_scratch" in mapc, "pdna_map.c: the NPC line is not on the shared scratch")
    need(not re.search(r"\bpcl_\w+|pdna_parcel\.h|pdna_deliver", mapc), "pdna_map.c reaches the parcel module (the scratch could overlap)")
    need(not re.search(r"show_npc_dialog|map_text_page|pdna_map\.h", parcel), "pdna_parcel.c reaches the map (the scratch could overlap)")
    need(len(re.findall(r"\bg_pdna_scratch\b", mapc)) == 1, "pdna_map.c: a second user of the scratch")
    # F7
    for n in GIVE_STATICS:
        decl = re.search(r"^static[^;(\n]*\b" + n + r"\b[^;(\n]*;", box, re.M)
        need(decl is not None and "EWRAM_BSS" in decl.group(0) and "=" not in decl.group(0),
             "pdna_box.c: %s is not a zero-initialised EWRAM_BSS static" % n)
    # F5
    hg = body(box, "hand_give")
    i_s, i_c = hg.find("boxoam_suspend()"), hg.find("src->commit()")
    need(0 <= i_s < i_c, "hand_give: boxoam_suspend() does not precede the commit")
    need(len(re.findall(r"boxoam_resume\(\)", hg)) == 2, "hand_give: boxoam_resume() is not on both exits")
    need(hg.find("boxoam_resume()") > i_c and "boxoam_resume(); s_hand_given = true" in hg, "hand_give: success exit does not resume before returning")
    # F6
    need(re.search(r"if\s*\(\s*give_live\(src\)\s*\|\|\s*s_hand_active\s*\)[^\n]*\n\s*draw_banner\([^;]*PDNA_P471_GIVE_TITLE", box) is not None,
         "pdna_box.c: the PC hand mode does not draw PDNA_P471_GIVE_TITLE")
    # leftover b
    need("ui_truncate(rt, row, PDNA_BAGROW_NAME_COLS);" in main_c and "PDNA_BAGROW_QTY_END - 8 * (int)strlen(n)" in main_c,
         "pdna_main.c bg_draw_row: the name column or the right-aligned quantity changed")
    return bad


def main():
    rd = lambda n: strip_comments(read(n))
    args = [rd("pdna_box.c"), rd("pdna_parcel.c"), rd("pdna_map.c"), rd("pdna_scratch.c"), rd("pdna_scratch.h"), rd("pdna_main.c")]
    fails = check_all(*args)
    for f in fails:
        print("FAIL:", f)
    if fails:
        return 1
    box, parcel, mapc, sc, sh, mn = args
    muts = [
        ("F3 parcel gets its own buffer back", (box, parcel + "\nstatic uint8_t s_pcl_buf[IP_FILE_MAX + 1];", mapc, sc, sh, mn)),
        ("F3 map calls the parcel", (box, parcel, mapc + "\nvoid x(void){ pcl_room(); }", sc, sh, mn)),
        ("F3 parcel calls the map", (box, parcel + "\nvoid y(void){ show_npc_dialog(0); }", mapc, sc, sh, mn)),
        ("F3 scratch too small", (box, parcel, mapc, sc, sh.replace("512", "136"), mn)),
        ("F3 scratch leaves EWRAM", (box, parcel, mapc, sc.replace("EWRAM_BSS", ""), sh, mn)),
        ("F3 map back on its own text[512]", (box, parcel, mapc.replace("g_pdna_scratch", "text[512]"), sc, sh, mn)),
        ("F7 a give static back in IWRAM", (box.replace("static uint16_t EWRAM_BSS s_give_item;", "static uint16_t s_give_item;"), parcel, mapc, sc, sh, mn)),
        ("F7 a -1 initialiser", (box.replace("EWRAM_BSS s_give_obox, s_give_oslot;", "EWRAM_BSS s_give_obox = -1, s_give_oslot;"), parcel, mapc, sc, sh, mn)),
        ("F5 no suspend", (re.sub(r"(static bool __attribute__\(\(noinline\)\) hand_give.*?)boxoam_suspend\(\);", r"\1", box, flags=re.S), parcel, mapc, sc, sh, mn)),
        ("F5 failure exit never resumes", (box.replace("  boxoam_resume();\n  if (box_set_held(recs, cur, 0))", "  if (box_set_held(recs, cur, 0))"), parcel, mapc, sc, sh, mn)),
        ("F6 hand mode title gone", (box.replace("give_live(src) || s_hand_active", "give_live(src)"), parcel, mapc, sc, sh, mn)),
        ("L-b row loses its gap", (box, parcel, mapc, sc, sh, mn.replace("PDNA_BAGROW_QTY_END - 8 * (int)strlen(n)", "4 + 8 * (int)strlen(rt)"))),
    ]
    for name, a in muts:
        if not check_all(*a):
            print("SURVIVED mutant:", name)
            return 1
    print("host_p471bfixb_sites_test: ok (%d mutants killed)" % len(muts))
    return 0


if __name__ == "__main__":
    sys.exit(main())
