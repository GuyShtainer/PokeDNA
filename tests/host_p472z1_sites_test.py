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
Usage: host_p472z1_sites_test.py [pdna_gbmap2.c [pdna_gbscreen.c]]  (paths for the mutant runs)."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
P2 = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "source" / "pdna_gbmap2.c"
PS = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "source" / "pdna_gbscreen.c"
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
check(src2.count("gbscr_toggle_scale(") == 2 and zoom.count("gbscr_toggle_scale(gs)") == 2,
      "the scale toggle is called twice in the whole file, both in gbmap2_zoom")
check(re.search(r"if \(zoom_in\) \{\s*if \(st->zlv > 0\) \{ gbmap2_set_level\(gs, st, meta_cache, st->zlv - 1\); snd_tab\(\); return; \}\s*"
                r"if \(gb_scale_mode != 0\) \{ snd_deny\(\); return; \}[^\n]*\n\s*gbscr_toggle_scale\(gs\);", zoom) is not None,
      "R: a zoomed-out level steps in first; at 1:1 it toggles to stretched; stretched refuses")
check(re.search(r"if \(gb_scale_mode != 0\) \{ gbscr_toggle_scale\(gs\); snd_tab\(\); return; \}[^\n]*\n\s*"
                r"if \(st->zlv >= GBMAP2_ZMAX\) \{ snd_deny\(\); return; \}[^\n]*\n\s*gbmap2_set_level\(gs, st, meta_cache, st->zlv \+ 1\);", zoom) is not None,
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
check(all(re.search(p, view) for p in (r"nvbx -= sstep;", r"nvbx \+= sstep;", r"nvby -= sstep;", r"nvby \+= sstep;")),
      "the viewport pan uses sstep in all four directions")
check(all(re.search(p, view) for p in (r"ncx -= sstep;", r"ncx \+= sstep;", r"ncy -= sstep;", r"ncy \+= sstep;")),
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
check(re.search(r"uint32_t extra = scratch_len \+ GBMAP2_GFX_CACHE_BYTES \+ GBMAP2_ZOOM_TAIL_BYTES;", src2) is not None
      and "_Static_assert(GBMAP2_SHELL_NEED_MEASURED" in src2,
      "the zoom tiles are part of the one arena-tail request, and a static assert proves it fits")
check(not re.search(r"^static (?!const|inline|bool|int|void|uint\d+_t|u16|GbJump2|__attribute__)\w", src2, re.M)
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
check(re.search(r"gbmap2_frame\(&st, block_px, block_py", view) is not None and re.search(r"gbmap2_frame\(&st, cur_bx, cur_by", view) is not None
      and "int cs = 4 >> st->zlv;" in body("gbmap2_frame", raw2),
      "the player frame and the cursor frame scale with the level")
check("jump = gbmap2_home_jump(&st, block_px, block_py)" in view and "st.zlv != was_level" in view,
      "SEL's home is recomputed when the level changes")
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

print("host_p472z1_sites_test:", "all checks passed" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
