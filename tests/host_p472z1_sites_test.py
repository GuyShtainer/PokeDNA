#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-Z1-A sites pin: the Gen-2 map screen's 1/2 and 1/4 zoom-out levels (source/pdna_gbmap2.c, source/gb_mapzoom.c,
the MAPTILES_HI src in source/pdna_gbscreen.[ch]).

Pins what a review would otherwise re-derive by reading:
  * the ladder  stretched <-> 1:1 <-> 1/2 <-> 1/4: R in / L out, a refusal at both ends; the shell's scale toggle is used
    ONLY between stretched and 1:1, so the zoom level is never written into gb_scale_mode (a shared, persisted byte);
  * the level is a field of the screen's own stack state, reset per visit, never persisted;
  * a single tap moves ONE block, a held D-pad scales its step by 1 << level, for the viewport pan AND the place cursor;
  * a block is 4 / 2 / 1 cells wide by level (cs = 4 >> level), the viewport (5 / 10 / 20) x (5 / 9 / 18) blocks;
  * the reduced-tile cache is keyed by level (reset on every level change) and built without a ROM read;
  * the zoom tiles live in the arena tail (no mutable file-scope state in either file);
  * A places at any level (no snap to 1:1: Gen 3 only forces 1:1 for its START panel); L/R stay inert while placing;
  * the hint names the level; the shell serves tiles 256..511 through MAPTILES_HI.
P472-Z1-B adds the same pins for the Gen-1 map screen (source/pdna_gbmap.c): the ladder, the held-step scale, the
cache key, the arena tail, the marker shrink/merge and the level-aware frames.
P472-W5A (F2) adds: a region pick keeps PLACE on Gen 2 as on Gen 1 and Gen 3: only a lists jump sets the view-only flag.
Usage: host_p472z1_sites_test.py [pdna_gbmap2.c [pdna_gbscreen.c [pdna_gbmap.c]]]  (paths for the mutant runs)
       host_p472z1_sites_test.py --mutants                                       also run every named mutant on a scratch copy (each must go RED)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
