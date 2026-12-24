#!/usr/bin/env python3
"""B567-F5 text-level pins for the leftover fixes that are not strings (each shown RED on a mutant every run):
  M1 the map-list window keeps map sprites off window 1 (the legend strip)
  M2 the map-list progress line repaints every 16th map and on the last one
  I1 the split item view's name ends inside its selection bar
  D1 the GB dex portrait page fills the whole frame; D2 an unseen entry shows ????? on both sides
  G1 the no-ROM Game Boy map page draws neither a ROM name nor a map count"""
import os, re, sys
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "source")
NAMES = ("pdna_map.c", "pdna_pick.c", "pdna_gbmapinfo.c")
SRC = {n: open(os.path.join(R, n)).read() for n in NAMES}


def split_fits(p):
    cw = re.search(r"case IV_SPLIT: \*cols = 1; \*cw = (\d+);", p)
    tx = re.search(r"ui_ptext_fit\(x \+ (\d+), y \+ 8, (\d+), UI_TEXT, lbl\);", p)
    return bool(cw and tx and int(tx[1]) + int(tx[2]) <= int(cw[1]) - 1 and int(cw[1]) + 2 <= 122)


def checks(s):
    m, p, g = s["pdna_map.c"], s["pdna_pick.c"], s["pdna_gbmapinfo.c"]
    return {
        "M1 sprites off window 1 in the list modes": "mgfx_panel_win(mode);\n  if (mode >= 1) REG_WININ &= ~(WIN_OBJ << 8);" in m,
        "M2 progress every 16th and last": "if (done % 16 && done != total) return;" in m,
        "I1 split name inside the bar": split_fits(p),
        "D1 GB page fills the frame": "if (art.gen != PDNA_GEN3) ui_fill_rect(12, 14, 68, 64, 0x7FFF);" in p,
        "D2 unseen name hidden on the right": 'ui_ptext_fit(100, 20, 136, UI_TITLE, st ? pk_species_name(in) : "?????");' in p,
        "G1 no-ROM page skips ROM and count": "if (in->ok || !in->err || strcmp(in->err, PDNA_GBINFO_NO_ROM) != 0) {" in g,
    }


MUTANTS = [
    ("M1", "pdna_map.c", "REG_WININ &= ~(WIN_OBJ << 8);", "REG_WININ &= ~(WIN_OBJ << 0);"),
    ("M2", "pdna_map.c", "if (done % 16 && done != total) return;", "if (done % 16) return;"),
    ("I1", "pdna_pick.c", "*cw = 119;", "*cw = 116;"),
    ("D1", "pdna_pick.c", "ui_fill_rect(12, 14, 68, 64, 0x7FFF);", "ui_fill_rect(ax, ay, art.w, art.h, 0x7FFF);"),
    ("D2", "pdna_pick.c", 'UI_TITLE, st ? pk_species_name(in) : "?????");', "UI_TITLE, pk_species_name(in));"),
    ("G1", "pdna_gbmapinfo.c", "strcmp(in->err, PDNA_GBINFO_NO_ROM) != 0", "1"),
]

bad = [k for k, v in checks(SRC).items() if not v]
for k in bad:
    print("FAIL", k)
for tag, name, a, b in MUTANTS:
    if SRC[name].count(a) != 1:
        print("FAIL mutant target not found:", tag); bad.append(tag); continue
    red = [k for k, v in checks(dict(SRC, **{name: SRC[name].replace(a, b)})).items() if not v]
    ok = any(k.startswith(tag) for k in red)
    print(("ok   " if ok else "FAIL ") + f"mutant {tag}: red={red}")
    if not ok:
        bad.append(tag)
if bad:
    sys.exit(1)
print("host_b567_f5_sites_test: all pins green on source and red on mutants")
