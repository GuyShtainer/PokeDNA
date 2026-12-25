#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B567 lane F4 (Game Boy screens): source-shape pins, each with a mutant of the real source that must go RED.

Pure logic has its own host C test (tests/host_gb_text_view_test.c); this file pins what only the source shows.
Usage: host_b567_f4_sites_test.py [source_dir]."""
import re
import sys
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "source"
PINS = []      # (name, predicate over the source texts)
MUTANTS = []   # (name, file, old, new, pin name it must turn red)


class Texts(dict):
    def __missing__(self, key):
        self[key] = (SRC / key).read_text()
        return self[key]


def body(text, name):
    """The definition of function `name` (column-0 signature to the closing column-0 brace)."""
    m = re.search(r"^[A-Za-z][^\n;=]*\b" + re.escape(name) + r"\([^;{]*\)[^;{\n]*\{.*?^}", text, re.S | re.M)
    return m.group(0) if m else ""


def strip_comments(t):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)


def order(t, *needles):
    at = 0
    for n in needles:
        at = t.find(n, at)
        if at < 0:
            return False
        at += len(n)
    return True


def pin(name):
    def add(fn):
        PINS.append((name, fn))
        return fn
    return add


def mutant(name, fname, old, new, red):
    MUTANTS.append((name, fname, old, new, red))


# ---- step 1: f4-6 leaving with changes, f4-21 the saved message -----------------------------------------------------
@pin("f4-6 the report is not part of the session core")
def _(T):
    core = strip_comments(body(T["pdna_gen12.c"], "gb_session_core"))
    return bool(core) and "gb_report_page" not in core


@pin("f4-6 editable session: the question, then the report, none after a discard")
def _(T):
    so = strip_comments(body(T["pdna_gen12.c"], "pdna_gen12_show_image"))
    return (order(so, "gb_session_core(m, 0);", "discarded = gb_flush_on_exit();", "app_gb_close();",
                  "if (!discarded && (m->nblocked || m->nunreadable)) gb_report_page(m);", "app_arena_release();"))


@pin("f4-6 both read-only sessions show the report right after the core")
def _(T):
    t = strip_comments(T["pdna_gen12.c"])
    return len(re.findall(r"gb_session_core\(m, vw_ok \? &vw->s : 0\);\s*if \(m->nblocked \|\| m->nunreadable\) gb_report_page\(m\);", t)) == 2


@pin("f4-6 the flush: one answer, one action, true = not on the card")
def _(T):
    fo = strip_comments(body(T["pdna_gen12.c"], "gb_flush_on_exit")).strip().rstrip("}")
    return re.search(r'if \(!app_gb_dirty\(\)\) return false;\s*if \(app_confirm\("Save changes\?", PDNA_LEAVE_L2\)\) \{\s*'
                     r'const bool ok = gb_persist\("exit"\);\s*app_gb_rest\(\);\s*return !ok;\s*\}\s*'
                     r'gb_discard_staged\(\);\s*return true;\s*$', fo) is not None


@pin("f4-21 SAVED only for a verified write on leaving; the safety copy says so")
def _(T):
    gp = strip_comments(body(T["pdna_gen12.c"], "gb_persist_ex"))
    return (re.search(r'snd_save\(\);\s*if \(wst == SF_OK && strcmp\(what_for_log, "exit"\) == 0\)\s*msg_wait\(PDNA_GB_SAVED_TITLE', gp) is not None
            and order(gp, "s_busy(PDNA_GBEDIT_BUSY_SAFETY);", "app_second_begin", "s_busy(PDNA_GBEDIT_BUSY_BACKUP);",
                      "s_busy(PDNA_GBEDIT_BUSY_WRITING);", "sf_put_in_place"))


mutant("yes writes twice", "pdna_gen12.c", 'const bool ok = gb_persist("exit");',
       '(void)gb_persist("exit");\n    const bool ok = gb_persist("exit");', "f4-6 the flush: one answer, one action, true = not on the card")
mutant("answers swapped", "pdna_gen12.c", 'if (app_confirm("Save changes?", PDNA_LEAVE_L2)) {',
       'if (!app_confirm("Save changes?", PDNA_LEAVE_L2)) {', "f4-6 the flush: one answer, one action, true = not on the card")
mutant("saves whatever the answer", "pdna_gen12.c", 'if (app_confirm("Save changes?", PDNA_LEAVE_L2)) {',
       'if (app_confirm("Save changes?", PDNA_LEAVE_L2) || 1) {', "f4-6 the flush: one answer, one action, true = not on the card")
mutant("report after a failed save", "pdna_gen12.c", "    return !ok;\n", "    return false;\n", "f4-6 the flush: one answer, one action, true = not on the card")
mutant("report before the question", "pdna_gen12.c",
       "  pdna_gen12_source(0);                      /* unmount: no dangling arena pointers */\n",
       "  pdna_gen12_source(0);\n  if (m->nblocked || m->nunreadable) gb_report_page(m);\n",
       "f4-6 the report is not part of the session core")
mutant("report after a discard", "pdna_gen12.c",
       "if (!discarded && (m->nblocked", "if ((m->nblocked",
       "f4-6 editable session: the question, then the report, none after a discard")
mutant("SAVED without the exit test", "pdna_gen12.c",
       'wst == SF_OK && strcmp(what_for_log, "exit") == 0', "wst == SF_OK",
       "f4-21 SAVED only for a verified write on leaving; the safety copy says so")


# ---- step 2: f4-1 the wait has a sign ------------------------------------------------------------------------------
def loading_first(t):
    t = strip_comments(t)
    return re.search(r"gbscr_loading\(\);\s*bool ok = gbscr_open\(PDNA_GEN", t) is not None


@pin("f4-1 both map views and both trainer cards show Loading before the scan")
def _(T):
    return (loading_first(body(T["pdna_gbmap.c"], "gbmap1_view")) and loading_first(body(T["pdna_gbmap2.c"], "gbmap2_view"))
            and loading_first(body(T["pdna_gbtrainer.c"], "pdna_gbtrainer_gen1_card"))
            and loading_first(body(T["pdna_gbtrainer.c"], "pdna_gbtrainer_gen2_card")))


for _f in ("pdna_gbmap.c", "pdna_gbmap2.c"):
    mutant("no Loading box in " + _f, _f, "  gbscr_loading();\n", "",
           "f4-1 both map views and both trainer cards show Loading before the scan")


@pin("rt the map page shows Loading before its own scan, both generations")
def _(T):
    return (order(strip_comments(body(T["pdna_gbmap.c"], "pdna_gbmap_gen1")), "if (!vc.key.ok) gbscr_loading();", "gbmap1_info(s, &info, &vc);", "gbmapinfo_page(&info)")
            and order(strip_comments(body(T["pdna_gbmap2.c"], "pdna_gbmap_gen2")), "if (!vc.key.ok) gbscr_loading();", "gbmap2_info(s, &info, &vc);"))


mutant("no Loading on the Gen 1 page", "pdna_gbmap.c", "    if (!vc.key.ok) gbscr_loading();", "    ",
       "rt the map page shows Loading before its own scan, both generations")
mutant("no Loading on the Gen 2 page", "pdna_gbmap2.c", "    if (!vc.key.ok) gbscr_loading();", "    ",
       "rt the map page shows Loading before its own scan, both generations")


@pin("rt the summary's rows draw the name's view, the Hall of Fame frame stands off the letters, the pack count has its own column")
def _(T):
    return (order(strip_comments(body(T["pdna_gbsummary.c"], "field_row")), "gbe_value(e, field, val", "gb_text_view(val);", "ui_truncate(vt, val")
            and order(strip_comments(body(T["pdna_gbhof.c"], "hof_card_screen")), "gbscr_cell_rect(", "px0--; py0--; px1++;", "m3_frame(")
            and "ui_text(6 + 13 * 8, y," in body(T["pdna_gbpack.c"], "gbpack_row_paint"))


for _n, _f, _a, _b in (("raw name", "pdna_gbsummary.c", "  gb_text_view(val);", "  "),
                       ("frame on the letters", "pdna_gbhof.c", "px0--; py0--; px1++;", ""),
                       ("count against the name", "pdna_gbpack.c", "6 + 13 * 8", "6 + 12 * 8")):
    mutant(_n, _f, _a, _b, "rt the summary's rows draw the name's view, the Hall of Fame frame stands off the letters, the pack count has its own column")


# ---- step 3: f4-2 the Hall of Fame frame, f4-3 the Gen 2 text column ----------------------------------------------
@pin("f4-2 six frame tiles, per generation")
def _(T):
    t = strip_comments(T["pdna_gbhof.c"])
    b = body(t, "hof_card_border")
    return ("enum { G1I_UL = 25, G1I_H = 26, G1I_UR = 27, G1I_V = 28, G1I_DL = 29, G1I_DR = 30 };" in t
            and "g2 ? 0 : G1I_UL, h = g2 ? 1 : G1I_H, ur = g2 ? 2 : G1I_UR" in b
            and "g2 ? 3 : G1I_V, dl = g2 ? 4 : G1I_DL, dr = g2 ? 5 : G1I_DR" in b
            and all(x in b for x in ("0, 0, GBSCR_SRC_TEXTBOX, ul)", "GBSCR_SRC_TEXTBOX, ur)", "GBSCR_SRC_TEXTBOX, dl)", "GBSCR_SRC_TEXTBOX, dr)")))


@pin("f4-3 Gen 2 text from column 4, the detail cursor with it, a full name keeps Lv100")
def _(T):
    t = strip_comments(T["pdna_gbhof.c"])
    lay = T["pdna_layout.h"]
    cur = body(t, "hof_card_cursor")
    return (re.search(r"#define PDNA_GBHOF_G2_TEXT_X\s+4\b", lay) is not None
            and "*cx = HOF_CARD_TEXT_X(gen); *cw = HOF_CARD_COLS + 1 - *cx;" in cur
            and 'siprintf(plain, "%sLv%d", nm, mn->level);' in t
            # 10 letters (the longest species) + "Lv100" = 15 glyphs = columns 4..18
            and len("BELLSPROUT" + "Lv100") <= 18 + 1 - 4)


mutant("tile 0 all the way round", "pdna_gbhof.c", "h = g2 ? 1 : G1I_H", "h = 0", "f4-2 six frame tiles, per generation")
mutant("the detail cursor spans the icon", "pdna_gbhof.c", "*cx = HOF_CARD_TEXT_X(gen); *cw = HOF_CARD_COLS + 1 - *cx;", ";",
       "f4-3 Gen 2 text from column 4, the detail cursor with it, a full name keeps Lv100")


# ---- step 4: f4-4, f4-14, f4-16 the Day Care ------------------------------------------------------------------------
@pin("f4-4 a boarder is drawn by one helper in the paint and the bob: Gen-3 icon, Game Boy picture, else a chip")
def _(T):
    t = strip_comments(T["pdna_gbdaycare.c"])
    d = body(t, "gbdc_boarder_draw")
    return (order(d, "mon_icon_for_form_frame", "b->art_ok[i]", "dc_icon_over_bg", "ui_name_chip")
            and "gbdc_boarder_draw(board, i, frame, false);" in body(t, "gbdc_paint")
            and "gbdc_boarder_draw(board, i, frame, true);" in body(t, "gbdc_bob")
            and "gbdc_art_load(board, dc->gen1);" in body(t, "gbdc_roll_and_place")
            and "pdna_origin_art_icon" not in body(t, "gbdc_bob"))


@pin("f4-16 two boarders: both names on the third row")
def _(T):
    return "if (n == 2) { gbdc_pair_line(dc, dcy0 + 2 * dcyp); return; }" in strip_comments(body(T["pdna_gbdaycare.c"], "gbdc_panel"))


mutant("no Game Boy picture", "pdna_gbdaycare.c", "if (!ic && b->art_ok[i])", "if (0)",
       "f4-4 a boarder is drawn by one helper in the paint and the bob: Gen-3 icon, Game Boy picture, else a chip")
mutant("the pair goes unnamed", "pdna_gbdaycare.c", "gbdc_pair_line(dc, dcy0 + 2 * dcyp); return;", "return;",
       "f4-16 two boarders: both names on the third row")


# ---- step 5: f4-5 the full stop on screen only, f4-18 EGG and no Gen 1 gender ---------------------------------------
@pin("f4-5 the save decoder never turns {F2} into a full stop")
def _(T):
    return all("gb_text_view" not in T[f] for f in ("gb_edit.c", "gb_hof.c", "gb_trainer.c", "gb_boxnames.c", "gb_sidecar.c", "xfer_rec.c"))


@pin("f4-5 every drawn name goes through the view")
def _(T):
    def n(f, call):
        return strip_comments(T[f]).count(call)
    return (n("pdna_gbsummary.c", "gb_text_view(in.ot_name); gb_text_view(in.nickname);") == 1
            and n("pdna_gbtrainer.c", "gb_text_view(val);") == 1 and n("pdna_gbflags.c", "gb_text_view(nm);") == 1
            and n("pdna_gen12.c", "gb_text_view(") == 5 and n("pdna_gbdaycare.c", "gb_text_view(") == 3
            and n("pdna_gbhof.c", "gb_text_view(nick);") == 2)


@pin("f4-18 the summary says EGG, and Generation 1 has no gender")
def _(T):
    t = strip_comments(T["pdna_gbsummary.c"])
    d = body(t, "gbsum_dress")
    return ('strcpy(out->nickname, "EGG")' in d and "if (e->gen == GB_GEN1) out->gender = 2;" in d
            and len(re.findall(r"pk_resolve\(out\);\s*gbsum_dress\(e, out\);", t)) == 2)


mutant("the decoder draws the stop", "gb_edit.c", "  out[n] = 0;\n  return n;\n}", "  out[n] = 0;\n  gb_text_view(out);\n  return n;\n}",
       "f4-5 the save decoder never turns {F2} into a full stop")
mutant("the box title keeps {F2}", "pdna_gen12.c", "      gb_text_view(nm);   /* the title is drawn only", "      ;   /* the title is drawn only", "f4-5 every drawn name goes through the view")
mutant("the trainer row keeps {F2}", "pdna_gbtrainer.c", "gb_text_view(val);", ";", "f4-5 every drawn name goes through the view")
mutant("the stand-in is not dressed", "pdna_gbsummary.c", "em_preview(&ed2, out); pk_resolve(out);\n    gbsum_dress(e, out);",
       "em_preview(&ed2, out); pk_resolve(out);", "f4-18 the summary says EGG, and Generation 1 has no gender")


@pin("b570-6 an egg's Name row says EGG, on the drawn copy only")
def _(T):
    r = strip_comments(body(T["pdna_gbsummary.c"], "field_row"))
    return order(r, "gbe_value(e, field, val, sizeof val);", "if (field == GBE_NICK && gb_is_egg(e)) strcpy(val, \"EGG\");",
                 "ui_truncate(vt, val, vw / 8);")


mutant("the row keeps the stored name", "pdna_gbsummary.c", 'if (field == GBE_NICK && gb_is_egg(e)) strcpy(val, "EGG");', "",
       "b570-6 an egg's Name row says EGG, on the drawn copy only")


# ---- step 6: lists and menus ---------------------------------------------------------------------------------------
@pin("f4-7 no view and no lists in the footer of a page without a map")
def _(T):
    t = strip_comments(T["pdna_gbmapinfo.c"])
    return "if (in->ok)        ui_text(4, 141" in t and "in->lists && in->ok ? PDNA_ML_INFO_FOOT" in t


@pin("b570-8 the two footer rows of both map info pages stand apart")
def _(T):
    g = strip_comments(T["pdna_gbmapinfo.c"])
    m = strip_comments(T["pdna_map.c"])
    return (order(g, "ui_hline(0, 137,", "ui_text(4, 141,", "ui_text(4, 151,")
            and order(m, "ui_hline(0, 137,", 'ui_text(4, 141, UI_DIM, "A view map', "ui_text(4, 151, UI_DIM, PDNA_ML_INFO_FOOT)"))


@pin("f4-7 both generations say the ROM is missing")
def _(T):
    return all("out->err = PDNA_GBINFO_NO_ROM;" in strip_comments(T[f]) for f in ("pdna_gbmap.c", "pdna_gbmap2.c"))


@pin("f4-8 both panels dim two steps and keep the glove off the text")
def _(T):
    ok = all("PDNA_A2_DIM_H, 2)" in T[f] and "gbglove_panel(h->wide);" in T[f] for f in ("pdna_gbmap.c", "pdna_gbmap2.c"))
    g = body(T["gb_glove.c"], "gbglove_panel")
    return ok and "x0 < PDNA_A2_DIM_W" in g and "wide ||" in g


@pin("f4-10 the trainer frame stands outside the value, on both cards")
def _(T):
    return strip_comments(T["pdna_gbtrainer.c"]).count("px0--; py0--; px1++; py1++;") == 2


@pin("f4-11 an editor row paints only its own 8 lines")
def _(T):
    r = strip_comments(body(T["pdna_gbedit.c"], "row_paint"))
    return "ui_fill_rect(2, y, 236, 8," in r and "ui_panel" not in r and "y - 1" not in r


@pin("f4-9 a cursor move in the bag menu repaints two rows")
def _(T):
    f = strip_comments(body(T["pdna_gbbag.c"], "gbbag_start_menu"))
    return order(f, "gen != ui_clear_gen()", "else if (psel != csel)", "psel = csel;", "psel = -1;")


mutant("the view key stays on a page without a map", "pdna_gbmapinfo.c", "if (in->ok)        ui_text(4, 141", "if (1)        ui_text(4, 141",
       "f4-7 no view and no lists in the footer of a page without a map")
mutant("the Game Boy rows touch again", "pdna_gbmapinfo.c", "ui_text(4, 151,", "ui_text(4, 149,",
       "b570-8 the two footer rows of both map info pages stand apart")
mutant("the Gen 3 rows touch again", "pdna_map.c", "ui_text(4, 151, UI_DIM, PDNA_ML_INFO_FOOT)", "ui_text(4, 149, UI_DIM, PDNA_ML_INFO_FOOT)",
       "b570-8 the two footer rows of both map info pages stand apart")
mutant("one dim step again", "pdna_gbmap2.c", "PDNA_A2_DIM_H, 2)", "PDNA_A2_DIM_H, 1)", "f4-8 both panels dim two steps and keep the glove off the text")
mutant("the frame back on the letters", "pdna_gbtrainer.c", "px0--; py0--; px1++; py1++;", "",
       "f4-10 the trainer frame stands outside the value, on both cards")
mutant("the framed bar back", "pdna_gbedit.c", "ui_fill_rect(2, y, 236, 8, sel ? UI_SEL : UI_BG);",
       "ui_fill_rect(2, y - 1, 236, 9, UI_BG); if (sel) ui_panel(2, y - 1, 236, 9, UI_SEL, UI_TITLE);",
       "f4-11 an editor row paints only its own 8 lines")
mutant("the whole menu on every move", "pdna_gbbag.c", "if (psel < 0 || gen != ui_clear_gen()) {", "if (1) {", "f4-9 a cursor move in the bag menu repaints two rows")


# ---- step 7: words -------------------------------------------------------------------------------------------------
@pin("f4-15 the Gen 3 art line shows only over Gen 3 art")
def _(T):
    t = strip_comments(T["pdna_gbsummary.c"])
    return ("a.gen == PDNA_GEN3" in body(t, "gbsum_art_is_gen3")
            and "if (left && gbsum_art_is_gen3(left)) { ui_ptext_fit(x, y, PDNA_SUM_CARD_W, UI_DIM, PDNA_GBSUM_ORIGIN_ART_L1);" in t)


mutant("the art line always drawn", "pdna_gbsummary.c", "if (left && gbsum_art_is_gen3(left)) {", "{",
       "f4-15 the Gen 3 art line shows only over Gen 3 art")


# ---- step 8: f4-20 the Gold bag description -------------------------------------------------------------------------
@pin("f4-20 the pack reads the description once per key, outside the paint")
def _(T):
    f = strip_comments(body(T["pdna_gbpack.c"], "pdna_gbpack_gen2_screen"))
    d = strip_comments(body(T["pdna_gbpack.c"], "g2pack_desc_of"))
    return (order(f, "for (;;) {", "g2pack_desc_text(gs, bag, pocket, sel, in_pc);", "gbscr_flush(gs, 0);", "key_hit")
            and f.count("g2pack_desc_text(") == 1
            and "d[0] == '?' && d[1] == 0" in d and "GBB_POCKET_TMHM" in d)


@pin("f4-20 the text view shows it under the list")
def _(T):
    f = strip_comments(body(T["pdna_gbpack.c"], "pdna_gbpack_plain"))
    return order(f, "gbpack_row_paint(", "g2pack_desc_of(bag, pocket, sel)", "if (d) ui_ptext_wrap(4, 133, 232, 9, 2,")


mutant("the description read while the screen waits", "pdna_gbpack.c",
       "    g2pack_desc_text(gs, bag, pocket, sel, in_pc);\n    gbscr_flush(gs, 0);",
       "    gbscr_flush(gs, 0);",
       "f4-20 the pack reads the description once per key, outside the paint")
mutant("an unused id's ? shown", "pdna_gbpack.c", "d && !(d[0] == '?' && d[1] == 0)", "d",
       "f4-20 the pack reads the description once per key, outside the paint")
mutant("the text view without it", "pdna_gbpack.c", "if (d) ui_ptext_wrap(4, 133, 232, 9, 2, UI_DIM, d); }", "(void)d; }",
       "f4-20 the text view shows it under the list")


def results(T):
    return {name: bool(fn(T)) for name, fn in PINS}


def main():
    T = Texts()
    base = results(T)
    fails = 0
    for name, ok in base.items():
        print(f"  {'ok  ' if ok else 'FAIL'} {name}")
        fails += 0 if ok else 1
    for name, fname, old, new, red in MUTANTS:
        if T[fname].count(old) < 1:
            print(f"  FAIL mutant '{name}': its anchor is gone from {fname}")
            fails += 1
            continue
        M = Texts(T)
        M[fname] = T[fname].replace(old, new, 1)
        got = results(M)[red]
        print(f"  {'FAIL SURVIVED' if got else 'ok   RED     '} mutant: {name}")
        fails += 1 if got else 0
    print(f"host_b567_f4_sites_test: {len(PINS)} pins, {len(MUTANTS)} mutants, {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
