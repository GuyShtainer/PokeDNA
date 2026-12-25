#!/usr/bin/env python3
"""B567 f2 (summary, editors, pickers, keyboard, shared text): source-shape pins.

Every pin runs against the shipped source and then against a mutant of it, which must fail.
The Gen 1 ceiling block of pdna_pick.c is pure, so it is compiled and run instead.
"""
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
FAILS = []


def read(name):
    return (ROOT / "source" / name).read_text()


def between(text, a, b):
    i = text.index(a)
    return text[i:text.index(b, i)]


def before(text, first, second):
    return first in text and second in text and text.index(first) < text.index(second)


def pin(name, fname, check, old, new):
    text = read(fname)
    ok = False
    try:
        ok = check(text)
    except ValueError:
        pass
    mutant = text.replace(old, new)
    try:
        red = mutant != text and not check(mutant)
    except ValueError:
        red = mutant != text
    print("  %-4s %-62s mutant %s" % ("ok" if ok else "FAIL", name, "RED" if red else "SURVIVED"))
    if not ok or not red:
        FAILS.append(name)


def row_loop(t):
    body = between(t, "  for (int yy = 14; yy <= 77; yy++) {\n    const u16 bg", "    memcpy32(&vid_mem[yy * 240 + 12]")
    code = "\n".join(l.split("//")[0] for l in body.split("\n") if "/*" not in l)
    return "/" not in code and "%" not in code and "portrait_bg(" not in code


S, P, O, L = "pdna_summary.c", "pdna_pick.c", "pdna_origin_art.c", "pdna_layout.h"

pin("f2-1 the portrait is fetched before the pane is drawn", S,
    lambda t: before(between(t, "draw_left_ex(", "draw_left_conditional"), "pdna_origin_art_portrait(", "ui_panel("),
    "  pdna_origin_art_portrait(p, back, &art, &org);\n", "")
pin("f2-1 the pane is drawn before the card column is cleared", S,
    lambda t: before(between(t, "static bool render_card(", "static bool confirm_q("), "draw_left_conditional(p)", "pdna_summary_bg();"),
    "  bool dl_ran = draw_left_conditional(p);\n  VBlankIntrWait();                         /* B570: and the card column behind it */\n  pdna_summary_bg();",
    "  pdna_summary_bg();\n  bool dl_ran = draw_left_conditional(p);")
pin("f2-2 the portrait rows are ARM code in IWRAM (from ROM the beam catches the copy)", S,
    lambda t: 'static IWRAM_CODE __attribute__((target("arm"), long_call, noinline)) void portrait_rows(' in t,
    'static IWRAM_CODE __attribute__((target("arm"), long_call, noinline)) void portrait_rows(', 'static void portrait_rows(')
pin("f2-6 Pokerus on the pane only while active", S,
    lambda t: '(p->pokerus & 0x0F) ui_text(6, 140' in t,
    '(p->pokerus & 0x0F) ui_text(6, 140', '(p->pokerus) ui_text(6, 140')
pin("f2-6 the origin card says cured otherwise", S,
    lambda t: '"Pokerus" : "Pokerus cured"' in t, '"Pokerus cured"', '"Pokerus"')
pin("f2-7 type badges one row under the TID", S,
    lambda t: "type_badge(x + 46, y - 1, t1)" in t and "type_badge(x + 80, y - 1, t2)" in t and "y - 2, t" not in t,
    "type_badge(x + 80, y - 1, t2)", "type_badge(x + 80, y - 2, t2)")
pin("f2-7 the line under the EV hint", S,
    lambda t: "ui_hline(x, y - 1, 138, UI_BORDER)" in t,
    "ui_hline(x, y - 1, 138, UI_BORDER)", "ui_hline(x, y - 2, 138, UI_BORDER)")
pin("f2-8 no second Lv100 line at Lv99", S,
    lambda t: before(t, "if (p->level < 99) {", '"Lv100 +%lu"'), "if (p->level < 99) {", "{")
