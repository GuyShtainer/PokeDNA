#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-B1-A sites pin: the Gen-1 map screen's seams, cross-map place and warnings (source/pdna_gbmap.c).

Pins what a review would otherwise re-derive by reading:
  * seams: a blocked pan / cursor step crosses through gbmap_seam_step (a connection) or stops at the
    edge (none), the hold counter is reset on every crossing, a landing off the next map shows the
    SEAM note; the crossing lands through gbmap_seam_land in step coordinates on conn[i].y/.x;
  * gbmap_do_place order: the Omega gate (app_can_edit) first, then bounds, then the save-state warnings
    for BOTH in-map and cross-map, then the not-joined warning (cross only), then ONE confirm and ONE write;
    a risky or unknown map WARNS and asks, it never refuses (Q4/Q5/Q7);
  * the cross-map place: the build/snapshot live in the arena tail (never the stack, never a static),
    the LASTMAP-unknown warning, GB1XW_WRITE rolls back (never gbs_finish), the journal tags, the undo;
  * the file-local strings carry their S0-MOVE tag with pinned text and a worst-case width.
Usage: host_p472b1_sites_test.py [pdna_gbmap.c]  (the path is for the mutant runs)."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAP1 = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "source" / "pdna_gbmap.c"
src = MAP1.read_text()
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text=src):
    """The text of function `name` (from its signature line to the closing brace at column 0)."""
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return m.group(0) if m else ""


def nocomment(text):
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


def before(text, first, second):
    """True when `first` occurs and `second` occurs after it."""
    a = text.find(first)
    return a >= 0 and text.find(second, a + len(first)) > a


place, view = body("gbmap_do_place"), body("gbmap1_view")
warn_state, warn_noroad = body("gbmap_warn_state"), body("gbmap_warn_noroad")
xbuild, xrun, xwrap, xundo = (body("gbmap_xbuild"), body("gbmap_place_cross_run"),
                              body("gbmap_place_cross"), body("gbmap_undo_cross"))
inplace, seam_cross, switch, wait = (body("gbmap_place_in"), body("gbmap_seam_cross"),
                                     body("gbmap_switch_map"), body("gbmap_wait"))
check(all((place, view, warn_state, warn_noroad, xbuild, xrun, xwrap, xundo, inplace, seam_cross, switch, wait)),
      "do_place, view, both warnings, the cross-map build/run/wrapper/undo, in-map place, seam helpers all exist")

print("seams:")
check("gbmap_seam_land(" in seam_cross and "conn[i].y, st->hdr.conn[i].x" in seam_cross
      and "(uint8_t)(sbx * 2)" in seam_cross and "(uint8_t)(sby * 2)" in seam_cross,
      "the crossing lands through gbmap_seam_land in step coordinates (2 per block) on conn[i].y/.x")
check(re.search(r"\)\) return GBSEAM_OFF;", seam_cross) is not None and "return GBSEAM_NONE;" in seam_cross,
      "a landing off the next map is GBSEAM_OFF, no connection is GBSEAM_NONE")
check("memset(st->tile_seen, 0" in switch, "the seam switch drops the tile cache (it holds the old tileset's ids)")
pan = view[view.find("gbmap_pan_to(&gs, &st, maptiles, nvbx, nvby)"):]
check("gbmap_seam_step(&gs, &st, maptiles, dir," in pan and "gbmap_dir_key(k)" in pan,
      "view mode: a blocked pan tries the seam of the pressed direction (the clamp alone is not enough)")
check(view.count("hold = 0;") >= 2 and before(view, "gbmap_seam_step(&gs, &st, maptiles, dir,", "hold = 0;"),
      "the hold counter is reset on a crossing, view and placing (or a held D-pad re-crosses)")
check(len(re.findall(r"if \(r == GBSEAM_OFF\) \{ gbmap_seam_note\(&gs\); seam_note = true; \}", view)) == 2,
      "a landing off the next map shows the SEAM note in both modes")
check("gbmap_dir_off(ncx, ncy, &st.hdr)" in view and view.count("gbmap_seam_step(") == 2,
      "placing: a cursor step off the map takes the seam (no connection = the cursor stops)")
check("PDNA_GBMAP_SEAM_L1" in body("gbmap_seam_note") and "PDNA_GBMAP_SEAM_L2" in body("gbmap_seam_note"),
      "the seam note is the shared SEAM pair")
check("if (*hold" not in wait and "++*hold > 10" in wait and "*hold = 9" in wait and "*hold = 0" in wait,
      "held D-pad glide: moves after 10 frames then every frame, any release resets the counter")
