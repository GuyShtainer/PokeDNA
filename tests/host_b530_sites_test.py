#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B530 pin: the full-screen map lists slide the cursor row's long name (People / Trainers, Gen 3). Source pins on pdna_pick.[ch],
pdna_maplist.c, ui.[ch], pdna_layout.h and tools/stack_edges.txt (the code the host cannot compile) plus, with --mutants, every
named mutant of the real sources applied to a scratch copy: each must make this file's pins fail.
Usage: host_b530_sites_test.py [source-dir]   |   --mutants"""
import os, re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"


def fn_body(txt, sig):
    i = txt.index(sig)
    j = txt.index("\n}\n", i)
    return txt[i:j]


def pins(src, tools=None):
    f = []
    def check(ok, msg):
        if not ok: f.append(msg)
    src = Path(src)
    tools = Path(tools) if tools else ROOT / "tools"
    ml = (src / "pdna_maplist.c").read_text()
    pk = (src / "pdna_pick.c").read_text()
    ph = (src / "pdna_pick.h").read_text()
    ui = (src / "ui.c").read_text()
    uh = (src / "ui.h").read_text()
    lay = (src / "pdna_layout.h").read_text()
    se = (tools / "stack_edges.txt").read_text()
    # ---- the shared window draw (ui.c)
    clip = fn_body(ui, "int ui_ptext_clip(")
    check("if (px >= cx0 && px < cx1) row[px] = ink;" in clip, "ui_ptext_clip draws only the columns [cx0, cx1)")
    check("if (cx0 < 0) cx0 = 0;" in clip and "if (cx1 > UI_SCR_W) cx1 = UI_SCR_W;" in clip, "ui_ptext_clip clamps the window to the screen (no row overrun)")
    check("return ui_ptext_clip(x, y, 0, UI_SCR_W, ink, s);" in fn_body(ui, "int ui_ptext(int x"), "ui_ptext is the whole-screen window of the one body (no second glyph loop)")
    check("int ui_ptext_clip(int x, int y, int cx0, int cx1, u16 ink, const char* s);" in uh, "ui.h declares ui_ptext_clip")
    # ---- the picker tick
    check("PickTick tick; } PickRowsEx;" in ph and "typedef void (*PickTick)(int id, int y, uint32_t t, void* ctx);" in ph, "PickRowsEx.tick is the LAST field (every other caller's init leaves it NULL)")
    wt = fn_body(pk, "static u16  s_wait_t(")
    check("s_vsync(); if (tick) tick(id, y, ++t, tctx);" in wt, "s_wait_t ticks once per frame, right after the vblank wait, t from 1")
    check("\n  uint32_t t = 0;" in wt and "static uint32_t" not in wt, "t restarts at 0 on every wait (a cursor move resets the slide)")
    check("static inline u16 s_wait(u16 m) { return s_wait_t(m, 0, 0, 0, 0); }" in pk, "every other picker waits with a NULL tick")
    pr = fn_body(pk, "int pick_rows(const char* title")
    check("const bool ticking = ex->tick && m && sel >= top && sel < top + vis;" in pr, "pick_rows ticks only with a tick set, a non-empty list and the cursor on screen")
    check("s_wait_t(mask, ex->tick, ex->idx[sel], 14 + (sel - top) * rowh, ctx)" in pr, "the tick gets the cursor row's id and its text y")
    check(pr.index("row(ex->idx[sel], 14 + (sel - top) * rowh, true, ctx);") < pr.index("const bool ticking"), "the cursor row is painted before the first tick")
    # ---- the list side
    check("typedef struct { int k, wn, fld, off; char nm[40]; } ListSlide;" in ml, "ListSlide holds the row, name px, window px, offset, name copy")
    lr = fn_body(ml, "static void list_row(")
    check("ListCtx* lc = (ListCtx*)vc;" in lr and "const MlScreen* m = lc->m;" in lr, "list_row reads m through ListCtx")
    check("    fld = dw;\n" in lr and "int fld = PDNA_ML_NAME_W;" in lr, "the window is the drawn name's width for a twin (its ' N' stays put), else the name column")
    check("if (sel) {" in lr and "lc->sl.k = k; lc->sl.off = 0; lc->sl.fld = fld; lc->sl.wn = ui_ptext_w(name);" in lr, "the cursor row refills the slide state with off 0 (every repaint restarts it)")
    check("strncpy(lc->sl.nm, name, sizeof lc->sl.nm - 1);" in lr and "lc->sl.nm[sizeof lc->sl.nm - 1] = 0;" in lr, "the name copy is bounded and terminated")
    tk = fn_body(ml, "static void list_tick(")
    check("if (sl->k != k || sl->wn <= sl->fld) return;" in tk, "list_tick: only the cursor row, only a name wider than its window")
    check("mlf_slide_off(sl->wn, sl->fld, t, PDNA_A2_SLIDE_PAUSE, PDNA_ML_SLIDE_PX_FRAMES)" in tk, "list_tick reuses the panel's mlf_slide_off and pause")
    check("if (o == sl->off) return;" in tk and "sl->off = o;" in tk, "list_tick draws only when the offset moved")
    fi = tk.index("ui_fill_rect(PDNA_ML_NAME_X, y, sl->fld, PDNA_ML_SLIDE_ROWS, UI_SEL);")
    ik = tk.index("ui_ptext_clip(PDNA_ML_NAME_X - o, y, PDNA_ML_NAME_X, PDNA_ML_NAME_X + sl->fld, UI_SELTEXT, sl->nm)")
    check(fi < ik, "list_tick refills the bar's flat UI_SEL over the field, THEN inks the clipped window (same frame)")
    check("list_tick" not in lr and "row_text" not in tk and "ml_bar" not in tk, "list_tick never reads the ROM (no row_text) and never touches the bar")
    ls = fn_body(ml, "static bool list_screens(")
    check("PDNA_ML_NO_ROWS, list_tick };" in ls and "pick_rows_ex(title, n, m->cur[list], list_row, &lc, 0, &ex)" in ls, "list_screens hands the picker list_tick and the ListCtx")
    check("lc.m = m; lc.sl.k = -1;" in ls, "the slide starts empty (k = -1) on every pick_rows_ex entry")
    for other in ("static void chooser(", "static void menu_screen(") if "static void menu_screen(" in ml else ("static void chooser(",):
        check("list_tick" not in fn_body(ml, other), f"{other.strip()} has no tick")
    check("PDNA_ML_SLIDE_PX_FRAMES 2 " in lay and "PDNA_ML_SLIDE_ROWS      8 " in lay and "PDNA_A2_SLIDE_PAUSE     60" in lay, "layout: 1 px per 2 frames, 8 rows, pause 60 (the panel's)")
    check("s_wait_t argsites=1 -> list_tick" in se, "stack_edges declares the one tick dispatch")
    return f


# name, file, old, new
MUT = [
 ("a no refill before the ink", "pdna_maplist.c", "  ui_fill_rect(PDNA_ML_NAME_X, y, sl->fld, PDNA_ML_SLIDE_ROWS, UI_SEL);\n", ""),
 ("b ink before the refill", "pdna_maplist.c", "  ui_fill_rect(PDNA_ML_NAME_X, y, sl->fld, PDNA_ML_SLIDE_ROWS, UI_SEL);\n  (void)ui_ptext_clip(PDNA_ML_NAME_X - o, y, PDNA_ML_NAME_X, PDNA_ML_NAME_X + sl->fld, UI_SELTEXT, sl->nm);", "  (void)ui_ptext_clip(PDNA_ML_NAME_X - o, y, PDNA_ML_NAME_X, PDNA_ML_NAME_X + sl->fld, UI_SELTEXT, sl->nm);\n  ui_fill_rect(PDNA_ML_NAME_X, y, sl->fld, PDNA_ML_SLIDE_ROWS, UI_SEL);"),
 ("c window clip wider than the field", "pdna_maplist.c", "PDNA_ML_NAME_X, PDNA_ML_NAME_X + sl->fld, UI_SELTEXT", "PDNA_ML_NAME_X, PDNA_ML_NAME_X + sl->fld + 4, UI_SELTEXT"),
 ("d twin window ignores its suffix", "pdna_maplist.c", "    fld = dw;\n", ""),
 ("e tick for every row, not the cursor's", "pdna_maplist.c", "if (sl->k != k || sl->wn <= sl->fld) return;", "if (sl->wn <= sl->fld) return;"),
 ("f a fitting name slides", "pdna_maplist.c", "if (sl->k != k || sl->wn <= sl->fld) return;", "if (sl->k != k) return;"),
 ("g redraw every frame", "pdna_maplist.c", "  if (o == sl->off) return;\n", ""),
 ("h own timing instead of the panel's", "pdna_maplist.c", "PDNA_A2_SLIDE_PAUSE, PDNA_ML_SLIDE_PX_FRAMES)", "30, PDNA_ML_SLIDE_PX_FRAMES)"),
 ("i slide not reset on a repaint", "pdna_maplist.c", "lc->sl.k = k; lc->sl.off = 0;", "lc->sl.k = k;"),
 ("j list_screens passes no tick", "pdna_maplist.c", "PDNA_ML_NO_ROWS, list_tick };", "PDNA_ML_NO_ROWS };"),
 ("k name copy unbounded", "pdna_maplist.c", "strncpy(lc->sl.nm, name, sizeof lc->sl.nm - 1);", "strcpy(lc->sl.nm, name);"),
 ("l name copy not terminated", "pdna_maplist.c", "    lc->sl.nm[sizeof lc->sl.nm - 1] = 0;\n", ""),
 ("m tick reads the ROM", "pdna_maplist.c", "  const int o = mlf_slide_off(sl->wn", "  char nb[40], pl[4], st[2]; ((const MlScreen*)0)->ops->row_text(0, 0, k, nb, 40, pl, 4, st, 0);\n  const int o = mlf_slide_off(sl->wn"),
 ("n picker ticks an empty list", "pdna_pick.c", "ex->tick && m && sel >= top", "ex->tick && sel >= top"),
 ("o picker ticks before the vblank", "pdna_pick.c", "s_vsync(); if (tick) tick(id, y, ++t, tctx);", "if (tick) tick(id, y, ++t, tctx); s_vsync();"),
 ("p t not reset per wait", "pdna_pick.c", "  uint32_t t = 0;                              /* B530", "  static uint32_t t = 0;                       /* B530"),
 ("q tick gets the wrong y", "pdna_pick.c", "ex->idx[sel], 14 + (sel - top) * rowh, ctx)", "ex->idx[sel], 14 + sel * rowh, ctx)"),
 ("r every picker ticks", "pdna_pick.c", "static inline u16 s_wait(u16 m) { return s_wait_t(m, 0, 0, 0, 0); }", "static inline u16 s_wait(u16 m) { return s_wait_t(m, (PickTick)0x1, 0, 0, 0); }"),
 ("s clip lets the right side through", "ui.c", "if (px >= cx0 && px < cx1) row[px] = ink;", "if (px >= cx0) row[px] = ink;"),
 ("t clip lets the left side through", "ui.c", "if (px >= cx0 && px < cx1) row[px] = ink;", "if (px < cx1) row[px] = ink;"),
 ("u ui_ptext a second glyph loop", "ui.c", "  return ui_ptext_clip(x, y, 0, UI_SCR_W, ink, s);", "  return x;"),
 ("v tick field not last", "pdna_pick.h", "const char* empty; PickTick tick; } PickRowsEx;", "PickTick tick; const char* empty; } PickRowsEx;"),
 ("w step speed changed", "pdna_layout.h", "PDNA_ML_SLIDE_PX_FRAMES 2 ", "PDNA_ML_SLIDE_PX_FRAMES 5 "),
 ("x field refill too short", "pdna_layout.h", "PDNA_ML_SLIDE_ROWS      8 ", "PDNA_ML_SLIDE_ROWS      6 "),
 ("y clip window unclamped (row overrun)", "ui.c", "  if (cx1 > UI_SCR_W) cx1 = UI_SCR_W;\n", ""),
]


def mutants():
    bad = 0
    tmp = tempfile.mkdtemp(prefix="b530mut_")
    try:
        sc = os.path.join(tmp, "source")
        os.makedirs(sc)
        for p in SRCDIR.iterdir():
            if p.is_file() and p.suffix in (".c", ".h"):
                shutil.copy(p, sc)
        for name, fl, old, new in MUT:
            fp = Path(sc) / fl
            orig = fp.read_text()
            if orig.count(old) < 1:
                print(f"  mutant {name}: pattern not found FAIL"); bad += 1; continue
            fp.write_text(orig.replace(old, new, 1))
            try:
                red = bool(pins(sc))
            except ValueError:
                red = True                      # a pin's anchor vanished: that is a RED too
            fp.write_text(orig)
            print(f"  mutant {name}: {'RED' if red else 'SURVIVED'}")
            bad += 0 if red else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return bad


if "--mutants" in sys.argv:
    sys.exit(1 if mutants() else 0)
fl = pins(SRCDIR)
for m in fl:
    print("  FAIL", m)
print("host_b530_sites_test:", "FAIL" if fl else "all checks passed")
sys.exit(1 if fl else 0)
