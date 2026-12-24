#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b566s2b_sites_test.py -- B566 slice 2b: moving decorations on the map, pinned with teeth.

The placement rules are pure C (tests/host_sbplace_test.c). The wiring in pdna_map.c / pdna_main.c / pdna_decor.c
cannot be host-run, so it is pinned on comment-stripped function bodies, and every pin is shown to FAIL on a mutant
of the real source on every run:

  F1  SELECT swaps the base identity with the place, and home is drawn with none (F-j)
  F2  the door's record is used only on that record's own room, else the save's var
  F3  outside group 25 no base identity survives; base_slot starts at -1 on every load
  F4  the list panel and the full lists put the base identity back before they return to where they started
  S1  moved decorations are staged with or without switches; a refusal re-reads SaveBlock1
  S2  the save standing in the edited base: the room draws again, same-tile landing, warp restored on refusal
  S3  the hand is emptied on every way out, and a failed repaint puts the decoration back before ending the view
  S4  while holding: B returns first, SELECT stows, START and L/R do nothing, the cursor stays in the room
  S5  A order (hand, character, base); read-only is asked before anything is lifted; a drop writes only if it fits
  S6  a friend's base offers every id; Put away says when the dolls went too
  S7  a piece dropped where it was lifted goes back unchanged, nothing is staged
  S8  the carried piece is a picture only: off before the room is judged, on put away and on a map load
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "source"
SRC = {n: (ROOT / n).read_text() for n in ("pdna_map.c", "pdna_main.c", "pdna_decor.c")}


def strip(text: str) -> str:
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def body(text: str, name: str) -> str:
    """The body of the DEFINITION of `name` (a declaration or call is skipped)."""
    m = re.search(r"^[A-Za-z_][^\n;=]*\b" + name + r"\s*\([^;{]*\)\s*\{", text, flags=re.M)
    if not m:
        return ""
    depth, i = 1, m.end()
    while depth and i < len(text):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[m.end():i - 1]


def before(b: str, first: str, then: str) -> bool:
    a, z = b.find(first), b.find(then)
    return 0 <= a < z


def f1(t):
    b = body(t["pdna_map.c"], "map_select_swap")
    fail = b[b.find("!map_switch("):]
    return ("v->base_id = to.base;" in b and "to.base == here.base" in b
            and "(MvPlace){ v->home_group, v->home_num, 0, 0, 0, false," in b
            and "v->away_base = here.base;" in b
            and "v->base_id = here.base;" in fail and "v->away_base = was_away.base;" in fail
            and "map_select_swap();" in body(t["pdna_map.c"], "map_view"))


def f2(t):
    return "if (v->base_id && sbmap_interior(v->base_id) == (int)v->num) {" in body(t["pdna_map.c"], "apply_base_decor")


def f3(t):
    a = body(t["pdna_map.c"], "apply_base_decor")
    return (before(a, "v->base_slot = -1;", "v->group != SB_INTERIOR_GROUP")
            and before(a, "if (!rec) {", "v->base_slot = (int8_t)slot;")
            and "if (ng != SB_INTERIOR_GROUP) v->base_id = 0;" in body(t["pdna_map.c"], "map_switch"))


def f4(t):
    p = body(t["pdna_map.c"], "map_open_panel_run")
    full = body(t["pdna_map.c"], "map_open_lists")
    n_switch = len(re.findall(r"map_switch\(og, on, ox, oy\)", p))
    n_put = len(re.findall(r"v->base_id = bid;(?:(?!map_switch).)*?map_switch\(og, on, ox, oy\)", p, flags=re.S))
    return ("const uint8_t bid = v->base_id;" in p and "const uint8_t bid = v->base_id;" in full
            and n_switch == 3 and n_put == 2       # the third runs only when base_id == bid already
            and "v->num != on || v->base_id != bid)" in p
            and "if (lost) v->base_id = bid;" in p and "if (c.flipped || lost) {" in p
            and before(full, "v->base_id = bid;", "map_switch(og, on, ox, oy)"))


def s1(t):
    b = body(t["pdna_map.c"], "map_flags_stage")
    return ("if (!flags && !v->decor_dirty) return;" in b
            and 'if (!v->decor_dirty) ok = v->sb1 && app_hold_sb1("Map flags");' in b
            and 'decor_stage(flags ? "Map changes" : "Base decor")' in b
            and "if (!ok && v->decor_dirty) app_sb1_reload();" in b
            and before(b, "app_sb1_reload();", "v->decor_dirty = false;")
            and "gen3_read_saveblock1(g_save, g_vinfo.slot, g_sb1);" in body(t["pdna_main.c"], "app_sb1_reload"))


