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
P472-B1-B adds: the marker hide rule, START on a marker (CAUTION once, one save at close, door opens the target map,
    read-only denies), START lists from the view (view-only after a jump) and the Gen-1 list-to-map jump (g1l_jump).
P472-W5A adds: the Gb1XMem arena-tail pin (no stack local), no `if (0` before the seam step, the view-only deny text (F1),
    the write-site gate in gbmap1_flip (F3), a declined PLACE stays on the map (F4), the HUD's START words only when the visit can write.
Usage: host_p472b1_sites_test.py [pdna_gbmap.c [pdna_gbmaplist1.c]]  (the paths are for the mutant runs)
       host_p472b1_sites_test.py --mutants                         also run every named mutant on a scratch copy (each must go RED)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
MAP1 = Path(ARGS[0]) if ARGS else ROOT / "source" / "pdna_gbmap.c"
LIST1 = Path(ARGS[1]) if len(ARGS) > 1 else ROOT / "source" / "pdna_gbmaplist1.c"
src = MAP1.read_text()
lsrc = LIST1.read_text()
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
check("gbmap_dir_off(ncx, ncy, &st.hdr)" in view and view.count("gbmap_seam_step(") == 1,
      "view and placing share ONE cursor move: a step off the map takes the seam (no connection = the cursor stops)")
check(re.search(r"if \(\s*0\b", nocomment(view)) is None and re.search(r"if \(\s*0\b", nocomment(seam_cross)) is None
      and re.search(r"if \(\s*0\b[^\n]*gbmap_seam_step\(|if \(\s*0\b[^\n]*\n[^\n]*gbmap_seam_step\(", nocomment(view)) is None,
      "no `if (0` guard disables the seam step in the view (P472-W5A F5)")
check(view.count("hold = 0;") >= 1 and before(view, "gbmap_seam_step(&gs, &st, maptiles, dir,", "hold = 0;")
      and re.search(r"if \(r == GBSEAM_OK\) \{[^}]*\bhold = 0;", view) is not None,
      "the hold counter is reset on a crossing (or a held D-pad re-crosses)")
check(len(re.findall(r"gbmap_step\(cur_b[xy], [-]?sstep, st\.hdr\.(?:width|height)\)", view)) == 4,
      "B534: all four held-step moves go through gbmap_step, which stops a held step on the edge block")
check("clampi(cur_bx, 0, st.hdr.width - 1)," in view and "clampi(cur_by, 0, st.hdr.height - 1), &lbx, &lby)" in view,
      "B534: the seam step is handed the cursor clamped onto the map (an overshoot never leaves the tile arrays)")
check(len(re.findall(r"if \(r == GBSEAM_OFF\) \{ gbmap_seam_note\(&gs\); st.seam_note = true; \}", view)) == 1,
      "a landing off the next map shows the SEAM note")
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
      and before(place, "gbmap_warn_state(s)", "gbmap_warn_noroad(p)") and before(place, "gbmap_warn_noroad(p)", "gbmap_place_cross(s, p, vc)")
      and before(place, "gbmap_place_cross(s, p, vc)", "app_confirm(PDNA_GBMAP_CONFIRM_TITLE") and before(place, "app_confirm(PDNA_GBMAP_CONFIRM_TITLE", "gbmap_place_in(s, p)"),
      "order: Omega gate, bounds, save-state warnings, not-joined warning, then the confirm and the one write")
check(place.find("app_can_edit()") < place.find("gbmap_place") and place.count("app_can_edit()") == 1
      and re.search(r"if \(!app_can_edit\(\)\) \{[^}]*return false;", place, re.S) is not None,
      "the Omega gate denies and returns before anything is applied, in-map and cross-map")
check(re.search(r"\n  if \(!gbmap_warn_state\(s\)\) return false;\n", place) is not None,
      "the save-state warnings run on BOTH paths (not only cross-map)")
