#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-B2-A sites pin: the Gen-2 map screen's seams, cross-map place and warnings (source/pdna_gbmap2.c).

Pins what a review would otherwise re-derive by reading (the twin of host_p472b1_sites_test.py):
  * seams: a step off the map (cursor) or a press at the viewport's edge (pan) crosses through gbmap2_seam_step or stops;
    the landing is checked against the TARGET map's own size (the 8-bit step wrap), the hold counter resets on a crossing;
  * gbmap2_do_place order: the Omega gate (app_can_edit) first, then bounds, then the save-state warnings for BOTH in-map
    and cross-map, then the not-joined warning (cross only), then ONE confirm and ONE write; a risky or unknown map WARNS
    and asks, it never refuses (Q4/Q5/Q7);
  * the cross-map place: Gb2XBuild/Gb2XSnap live in the arena tail (never a stack local, never a static), a refused write
    rolls back (never gbs_finish), the journal tags, the undo;
  * the file-local strings carry their S0-MOVE tag with pinned text and a worst-case width.
Usage: host_p472b2_sites_test.py [pdna_gbmap2.c]            run the pins
       host_p472b2_sites_test.py --mutants                  also run every named mutant on a scratch copy (each must go RED)"""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
MAP2 = Path(ARGS[0]) if ARGS else ROOT / "source" / "pdna_gbmap2.c"
src = MAP2.read_text()
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text=src):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return m.group(0) if m else ""


def nocomment(text):
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


def before(text, first, second):
    a = text.find(first)
    return a >= 0 and text.find(second, a + len(first)) > a


place, view = body("gbmap2_do_place"), body("gbmap2_view")
warn_state, warn_noroad, conf = body("gbmap2_warn_state"), body("gbmap2_warn_noroad"), body("gbmap2_confirm_line")
xbuild, xrun, xwrap, xundo = (body("gbmap2_xbuild"), body("gbmap2_place_cross_run"),
                              body("gbmap2_place_cross"), body("gbmap2_undo_cross"))
inplace, seam_cross, switch = body("gbmap2_place_in"), body("gbmap2_seam_cross"), body("gbmap2_switch_map")
check(all((place, view, warn_state, warn_noroad, conf, xbuild, xrun, xwrap, xundo, inplace, seam_cross, switch)),
      "do_place, view, both warnings, the cross-map build/run/wrapper/undo, in-map place, seam helpers all exist")

print("seams:")
check("gbmap_seam_land(" in seam_cross and "st->map.conn[i].y, st->map.conn[i].x" in seam_cross
      and "(uint8_t)(sbx * 2)" in seam_cross and "(uint8_t)(sby * 2)" in seam_cross,
      "the crossing lands through gbmap_seam_land in step coordinates (2 per block) on conn[i].y/.x")
check("*lbx >= nm->width || *lby >= nm->height) return GBSEAM2_OFF;" in seam_cross,
      "drop-target-bound-check: the landed block is checked against the TARGET map's own size")
check(re.search(r"\)\) return GBSEAM2_OFF;", seam_cross) is not None and "return GBSEAM2_NONE;" in seam_cross,
      "a landing off the next map is GBSEAM2_OFF, no connection is GBSEAM2_NONE")
check("gbmz_cache_reset(&st->zc" in switch and "gbmap2_bind_tiles(gs, st);" in switch and "gbmap2_load_tileset(st)" in switch,
      "the seam switch reloads the tileset, restarts the zoom cache and rebinds the tiles")
check("gbmap2_dir_off(ncx, ncy, &st.map)" in view and "ncx = gbmap2_step(cur_bx, -sstep, st.map.width);" in view,
      "keep-clamp: the placing cursor steps through gbmap2_step and a step off the map takes the seam (no connection = it stops)")
check(view.count("gbmap2_seam_step(") == 1, "the one cursor (plain and placing, P472-B2-B) crosses through gbmap2_seam_step")
check(len(re.findall(r"hold = 0;", view)) >= 1 and before(view, "gbmap2_seam_step(&gs, &st, cdir", "hold = 0;"),
      "drop-hold-reset: the hold counter is reset on every crossing (or a held D-pad re-crosses)")
check(len(re.findall(r"if \(r == GBSEAM2_OFF\) \{ gbmap2_seam_note\(&gs\); st.seam_note = true; \}", view)) == 1,
      "a landing off the next map shows the SEAM note")
check("PDNA_GBMAP_SEAM_L1" in body("gbmap2_seam_note") and "PDNA_GBMAP_SEAM_L2" in body("gbmap2_seam_note"),
      "the seam note is the shared SEAM pair")
check("pick->group = st.map.group; pick->number = st.map.number;" in view and "pick->save_group = group;" in view,
      "the pick names the cursor's map and the save's own map")
check("gbmap2_on(st, group, number)) gbmap2_frame(st, pbx, pby" in body("gbmap2_overlay") and "gbmap2_overlay(&st, mk, group, number, block_px, block_py" in view,   # P472-PN1: one overlay shared by the view and the panel
      "the player's frame shows only on the save's own map")
check("PDNA_GBMAP_PLACED" not in nocomment(view) and "app_confirm" not in nocomment(view) and "msg_wait" not in nocomment(view),
      "no Mode-3 dialog inside the shell view (they run after it closes)")
check("if (st.dead)" in view, "a failed double reload leaves the view (st.dead)")

print("place order and warnings:")
check(before(place, "if (!app_can_edit())", "gb2warp_check(") and before(place, "gb2warp_check(", "gbmap2_warn_state(s, &accepted)")
      and before(place, "gbmap2_warn_state(s, &accepted)", "gbmap2_warn_noroad(s, p)")
      and before(place, "gbmap2_warn_noroad(s, p)", "gbmap2_place_cross(") and before(place, "gbmap2_place_cross(", "gbmap2_place_in("),
      "order: Omega gate, bounds, save-state warnings, not-joined warning, then the place")
check(place.find("app_can_edit()") < place.find("gbmap2_place") and place.count("app_can_edit()") == 1
      and re.search(r"if \(!app_can_edit\(\)\) \{[^}]*return false;", place, re.S) is not None,
      "drop-app_can_edit: the Omega gate denies and returns before anything is applied, in-map and cross-map")
check(re.search(r"\n  if \(!gbmap2_warn_state\(s, &accepted\)\) return false;\n", place) is not None,
      "skip-in-map-risk-check: the save-state warnings run on BOTH paths (not only cross-map)")
check(re.search(r"\n  if \(cross && !gbmap2_warn_noroad\(s, p\)\) return false;\n", place) is not None,
      "the not-joined warning is cross-map only")
check("gbrisky_state(s, &mask)" in warn_state and "GBRISK_ST_SURF" in warn_state and "GBRISK_ST_SPAWN" in warn_state
      and "GBRISK_ST_CONTEST" in warn_state and warn_state.count("gbmap2_ask(") == 3
      and "PDNA_GBRISK_SURF" in warn_state and "PDNA_GBRISK_SPAWN" in warn_state and "PDNA_GBRISK_CONTEST" in warn_state,
      "one PLACE ANYWAY? confirm per set Gen-2 state bit (surf, spawn, contest)")
check("gbrisky_map(game, p->group, p->number, &rm)" in warn_noroad and "gbrisky_joined(game, p->save_group, p->save_number, p->group, p->number)" in warn_noroad
      and "return gbmap2_ask(body);" in warn_noroad and "PDNA_GBMAP_NOROAD_L1" in warn_noroad and "PDNA_GBMAP_NOROAD_L2" in warn_noroad,
      "an unknown or unjoined map WARNS and asks")
check(re.search(r"return false;", warn_noroad) is None, "refuse-on-unjoined: the not-joined warning has no unconditional refusal")
check("gbrisky_map(game, p->group, p->number, &rm)" in conf and "PDNA_GBMAP_WARN_BIKE" in conf
      and "PDNA_GBMAP_WARN_STORY" in conf and "PDNA_GBMAP_NOT_WALKABLE" in conf,
      "the confirm line carries the story / bike / not-walkable suffixes")
check(place.find('"CANNOT PLACE"') > 0 and "gb2warp_check(&b, &w," in place, "CANNOT PLACE stays for a spot outside the map")

print("cross-map place:")
check("gb12_arena_tail((uint32_t)sizeof(Gb2XMem))" in xwrap and "gb12_arena_tail_release();" in xwrap
      and "PDNA_GBMAP_NOROOM_L1" in xwrap and before(xwrap, "gb12_arena_tail(", "gbmap2_place_cross_run(") and before(xwrap, "gbmap2_place_cross_run(", "gb12_arena_tail_release()"),
      "the arena tail is borrowed for the build, released after the run, and a miss shows NO ROOM")
code = nocomment(src)
cut = code.replace(code[code.find("typedef struct {\n  RomGbMap2   g;"):code.find("} Gb2XMem;")], "")
check(re.search(r"\bGb2XBuild\s+\w+\s*[;=\[]", cut) is None and re.search(r"\bGb2XSnap\s+\w+\s*[;=\[]", cut) is None
      and "static Gb2XMem" not in src and "static Gb2XBuild" not in src and "static Gb2XSnap" not in src
      and "Gb2XBuild   build;" in src and "Gb2XSnap    snap;" in src,
      "Gb2XBuild-as-stack-local: Gb2XBuild / Gb2XSnap are fields of the arena-tail Gb2XMem only (no stack local, no static)")
check(re.search(r"\bGb2XMem\s+\w+\s*[;=\[]", cut) is None and "static Gb2XMem" not in src and "(Gb2XMem*)(void*)tail" in xwrap,
      "Gb2XMem-as-stack-local: Gb2XMem itself is never a stack local or a static: it is the arena-tail cast (P472-W5A F5)")
check("_Static_assert(sizeof(Gb2XMem) <= GB12_ARENA_TAIL_SLACK" in src, "Gb2XMem is compile-time checked against the arena tail slack")
check(xbuild.count("gb2xwarp_build(&m->g, game, p->group, p->number") == 1 and "gbmap2_rom_close(&rom);" in xbuild,
      "the build runs for the pick's map through the one fused-or-SD reader, and the ROM is closed before any dialog (B524-H2)")
check(before(xrun, "gbmap2_xbuild(s, p, m, cache)", "m->build.accept =") and before(xrun, "m->build.accept =", "PDNA_GBMAP_XCONFIRM_TITLE")
      and before(xrun, "PDNA_GBMAP_XCONFIRM_TITLE", "gb2xwarp_apply(") and xrun.count("gb2xwarp_apply(") == 1,
      "build, then the confirm, then the ONE apply")
check("accepted ? GB2W_ACCEPT_SPAWN : 0" in xrun and "accepted ? GB2W_ACCEPT_SPAWN : 0" in inplace,
      "GB2W_ACCEPT_SPAWN is passed only through `accepted` (set by the confirmed spawn warning)")
check(re.search(r"if \(arc != GB2W_OK\) \{\s*gb_rollback\(\);", xrun) is not None and "gbs_finish" not in nocomment(xrun)
      and "gbs_save" not in nocomment(xrun) and "arc == GB2W_WRITE_FAIL ? gbs_status_text(wst)" in xrun,
      "write-failure-as-success: a refused apply (any code) rolls back, never gbs_finish/saves the half edit, and says so")
check(before(xrun, "gb2xwarp_apply(", 'gb_hold_commit("gb2 teleport")') and before(xrun, 'gb_hold_commit("gb2 teleport")', "gbmap2_undo_cross(s, &m->snap)"),
      "success commits the verified journal, then offers the undo")
check("gb2xwarp_restore(s, snap)" in xundo and 'gb_hold_commit("gb2 teleport undo")' in xundo and "gb_rollback();" in xundo
      and re.search(r"if \(!snap->valid\) return;", xundo) is not None,
      "the undo needs a valid snapshot, restores it byte for byte, commits its own journal tag, rolls back on a refusal")
check(re.search(r"rc == GB2W_OUT_OF_BOUNDS\) s_msg\(\"CANNOT PLACE\"", xrun) is not None,
      "a build that finds the spot out of bounds shows CANNOT PLACE")
check('gb_hold_commit("gb2 teleport")' in inplace and "gb_rollback();" in inplace and "gbs_finish" not in nocomment(inplace),
      "the in-map place keeps its verified commit and rollback")
ent = body("pdna_gbmap_gen2")
check("app_can_edit() ? PDNA_GBMAP_VIEWONLY_WHY : app_readonly_why()" in ent and "PDNA_GBMAP_VIEWONLY_WHY" in (ROOT / "source" / "pdna_layout.h").read_text(),
      "deny-says-omega: F1: the DENY note names the view-only visit when the cart can write, the Omega reason only when it cannot")
check("st.ed = can_edit;" in view and "!st->ed ?" in body("gbmk2_hud_sync") and 'k_gm2_hud_vo_here[] = "Here";' in src,
      "viewonly-hud-offers-start: F1: a view-only visit's HUD carries no START: remove/take words")
check(re.search(r"bool placed = false;\s*\n\s*if \(pick\.want\) \{ gbmap2_flips_commit\(s, &fl\); placed = gbmap2_do_place\(s, &pick, &cache\); \}[^\n]*\n\s*if \(pick\.want && !placed\) continue;", ent) is not None
      and re.search(r"static bool gbmap2_do_place\(", src) is not None and "return true;" not in place and re.search(r"return;", place) is None
      and "gbmap2_place_cross(s, p, cache, accepted) : gbmap2_place_in(s, p, accepted)" in place
      and re.search(r"bool yes = app_confirm\(PDNA_GBMAP_CONFIRM_TITLE, l1\);\s*s_flush_keys\(\);\s*if \(!yes\) return false;", inplace) is not None
      and re.search(r"bool yes = app_confirm\(PDNA_GBMAP_XCONFIRM_TITLE, l1\);\s*s_flush_keys\(\);\s*if \(!yes\) return false;", xrun) is not None
      and "return true;" in inplace and "return true;" in xrun,
      "decline-leaves-map: F4: a declined PLACE or warning stays on the map; do_place returns true only after a real place")
check("gbmap2_do_place(s, &pick, &cache);" in ent, "the entry passes its ROM-anchor cache to the place tail")

print("strings (S0-MOVE):")
pins = {
    "k_gm2_cantwrite_t": ("READ-ONLY", 16), "k_gm2_nothing_l2": ("Nothing was changed.", 28),
    "k_gm2_noread_l1": ("Could not read the save.", 28), "k_gm2_nobuild_l1": ("Could not build that map.", 28),
    "k_gm2_nowrite_l1": ("Could not start the write.", 28),
}
for name, (text, maxch) in pins.items():
    m = re.search(name + r'\[\]\s*=\s*"([^"]*)";([^\n]*)', src)
    check(m is not None and m.group(1) == text and "S0-MOVE" in m.group(2) and len(text) <= maxch,
          f"{name} is {text!r}, tagged S0-MOVE, fits ({len(text)} <= {maxch})")
m = re.search(r'k_gm2_line_fmt\[\]\s*=\s*"([^"]*)";([^\n]*)', src)
check(m is not None and m.group(1) == "Block (%d,%d)" and "S0-MOVE" in m.group(2), "k_gm2_line_fmt is 'Block (%d,%d)' and tagged S0-MOVE")
m = re.search(r'k_gm2_hud_fmt\[\]\s*=\s*"([^"]*)";([^\n]*)', src)
check(m is not None and m.group(1) == "MAP %u.%u" and "S0-MOVE" in m.group(2) and len(m.group(1).replace("%u", "255")) <= 11,
      "k_gm2_hud_fmt is 'MAP %u.%u' (names the shown map), tagged S0-MOVE, worst case fits")
lines = re.findall(r"^static const char k_gm2_\w+\[\][^\n]*", src, re.M)
check(len(lines) >= 6 and all("S0-MOVE" in l for l in lines), f"every file-local k_gm2_ string ({len(lines)}) carries its S0-MOVE tag")


# ---------------------------------------------------------------------------- P472-B2-B: the markers
print("P472-B2-B: markers, the cell lines, START:")
draw, build, objs, flip, fcommit, hud = (body("gbmk2_draw"), body("gbmk2_build"), body("gbmk2_objects"), body("gbmap2_flip"),
                                         body("gbmap2_flips_finish") + body("gbmap2_flips_commit"), body("gbmk2_hud_sync"))   # P472-PN1: the commit tail lives in gbmap2_flips_finish
check(all((draw, build, objs, flip, fcommit, hud)), "the marker functions all exist")
check("if (!gbmk2_drawn(m)) continue;" in draw and "return !(m->gone && m->kind != GBMK2_HIDDEN);" in body("gbmk2_drawn"),   # B522-F: the rule is a shared predicate the glove hover also uses
      "the hide rule: a person, trainer or ball whose flag is set is not drawn (a taken hidden item is, dimmed)")
check("if (o[0] == 0u) continue;" in objs and "(flag >> 8) == 0xFFu && (flag & 0xFFu) != 0xFFu) continue;" in objs
      and "m.gone = gbmk2_flag_set(s, game, flag)" in objs,
      "the game's own mask rule: sprite 0 and the always-masked flags are left out, a set flag = gone")
check("static GbMk2" not in nocomment(src) and "GbMk2Buf* mk = (GbMk2Buf*)" in view and "_Static_assert(GBMAP2_SHELL_NEED_MEASURED" in src
      and "sizeof(GbMk2Buf)" in src, "the marker table sits in the arena tail past the zoom data, a static assert proves it fits")
check(re.search(r"if \(m && m->kind == GBMK2_DOOR\) \{\s*GbMap2Map nm; GbMap2Events dev;\s*if \(m->a == 0xFFu \|\| !rgm2_map\(&st\.g, m->a, m->b, &nm\) \|\| !gbmap2_switch_map\(&gs, &st, &nm\)\) \{ snd_deny\(\); continue; \}", view),
      "START on a door opens its target map (the exit door has none)")
check(re.search(r"if \(m && gbmk2_switchable\(m\)\) \{\s*if \(!can_edit\) want_act = GB2ACT_DENY;\s*else \{ want_act = GB2ACT_FLIP; want_flag = m->flag; \}\s*break;", view),
      "START on a ball or hidden item breaks out with a flip, or a deny when read-only (no write from inside the shell)")
check("gbfl_set(" not in view and "gbs_finish" not in view and "gbs_write" not in view, "the view itself writes nothing")
check(before(flip, "const bool omega = app_can_edit();", "gbml2_key_set(s, game, flag, !was)") and "if (!omega) { snd_deny();" in flip
      and before(flip, "if (!f->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T", "gbml2_key_set(s, game, flag, !was)")
      and "f->warned = true;" in flip,
      "the switch: the Omega gate, then CAUTION once per visit, then the one gbml2_key_set (B509-L2: region-aware)")
check("flag >= (uint16_t)GBML2_KEYS" in flip and "!gbml2_key_editable(game, flag)" in flip, "a key past the event + daily regions (or an unmeasured one) is refused, never written")
check(fcommit.count("gbs_finish(s)") == 1 and fcommit.count("gb_rollback();") == 2 and 'gb_hold_commit("map flags")' in fcommit
      and "if (!dirty) return;" in fcommit, "ONE gbs_finish per visit, a refusal or decline rolls back, a net-zero visit writes nothing")
check(re.search(r"if \(pick\.act == GB2ACT_FLIP\) gbmap2_flip\(s, &fl, pick\.flag\);", entry_src := body("pdna_gbmap_gen2"))
      and entry_src.count("gbmap2_flips_commit(s, &fl);") >= 3, "the entry runs the switch after the shell, and commits before a place, the lists and the info page")
check("gb_item_label(GBIN_GEN2, m->a" in hud and "k_gm2_hud_door" in hud, "the cell line names the item (Gen-2 table) and the door's target map")

# ----------------------------------------------------------------------------------------------- mutants
MUTANTS = {
    "keep-clamp": ("ncx = gbmap2_step(cur_bx, -sstep, st.map.width);", "ncx = clampi(cur_bx - sstep, 0, st.map.width - 1);"),
    "drop-hold-reset": ("        cjump.at_home = false;\n        hold = 0;\n", "        cjump.at_home = false;\n"),
    "drop-target-bound-check": ("  if (*lbx >= nm->width || *lby >= nm->height) return GBSEAM2_OFF;\n", ""),
    "drop-app_can_edit": ("  if (!app_can_edit()) {", "  if (0) {"),
    "write-failure-as-success": ("  if (arc != GB2W_OK) {\n    gb_rollback();", "  if (arc != GB2W_OK) {\n    gbs_finish(s);"),
    "Gb2XBuild-as-stack-local": ("static bool gbmap2_place_cross_run(GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache, bool accepted) {\n",
                                 "static bool gbmap2_place_cross_run(GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache, bool accepted) {\n  Gb2XBuild stray;\n"),
    "skip-in-map-risk-check": ("  if (!gbmap2_warn_state(s, &accepted)) return false;\n", "  if (cross && !gbmap2_warn_state(s, &accepted)) return false;\n"),
    "refuse-on-unjoined": ("  return gbmap2_ask(body);\n", "  gbmap2_ask(body);\n  return false;\n"),
    "toggled-off-item-drawn": ("    if (!gbmk2_drawn(m)) continue;   /* the hide rule */\n", ""),
    "start-flips-without-caution": ("  if (!f->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T", "  if (0 && !f->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T"),
    "start-on-door-does-nothing": ("          if (m->a == 0xFFu || !rgm2_map(&st.g, m->a, m->b, &nm) || !gbmap2_switch_map(&gs, &st, &nm)) { snd_deny(); continue; }\n",
                                   "          (void)nm; snd_deny(); continue;\n"),
    "Gb2XMem-as-stack-local": ("static bool gbmap2_place_cross_run(GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache, bool accepted) {\n",
                               "static bool gbmap2_place_cross_run(GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache, bool accepted) {\n  Gb2XMem stray;\n"),
    "deny-says-omega": ("app_can_edit() ? PDNA_GBMAP_VIEWONLY_WHY : app_readonly_why()", "app_readonly_why()"),
    "viewonly-hud-offers-start": ("  st.ed = can_edit;\n", "  st.ed = true;\n"),
    "decline-leaves-map": ("      if (pick.want && !placed) continue;", "      if (0) continue;"),
    "do-place-true-on-decline": ("  if (!gbmap2_warn_state(s, &accepted)) return false;\n", "  if (!gbmap2_warn_state(s, &accepted)) return true;\n"),
    "in-map-decline-reports-placed": ("  if (!yes) return false;\n\n  Gb2WarpSnap snap;", "  if (!yes) return true;\n\n  Gb2WarpSnap snap;"),
    "flip-skips-omega-gate": ("  if (!omega) { snd_deny();", "  if (0) { snd_deny();"),
    "readonly-start-flips": ("          if (!can_edit) want_act = GB2ACT_DENY;\n          else {", "          if (0) want_act = GB2ACT_DENY;\n          else {"),
}
if "--mutants" in sys.argv:
    print("mutants:")
    (ROOT / "tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (old, new) in MUTANTS.items():
            if src.count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {src.count(old)} times")
                continue
            p = Path(td) / (name + ".c")
            p.write_text(src.replace(old, new))
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(p)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")

print("host_p472b2_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