pin("f2-11 no origin data: no OT name and no ID", S,
    lambda t: "return !p->otName[0] && p->otId == 0;" in t and t.count("no_origin(p)") >= 4,
    "return !p->otName[0] && p->otId == 0;", "return !p->otName[0];")
pin("f2-2 the row loop has no division and no colour call", S, row_loop,
    "      sj += qstep; rem += rstep;", "      sj = (yy - top) * sh / ih;")
pin("f2-3 both pose sites are held inside the frame", S,
    lambda t: t.count("portrait_limit(&p_free, p_sw, p_sh, &wx, &sy, &dx, &dy);") == 2,
    "                                   if (!p_icon) portrait_limit", "                                   if (0) portrait_nolimit")
pin("f2-4 a Game Boy picture sits on white", S,
    lambda t: "const u16 bg = era ? 0x7FFF : s_portrait_bg[yy - 14];" in t and "ui_fill_rect(12, 14, 68, 64, 0x7FFF)" in t,
    "era ? 0x7FFF : s_portrait_bg[yy - 14]", "s_portrait_bg[yy - 14]")
pin("f2-5 the memo key holds the wanted picture", O,
    lambda t: "s_pmemo.back == ((back ? 1u : 0u) | ((s_pframe & 1u) << 1))" in t,
    "s_pmemo.back == ((back ? 1u : 0u) | ((s_pframe & 1u) << 1))", "s_pmemo.back == (back ? 1u : 0u)")
pin("f2-5 the wanted picture is reset right after its fetch", S,
    lambda t: before(between(t, "pdna_origin_art_set_frame(want);", "s_vsync();"), "portrait_sprite(", "pdna_origin_art_set_frame(0);"),
    "             pdna_origin_art_set_frame(0);\n", "")
pin("f2-9 a short selection bar has no frame", "ui.c",
    lambda t: "if (h <= 9 && fill == UI_SEL) border = fill;" in t, "h <= 9 && fill", "h <= 8 && fill")
pin("f2-10 the editor bar stays in its own row", "pdna_edit.c",
    lambda t: "ui_panel(2, y, 236, UI_ROW_H, UI_SEL" in t and "ui_fill_rect(2, y, 236, UI_ROW_H, UI_BG)" in t,
    "ui_panel(2, y, 236, UI_ROW_H", "ui_panel(2, y - 1, 236, 9")
pin("f2-13 the keyboard footer and title", "osk.c",
    lambda t: "ui_ptext_fit(2, 150, 236, warn ? UI_WARN : UI_DIM, warn ? warn : PDNA_OSK_FOOT)" in t
    and "ui_text(2, 1, UI_TITLE, p)" in t,
    "ui_text(2, 1, UI_TITLE, p)", "ui_text(2, 0, UI_TITLE, p)")
pin("f2-14 picker footers are drawn proportional", P,
    lambda t: all(k in t for k in ("PDNA_DEX_FOOT);", "PDNA_MOVE_FOOT);", "PDNA_ITEM_GB2_FOOT : PDNA_ITEM_FOOT);")),
    "PDNA_MOVE_FOOT);", '"A pick  L/R type  SEL find");')
pin("f2-14 the summary footer is drawn proportional", S,
    lambda t: "ui_ptext_fit(4, PDNA_SUM_FOOTER_Y, 232, UI_DIM, foot);" in t,
    "ui_ptext_fit(4, PDNA_SUM_FOOTER_Y, 232,", "ui_text(4, PDNA_SUM_FOOTER_Y,")
pin("f2-15 the species header has no 'sort:'", P,
    lambda t: '"[%s] %s  %d"' in t and "sort:%s" not in t, '"[%s] %s  %d"', '"[%s] sort:%s  %d"')
pin("f2-15 the dex types are right aligned, the words clipped before them", P,
    lambda t: before(between(t, "static void dex_header(", "ui_hline(0, 22"), "ui_ptext(tx, 12", "ui_ptext_fit(4, 12, left_w")
    and "left_w = tx - 4 - 6;" in t,
    "left_w = tx - 4 - 6;", "")
