#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B509-L3 sites pin: the A2 see-through map-lists panel's behaviours that live in code the host cannot compile
(pdna_map.c, pdna_maplist.c, pdna_gbmap.c). Each pin has a named mutant that must go RED.
Usage: host_b509l3_sites_test.py [source-dir]   |   --mutants   also runs every mutant on a scratch copy."""
import subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
FILES = ("pdna_map.c", "pdna_maplist.c", "pdna_gbmap.c", "pdna_gbmap2.c", "pdna_layout.h")
T = {f: (SRCDIR / f).read_text() for f in FILES}
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(f, sig):
    i = T[f].index(sig)
    return T[f][i:i + 1400]


flip = body("pdna_map.c", "ml3_flip(")
check("if (!app_can_edit()) return false;" in flip and flip.index("app_can_edit") < flip.index("pk_flag_set") if "pk_flag_set" in flip else "if (!app_can_edit()) return false;" in flip,
      "M8: ml3_flip refuses on a read-only session before any flag is touched")
check("r->flag == ML_FIXED_FLAG || ML_ROW_CLASS(r) == ML_C_FIXED) return false;" in flip, "B2: ml3_flip refuses a FIXED row (no hide flag to flip)")
check('PDNA_ML_S_GIVEN_HUD : PDNA_ML_S_READY' in T["pdna_map.c"] and 'PDNA_ML_S_GIVEN_HUD     "given today"' in T["pdna_layout.h"], 'HUD: a gift reads "given today" / "ready"')
check("? PDNA_A2_W_FIXED : 0;" in T["pdna_map.c"], "HUD: an always-here object reads fixed, never hidden")
ml = T["pdna_maplist.c"]
check("if (!m->started) {" in ml and "m->flt[l].where = ML_WHERE_MAP;" in ml and "m->started = 1;" in ml, '"this map" is the first panel of a visit only (kept after)')
check("void maplist_visit_reset(void) { memset(&s_ml, 0, sizeof s_ml); }" in ml, "a new visit forgets filters and the started flag")
check("maplist_visit_reset();" in T["pdna_map.c"], "map_view starts a visit fresh")
check("m->flt[list].kind = 0;" in ml, "the full-screen lists drop a panel tab's People group")
check("if (kind >= ML_SW_EXPLAIN_FROM) { dlg_text(&d, kind, 0);" in ml, "explain kinds (incl. FIXED) show their text and never flip")
check("if (kind == ML_SW_GIFT_MON) {" in ml and "PDNA_ML_DLG_SURE_T" in ml, "a Pokemon gift gets a second confirm")
gb = T["pdna_gbmap.c"]
check("gb1p_erase, gb1p_put };" in gb, "Gen 1 panel env: erase then put, in struct order")
check("gbscr_dim_rect(0, 0, PDNA_A2_DIM_W, PDNA_A2_DIM_H, 1);" in gb and "ui_fill_rect(0, PDNA_A2_DIM_H, 240, 160 - PDNA_A2_DIM_H, RGB15(1, 2, 4));" in gb, "Gen 1 panel dims the 128x144 block and solids the legend strip only")

check("gbscr_dim_rect(PDNA_A2_DIM_W, 0, 240, 16, 2);" in gb, "B509-R1: Gen 1 tones the whole top row right of the block (x1 = 240), not just to x=168")
g2 = T["pdna_gbmap2.c"]
check("gb2p_erase, gb2p_put };" in g2, "B509-R1: Gen 2 panel env: erase then put, in struct order (Gold/Crystal draw the A2 colours)")
check("void pdna_gbmap_gen2(GbSession* s, bool can_edit) {" in g2 and "maplist_visit_reset();" in g2[g2.index("void pdna_gbmap_gen2(GbSession* s, bool can_edit) {"):][:1800],
      "B509-R1: a Gen 2 map visit starts with maplist_visit_reset()")

MUTANTS = {
    "gb1-top-row-strip-stops-at-168": ("pdna_gbmap.c", "gbscr_dim_rect(PDNA_A2_DIM_W, 0, 240, 16, 2);", "gbscr_dim_rect(PDNA_A2_DIM_W, 0, 168, 16, 2);"),
    "gb2-env-put-in-erase-slot": ("pdna_gbmap2.c", "gb2p_erase, gb2p_put };", "gb2p_erase, 0, gb2p_put };"),
    "gb2-visit-never-resets": ("pdna_gbmap2.c", "  maplist_visit_reset();                           /* B509-R1", "  /* B509-R1"),
    "flip-ignores-read-only": ("pdna_map.c", "  if (!app_can_edit()) return false;                 /* M8", "  /* M8"),
    "flip-fixed-row": ("pdna_map.c", "r->flag == ML_FIXED_FLAG || ML_ROW_CLASS(r) == ML_C_FIXED) return false;", "0) return false;"),
    "hud-fixed-reads-hidden": ("pdna_map.c", "? PDNA_A2_W_FIXED : 0;", "? 0 : 0;"),
    "hud-word-changed": ("pdna_layout.h", '"given today"', '"hidden"'),
    "hud-gift-reads-hidden": ("pdna_map.c", "PDNA_ML_S_GIVEN_HUD : PDNA_ML_S_READY", "PDNA_ML_S_READY : PDNA_ML_S_READY"),
    "second-open-forgets-this-map": ("pdna_maplist.c", "if (!m->started) {", "if (1) {"),
    "new-visit-keeps-old-filter": ("pdna_maplist.c", "void maplist_visit_reset(void) { memset(&s_ml, 0, sizeof s_ml); }", "void maplist_visit_reset(void) { }"),
    "map-view-never-resets": ("pdna_map.c", "  maplist_visit_reset();", "  /* no reset */"),
    "list-screen-keeps-tab-kind": ("pdna_maplist.c", "m->flt[list].kind = 0;", "/* kept */"),
    "fixed-opens-the-flip": ("pdna_maplist.c", "if (kind >= ML_SW_EXPLAIN_FROM) {", "if (kind > ML_SW_FIXED) {"),
    "gift-mon-one-confirm": ("pdna_maplist.c", "if (kind == ML_SW_GIFT_MON) {", "if (0) {"),
    "gb1-env-put-in-erase-slot": ("pdna_gbmap.c", "gb1p_erase, gb1p_put };", "gb1p_erase, 0, gb1p_put };"),
    "gb1-dims-the-whole-screen": ("pdna_gbmap.c", "gbscr_dim_rect(0, 0, PDNA_A2_DIM_W, PDNA_A2_DIM_H, 1);", "gbscr_dim_rect(0, 0, 240, 160, 1);"),
}
if "--mutants" in sys.argv:
    print("mutants:")
    (ROOT / "tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (f, old, new) in MUTANTS.items():
            if T[f].count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {T[f].count(old)} times")
                continue
            d = Path(td) / name
            d.mkdir()
            for g in FILES:
                (d / g).write_text(T[g].replace(old, new) if g == f else T[g])
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(d)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")

print("host_b509l3_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