check("pick->map_id = st.hdr.map_id;" in view and "pick->save_map = map_id;" in view,
      "the pick names the cursor's map and the save's own map")
check("PDNA_GBMAP_PLACED" not in nocomment(view) and "app_confirm" not in nocomment(view) and "msg_wait" not in nocomment(view),
      "no Mode-3 dialog inside the shell view (they run after it closes)")

print("place order and warnings:")
check(before(place, "if (!app_can_edit())", "gb1warp_check(") and before(place, "gb1warp_check(", "gbmap_warn_state(s)")
      and before(place, "gbmap_warn_state(s)", "gbmap_warn_noroad(p)") and before(place, "gbmap_warn_noroad(p)", "gbmap_place_cross(s, p)")
      and before(place, "gbmap_place_cross(s, p)", "app_confirm(PDNA_GBMAP_CONFIRM_TITLE") and before(place, "app_confirm(PDNA_GBMAP_CONFIRM_TITLE", "gbmap_place_in(s, p)"),
      "order: Omega gate, bounds, save-state warnings, not-joined warning, then the confirm and the one write")
check(place.find("app_can_edit()") < place.find("gbmap_place") and place.count("app_can_edit()") == 1
      and re.search(r"if \(!app_can_edit\(\)\) \{[^}]*return;", place, re.S) is not None,
      "the Omega gate denies and returns before anything is applied, in-map and cross-map")
check(re.search(r"\n  if \(!gbmap_warn_state\(s\)\) return;\n", place) is not None,
      "the save-state warnings run on BOTH paths (not only cross-map)")
check(re.search(r"\n  if \(cross && !gbmap_warn_noroad\(p\)\) return;\n", place) is not None,
      "the not-joined warning is cross-map only")
check("gbrisky_state(s, &mask)" in warn_state and "GBRISK_ST_SURF" in warn_state and "GBRISK_ST_SAFARI" in warn_state
      and warn_state.count("app_confirm(PDNA_GBRISK_TITLE") == 2 and "PDNA_GBRISK_SURF" in warn_state and "PDNA_GBRISK_SAFARI" in warn_state,
      "one PLACE ANYWAY? confirm per set Gen-1 state bit (surf, Safari)")
check("gbrisky_map(GBF_G_RED, 0, p->map_id, &rm)" in warn_noroad and "gbrisky_joined(GBF_G_RED, 0, p->save_map, 0, p->map_id)" in warn_noroad
      and "return app_confirm(PDNA_GBRISK_TITLE, body);" in warn_noroad and "PDNA_GBMAP_NOROAD_L1" in warn_noroad and "PDNA_GBMAP_NOROAD_L2" in warn_noroad,
      "an unknown or unjoined map WARNS and asks (never refuses)")
check(re.search(r"return false;", warn_noroad) is None, "the not-joined warning has no unconditional refusal")
check("gbrisky_map(GBF_G_RED, 0, p->map_id, &rm)" in body("gbmap_confirm_line") and "PDNA_GBMAP_WARN_BIKE" in body("gbmap_confirm_line")
      and "PDNA_GBMAP_WARN_STORY" in body("gbmap_confirm_line") and "PDNA_GBMAP_NOT_WALKABLE" in body("gbmap_confirm_line"),
      "the confirm line carries the story / bike / not-walkable suffixes")
check(place.find('"CANNOT PLACE"') > 0 and "gb1warp_check(&b, &w) != GB1W_OK" in place,
      "CANNOT PLACE stays for a spot outside the map")

print("cross-map place:")
check("gb12_arena_tail((uint32_t)sizeof(Gb1XMem))" in xwrap and "gb12_arena_tail_release();" in xwrap
      and "PDNA_GBMAP_NOROOM_L1" in xwrap and before(xwrap, "gb12_arena_tail(", "gbmap_place_cross_run(") and before(xwrap, "gbmap_place_cross_run(", "gb12_arena_tail_release()"),
      "the arena tail is borrowed for the build, released after the run, and a miss shows NO ROOM")
code = nocomment(src)
outside = code.replace(code[code.find("typedef struct {\n  RomGbMap1   g;"):code.find("} Gb1XMem;")], "")
check(re.search(r"\bGb1XBuild\s+\w+\s*[;=\[]", outside) is None and re.search(r"\bGb1XSnap\s+\w+\s*[;=\[]", outside) is None
      and "static Gb1XMem" not in src and "static Gb1XBuild" not in src and "static Gb1XSnap" not in src
      and "RomGbMap1   g;" in src and "Gb1XBuild   build;" in src and "Gb1XSnap    snap;" in src,
      "Gb1XBuild / Gb1XSnap are fields of the arena-tail Gb1XMem only (no stack local, no static)")
