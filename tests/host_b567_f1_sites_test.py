#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b567_f1_sites_test.py -- lane B567-F1's source pins and compile mutants. Every pin is checked on the real source
and on an in-memory MUTANT; a pin green on its mutant is a defect.

  f1-1  tests/host_box_keys_test.c passes as is and FAILS built with -DMUT_ORDER, -DMUT_ON or -DMUT_PREV"""
import re
import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOX = (ROOT / "source" / "pdna_box.c").read_text(encoding="utf-8")
fails = []


def compile_mutants(test, sources, defines):
    """Build tests/<test> plain (must pass) and once per define (must fail)."""
    with tempfile.TemporaryDirectory() as d:
        for define in [None, *defines]:
            exe = str(Path(d) / (define or "plain"))
            cmd = ["cc", "-std=c11", "-Wall", "-Wextra", "-I", str(ROOT / "source"), str(ROOT / "tests" / test),
                   *[str(ROOT / s) for s in sources], "-o", exe]
            if define:
                cmd.insert(1, "-D" + define)
            if subprocess.run(cmd, capture_output=True).returncode:
                fails.append(f"{test} {define or 'plain'}: does not build")
                continue
            ran = subprocess.run([exe], capture_output=True).returncode
            if not define and ran:
                fails.append(f"{test}: RED on real source")
            elif define and not ran:
                fails.append(f"{test}: mutant {define} SURVIVED")
            elif define:
                print(f"  mutant {define}: RED")


compile_mutants("host_box_keys_test.c", ["source/chord.c"], ["MUT_ORDER", "MUT_ON", "MUT_PREV", "MUT_UNCHORD"])


def header_mutant(tag, old, new):
    """host_box_keys_test.c against a box_keys.h with one rule broken: it must fail."""
    with tempfile.TemporaryDirectory() as d:
        text = (ROOT / "source" / "box_keys.h").read_text()
        if text.count(old) != 1:
            fails.append(f"header mutant {tag}: its text is not in box_keys.h exactly once")
            return
        (Path(d) / "box_keys.h").write_text(text.replace(old, new))
        exe = str(Path(d) / "t")
        cmd = ["cc", "-std=c11", "-I", d, "-I", str(ROOT / "source"), str(ROOT / "tests" / "host_box_keys_test.c"),
               str(ROOT / "source" / "chord.c"), "-o", exe]
        if subprocess.run(cmd, capture_output=True).returncode:
            fails.append(f"header mutant {tag}: does not build")
        elif not subprocess.run([exe], capture_output=True).returncode:
            fails.append(f"header mutant {tag} SURVIVED")
        else:
            print(f"  mutant {tag}: RED")


header_mutant("a waiting A drops Bank to PC", "may_a && (st & BOXQ_FROM_PC) && (st & BOXQ_ON_PC)", "may_a && (st & BOXQ_ON_PC)")
header_mutant("a waiting A drops a block", "BOXQ_TABS | BOXQ_CHUNK | ", "BOXQ_TABS | ")
header_mutant("give mode unfiltered", "if (st & BOXQ_GIVE) return 0;", "")
header_mutant("forget keeps q[1]", "  k->q[1] = 0;\n}", "}")



# f1-2: the bank-map memo. The checks live in host_gbscan_test.c (part_b_f1_memo, D2); each mutant must turn it red.
GBSCAN = ["source/rom_gbicon.c", "source/rom_gbui.c", "source/gb_shapescan.c", "source/gb_sprite_codec.c", "lib/fatfs/ff.c",
          "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c"]
COPY = "memcpy(gs->bank_map, s_bank_memo.bank_map, sizeof gs->bank_map);"


def gbscan_mutant(tag, name, old, new):
    with tempfile.TemporaryDirectory() as d:
        for f in ("rom_gbsprite.c", "rom_gbsprite.h", "rom_gbsprite_known.h"):
            text = (ROOT / "source" / f).read_text()
            if f == name:
                if text.count(old) != 1:
                    fails.append(f"gbscan mutant {tag}: its text is not in {name} exactly once")
                    return
                text = text.replace(old, new)
            (Path(d) / f).write_text(text)
        exe = str(Path(d) / "t")
        cmd = ["cc", "-std=c11", "-DFF_USE_MKFS=1", "-DROM_GBSPRITE_JOB_COUNTERS=1", "-Dsiprintf=sprintf",
               "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf", "-I", d, "-I", str(ROOT / "tests" / "hostfat"),
               "-I", str(ROOT / "tests"), "-I", str(ROOT / "lib" / "fatfs"), "-I", str(ROOT / "source"),
               str(ROOT / "tests" / "host_gbscan_test.c"), str(Path(d) / "rom_gbsprite.c"),
               *[str(ROOT / s) for s in GBSCAN], "-o", exe]
        roms = os.environ.get("PDNA_ROMS")
        if roms:
            cmd.insert(1, f'-DPDNA_ROMS="{roms}"')
        if subprocess.run(cmd, capture_output=True).returncode:
            fails.append(f"gbscan mutant {tag}: does not build")
        elif not subprocess.run([exe], capture_output=True, cwd=str(ROOT)).returncode:
            fails.append(f"gbscan mutant {tag} SURVIVED")
        else:
            print(f"  mutant {tag}: RED")


roms_dir = Path(os.environ.get("PDNA_ROMS") or ROOT.parent.parent / "roms")
if (roms_dir / "gb" / "Gold.gbc").exists() and (roms_dir / "gb" / "Crystal.gbc").exists():
    gbscan_mutant("memo ignores id_hash", "rom_gbsprite.c",
                  "s_bank_memo.id_hash == gs->id_hash)", "s_bank_memo.id_hash)")
    gbscan_mutant("memo copies bank_ok", "rom_gbsprite.c", COPY, "{ " + COPY + " gs->bank_ok = 0xFFFFFFFFu; }")
    gbscan_mutant("Gold row 0x13 back to 0x13", "rom_gbsprite_known.h", "18,31,32,", "18,19,32,")
    gbscan_mutant("old .loc keeps its default map", "rom_gbsprite.c",
                  "memcpy(gs->bank_map, row->bank_map, sizeof gs->bank_map);", ";")
    gbscan_mutant("a wrong memory skips the default bank", "rom_gbsprite.c",
                  "def = gs->pic_ptrs / GB_BANK + i;", "def = 0;")
else:
    print("  f1-2 gbscan mutants: SKIP (no Gold/Crystal dump)")


# f1-4: the pane asks for the portrait with the slot's generation, the same hint the icon path uses.
BOX = (ROOT / "source" / "pdna_box.c").read_text()
ART = (ROOT / "source" / "pdna_origin_art.c").read_text()


def pin(name, ok_on):
    """ok_on(text) -> bool, checked on the real source and once on the mutant given with it."""
    text, mutate, check = ok_on
    if not check(text):
        fails.append(f"pin {name}: RED on real source")
        return
    bad = mutate(text)
    if bad == text or check(bad):
        fails.append(f"pin {name}: mutant SURVIVED")
    else:
        print(f"  pin {name}: green, mutant RED")


pin("pane portrait is hinted", (BOX, lambda t: t.replace("portrait_hint(p, 0, hint,", "portrait_hint(p, 0, 0,"),
                                lambda t: "pdna_origin_art_portrait_hint(p, 0, hint, art, 0);" in t and
                                "pdna_origin_box_gen((int)(p - g_box))" in t))
pin("the hint reaches the router", (ART, lambda t: t.replace("m ? hint_gen : 0, o);", "0, o);"),
                                    lambda t: "pdna_origin_of_hint(m, m ? hint_gen : 0, o);" in t))



# f1-3: a box flip never shows an empty pane or name strip.
def body(t, head):
    a = t.index(head)
    return t[a:t.index("\n}\n", a)]


def before(t, head, first, then):
    b = body(t, head)
    return first in b and then in b and b.index(first) < b.index(then)


DL, RF = "static void draw_left(const PkMon* p) {", "static void render_full(BoxSource* src"
FETCH = "  if (mon && !defer) draw_left_fetch(p, &art);"
PANEL = "  ui_panel(0, 0, PANEL_W, 160"
pin("the portrait is fetched before the pane is wiped",
    (BOX, lambda t: t.replace(FETCH + "\n", "").replace(PANEL, PANEL + ");\n" + FETCH + "\n  (void)(0", 1),
     lambda t: before(t, DL, "draw_left_fetch(", "ui_panel(")))
BANNER = "  draw_box_banner(src, box, on_title);"
pin("the name strip follows the wallpaper",
    (BOX, lambda t: t.replace(BANNER, "", 1).replace("  blocked_cells(src, box);", BANNER + "\n  blocked_cells(src, box);", 1),
     lambda t: before(t, RF, "draw_box_banner(", "era_cells(")))
pin("the wallpaper's strip rows come last", (BOX, lambda t: t.replace("(n + 2) % 18", "n % 18"),
                                            lambda t: "const int ty = (n + 2) % 18;" in t))
pin("a key loop forgets the pane", (BOX, lambda t: t.replace("s_pane_key = 0; s_owed_gen = 0; }", "s_owed_gen = 0; }"),
                                    lambda t: "void rp_forget(void) { box_keys_forget(&s_keys); s_pane_key = 0; s_owed_gen = 0; }" in t))
pin("a matching pane is kept", (BOX, lambda t: t.replace("s_pane_key != pane_key(pane)", "1"),
                                lambda t: "if (s_pane_key == 0u || s_pane_key != pane_key(pane)) {" in body(t, RF)))


# f1-5..f1-9: the small pane fixes.
pin("the white page fills the frame", (BOX, lambda t: t.replace("ui_fill_rect(6, 16, 64, 64, ERA", "ui_fill_rect(ax, ay, art->w, art->h, ERA"),
                                       lambda t: "ui_fill_rect(6, 16, 64, 64, ERA_PAGE_WHITE);" in t))
pin("no gender on a Gen 1 record", (BOX, lambda t: t.replace('gen1 ? "" : gender_str(p->gender)', "gender_str(p->gender)"),
                                    lambda t: 'gen1 ? "" : gender_str(p->gender)' in t))
pin("no item line on a Gen 1 record", (BOX, lambda t: t.replace('if (!gen1) ui_text(4, 128', "ui_text(4, 128"),
                                       lambda t: 'if (!gen1) ui_text(4, 128, UI_DIRCLR, "Item");' in t and
                                       "  if (gen1) {\n" in body(t, DL)))
pin("the CANCEL stop says so", (BOX, lambda t: t.replace("focus != PCP_FOCUS_GRID && sel >= rows", "0"),
                                lambda t: "if (focus != PCP_FOCUS_GRID && sel >= rows) {" in t))
pin("the gutter is filled on every build", (BOX, lambda t: t.replace(
    "  if (!clear) ui_fill_rect(PANEL_W, WP_Y", "#ifdef PDNA_DELTA\n  if (!clear) ui_fill_rect(PANEL_W, WP_Y"),
    lambda t: "* Re-fill it on every non-clearing repaint. */\n  if (!clear) ui_fill_rect(PANEL_W, WP_Y" in t))


# f1-10..f1-12: the hands.
OAM = (ROOT / "source" / "box_oam.c").read_text()
pin("the title glove clears the printed title", (BOX, lambda t: t.replace("return s_banner_w;", "return WP_W - 28;"),
                                                 lambda t: "if (title_row == 1) return s_banner_w;" in t and
                                                 "s_banner_w = (uint8_t)(pw + tw);" in t))
pin("the glove stays on screen", (OAM, lambda t: t.replace("if (*hx + 32 > limit) {", "if (0) {"),
                                  lambda t: "if (*hx + 32 > limit) {" in t))
pin("the top party glove is not cut", (BOX, lambda t: t.replace("if (gy < 0) gy = 0;", ""),
                                       lambda t: before(t, "static void pcp_glove(", "if (gy < 0) gy = 0;", "boxoam_panel_glove(")))
pin("the carried mon rides 2 rows under the fist", (OAM, lambda t: t.replace("iy = fy + 2;", "iy = fy + 4;"),
                                                    lambda t: "int ix = fx - 3 + 0, iy = fy + 2;" in t))

# f1-13: the footers are the layout macros, drawn in the proportional face.
pin("the footer is drawn proportional", (BOX, lambda t: t.replace("ui_ptext_fit(WP_X + 2, 152, 160, ", "ui_text(WP_X + 2, 152, "),
                                         lambda t: "ui_ptext_fit(WP_X + 2, 152, 160, RGB15(31, 31, 31), f);" in t))
pin("the grid footer is the macro", (BOX, lambda t: t.replace("PDNA_BOX_FOOT_BANK : PDNA_BOX_FOOT_PC", '"A menu  SEL  L/R  B" : "A menu  UP  SEL  B"'),
                                     lambda t: "f = is_bank ? PDNA_BOX_FOOT_BANK : PDNA_BOX_FOOT_PC;" in t))

# f1-1 after the as-built review.
pin("the window opens on the last poll", (BOX, lambda t: t.replace("box_keys_open(&s_keys, (uint16_t)(key_curr_state() & KEY_MASK));", "box_keys_open(&s_keys, (uint16_t)(~REG_KEYINPUT & KEY_MASK));"),
                                          lambda t: "box_keys_open(&s_keys, (uint16_t)(key_curr_state() & KEY_MASK));" in t))
for flag, test in (("GIVE", "give_live(src)"), ("TABS", "s_tab_focus >= 0"), ("CHUNK", "s_ch_hold"),
                   ("ITEM_HELD", "s_item_held"), ("ITEM_MODE", "s_cur_mode == CM_ITEM"), ("HOLDING", "s_holding"),
                   ("FROM_PC", "s_orig_scope == BOXSCOPE_PC"), ("ON_PC", "src->scope == BOXSCOPE_PC")):
    want = re.compile(r"if \(%s\)\s+st \|= BOXQ_%s;" % (re.escape(test), flag))
    pin("the filter is told " + flag, (BOX, lambda t, w=want: w.sub("", t), lambda t, w=want: bool(w.search(t))))
pin("a queued L or R alone lets the old SELECT go", (BOX, lambda t: t.replace("chord.down = 0;", ";"),
                                                     lambda t: "if (box_keys_unchorded(queued, cf)) chord.down = 0;" in t))
pin("a Bank box switch forgets", (BOX, lambda t: t.replace("if (bank) rp_forget(); else rp_open();", "rp_open();"),
                                  lambda t: "static void __attribute__((noinline)) rp_switch(bool bank) { if (bank) rp_forget(); else rp_open(); }" in t))
pin("a box switch is blind before the box is loaded", (BOX, lambda t: t.replace("rp_switch(src->scope == BOXSCOPE_BANK); \\", " \\"),
                                                     lambda t: re.search(r"rp_switch\(src->scope == BOXSCOPE_BANK\); \\\n\s*uint8_t\* nr__ = src->records\(nb__\);", t) is not None))
pin("a Game Boy box switch keeps the window", (BOX, lambda t: t.replace("rp_switch(src->scope == BOXSCOPE_BANK)", "rp_switch(src->is_bank)"),
                                              lambda t: "rp_switch(src->scope == BOXSCOPE_BANK)" in t))
OWED = re.compile(r"rp_open\(\);\n      draw_left_owed\(&g_box\[s_hover_cur\]\);")
pin("the owed portrait does not wipe the pane", (BOX, lambda t: OWED.sub("rp_open();\n      draw_left(&g_box[s_hover_cur]);", t),
                                                lambda t: bool(OWED.search(t))))
pin("a popup over the pane gets it repainted whole", (BOX, lambda t: t.replace("s_pane_key = 0; s_owed_gen = 0; }", "s_pane_key = 0; }"),
                                                     lambda t: "s_pane_key = 0; s_owed_gen = 0; }" in t))
pin("the owed portrait is a blind window", (BOX, lambda t: OWED.sub("draw_left_owed(&g_box[s_hover_cur]);", t),
                                            lambda t: bool(OWED.search(t))))

REPAINT = re.compile(r'msg_wait\("NO BOX NAMES"[^\n]*\n\s*boxoam_resume\(\);\n\s*s_oam_reload = true; need_full = true;')
pin("the title-row NO BOX NAMES dialog is repainted away", (BOX, lambda t: REPAINT.sub(lambda m: m.group(0).replace("need_full = true;", ";"), t),
                                                           lambda t: bool(REPAINT.search(t))))

if fails:
    print("FAIL host_b567_f1_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_b567_f1_sites_test: all pins green and every mutant red")
