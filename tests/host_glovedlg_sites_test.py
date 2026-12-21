#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_glovedlg_sites_test.py -- B541 fix round (glovedlg): the glove is hidden under EVERY Gen-1/2 map-panel dialog.

  G1 msg_wait and app_confirm_b begin with gbglove_dialog_hide() (the plain-row CAUTION / NOSAVE / save-confirm
     dialogs call them directly, bypassing env->ask).
  G2 gb1p_leave / gb2p_leave (first-scan and name-search progress screens) call gbglove_dialog_hide().
  G3 gb_glove.c: gbglove_dialog_hide sets s_gg_dlg = 1 after the hide, gbglove_dialog_end returns early on !s_gg_dlg
     and re-places the sprite at the remembered s_gg_dx/dy/do (the restore logic the s_gg_dlg=1 mutant used to survive).
  G4 pdna_main.c includes gb_glove.h.
Each pin is shown RED on a mutant of the real text every run.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "source"
fails: list[str] = []


def strip(t: str) -> str:
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(t: str, fn: str) -> str:
    t = strip(t)
    m = re.search(r"(?m)^[A-Za-z_][^;{}\n]*\b" + re.escape(fn) + r"\s*\([^;{]*\)\s*\{", t)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(t) and d:
        d += (t[i] == "{") - (t[i] == "}")
        i += 1
    return t[m.end():i - 1]


def first_stmt_is_hide(b: str) -> bool:
    return bool(re.match(r"\s*gbglove_dialog_hide\(\)\s*;", b))


def hide_after_note(b: str) -> bool:
    """msg_wait: B494 pins app_commit_note(CW_PANEL) as the first statement; the hide must come right after it, before
    any drawing."""
    return bool(re.match(r"\s*app_commit_note\(CW_PANEL\);[^\n]*\n\s*gbglove_dialog_hide\(\)\s*;", b))


def g1(main: str) -> bool:
    return hide_after_note(body(main, "msg_wait")) and first_stmt_is_hide(body(main, "app_confirm_b"))


def g2(m1: str, m2: str) -> bool:
    return ("gbglove_dialog_hide()" in body(m1, "gb1p_leave")) and ("gbglove_dialog_hide()" in body(m2, "gb2p_leave"))


def g3(gg: str) -> bool:
    h = re.sub(r"\s+", " ", body(gg, "gbglove_dialog_hide"))
    e = re.sub(r"\s+", " ", body(gg, "gbglove_dialog_end"))
    return (bool(re.search(r"if \(!s_gg_shown\) return; gbglove_hide\(\); s_gg_dlg = 1;", h))
            and bool(re.search(r"if \(!s_gg_dlg\) return; gbglove_place\(s_gg_dx, s_gg_dy, s_gg_do\);", e)))


def g4(main: str) -> bool:
    return '#include "gb_glove.h"' in strip(main)


def run(main, m1, m2, gg):
    return (g1(main), g2(m1, m2), g3(gg), g4(main))


def check(name, ok):
    print(f"  {'ok  ' if ok else 'FAIL'} {name}")
    if not ok:
        fails.append(name)


main = (SRC / "pdna_main.c").read_text()
m1 = (SRC / "pdna_gbmap.c").read_text()
m2 = (SRC / "pdna_gbmap2.c").read_text()
gg = (SRC / "gb_glove.c").read_text()
base = run(main, m1, m2, gg)
for n, v in zip(("G1 msg_wait/app_confirm_b hide first", "G2 gb1p/gb2p_leave hide", "G3 gb_glove hide/end state machine", "G4 gb_glove.h included"), base):
    check(n, v)


def mut(name, idx, a, b, which):
    srcs = {"main": main, "m1": m1, "m2": m2, "gg": gg}
    t = srcs[which]
    assert a in t, name
    srcs[which] = t.replace(a, b, 1)
    r = run(srcs["main"], srcs["m1"], srcs["m2"], srcs["gg"])
    check(f"{name} goes RED", r[idx] is False)


H = "gbglove_dialog_hide();"
mut("M1 msg_wait without the hide", 0, "\n  " + H + "   /* B541 fix", "\n  /* B541 fix", "main")
mut("M2 app_confirm_b without the hide", 0, "const char* b_line) {\n  " + H, "const char* b_line) {\n  ", "main")
mut("M3 hide moved after ui_clear in msg_wait", 0, "  " + H + "   /* B541 fix: no GB map glove over a dialog; the panel's next erase puts it back */\n  ui_clear();", "  ui_clear();\n  " + H, "main")
mut("M4 gb1p_leave without the hide", 1, "(void)vc; " + H, "(void)vc;", "m1")
mut("M5 gb2p_leave without the hide", 1, "(void)vc; " + H, "(void)vc;", "m2")
mut("M6 delete s_gg_dlg = 1 in gb_glove.c", 2, "gbglove_hide();\n  s_gg_dlg = 1;", "gbglove_hide();", "gg")
mut("M7 dialog_end ignores s_gg_dlg", 2, "if (!s_gg_dlg) return;", "", "gg")
mut("M8 dialog_end places at the wrong spot", 2, "gbglove_place(s_gg_dx, s_gg_dy, s_gg_do);", "gbglove_place(s_gg_dx, s_gg_dy, 0);", "gg")
mut("M9 gb_glove.h include dropped", 3, '#include "gb_glove.h"', "", "main")

print("FAILED" if fails else "all ok")
sys.exit(1 if fails else 0)