P2 = Path(ARGS[0]) if len(ARGS) > 0 else ROOT / "source" / "pdna_gbmap2.c"
PS = Path(ARGS[1]) if len(ARGS) > 1 else ROOT / "source" / "pdna_gbscreen.c"
P1 = Path(ARGS[2]) if len(ARGS) > 2 else ROOT / "source" / "pdna_gbmap.c"
PH = ROOT / "source" / "pdna_gbscreen.h"
PZ = ROOT / "source" / "gb_mapzoom.c"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def strip(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def body(name, text):
    m = re.search(r"^(?:static |void |bool |int |u16 |uint)[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return strip(m.group(0)) if m else ""


def before(text, first, second):
    a = text.find(first)
    return a >= 0 and text.find(second, a + len(first)) > a


raw2 = P2.read_text()
src2 = strip(raw2)
zoom, setlv, paint, view = (body(n, raw2) for n in ("gbmap2_zoom", "gbmap2_set_level", "gbmap2_paint", "gbmap2_view"))
ztile, load, glide = body("gbmap2_zoom_tile", raw2), body("gbmap2_load_viewport_blocks", raw2), body("s_wait_glide", raw2)
check(all((zoom, setlv, paint, view, ztile, load, glide)), "zoom, set_level, paint, view, zoom_tile, load, glide all exist")

print("ladder (the zoom level never touches the shell's scale):")
prun2 = body("gbmap2_panel_run", raw2)
check(src2.count("gbscr_toggle_scale(") == 4 and zoom.count("gbscr_toggle_scale(gs)") == 2 and prun2.count("gbscr_toggle_scale(gs)") == 2,
      "the scale toggle is called four times in the whole file: twice in gbmap2_zoom, and (P472-PN1) twice in gbmap2_panel_run (force 1:1 on open, put the player's choice back on close)")
check(re.search(r"if \(zoom_in\) \{\s*if \(st->zlv > 0\) \{ gbmap2_set_level\(gs, st, meta_cache, st->zlv - 1, cx, cy\); snd_tab\(\); return; \}\s*"
                r"if \(gb_scale_mode != 0\) \{ snd_deny\(\); return; \}[^\n]*\n\s*gbscr_toggle_scale\(gs\);", zoom) is not None,
      "R: a zoomed-out level steps in first; at 1:1 it toggles to stretched; stretched refuses")
check(re.search(r"if \(gb_scale_mode != 0\) \{ gbscr_toggle_scale\(gs\); snd_tab\(\); return; \}[^\n]*\n\s*"
                r"if \(st->zlv >= GBMAP2_ZMAX\) \{ snd_deny\(\); return; \}[^\n]*\n\s*gbmap2_set_level\(gs, st, meta_cache, st->zlv \+ 1, cx, cy\);", zoom) is not None,
      "L: stretched returns to 1:1 first; then out a level; the far end refuses")
check("gb_scale_mode" not in setlv and "gbscr_toggle_scale" not in setlv and "gb_scale_mode" not in paint,
      "set_level and paint never read or write gb_scale_mode")
check(re.search(r"gb_scale_mode\s*=[^=]", src2) is None and "gbscr_persist_mode" not in src2 and "cfg_" not in src2,
      "nothing in the screen assigns gb_scale_mode or persists a config byte")
check("GBMAP2_ZMAX         2" in strip(raw2).replace("\t", " ") or re.search(r"#define GBMAP2_ZMAX\s+2\b", raw2) is not None,
      "the far end is level 2 (1/4)")
check(re.search(r"^\s*GbMap2State st;\s*\n\s*memset\(&st, 0, sizeof st\);", view, re.M) is not None and "static GbMap2State" not in src2,
      "the level is a field of the view's own stack state, zeroed per visit")

print("steps (a tap is one block, a hold scales):")
check(re.search(r"const int sstep = fresh \? 1 : \(1 << st\.zlv\);", view) is not None, "sstep = fresh ? 1 : 1 << level")
check(not re.search(r"nvb[xy] [-+]= sstep;", view),
      "no viewport pan is left: the plain view moves the cursor too (P472-B2-B), so the cursor's steps below are the only ones")
check(all(re.search(p, view) for p in (r"ncx -= sstep;", r"ncx \+= sstep;", r"ncy -= sstep;", r"ncy \+= sstep;"))
      or all(re.search(p, view) for p in (r"gbmap2_step\(cur_bx, -sstep,", r"gbmap2_step\(cur_bx, sstep,",   # P472-B2-A: seam-aware stepping
                                           r"gbmap2_step\(cur_by, -sstep,", r"gbmap2_step\(cur_by, sstep,")),
      "the place cursor uses sstep in all four directions")
check(not re.search(r"(nvb|ncx|ncy)[xy]?\s*(--|\+\+)", view) and not re.search(r"\b(nvbx|nvby|ncx|ncy)(--|\+\+)", view),
      "no unscaled one-block step is left in the view")
check("s_wait_glide(" in view and "++*hold > 10" in glide and "*hold = 9" in glide and "*fresh = false" in glide and "*fresh = true" in glide,
      "the view waits through the glide: a hold past 10 frames repeats, a fresh press is one step")

print("geometry and cache:")
check("st->bw = VBW << level;" in setlv and re.search(r"st->bh = level == 0 \? VBH : \(level == 1 \? 9 : 18\);", setlv) is not None,
      "viewport = (5 << level) x (5, 9, 18) blocks")
check("const int cs = 4 >> st->zlv;" in paint and "sx / cs" in paint and "sy / cs" in paint and "ty * cs + tx" in paint,
      "a block spans 4 >> level cells; the output tile is picked row-major by (ty * cs + tx)")
check("gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, (uint8_t)level)" in setlv,
      "every level change restarts the reduced-tile cache under the new level (its key)")
check("gbmz_cache_has(&st->zc, st->zlv, block_id)" in ztile and "gbmz_cache_build(&st->zc, st->zlv, block_id" in ztile,
      "the cache is asked and built with the current level")
check(".read(" not in ztile and "f_read" not in ztile and ".read(" not in paint,
      "building a reduced tile reads no ROM (OS-mode: no drawing during a transfer)")
check(re.search(r"ti > 255u \? GBSCR_SRC_MAPTILES_HI : GBSCR_SRC_MAPTILES", paint) is not None and "st->zc.slot[ti]" in paint,
      "tiles above 255 go through MAPTILES_HI; the palette slot follows the tile")
check("gs->cache.maptiles = st->zc.tiles;" in setlv and "gs->cache.maptiles = st->gfx;" in setlv,
      "the shell reads the reduced tiles above level 0 and the 1:1 GFX at level 0")
check("uint8_t* tail = gb12_arena_tail(GB12_ARENA_TAIL_SLACK);" in src2   # P472-PN1: the view asks for the whole slack (the panel's lists borrow what it does not hold)
      and "_Static_assert(GBMAP2_SHELL_NEED_MEASURED" in src2,
      "the zoom tiles are part of the one arena-tail request, and a static assert proves it fits")
check(not re.search(r"^static (?!const|inline|bool|int|void|uint\d+_t|u16|GbJump2|Gb2Pnl\*|__attribute__)\w", src2, re.M)   # Gb2Pnl* = the panel host accessor (a function)
      and not re.search(r"^static (?:uint|int|char|bool|u16|GbMap2State)\w*\s+\w+\s*(?:\[[^\]]*\])?\s*(?:=|;)", src2, re.M),
      "no mutable file-scope state in pdna_gbmap2.c (no new EWRAM statics)")
zsrc = strip(PZ.read_text())
check(not re.search(r"^static (?!const|inline|bool|int|void|uint\d+_t)\w", zsrc, re.M)
      and not re.search(r"^static (?:uint|int|char|bool)\w*\s+\w+\s*(?:\[[^\]]*\])?\s*(?:=|;)", zsrc, re.M)
      and "tonc" not in zsrc and "ff.h" not in zsrc and re.findall(r"#include\s*[<\"]([^>\"]+)", PZ.read_text()) == ["gb_mapzoom.h", "stddef.h"],
      "gb_mapzoom.c is pure C (stddef + its header), no file-scope state")

print("placing and legend:")
check(not re.search(r"KEY_A\) \{[^}]*gbmap2_set_level\(", view) and "gbmap2_set_level(&gs, &st, meta_cache, 0)" not in view,
      "A does not snap to 1:1: placing works at every level (Gen 3 forces 1:1 only for its START panel)")
check("if (k & (KEY_L | KEY_R)) continue;" in view and before(view, "placing = true;", "if (k & (KEY_L | KEY_R)) continue;"),
      "L/R stay inert while placing")
ov2 = body("gbmap2_overlay", raw2)
check(re.search(r"gbmap2_frame\(st, pbx, pby", ov2) is not None and re.search(r"gbmap2_frame\(st, cbx, cby", ov2) is not None   # P472-PN1: shared overlay
      and "int cs = 4 >> st->zlv;" in body("gbmap2_frame", raw2),
      "the player frame and the cursor frame scale with the level")
check("gbmap2_home_jump" not in raw2 and "GbJump2 jump " not in view and "cjump" in view,
      "SEL's home is the cursor's, one per visit (P472-B2-B: no per-level viewport home any more)")
idle = re.search(r"k_gm2_zl_idle\[3\]\[9\] = \{([^}]*)\}", raw2)
check(idle is not None and '"L/R 1/2 "' in idle.group(1) and '"L/R 1/4 "' in idle.group(1) and "PDNA_GBMAP_HINT_ZOOM" in idle.group(1),
      "the hint names the level: L/R ZOOM at 1:1, L/R 1/2, L/R 1/4 (each 8 glyphs)")
check("gbmap2_zoom_label(st)" in paint and "PDNA_GBMAP_HINT_ZOOM" in raw2, "paint draws the per-level hint")

print("shell:")
hdr, sc = PH.read_text(), PS.read_text()
check(re.search(r"GBSCR_SRC_CARDCORNER,.*?GBSCR_SRC_MAPTILES_HI,.*?GBSCR_SRC_COUNT", hdr, re.S) is not None,
      "MAPTILES_HI is appended after CARDCORNER, before the sentinel (the enum stays append-only)")
tp = body("gbscr_tile_pixels", sc)
check("case GBSCR_SRC_MAPTILES_HI:" in tp and "(s == GBSCR_SRC_MAPTILES_HI ? 256u : 0u)" in sc and "tv < gs->cache.maptiles_n" in tp
      and "gs->cache.maptiles + (uint32_t)tv * 16u" in tp,
      "tile_pixels serves MAPTILES_HI as 256 + the cell byte through the same cache")
tg = body("gbscr_toggle_scale", sc)
check(tg.replace(" ", "").replace("\n", "") == "voidgbscr_toggle_scale(GbScreen*gs){gb_scale_mode=gb_scale_mode?0:1;if(gs){gbscr_mark_all_dirty(gs);gs->scale_dirty=true;}}",
      "gbscr_toggle_scale is byte-for-byte what bag/pack/hof/trainer rely on")

print("P472-Z1-B: the Gen-1 map screen (pdna_gbmap.c):")
raw1 = P1.read_text()
src1 = strip(raw1)
z1, sl1, pt1, vw1, zt1 = (body(n, raw1) for n in ("gbmap_zoom", "gbmap_set_level", "gbmap_paint", "gbmap1_view", "gbmap_zoom_tile"))
ld1, mkd, st1, wt1, sw1 = (body(n, raw1) for n in ("gbmap_load_viewport_blocks", "gbmk_draw", "gbmap_step", "gbmap_wait", "gbmap_switch_map"))
check(all((z1, sl1, pt1, vw1, zt1, ld1, mkd, st1, wt1, sw1)), "Gen 1: zoom, set_level, paint, view, zoom_tile, load, markers, step, wait, switch all exist")
pr1 = body("gbmap1_panel_run", raw1)
check(src1.count("gbscr_toggle_scale(") == 4 and z1.count("gbscr_toggle_scale(gs)") == 2 and pr1.count("gbscr_toggle_scale(gs)") == 2,   # P472-PN1: the panel forces 1:1 and restores it
      "Gen 1: the scale toggle is called twice in gbmap_zoom and twice in the panel (force 1:1, restore); a level is never written to gb_scale_mode")
check(re.search(r"if \(zoom_in\) \{\s*if \(st->zlv > 0\) \{ gbmap_set_level\(gs, st, maptiles, st->zlv - 1, cbx, cby\); snd_tab\(\); return; \}\s*"
                r"if \(gb_scale_mode != 0\) \{ snd_deny\(\); return; \}[^\n]*\n\s*gbscr_toggle_scale\(gs\);", z1) is not None
      and re.search(r"if \(gb_scale_mode != 0\) \{ gbscr_toggle_scale\(gs\); snd_tab\(\); return; \}[^\n]*\n\s*"
                    r"if \(st->zlv >= GBMAP_ZMAX\) \{ snd_deny\(\); return; \}[^\n]*\n\s*gbmap_set_level\(gs, st, maptiles, st->zlv \+ 1, cbx, cby\);", z1) is not None,
      "Gen 1: the ladder stretched <-> 1:1 <-> 1/2 <-> 1/4, a refusal at both ends")
check("gb_scale_mode" not in sl1 and "gb_scale_mode" not in pt1 and re.search(r"gb_scale_mode\s*=[^=]", src1) is None
      and "gbscr_persist_mode" not in src1, "Gen 1: set_level and paint never touch gb_scale_mode; nothing persists the level")
check(re.search(r"#define GBMAP_ZMAX\s+2\b", raw1) is not None, "Gen 1: the far end is level 2 (1/4)")
check("st->bw = VBW << level;" in sl1 and re.search(r"st->bh = level == 0 \? VBH : \(level == 1 \? 9 : 18\);", sl1) is not None
      and "const int cs = 4 >> st->zlv;" in pt1 and "sx / cs" in pt1 and "ty * cs + tx" in pt1,
      "Gen 1: viewport (5 << level) x (5, 9, 18) blocks; a block spans 4 >> level cells")
check("gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, (uint8_t)level)" in sl1
      and "gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, st->zlv)" in sw1
      and "gbmz_cache_has(&st->zc, st->zlv, block_id)" in zt1 and "gbmz_cache_build(&st->zc, st->zlv, block_id" in zt1,
      "Gen 1: the reduced-tile cache is keyed by level and also restarts on a map switch (the old tileset's tiles)")
check("gs->cache.maptiles = st->zc.tiles;" in sl1 and "gs->cache.maptiles = maptiles;" in sl1
      and re.search(r"ti > 255u \? GBSCR_SRC_MAPTILES_HI : GBSCR_SRC_MAPTILES", pt1) is not None,
      "Gen 1: the shell reads the reduced tiles above level 0 (MAPTILES_HI past 255) and the 1:1 cache at level 0")
check("st->block_ids[by * st->bw + bx]" in pt1 and "st->block_ids[by * st->bw + bx] = id;" in ld1 and "block_ids[VBW" not in src1,
      "Gen 1: the viewport block ids are bw wide (arena tail), not the old 5 x 5 stack array")
check(re.search(r"const int sstep = fresh \? 1 : \(1 << st\.zlv\);", vw1) is not None
      and all(re.search(p, vw1) for p in (r"ncx = gbmap_step\(cur_bx, -sstep, st\.hdr\.width\);", r"ncx = gbmap_step\(cur_bx, sstep, st\.hdr\.width\);",
                                          r"ncy = gbmap_step\(cur_by, -sstep, st\.hdr\.height\);", r"ncy = gbmap_step\(cur_by, sstep, st\.hdr\.height\);"))
      and "*fresh = false" in wt1 and "*fresh = true" in wt1 and not re.search(r"\bnc[xy]--|\bnc[xy]\+\+", vw1),
      "Gen 1: a tap moves one block, a held D-pad scales the cursor step by 1 << level in all four directions")
check("nx >= 0 && nx < n" in st1 and "return step < 0 ? 0 : n - 1;" in st1,
      "Gen 1: a held step stops on the edge block instead of jumping the seam; the next step crosses it")
ov1 = body("gbmap1_overlay", raw1)
check("const int cs = 4 >> st->zlv;" in ov1 and "gbscr_cell_rect(rel_bx * cs, rel_by * cs, cs, cs," in ov1   # P472-PN1: the shared overlay
      and "gbscr_cell_rect(crel_bx * cs, crel_by * cs, cs, cs," in ov1 and "rel_bx < st->bw" in ov1 and "crel_by < st->bh" in ov1,
      "Gen 1: the player frame and the cursor frame scale with the level")
check("const int cs = 4 >> st->zlv, msz = cs >> 1 ? cs >> 1 : 1;" in mkd and "gbscr_cell_rect(cx, cy, msz, msz," in mkd
      and "(int)m->sx - 2 * st->vbx) * cs / 2" in mkd and "gbmk_at(b, m->sx >> 1, m->sy >> 1) != m" in mkd,
      "Gen 1: markers shrink to one step per level (2, 1, then 1 cell) and merge to the block's top-ranked marker at 1/4")
check("(4 >> st->zlv) >= GBSCR_ROWS / 2" in body("gbmk_hud_sync", raw1).replace(" * ", " * ") or "(4 >> st->zlv)" in body("gbmk_hud_sync", raw1),
      "Gen 1: the HUD's half-screen row choice follows the level")
check("if (k & (KEY_L | KEY_R)) continue;" in vw1 and before(vw1, "placing = true;", "if (k & (KEY_L | KEY_R)) continue;"),
      "Gen 1: L/R stay inert while placing; A places at any level (no snap)")
idle1 = re.search(r"k_gbm_zl_idle\[3\]\[9\] = \{([^}]*)\}", raw1)
check(idle1 is not None and '"L/R 1/2 "' in idle1.group(1) and '"L/R 1/4 "' in idle1.group(1) and "gbmap_zoom_label(st)" in pt1,
      "Gen 1: the hint names the level (L/R ZOOM, L/R 1/2, L/R 1/4)")
check(".read(" not in strip(body("gbmap_zoom_tile", raw1)).replace("rgm1_block(&st->g", "") and "f_read" not in zt1,
      "Gen 1: the zoom tile builder reads through rgm1_block/the 1:1 tile cache only (no direct ROM transfer while drawing)")
check("_Static_assert(3072u + MAPTILE_CACHE_BYTES" in raw1 and "GBMAP_ZOOM_TAIL_BYTES" in raw1
      and "uint8_t* tail = gb12_arena_tail(GB12_ARENA_TAIL_SLACK);" in src1,   # P472-PN1: the whole slack is asked for
      "Gen 1: the zoom data is part of the one arena-tail request, and a static assert proves it fits")
check(not re.search(r"^static (?:uint|int|char|bool|u16|GbMapState)\w*\s+\w+\s*(?:\[[^\]]*\])?\s*(?:=|;)", src1, re.M) and "static GbMapState" not in src1,
      "Gen 1: no mutable file-scope state in pdna_gbmap.c (no new EWRAM statics)")

print("P472-Z1-C: the region (Town Map) rung above 1/4 (source/pdna_gbregion.c and its two entries):")
PR = ROOT / "source" / "pdna_gbregion.c"
rv1 = (re.search(r"gbmap_region_view\(GbScreen.*?\n}\n", raw1, re.S) or re.search("", "")).group(0)
rv2 = (re.search(r"gbmap2_region_view\(GbScreen.*?\n}\n", raw2, re.S) or re.search("", "")).group(0)
rawr = PR.read_text()
srcr = strip(rawr)
check("gbmap_at_region_rung(&st)" in src1 and re.search(r"if \(\(k & KEY_L\) && gbmap_at_region_rung\(&st\)\) \{ gbmap_region_view\(", src1) is not None
      and before(src1, "gbmap_at_region_rung(&st)) { gbmap_region_view(", "gbmap_zoom(&gs"),
      "Gen 1: L at the 1/4 rung opens the region view, tested BEFORE the generic L/R zoom")
check(re.search(r"if \(\(k & KEY_L\) && gbmap2_at_region_rung\(&st\)\) \{\s*if \(gbmap2_region_view\(", src2) is not None
      and before(src2, "gbmap2_at_region_rung(&st)", "gbmap2_zoom(&gs"),
      "Gen 2: L at the 1/4 rung opens the region view, tested BEFORE the generic L/R zoom")
check("gb_scale_mode == 0 && st->zlv >= GBMAP_ZMAX && gbrgn_next_level(st->zlv, false) == GBRGN_LEVEL_REGION" in src1
      and "gb_scale_mode == 0 && st->zlv >= GBMAP2_ZMAX && gbrgn_next_level(st->zlv, false) == GBRGN_LEVEL_REGION" in src2,
      "both entries need the 1:1-scale shell at the top zoom rung and ask the ladder function for the next rung")
check("level < GBRGN_LEVEL_REGION ? (uint8_t)(level + 1u) : GBRGN_LEVEL_REGION" in srcr and "if (level > GBRGN_LEVEL_REGION) level = GBRGN_LEVEL_REGION;" in srcr,
      "the ladder clamps at the region rung (no rung past the top)")
check(re.search(r"gbmap_set_level\(gs, st, maptiles, GBMAP_ZMAX,", rv1) is not None
      and "gbmap2_set_level(gs, st, meta_cache, GBMAP2_ZMAX, cx, cy)" in rv2,
      "leaving the view restores the 1/4 level (the zoom cache bytes were borrowed)")
check("gbregion_run(gs, 2, " in rv2 and "gbregion_run(gs, 1, " in rv1,
      "each entry names its generation to the view")
check(not re.search(r"^static (?:uint|int|char|bool|u16|Rg)\w*\s+\w+\s*(?:\[[^\]]*\])?\s*(?:=|;)", srcr, re.M),
      "pdna_gbregion.c: no mutable file-scope state (no new EWRAM statics; the arena tail carries everything)")
check(all(w in rawr for w in ('k_rg_go[]      = "GO"', 'k_rg_back[]    = "BACK"', 'k_rg_places[]  = "PLACES"', 'k_rg_switch[]  = "SWITCH"')) and
      rawr.count("S0-MOVE") >= 6,
      "the view's words are file-local S0-MOVE strings (legend words, GO / BACK / PLACES / SWITCH)")
check("f_write" not in srcr and "write_" not in srcr and "flashsave" not in srcr, "the region view writes nothing")

ent2 = body("pdna_gbmap_gen2", raw2)
ent1 = body("pdna_gbmap_gen1", raw1)
reg2 = ent2[ent2.find("if (pick.region)"):ent2.find("if (pick.lists)")]
check(reg2.startswith("if (pick.region)") and "aim = (GbMlAim){ true, pick.rgroup" in reg2 and "vonly" not in reg2,
      "F2 Gen 2: the region-pick branch aims the view but does not set the view-only flag (PLACE stays, as Gen 1 and Gen 3)")
check("gbmap2_view(s, can_edit && !vonly," in ent2 and "can_edit && !aim.set" not in ent2 and len(re.findall(r"vonly = true;", ent2)) == 1
      and re.search(r"if \(jumped\) \{ aim = next; vonly = true;", ent2) is not None,
      "F2 Gen 2: only a lists jump sets the view-only flag; the view takes can_edit && !vonly")
check("can_edit && !vonly" in ent1 and "A pick shows that map view-only" not in raw1,
      "F2 Gen 1: the view-only flag is the lists jump's alone and the old false comment (a pick shows that map view-only) is gone")

# ----------------------------------------------------------------------------------------------- mutants
MUTANTS = {
    "region-pick-sets-vonly": ("aim = (GbMlAim){ true, pick.rgroup, pick.rnum, 0, 0 };", "aim = (GbMlAim){ true, pick.rgroup, pick.rnum, 0, 0 }; vonly = true;", 2),
    "gen2-view-gated-on-aim": ("gbmap2_view(s, can_edit && !vonly,", "gbmap2_view(s, can_edit && !aim.set,", 2),
    "gen2-jump-not-view-only": ("if (jumped) { aim = next; vonly = true; pick.rvalid = false; }", "if (jumped) { aim = next; pick.rvalid = false; }", 2),
    "gen1-false-comment-back": ("A pick switches the view to that map (PLACE stays, as Gen 3)", "A pick shows that map view-only", 1),
}
if "--mutants" in sys.argv:
    print("mutants:")
    (ROOT / "tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (old, new, which) in MUTANTS.items():
            text = raw2 if which == 2 else raw1
            if text.count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {text.count(old)} times")
                continue
            mp = Path(td) / (name + ".c")
            mp.write_text(text.replace(old, new))
            a2, a1 = (str(mp) if which == 2 else str(P2)), (str(mp) if which == 1 else str(P1))
            rc = subprocess.run([sys.executable, str(Path(__file__)), a2, str(PS), a1], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")

print("host_p472z1_sites_test:", "all checks passed" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