pin("f2-16 every species list asks for the types under the ceiling", P,
    lambda t: t.count("species_types(") >= 4 and "gen1_has_no_type(f - 5)" in t and "if (filter_usable(5 + t))" in t,
    "if (filter_usable(5 + t))", "if (t != 9)")
pin("f2-16 the move type cycle skips the missing types", P,
    lambda t: t.count("while (move_type_skipped(tf));") == 2, "while (move_type_skipped(tf));", "while (tf == 9);")
pin("f2-17 the Game Boy move header names the type", P,
    lambda t: '"MOVES 1-%u [%.3s] %s %d"' in t and 'siprintf(h, "MOVES [%.3s] %s %d", tf < 0 ? "All" : pk_type_name((uint8_t)tf),' in t,
    '"MOVES 1-%u [%.3s] %s %d"', '"MOVES 1-%u %s %d"')
pin("f2-18 id 0 is 'No item' with no description", P,
    lambda t: 'if (id == 0) { siprintf(out, "No item"); return; }' in t and 'if (id == 0) return "";' in t,
    'if (id == 0) return "";', "")
pin("f2-19 the old cursor is erased before the rows move", P,
    lambda t: before(between(t, "dex_scroll(int x0", "static void dex_header("), "dex_cell_grid(px, py, g_list[old_sel], bob);", "memcpy32("),
    "    dex_cell_grid(px, py, g_list[old_sel], bob);\n", "")
pin("f2-19 only a one-row grid move takes that path", P,
    lambda t: "const bool step = grid && !relist && valid && gen == ui_clear_gen() && view == prev_view &&" in t,
    "const bool step = grid && !relist &&", "const bool step = grid &&")

# f2-16: the two Gen 1 ceilings, each alone.
MAIN = r'''
int main(void) {
  int bad = 0;
  bad += !gen1_ceiling_of(151, 386);            /* the create picker's ceiling alone */
  bad += !gen1_ceiling_of(0, 151);              /* the dex's ceiling alone           */
  bad += gen1_ceiling_of(0, 386) || gen1_ceiling_of(251, 251);
  uint8_t a = 13, b = 8; gen1_types(81, &a, &b, 1); bad += b != 13;
  b = 8; gen1_types(82, &a, &b, 1); bad += b != 13;
  b = 8; gen1_types(81, &a, &b, 0); bad += b != 8;
  b = 2; gen1_types(16, &a, &b, 1); bad += b != 2;
  for (int t = 0; t < 18; t++) bad += !!gen1_has_no_type(t) != (t == 8 || t == 17);
  return bad != 0;
}
'''


def run_block(block):
    with tempfile.TemporaryDirectory() as d:
        c = pathlib.Path(d) / "g1.c"
        c.write_text("#include <stdint.h>\n" + block + MAIN)
        exe = str(pathlib.Path(d) / "g1")
        subprocess.run(["cc", "-std=c11", "-o", exe, str(c)], check=True)
        return subprocess.run([exe]).returncode == 0


src = read(P)
a = src.index("*/", src.index("GEN1-PURE BEGIN")) + 2
block = src[a:src.index("/* GEN1-PURE END */")]
both = "(create_max && create_max <= 151u) || dex_max <= 151"
ok = run_block(block)
for label, one in (("create only", "(create_max && create_max <= 151u)"), ("dex only", "dex_max <= 151")):
    assert both in block
    red = not run_block(block.replace(both, one))
    print("  %-4s %-62s mutant %s" % ("ok" if ok else "FAIL", "f2-16 either ceiling (" + label + ")", "RED" if red else "SURVIVED"))
    if not ok or not red:
        FAILS.append("f2-16 " + label)

print("host_b567_f2_sites_test:", "ok" if not FAILS else "FAIL " + ", ".join(FAILS))
sys.exit(1 if FAILS else 0)
