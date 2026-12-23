#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p460_f1_sites_test.py -- P460 lane F1 structural pins (4270, 4300 call sites, 4320 fill site).

Text-level pins on the REAL source (pdna_gen12.c / pdna_gbtrainer.c / ... do not compile on the host).
Every pin has a MUTANT: the same text with the fix reverted must make the pin fail.
  4300 the four name-entry sites call osk_input_glyphs with 7 / 7 / (nick 10 | ot 7) / 10; osk START arm calls u8w_commit_ok.
  4320 s_gb_item filled in box_decode (not box_decode_to) via bc_gb2_item; draw_left else arm uses draw_left_gb_item.
  4270 gb_session_ops_install passes note 0 to app_src_readonly_set (a native GB mon is not a "Converted copy").
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"


def rd(name: str) -> str:
    return (SRC / name).read_text()


def strip(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return "\n".join(ln.split("//")[0] for ln in text.split("\n"))


def func(text: str, sig_re: str) -> str:
    lines = strip(text).split("\n")
    start = next((i for i, ln in enumerate(lines) if re.search(sig_re, ln)), None)
    if start is None:
        return ""
    depth, seen = 0, False
    for i in range(start, len(lines)):
        depth += lines[i].count("{") - lines[i].count("}")
        seen = seen or "{" in lines[i]
        if seen and depth == 0:
            return "\n".join(lines[start:i + 1])
    return ""


def p_4270(f: dict) -> str | None:
    fn = func(f["pdna_gen12.c"], r"^static void gb_session_ops_install\(")
    if not fn:
        return "gb_session_ops_install not found"
    if not re.search(r"app_src_readonly_set\(\s*pdna_gen12_why_locked\s*,\s*0\s*\)", fn):
        return "gb_session_ops_install does not pass note 0 to app_src_readonly_set"
    return None


def p_4300(f: dict) -> str | None:
    want = [("pdna_gbtrainer.c", r'osk_input_glyphs\(\s*"TRAINER NAME"[^;]*?,\s*GB_OT_GLYPHS\s*\)'),
            ("pdna_gbflags.c", r'osk_input_glyphs\(\s*"RIVAL NAME"[^;]*?,\s*GB_OT_GLYPHS\s*\)'),
            ("pdna_gbedit.c", r'osk_input_glyphs\([^;]*?f\s*==\s*GBE_NICK\s*\?\s*GB_NICK_GLYPHS\s*:\s*GB_OT_GLYPHS\s*\)'),
            ("pdna_gbhof.c", r'osk_input_glyphs\(\s*"NICKNAME"[^;]*?,\s*GB_NICK_GLYPHS\s*\)')]
    for fn, rx in want:
        if not re.search(rx, strip(f[fn]), flags=re.S):
            return f"{fn}: name entry does not call osk_input_glyphs with the glyph limit"
    if re.search(r"\bosk_input\(", strip(f["pdna_gbtrainer.c"]) + strip(f["pdna_gbflags.c"]) + strip(f["pdna_gbedit.c"]) + strip(f["pdna_gbhof.c"])):
        return "a GB name site still calls the unlimited osk_input"
    osk = strip(f["osk.c"])
    if not re.search(r"else if\s*\(\s*!\s*u8w_commit_ok\(\s*buf\s*,\s*initial\s*\?\s*initial\s*:\s*\"\"\s*,\s*max_glyphs\s*\)", osk):
        return "osk.c START arm does not check u8w_commit_ok(buf, seed, max_glyphs)"
    if not re.search(r"bool osk_input_glyphs\([^)]*\)\s*\{\s*return osk_core\(prompt, initial, out, cap, false, max_glyphs\);", osk):
        return "osk_input_glyphs does not hand max_glyphs to osk_core"
    if not re.search(r"U8W_OP_INSERT,\s*KB\[cr\]\[cc\],\s*max_glyphs\s*\)", osk):
        return "osk.c KEY_A insert does not pass max_glyphs to u8w_apply_key"
    return None


def p_4320(f: dict) -> str | None:
    box = f["pdna_box.c"]
    bd = func(box, r"^static void box_decode\(")
    bt = func(box, r"^static void box_decode_to\(")
    if not bd or not bt:
        return "box_decode / box_decode_to not found"
    if not re.search(r"for\s*\(int s = 0; s < G3_BOX_SLOTS; s\+\+\)\s*s_gb_item\[s\]\s*=\s*g_box\[s\]\.isBadEgg \? 0 : \(bc_is_native\(recs \+ \(uint32_t\)s \* 80\) \? bc_gb2_item\(recs \+ \(uint32_t\)s \* 80\) : pdna_gen12_item_of\(recs \+ \(uint32_t\)s \* 80\)\)", bd):
        return "box_decode does not fill s_gb_item over all slots via bc_gb2_item / pdna_gen12_item_of with the isBadEgg guard"
    if "s_gb_item" in bt:
        return "box_decode_to touches s_gb_item (it also decodes other boxes into picker lists)"
    if not re.search(r"static uint8_t EWRAM_BSS s_gb_item\[G3_BOX_SLOTS\];", strip(box)):
        return "s_gb_item is not a 30 B EWRAM_BSS static"
    dl = func(box, r"^static void draw_left\(const PkMon\* p\) \{")
    if (not re.search(r"const bool cell = p >= g_box && p < g_box \+ G3_BOX_SLOTS;", dl)
            or not re.search(r"cell && s_gb_item\[p - g_box\]\)\s*\{?\s*draw_left_gb_item\(", dl)):
        return "draw_left's else arm does not call draw_left_gb_item for an in-g_box mon with an item"
    gi = func(box, r"static void __attribute__\(\(noinline\)\) draw_left_gb_item\(")
    if not gi or "gb_item_label(GBIN_GEN2" not in gi or "siprintf" in gi:
        return "draw_left_gb_item missing, not Gen-2, or uses siprintf"
    return None


def p_4320gb(f: dict) -> str | None:
    g = f["pdna_gen12.c"]
    bs = func(g, r"^static void gb_build_slot\(")
    if not re.search(r"m->item\[slot\]\s*=\s*in\.held_item", bs):
        return "gb_build_slot does not record the Gen-2 held item per slot"
    pg = func(g, r"^uint8_t\* pdna_gen12_page\(")
    if not re.search(r"m->item\[s\]\s*=\s*0", pg):
        return "pdna_gen12_page does not clear the per-slot item cache on page-in"
    io = func(g, r"^uint8_t pdna_gen12_item_of\(")
    if not io or "g_m->item[d / 80u]" not in io:
        return "pdna_gen12_item_of missing or does not read g_m->item"
    return None


# (name, pin, [(file, old, new)])
PINS = [
    ("4320gb", p_4320gb, [("pdna_gen12.c", "m->item[slot] = in.held_item;", "m->item[slot] = 0;"),
                          ("pdna_gen12.c", "m->item[s] = 0; }", "}"),
                          ("pdna_gen12.c", "return g_m->item[d / 80u];", "return 0;")]),
    ("4320", p_4320, [("pdna_box.c", "for (int s = 0; s < G3_BOX_SLOTS; s++)\n    s_gb_item[s] = g_box[s].isBadEgg ? 0 : (", "for (int s = 0; s < G3_BOX_SLOTS - 1; s++)\n    s_gb_item[s] = g_box[s].isBadEgg ? 0 : ("),
                      ("pdna_box.c", "g_box[s].isBadEgg ? 0 : (bc_is_native", "(bc_is_native"),
                      ("pdna_box.c", " : pdna_gen12_item_of(recs + (uint32_t)s * 80));", " : 0);"),
                      ("pdna_box.c", "  for (int s = 0; s < G3_BOX_SLOTS; s++)\n    if (bc_is_native(", "  for (int s = 0; s < G3_BOX_SLOTS; s++) s_gb_item[s] = 0;\n  for (int s = 0; s < G3_BOX_SLOTS; s++)\n    if (bc_is_native("),
                      ("pdna_box.c", "draw_left_gb_item(s_gb_item[p - g_box]);", "ui_ptext(4, 150, UI_DIM, \"-\");")]),
    ("4300", p_4300, [("pdna_gbtrainer.c", "osk_input_glyphs(", "osk_input("),
                      ("pdna_gbflags.c", "GB_OT_GLYPHS)", "GB_NICK_GLYPHS)"),
                      ("pdna_gbedit.c", "GBE_NICK ? GB_NICK_GLYPHS : GB_OT_GLYPHS", "GBE_NICK ? GB_OT_GLYPHS : GB_OT_GLYPHS"),
                      ("pdna_gbhof.c", "osk_input_glyphs(", "osk_input("),
                      ("osk.c", "!u8w_commit_ok(buf", "!(1 || u8w_commit_ok(buf"),
                      ("osk.c", "cap, false, max_glyphs);", "cap, false, 0);"),
                      ("osk.c", "KB[cr][cc], max_glyphs)", "KB[cr][cc], 0)")]),
    ("4270", p_4270, [("pdna_gen12.c", "app_src_readonly_set(pdna_gen12_why_locked, 0);",
                       'app_src_readonly_set(pdna_gen12_why_locked, "Converted copy");')]),
]

checks = 0
fails: list[str] = []


def check(cond: bool, msg: str) -> None:
    global checks
    checks += 1
    if not cond:
        fails.append(msg)


def main() -> int:
    files = {n: rd(n) for n in {m[0] for p in PINS for m in p[2]} | {"pdna_gen12.c"}}
    for name, fn, muts in PINS:
        files = {n: rd(n) for n in {"pdna_gen12.c", "pdna_gbtrainer.c", "pdna_gbflags.c", "pdna_gbedit.c",
                                    "pdna_gbhof.c", "pdna_box.c", "osk.c"}}
        err = fn(files)
        check(err is None, f"{name}: {err}")
        for k, (fname, old, new) in enumerate(muts):
            if old not in files[fname]:
                check(False, f"{name} mutant {k}: anchor text not found (pin and source drifted)")
                continue
            m = dict(files)
            m[fname] = files[fname].replace(old, new, 1)
            check(fn(m) is not None, f"{name} mutant {k} NOT caught")
    print(f"host_p460_f1_sites: {checks} checks, {len(fails)} failed")
    for f in fails:
        print(f"  !! FAIL: {f}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
