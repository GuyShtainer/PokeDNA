#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-PN1 sites pin: the see-through list panel on the Game Boy map views (Gen 2 pdna_gbmap2.c, Gen 1 pdna_gbmap.c) and the one
optional MlPanelEnv.erase hook (pdna_maplist.c) that Gen 3 never sets.

Pins (each has a named mutant that must go RED):
  * back-restores: B / full screen / failure put the map and the cursor back where the panel opened; only STAY leaves it at the row;
  * the markers are rebuilt after a flip (in the erase hook) and after the panel returns;
  * follow(load=true) only reads and paints into the shell's cells: no flush, paint, m3_ or tte_ call (no drawing during a transfer);
  * a flip from the panel goes through the lists' flip op, gated on can_edit (the view's own ed && app_can_edit());
  * the panel forces 1:1 (zoom level 0 and the scale mode off) before it opens, and restores both;
  * Gen 3 unchanged: pdna_map.c's env has no erase, pnl_clear keeps tte_erase_screen for the NULL hook.
Usage: host_p472pn1_sites_test.py [source-dir]       run the pins (default: this tree's source/)
       host_p472pn1_sites_test.py --mutants          also run every named mutant on a scratch copy (each must go RED)"""
import re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
FILES = ("pdna_gbmap2.c", "pdna_gbmap.c", "pdna_gbmaplist.c", "pdna_gbmaplist1.c", "pdna_maplist.c", "pdna_map.c")
T = {f: (SRCDIR / f).read_text() for f in FILES}
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return m.group(0) if m else ""


def nocomment(text):
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


for gen, f, pre, setlvl in (("Gen 2", "pdna_gbmap2.c", "gb2p", "gbmap2_set_level"), ("Gen 1", "pdna_gbmap.c", "gb1p", "gbmap_set_level")):
    print(f"{gen} panel ({f}):")
    t = T[f]
    run = nocomment(body("gbmap2_panel_run" if gen == "Gen 2" else "gbmap1_panel_run", t))
    follow = nocomment(body(pre + "_follow", t))
    erase = nocomment(body(pre + "_erase", t))
    check(all((run, follow, erase)), f"{gen}: panel_run, follow and erase hooks exist")
    # B / FULL / FAIL restore the opening map and cursor; STAY is the only exit that keeps the row
    check(re.search(r"if \(r != MLP_STAY\) \{", run) is not None and "MLP_BACK" not in run
          and "*h->cbx = obx; *h->cby = oby;" in run, f"{gen}: every exit but STAY restores the opening map and cursor (MLP_BACK never keeps the row)")
    # the opening viewport is restored inside that branch (a pan that only keeps the cursor in view is not enough)
    pan = "gbmap2_pan_to(gs, st, h->meta, ovx, ovy)" if gen == "Gen 2" else "gbmap_pan_to(gs, st, h->maptiles, ovx, ovy)"
    i_br = run.find("if (r != MLP_STAY) {")
    check(0 <= i_br < run.find(pan) < run.find("gbmk", i_br), f"{gen}: the viewport restore `{pan}` sits in the non-STAY branch, before the markers are rebuilt")
    # the zoom and the stretched mode are forced off before the panel, restored after
    check(re.search(r"if \(st->zlv != 0\) " + setlvl + r"\(gs, st, h->\w+, 0, obx, oby\);", run) is not None
          and run.find("gbscr_toggle_scale(gs)") < run.find("_panel(") and "if (oz != 0) " + setlvl in run
          and "if (osc != 0 && gb_scale_mode == 0) gbscr_toggle_scale(gs);" in run, f"{gen}: the panel forces 1:1 before it opens and restores zoom and stretch after")
    # markers rebuilt after the panel returns
    after = run[run.find("_panel("):]
    check(("gbmk2_build(" if gen == "Gen 2" else "gbmk_build(") in after, f"{gen}: the marker table is rebuilt after the panel returns")
    # post-flip rebuild lives in the erase hook
    check(re.search(r"if \(gbmaplist1?_take_flipped\(vc\)\) gbmk2?_build\(", erase) is not None, f"{gen}: the erase hook rebuilds the markers after a flip")
    # no drawing while a transfer may be running
    bad = [w for w in ("gbscr_flush", "_paint(", "m3_", "tte_", "ui_text", "ui_clear", "gbmk_draw", "overlay", "dim_rect") if w in follow]
    check(not bad, f"{gen}: follow() never draws ({bad or 'no flush/paint/m3_/tte_/ui_ call'}); only the erase hook flushes")
    check("gbscr_flush(h->gs, 0);" in erase and erase.find("_paint(") < erase.find("gbscr_flush") < erase.find("_overlay(") < erase.find("gbscr_dim_rect"),
          f"{gen}: the erase hook paints, flushes, redraws the overlay, then dims, in that order")
    check("&k_" + pre + "_env" in run and "can_edit," in run[run.find("_panel("):], f"{gen}: the panel gets the view's own can_edit and its env")

print("Lists' flip gate:")
for f, fn in (("pdna_gbmaplist.c", "gml_flip"), ("pdna_gbmaplist1.c", "g1l_flip")):
    fb = body(fn, T[f])
    check(fb.find("if (!c->can_edit) return false;") > 0 and fb.find("if (!c->can_edit) return false;") < fb.find("gbfl_set") if "gbfl_set" in fb else "if (!c->can_edit) return false;" in fb,
          f"{fn}: refuses a flip without can_edit before it touches a flag")

print("Gen 3 unchanged:")
ml = T["pdna_maplist.c"]
clear = nocomment(body("pnl_clear", ml))
check("if (env->erase) env->erase(ctx, 0, 0, 240, 160);" in clear and "else tte_erase_screen();" in clear, "pnl_clear: a NULL erase keeps tte_erase_screen (Gen 3's path)")
check("const MlPanelEnv env = { mlp_frame, mlp_follow, mlp_place, mlp_leave, mlp_back, mlp_widen, mlp_ask, 0, mlp_put };" in T["pdna_map.c"],
      "pdna_map.c's panel env sets no erase hook (erase stays NULL; B509-L3 adds the put hook after it)")
check("if (env->erase) pnl_all(" in ml and "if (env->erase) env->erase(ctx, 0, 0, 240, 160);" in ml, "the rest of the panel's erase-only branches are gated on env->erase")

MUTANTS = {
    # name: (file, old, new)
    "back-leaves-map-at-row-gen2": ("pdna_gbmap2.c", "  if (r != MLP_STAY) {                           /* B, full screen", "  if (r != MLP_STAY && r != MLP_BACK) {                           /* B, full screen"),
    "back-leaves-map-at-row-gen1": ("pdna_gbmap.c", "  if (r != MLP_STAY) {                           /* B, full screen", "  if (r != MLP_STAY && r != MLP_BACK) {                           /* B, full screen"),
    "no-marker-rebuild-after-flip-gen2": ("pdna_gbmap2.c", "  if (gbmaplist_take_flipped(vc)) gbmk2_build(h->s, h->game, h->st, h->mk);\n", ""),
    "no-marker-rebuild-after-flip-gen1": ("pdna_gbmap.c", "  if (gbmaplist1_take_flipped(vc)) gbmk_build(h->s, h->st, h->mk);\n", ""),
    "follow-draws-during-load-gen2": ("pdna_gbmap2.c", "    bool ok = gbmap2_switch_map(h->gs, st, &nm);\n", "    bool ok = gbmap2_switch_map(h->gs, st, &nm);\n    gbscr_flush(h->gs, 0);\n"),
    "follow-draws-during-load-gen1": ("pdna_gbmap.c", "    gbmk_build(h->s, st, h->mk);\n  }\n  *h->cbx = clampi(gbmap_block_of(t.x), 0, st->hdr.width - 1);", "    gbmk_build(h->s, st, h->mk);\n    gbscr_flush(h->gs, 0);\n  }\n  *h->cbx = clampi(gbmap_block_of(t.x), 0, st->hdr.width - 1);"),
    "flip-without-can_edit-gen2": ("pdna_gbmaplist.c", "  if (!c->can_edit) return false;                          /* the gate sits here too", "  if (0) return false;                          /* the gate sits here too"),
    "flip-without-can_edit-gen1": ("pdna_gbmaplist1.c", "  if (!c->can_edit) return false;                          /* the gate sits here too", "  if (0) return false;                          /* the gate sits here too"),
    "panel-at-zoom-without-forcing-1to1-gen2": ("pdna_gbmap2.c", "  if (st->zlv != 0) gbmap2_set_level(gs, st, h->meta, 0, obx, oby);\n", ""),
    "panel-at-zoom-without-forcing-1to1-gen1": ("pdna_gbmap.c", "  if (st->zlv != 0) gbmap_set_level(gs, st, h->maptiles, 0, obx, oby);\n", ""),
    "no-viewport-restore-gen2": ("pdna_gbmap2.c", "    (void)gbmap2_pan_to(gs, st, h->meta, ovx, ovy);   /* the opening viewport, not just a pan that keeps the cursor in view */\n", ""),
    "no-viewport-restore-gen1": ("pdna_gbmap.c", "    (void)gbmap_pan_to(gs, st, h->maptiles, ovx, ovy);   /* the opening viewport, not just a pan that keeps the cursor in view */\n", ""),
    "gen3-loses-tte_erase_screen": ("pdna_maplist.c", "  else tte_erase_screen();\n", "  else {}\n"),
    "gen3-calls-erase-hook": ("pdna_map.c", "const MlPanelEnv env = { mlp_frame, mlp_follow, mlp_place, mlp_leave, mlp_back, mlp_widen, mlp_ask, 0, mlp_put };", "const MlPanelEnv env = { mlp_frame, mlp_follow, mlp_place, mlp_leave, mlp_back, mlp_widen, mlp_ask, mlp_back, mlp_put };"),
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

print("host_p472pn1_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