def s2(t):
    b = body(t["pdna_map.c"], "decor_stage")
    return (before(b, "sb_me_in(", "sb_redraw_on_load(v->sb1, v->game);")
            and before(b, "sb_redraw_on_load(v->sb1, v->game);", "sb_landing(")
            and before(b, "g3warp_snapshot(", "g3warp_apply(")
            and "if (g3warp_apply(v->sb1, v->sb2, v->game, &w) && app_hold_sb12(name)) return true;" in b
            and before(b, "app_hold_sb12(name)", "g3warp_restore(v->sb1, v->sb2, snap);"))


def s3(t):
    b = body(t["pdna_map.c"], "map_view")
    return (before(b, "decor_put_back();", "moam_shutdown();\n  mgfx_exit();")
            and before(b, "decor_put_back();", "map_flags_stage();")
            and "{ decor_put_back(); v->fatal = true; }" in body(t["pdna_map.c"], "decor_repaint"))


def s4(t):
    b = body(t["pdna_map.c"], "map_view")
    return (before(b, "if (key_hit(KEY_B)) {", "decor_cancel();") and before(b, "decor_cancel();", "v->in_base && v->ret_ok")
            and "if (v->held_id) decor_stow();" in b and "else map_select_swap();" in b
            and "if (key_hit(KEY_START) && !in_region && !v->held_id) {" in b
            and "if (zdir && v->held_id) { snd_deny(); zdir = 0; }" in b
            and "if ((unsigned)(v->cx + dx) >= (unsigned)v->lay.width)  dx = 0;" in b
            and "if ((unsigned)(v->cy + dy) >= (unsigned)v->lay.height) dy = 0;" in b)


def s5(t):
    b = body(t["pdna_map.c"], "map_view")
    a = body(t["pdna_map.c"], "decor_a")
    d = body(t["pdna_map.c"], "decor_drop")
    fit = body(t["pdna_map.c"], "decor_fit")
    return (before(b, "} else if (v->held_id) {", "v->cx == v->home_x && v->cy == v->home_y) {\n        v->carrying = true;")
            and before(a, "!app_can_edit()", "decor_pick_up(slot)")
            and before(d, "if (decor_fit(true)) {", "decor_changed();")
            and before(fit, "if (write) {", "memcpy(rec + SBREC_IDS, ids, sizeof ids);")
            and fit.count("rec + SBREC_IDS, ids") == 1
            and "} else if (v->group == SB_INTERIOR_GROUP && v->num < SB_INTERIOR_MAPS && v->sb1 && sbmap_supported((int)v->game)) {" in b
            and "if (v->group == SB_INTERIOR_GROUP && !v->carrying && !a_takes_me) drec = decor_rec_of(v->base_slot);" in b
            and "const bool a_takes_me = !v->held_id && v->group == v->home_group" in b)


def s6(t):
    return ("decor_pick(v->sb1, v->game, v->rc, v->base_slot != 0)" in body(t["pdna_map.c"], "decor_choose")
            and "if (dc_placed_list(s->sb1, s->g, s->ids) < was - 1) d_msg(UI_TITLE, PDNA_SBD_AWAY_DOLLS, 0);"
            in t["pdna_decor.c"]
            and "if (!s->any_id) siprintf(r, PDNA_P471_DECOR_USED_FMT," in t["pdna_decor.c"])


def s7(t):
    d = body(t["pdna_map.c"], "decor_drop")
    return (before(d, "v->cx == v->held_x && v->cy == v->held_y) {", "decor_put_back(); snd_ok(); decor_repaint();")
            and before(d, "decor_put_back();", "if (decor_fit(true)) {"))


def s8(t):
    m = t["pdna_map.c"]
    return (before(body(m, "decor_fit"), "decor_ghost(false);", "decor_try(rec, v->held_id)")
            and "decor_ghost(false);" in body(m, "decor_stow") and "v->gh_w = 0;" in body(m, "map_switch")
            and "if (!dfit) decor_ghost(true);" in body(m, "map_view"))


def sub(file, old, new, nth=0):
    """A mutant: replace the nth occurrence of `old` in `file`; the run fails loudly if the anchor is gone."""
    def f(t):
        i = -1
        for _ in range(nth + 1):
            i = t[file].find(old, i + 1)
            if i < 0:
                raise SystemExit(f"mutant anchor gone: {old!r}")
        out = dict(t)
        out[file] = t[file][:i] + new + t[file][i + len(old):]
        return out
    return f


M = "pdna_map.c"
PINS = (("F1", f1), ("F2", f2), ("F3", f3), ("F4", f4),
        ("S1", s1), ("S2", s2), ("S3", s3), ("S4", s4), ("S5", s5), ("S6", s6), ("S7", s7), ("S8", s8))