check("_Static_assert(sizeof(Gb1XMem) <= GB12_ARENA_TAIL_SLACK" in src, "Gb1XMem is compile-time checked against the arena tail slack")
check("gb1xwarp_build(&m->g, &m->x, p->map_id" in xbuild and xbuild.count("gb1xwarp_build(") == 2 and "f_close(&fil);" in xbuild,
      "the build runs for the pick's map on both the SD and the fused ROM, and the file is closed before any dialog")
check(before(xrun, "gbmap_xbuild(s, p, m)", "GB1X_FLAG_LASTMAP_UNKNOWN") and before(xrun, "GB1X_FLAG_LASTMAP_UNKNOWN", "PDNA_GBMAP_XCONFIRM_TITLE")
      and before(xrun, "PDNA_GBMAP_XCONFIRM_TITLE", "gb1xwarp_apply(") and xrun.count("gb1xwarp_apply(") == 1,
      "build, then the LASTMAP warning, then the confirm, then the ONE apply")
check(re.search(r"GB1X_FLAG_LASTMAP_UNKNOWN\) && !app_confirm\(PDNA_GBRISK_TITLE, k_gbm_lastmap_l1\)\) return;", xrun) is not None,
      "a LASTMAP-unknown build warns and asks (a warning, never a refusal)")
check(re.search(r"if \(arc != GB1XW_OK\) \{\s*gb_rollback\(\);", xrun) is not None and "gbs_finish" not in nocomment(xrun) and "gbs_save" not in nocomment(xrun)
      and "arc == GB1XW_WRITE ? gbs_status_text(wst)" in xrun,
      "a refused apply (GB1XW_WRITE or any other code) rolls back, never gbs_finish/saves the half edit")
check(before(xrun, "gb1xwarp_apply(", 'gb_hold_commit("gb1 teleport")') and before(xrun, 'gb_hold_commit("gb1 teleport")', "gbmap_undo_cross(s, &m->snap)"),
      "success commits the verified journal, then offers the undo")
check("gb1xwarp_restore(s, snap)" in xundo and 'gb_hold_commit("gb1 teleport undo")' in xundo and "gb_rollback();" in xundo
      and re.search(r"if \(!snap->valid\) return;", xundo) is not None,
      "the undo needs a valid snapshot, restores it byte for byte, commits its own journal tag, rolls back on a refusal")
check(re.search(r"GB1XW_OUT_OF_BOUNDS\) s_msg\(\"CANNOT PLACE\"", xrun) is not None,
      "a build that finds the spot out of bounds shows CANNOT PLACE")
check('gb_hold_commit("gb1 teleport")' in inplace and "gb_rollback();" in inplace and "gbs_finish" not in nocomment(inplace),
      "the in-map place keeps its verified commit and rollback")

print("strings (S0-MOVE):")
pins = {
    "k_gbm_lastmap_l1": ("Leaving by the door may glitch; place again from here.", 56),
    "k_gbm_cantwrite_t": ("READ-ONLY", 16),
    "k_gbm_nothing_l2": ("Nothing was changed.", 28),
    "k_gbm_noread_l1": ("Could not read the save.", 28),
    "k_gbm_nobuild_l1": ("Could not build that map.", 28),
    "k_gbm_nowrite_l1": ("Could not start the write.", 28),
}
for name, (text, maxch) in pins.items():
    m = re.search(name + r'\[\]\s*=\s*"([^"]*)";([^\n]*)', src)
    check(m is not None and m.group(1) == text and "S0-MOVE" in m.group(2), f"{name} is {text!r} and tagged S0-MOVE")
    check(m is not None and len(m.group(1)) <= maxch, f"{name} fits ({len(text)} <= {maxch} glyphs)")
m = re.search(r'k_gbm_line_fmt\[\]\s*=\s*"([^"]*)";([^\n]*)', src)
check(m is not None and m.group(1) == "Block (%d,%d)" and "S0-MOVE" in m.group(2), "k_gbm_line_fmt is 'Block (%d,%d)' and tagged S0-MOVE")
m = re.search(r'k_gbm_hud_fmt\[\]\s*=\s*"([^"]*)";', src)
check(m is not None and m.group(1) == "MAP 0.%u" and len(m.group(1).replace("%u", "255")) <= 12, "k_gbm_hud_fmt is 'MAP 0.%u' (names the shown map)")
lines = re.findall(r"^static const char k_gbm_\w+\[\][^\n]*", src, re.M)
check(len(lines) >= 8 and all("S0-MOVE" in l for l in lines), f"every file-local k_gbm_ string ({len(lines)}) carries its S0-MOVE tag")

print("host_p472b1_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
