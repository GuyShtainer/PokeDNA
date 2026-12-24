#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b567_f1b_sites_test.py -- lane B567-F1b's source pins. Every pin is checked on the real source and on an
in-memory MUTANT; a pin green on its mutant is a defect."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOX = (ROOT / "source" / "pdna_box.c").read_text(encoding="utf-8")
fails = []


def body(text, signature):
    """The function that starts with `signature`, up to its closing brace in column 0."""
    start = text.index(signature)
    return text[start:text.index("\n}\n", start)]


def code(text):
    """text without comments (the sources quote code in them)."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def pin(name, mutate, check, text):
    """check(text) holds on the real source and fails on mutate(text); the mutant must really differ."""
    mutant = mutate(text)
    if mutant == text:
        fails.append(f"{name}: the mutant changes nothing")
    elif not check(text):
        fails.append(f"{name}: RED on real source")
    elif check(mutant):
        fails.append(f"{name}: mutant SURVIVED")
    else:
        print(f"  mutant {name}: RED")


# f1b-a: the party popup owns the hand. With the caller's tab still focused, oam_sync drew it on the PARTY tab while
# the grid cell under an unseen cursor was the one A acted on.
def overlay(t):
    return body(t, "static int party_strip_overlay(")


def tab_cleared_before_the_loop(t):
    f = overlay(t)
    return "\n  s_tab_focus = -1;\n" in f[:f.index("  for (;;) {")]


pin("the popup takes the hand off the tab", lambda t: t.replace("\n  s_tab_focus = -1;\n  boxoam_strip_open(", "\n  boxoam_strip_open("),
    tab_cleared_before_the_loop, BOX)
pin("the popup puts the tab back", lambda t: t.replace("  s_tab_focus = tab_was;\n", ""),
    lambda t: "const int tab_was = s_tab_focus;" in overlay(t) and "out:\n  s_tab_focus = tab_was;\n" in overlay(t), BOX)
pin("no way out skips the restore", lambda t: t.replace("if (n < 1) goto out;", "if (n < 1) return 0;"),
    lambda t: len(re.findall(r"\breturn\b[^;\n]*;", code(overlay(t)).split("boxoam_strip_open(PDNA_PCP_OCCLUDE_X0", 1)[1])) == 1, BOX)

REOPEN = "false, false, false);  /* box grid/banner/footer stay alive"
pin("a reload under the popup is covered again", lambda t: t.replace("    boxoam_strip_open(PDNA_PCP_OCCLUDE_X0, PDNA_PCP_OCCLUDE_X1);   /*", "    /*"),
    lambda t: REOPEN in t and "boxoam_strip_open(" in overlay(t).split(REOPEN, 1)[1].split("pcp_glove(sel, rows);", 1)[0], BOX)

# f1b-b: tab 0 lies under the left pane, so no key may focus it.
pin("LEFT and RIGHT only reach drawn tabs (both handlers)", lambda t: t.replace("return tab == 1 ? 2 : 1;", "return tab == 1 ? 2 : 0;"),
    lambda t: "return tab == 1 ? 2 : 1;" in t and t.count("s_tab_focus = tab_other(s_tab_focus);") == 2
    and not re.search(r"s_tab_focus = \(?s_tab_focus [+>-]", t), BOX)

# f1b-c: the hand on a top tab is not cut at the top of the screen.
OAM = (ROOT / "source" / "box_oam.c").read_text(encoding="utf-8")
pin("the tab hand is kept on the screen", lambda t: t.replace("if (title_row >= 2 && *hy < 0) *hy = 0;", ""),
    lambda t: "if (title_row >= 2 && *hy < 0) *hy = 0;" in body(t, "static void tab_glove_xy("), OAM)

# f1b-d: nothing paints a tab where the pane is (it showed for the frames draw_left spends reading the portrait).
pin("no PKMN DATA tab under the pane", lambda t: t.replace("  draw_pane_edge();\n", '  draw_tab(0, PANEL_W + 1, "PKMN DATA", true);\n'),
    lambda t: "draw_tab(0," not in code(t) and t.count("  draw_pane_edge();\n") == 2, BOX)

# f1b-e: the two columns right of the 160 px wallpaper are painted on every repaint.
pin("the wallpaper's right edge is painted", lambda t: t.replace("if (w > 160) ui_fill_rect(x + 160, y, w - 160, h, UI_BG);", ""),
    lambda t: "if (w > 160) ui_fill_rect(x + 160, y, w - 160, h, UI_BG);" in
    body(t, "static void draw_wallpaper(int wp, int x, int y, int w, int h) {").split("if (!tiles || !map)", 1)[0], BOX)

# f1b-f: an egg is named EGG in the pane, and a Gen-2 egg goes on to a picture.
pin("the pane names an egg EGG", lambda t: t.replace("(p->isEgg && !p->isBadEgg) ? PDNA_BOX_EGG_NAME : ", ""),
    lambda t: "(p->isEgg && !p->isBadEgg) ? PDNA_BOX_EGG_NAME : p->nickname[0]" in body(t, "static void draw_left(const PkMon* p) {"), BOX)
ART = (ROOT / "source" / "pdna_origin_art.c").read_text(encoding="utf-8")
pin("a Gen-2 egg cell gets a picture", lambda t: t.replace(" && hint_gen != PDNA_GEN2) {", ") {"),
    lambda t: "if (m->isEgg && !m->isBadEgg && hint_gen != PDNA_GEN2) {" in
    body(t, "int pdna_origin_art_portrait_hint("), ART)

# f1b-g: registering a ROM forgets the sprite banks remembered from the last one.
SPR = (ROOT / "source" / "rom_gbsprite.c").read_text(encoding="utf-8")
SRC = (ROOT / "source" / "gb_art_source.c").read_text(encoding="utf-8")
pin("a registration forgets the banks", lambda t: t.replace("  rom_gbsprite_forget_banks();", ""),
    lambda t: "rom_gbsprite_forget_banks();" in code(body(t, "GbArtRegStatus gb_art_register(").split("if (!path || !path[0])", 1)[0]), SRC)
pin("forget clears the memo", lambda t: t.replace("{ s_bank_memo.id_hash = 0; }", "{ }"),
    lambda t: "void rom_gbsprite_forget_banks(void) { s_bank_memo.id_hash = 0; }" in t, SPR)

# step 1: the ROM wallpaper draws no title plate (map rows 0..2 become backdrop).
pin("no title plate under the strip", lambda t: t.replace("  e = rom_wallpaper_box_entry(e, ty);", ""),
    lambda t: "e = rom_wallpaper_box_entry(e, ty);" in body(t, "static bool wp_rom_cell(").split("rom_wallpaper_cell_key(", 1)[0], BOX)

# step 2 (f1-15): a Walda wallpaper depends on the save, so it is never cached, and its colours and icon are set
# before anything is read.
pin("a Walda wallpaper is not cached", lambda t: t.replace("  if (wp >= ROM_WP_COUNT) return;\n  uint8_t* t = boxoam_wp_cache();", "  uint8_t* t = boxoam_wp_cache();"),
    lambda t: "if (wp >= ROM_WP_COUNT) return;" in body(t, "static void wp_cache_store(").split("boxoam_wp_cache()", 1)[0], BOX)
pin("a Walda wallpaper is not loaded from the cache", lambda t: t.replace("  if (wp >= ROM_WP_COUNT) return false;     /*", "  /*"),
    lambda t: "if (wp >= ROM_WP_COUNT) return false;" in body(t, "static bool wp_cache_load(").split("boxoam_wp_cache()", 1)[0], BOX)
pin("the save's colours and icon are set before the reads", lambda t: t.replace("    rom_wallpaper_set_walda(col, app_walda_icon());\n", ""),
    lambda t: "rom_wallpaper_set_walda(col, app_walda_icon());" in body(t, "static bool wp_rom_stage(").split("wp_cache_load(", 1)[0], BOX)

if fails:
    print("FAIL host_b567_f1b_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_b567_f1b_sites_test: all pins green and every mutant red")