MUTANTS = [
    ("F1", f1, "swap line removed", sub(M, "v->base_id = to.base; ", "")),
    ("F1", f1, "home keeps the base", sub(M, "v->home_num, 0, 0, 0, false,", "v->home_num, here.base, 0, 0, false,")),
    ("F1", f1, "a failed switch keeps the new base", sub(M, "v->base_id = here.base; ", "")),
    ("F2", f2, "interior check removed", sub(M, " && sbmap_interior(v->base_id) == (int)v->num", "")),
    ("F3", f3, "base kept outside 25", sub(M, "if (ng != SB_INTERIOR_GROUP) v->base_id = 0;", "")),
    ("F3", f3, "stale slot", sub(M, "v->base_slot = -1;\n", "")),
    ("F4", f4, "panel B restore removed", sub(M, "    v->base_id = bid;\n    if (!map_switch(og, on, ox, oy)) { v->fatal = true; return; }\n  } else if", "    if (!map_switch(og, on, ox, oy)) { v->fatal = true; return; }\n  } else if")),
    ("F4", f4, "panel B ignores the lost base", sub(M, " || v->base_id != bid)", ")")),
    ("S1", s1, "decorations staged only when flags set",
     sub(M, "if (!flags && !v->decor_dirty) return;", "if (!flags) return;")),
    ("S1", s1, "app_sb1_reload not called", sub(M, "if (!ok && v->decor_dirty) app_sb1_reload();", "")),
    ("S2", s2, "no redraw", sub(M, "  sb_redraw_on_load(v->sb1, v->game);\n", "")),
    ("S2", s2, "no warp restore", sub(M, "g3warp_restore(v->sb1, v->sb2, snap);", "")),
    ("S3", s3, "exit keeps it in the hand", sub(M, "  decor_put_back();                                     ", "  ")),
    ("S3", s3, "failed repaint loses it", sub(M, "{ decor_put_back(); v->fatal = true; }", "v->fatal = true;")),
    ("S4", s4, "B leaves the base while holding", sub(M, "        decor_cancel();\n        if (v->fatal) break;", "")),
    ("S4", s4, "START works while holding", sub(M, " && !v->held_id) {", ") {")),
    ("S4", s4, "cursor leaves the room", sub(M, "      if ((unsigned)(v->cy + dy) >= (unsigned)v->lay.height) dy = 0;\n", "")),
    ("S5", s5, "read-only picks up", sub(M, "  if (!app_can_edit()) {\n    map_dialog(PDNA_SBD_RO_TITLE", "  if (0) {\n    map_dialog(PDNA_SBD_RO_TITLE")),
    ("S5", s5, "drop ignores the rules", sub(M, "if (decor_fit(true)) {", "if (0) {")),
    ("S5", s5, "no placing where the save stands",
     sub(M, "if (v->group == SB_INTERIOR_GROUP && !v->carrying && !a_takes_me) drec", "if (v->in_base && !v->carrying) drec")),
    ("S5", s5, "decoration words on the character's tile",
     sub(M, "if (v->group == SB_INTERIOR_GROUP && !v->carrying && !a_takes_me) drec", "if (v->group == SB_INTERIOR_GROUP && !v->carrying) drec")),
    ("S6", s6, "friend base counts like own", sub(M, "v->base_slot != 0);", "false);")),
    ("S6", s6, "friend categories show the player's counts",
     sub("pdna_decor.c", "if (!s->any_id) siprintf(r, PDNA_P471", "siprintf(r, PDNA_P471")),
    ("S6", s6, "dolls put away silently", sub("pdna_decor.c", "d_msg(UI_TITLE, PDNA_SBD_AWAY_DOLLS, 0);", ";")),
    ("S5", s5, "decorations on the tide ship", sub(M, "v->num < SB_INTERIOR_MAPS && ", "")),
    ("S7", s7, "a put-back counts as a change", sub(M, "!v->held_new && v->cx == v->held_x", "0 && v->cx == v->held_y")),
    ("S8", s8, "the picture is judged as the room", sub(M, "  decor_ghost(false);                            ", "")),
    ("S8", s8, "a map load keeps the old cells", sub(M, "  v->gh_w = 0;                       ", "")),
    ("F4", f4, "lists restore removed", sub(M, "    v->base_id = bid;\n    if (!jumped", "    if (!jumped")),
]


def main() -> int:
    real = {k: strip(v) for k, v in SRC.items()}
    bad = 0
    for name, pin in PINS:
        ok = pin(real)
        bad += not ok
        print(f"  {'ok  ' if ok else 'FAIL'} {name} on the source")
    for name, pin, what, mut in MUTANTS:
        red = not pin({k: strip(v) for k, v in mut(SRC).items()})
        bad += not red
        print(f"  {'ok  ' if red else 'FAIL'} {name} mutant '{what}' {'RED' if red else 'SURVIVED'}")
    print("host_b566s2b_sites_test: " + ("all pins hold, every mutant red" if not bad else f"{bad} FAILED"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