check(re.search(r"\n  if \(cross && !gbmap_warn_noroad\(p\)\) return false;\n", place) is not None,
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
check(re.search(r"\bGb1XMem\s+\w+\s*[;=\[]", outside) is None and "static Gb1XMem" not in src and "(Gb1XMem*)(void*)tail" in xwrap,
      "Gb1XMem itself is never a stack local or a static: it is the arena-tail cast (P472-W5A F5)")
check("_Static_assert(sizeof(Gb1XMem) <= GB12_ARENA_TAIL_SLACK" in src, "Gb1XMem is compile-time checked against the arena tail slack")
check("gb1xwarp_build(&m->g, &m->x, p->map_id" in xbuild and xbuild.count("gb1xwarp_build(") == 1 and "gbmap_rom_close(&rom);" in xbuild,
      "the build runs for the pick's map through the one fused-or-SD reader, and the ROM is closed before any dialog (B524-H2)")
check(before(xrun, "gbmap_xbuild(s, p, m, vc)", "GB1X_FLAG_LASTMAP_UNKNOWN") and before(xrun, "GB1X_FLAG_LASTMAP_UNKNOWN", "PDNA_GBMAP_XCONFIRM_TITLE")
      and before(xrun, "PDNA_GBMAP_XCONFIRM_TITLE", "gb1xwarp_apply(") and xrun.count("gb1xwarp_apply(") == 1,
      "build, then the LASTMAP warning, then the confirm, then the ONE apply")
check(re.search(r"GB1X_FLAG_LASTMAP_UNKNOWN\) && !app_confirm\(PDNA_GBRISK_TITLE, k_gbm_lastmap_l1\)\) return false;", xrun) is not None,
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

print("P472-B1-B markers, START, lists, jump:")
draw, hudf, flipf, commitf = body("gbmk_draw"), body("gbmk_hud_sync"), body("gbmap1_flip"), body("gbmap1_flips_finish") + body("gbmap1_flips_commit")   # P472-PN1: the commit tail lives in gbmap1_flips_finish
caller, lj = body("pdna_gbmap_gen1"), body("g1l_jump", lsrc)
check(all((draw, hudf, flipf, commitf, caller, lj, body("gbmk_build"), body("gbmk_at"))), "marker build/draw/HUD/flip/commit/caller/g1l_jump exist")
hide = "if (!gbmk_drawn(m)) continue;"   # B522-F: the rule is a shared predicate (gbmk_drawn) the glove hover also uses
check("return !(m->gone && m->kind != GBMK_HIDDEN && m->kind != GBMK_COIN);" in body("gbmk_drawn") and hide in draw and before(draw, hide, "gbmk_emblem(") and before(draw, hide, "gbscr_cell_rect("),
      "HIDE RULE: a toggled-off person/trainer/ball is skipped BEFORE it is drawn (a hidden item taken is drawn dim)")
check("m->gone = (m.tid != GBMK_NONE && gbfl_get_in(s, GBF_G_RED, GBF_TOGGLE_OBJ_FLAGS, m.tid))" in src.replace("m.gone", "m->gone").replace("m->gone = (m->tid", "m->gone = (m.tid") or
      "m.gone = (m.tid != GBMK_NONE && gbfl_get_in(s, GBF_G_RED, GBF_TOGGLE_OBJ_FLAGS, m.tid))" in src,
      "an object is gone when its toggle bit in GBF_TOGGLE_OBJ_FLAGS is SET")
check("GBF_HIDDEN_COIN_FLAGS : GBF_HIDDEN_ITEM_FLAGS" in src, "hidden items / coins read their own flag regions")
check("gbmk_draw(st, mk);" in body("gbmap1_overlay") and before(view, "gbscr_flush(&gs, 0);", "gbmap1_overlay(&st, mk,"), "the markers draw after the shell flush")   # P472-PN1: one overlay shared by the view and the panel
check("GbMkBuf* mk = (GbMkBuf*)(tail + mk_off);" in view and "static GbMkBuf" not in src and "(uint32_t)sizeof(GbMkBuf)" in view,
      "the marker table lives in the arena tail (no static, no stack copy)")
check("gb_item_label(GBIN_GEN1" in hudf, "the HUD names an item by the Gen-1 item table")
check("KEY_START" in view and "want_lists = true;" in view and "pick->lists = want_lists;" in view and "PDNA_GBSCR_ACT_LISTS" in view,
      "START on nothing breaks out to the lists; the legend says LISTS")
door = view[view.find("m->kind == GBMK_DOOR) {"):]
check(re.search(r"if \(m && m->kind == GBMK_DOOR\) \{\n\s+GbMap1Header nh;", view) is not None and door.startswith("m->kind == GBMK_DOOR) {") and "rgm1_header(&st.g, m->arg, &nh)" in door[:400] and "gbmap_switch_map(&gs, &st, maptiles, &nh)" in door[:400],
      "START on a door opens the target map (header read, then the shown map switches)")
check("app_can_edit() ? PDNA_GBMAP_VIEWONLY_WHY : app_readonly_why()" in caller and 'PDNA_GBMAP_VIEWONLY_WHY' in (ROOT / "source" / "pdna_layout.h").read_text(),
      "F1: the DENY note names the view-only visit when the cart can write, the Omega reason only when it cannot")
check(re.search(r"if \(!app_can_edit\(\)\) \{ snd_deny\(\); s_msg\(k_gbm_cantwrite_t, UI_WARN, app_readonly_why\(\), 0\); return; \}", flipf) is not None
      and before(flipf, "app_can_edit()", "gbfl_set_in("),
      "F3: gbmap1_flip carries its own write-site gate before the first switch")
check("st.ed = can_edit;" in view and "!st->ed ?" in hudf and 'k_gbm_hud_vo_here[] = "Here";' in src,
      "F1: a view-only visit's HUD carries no START: remove/take words (the cell line reads Here / Gone)")
check(re.search(r"bool placed = false;\s*\n\s*if \(pick\.want\) \{ gbmap1_flips_commit\(s, &fl\); placed = gbmap_do_place\(s, &pick, &vc\); \}", caller) is not None
      and "if (pick.want && placed) break;" in caller and "if (pick.want) break;" not in caller
      and "static bool __attribute__((noinline)) gbmap_do_place" not in src and re.search(r"static bool gbmap_do_place\(", src) is not None,
      "F4: the loop leaves for the info page only after a real place; a declined question stays on the map")
check(re.search(r"return;", place) is None and "return gbmap_place_cross(s, p, vc);" in place and "return gbmap_place_in(s, p);" in place
      and "return true;" not in place and "return true;" in xrun and "return true;" in inplace
      and re.search(r"if \(!app_confirm\(PDNA_GBMAP_CONFIRM_TITLE, l1\)\) return false;", place) is not None
      and re.search(r"if \(!app_confirm\(PDNA_GBMAP_XCONFIRM_TITLE, l1\)\) return false;", xrun) is not None,
      "F4: do_place returns what the place paths report: a declined confirm is false, true only after the write committed")
check("if (!can_edit) want_act = GB1ACT_DENY;" in view and "want_act = GB1ACT_FLIP;" in view
      and "GB1ACT_DENY) { snd_deny(); s_msg(k_gbm_cantwrite_t" in caller,
      "START on a switchable marker: read-only denies (READ-ONLY note), else breaks out with the flip")
check("PDNA_GBFLIP_CAUTION_T" in flipf and before(flipf, "PDNA_GBFLIP_CAUTION_T", "gbfl_set_in(") and "f->warned" in flipf,
      "the CAUTION shows once per visit, BEFORE the first switch")
check(commitf.count("gbs_finish(s)") == 1 and 'gb_hold_commit("map flags")' in commitf and "gb_rollback();" in commitf and "gbs_finish" not in nocomment(flipf),
      "ONE gbs_finish at close with rollback on refusal; the switch itself never saves")
check("gbmap1_flips_commit(s, &fl);" in caller and before(caller, "gbmap1_flips_commit(s, &fl);", "gbmap_do_place(s, &pick, &vc)"),
      "pending switches commit before a place writes (no mixed save)")
check("can_edit && !vonly" in caller and "bool vonly = aim.set;" in caller and "vonly = true;" in caller and "&next" in caller and "aim = next;" in caller,
      "a lists jump opens the view view-only (and it stays view-only for the visit)")
check(re.search(r"if \(jumped\) \{ aim = next; vonly = true; continue; \}", caller) is not None, "the info page's lists fall through to the view on a jump (a plain exit still returns to the page)")
lt = body("g1l_target", lsrc)   # P472-PN1: the aim maths moved to g1l_target (shared with the panel); g1l_jump only calls it
check(re.search(r"if \(x < 0 \|\| y < 0\) return false;\n  out->set = true;", lt) is not None and "- 4" in lt and "rgm1x_hidden(c->x, num, hd" in lt and "hd[i].idx == r->idx" in lt
      and "return true;" in lt and "g1l_target(c, list, k, &c->aim)" in lj and "snd_deny(); return false;" in lj,
      "g1l_jump aims at the row's own cell: object y/x minus 4, hidden y/x from rgm1x_hidden")
check("jumped = maplist_open(&k_g1l_ops, &c);" in lsrc and "*aim = c.aim; return true;" in lsrc, "gbmaplist1_run reports the jump and fills *aim")
for name in ("k_gbm_hud_person", "k_gbm_hud_trainer", "k_gbm_hud_item", "k_gbm_hud_hidden", "k_gbm_hud_coins", "k_gbm_hud_door", "k_gbm_hud_exit",
             "k_gbm_hud_here", "k_gbm_hud_gone", "k_gbm_hud_taken", "k_gbm_hud_open", "k_gbm_hud_go"):
    m = re.search(name + r'\[\]\s*=\s*"([^"]*)";([^\n]*)', src)
    shown = m.group(1).replace("%u-%u", "255-255").replace("%u", "255").replace("%s", "XXXXXXXXXXXX") if m else ""
    check(m is not None and "S0-MOVE" in m.group(2) and len(shown) <= 20, f"{name} is tagged S0-MOVE and fits the 20-cell line")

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

# ----------------------------------------------------------------------------------------------- mutants
MUTANTS = {
    "Gb1XMem-as-stack-local": ("static bool gbmap_place_cross_run(GbSession* s, const Gb1Pick* p, Gb1XMem* m, Gbj1Visit* vc) {\n",
                               "static bool gbmap_place_cross_run(GbSession* s, const Gb1Pick* p, Gb1XMem* m, Gbj1Visit* vc) {\n  Gb1XMem stray;\n"),
    "if0-seam-guard": ("    if (dir >= 0) {   /* off the map: a connection", "    if (0 && dir >= 0) {   /* off the map: a connection"),
    "drop-app_can_edit": ("  if (!app_can_edit()) {   /* the write-site gate", "  if (0) {   /* the write-site gate"),
    "flip-skips-omega-gate": ("  if (!app_can_edit()) { snd_deny(); s_msg(k_gbm_cantwrite_t, UI_WARN, app_readonly_why(), 0); return; }   /* the write-site gate */\n", ""),
    "deny-says-omega": ("app_can_edit() ? PDNA_GBMAP_VIEWONLY_WHY : app_readonly_why()", "app_readonly_why()"),
    "decline-leaves-map": ("if (pick.want && placed) break;", "if (pick.want) break;"),
    "do-place-true-on-decline": ("if (!app_confirm(PDNA_GBMAP_CONFIRM_TITLE, l1)) return false;", "if (!app_confirm(PDNA_GBMAP_CONFIRM_TITLE, l1)) return true;"),
    "cross-decline-reports-placed": ("  if (!app_confirm(PDNA_GBMAP_XCONFIRM_TITLE, l1)) return false;", "  if (!app_confirm(PDNA_GBMAP_XCONFIRM_TITLE, l1)) return true;"),
    "viewonly-hud-offers-start": ("  st.ed = can_edit;\n", "  st.ed = true;\n"),
    "skip-in-map-risk-check": ("  if (!gbmap_warn_state(s)) return false;\n", "  if (cross && !gbmap_warn_state(s)) return false;\n"),
    "drop-hold-reset": ("        hold = 0;   /* or a still-held D-pad re-crosses the seam */\n", ""),
    "step-without-clamp": ("if (k & KEY_RIGHT) ncx = gbmap_step(cur_bx, sstep, st.hdr.width);", "if (k & KEY_RIGHT) ncx = cur_bx + sstep;"),
    "seam-arg-unclamped": ("clampi(cur_bx, 0, st.hdr.width - 1),\n                              clampi(cur_by, 0, st.hdr.height - 1), &lbx, &lby);", "cur_bx, cur_by, &lbx, &lby);"),
    "GB1XW_WRITE-as-success": ("if (arc != GB1XW_OK) {", "if (arc != GB1XW_OK && arc != GB1XW_WRITE) {"),
    "drop-LASTMAP-warn": ("  if ((m->build.flags & GB1X_FLAG_LASTMAP_UNKNOWN) && !app_confirm(PDNA_GBRISK_TITLE, k_gbm_lastmap_l1)) return false;\n", ""),
    "refuse-on-unjoined": ("  return app_confirm(PDNA_GBRISK_TITLE, body);", "  app_confirm(PDNA_GBRISK_TITLE, body);\n  return false;"),
}
if "--mutants" in sys.argv:
    print("mutants:")
    (ROOT / "tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (old, new) in MUTANTS.items():
            if src.count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {src.count(old)} times")
                continue
            mp = Path(td) / (name + ".c")
            mp.write_text(src.replace(old, new))
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(mp), str(LIST1)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")

print("host_p472b1_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
