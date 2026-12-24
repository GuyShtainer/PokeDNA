#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-M1 (part A) sites pin: the Game Boy map screens' info page, L/R zoom, SEL jump and legend
(source/pdna_gbmap.c = Gen 1, source/pdna_gbmap2.c = Gen 2, source/pdna_gbmapinfo.c = the page).

Pins what a review would otherwise re-derive by reading:
  * page first: pdna_gbmap_gen1/2 loop gbmapN_info -> gbmapinfo_page -> view -> place tail; only a
    VIEW answer opens the view; the place tail runs only on a pick, after the view returned;
  * L/R step the zoom (R in, L out) through a refusing zoom helper; the view never calls
    gbscr_toggle_scale itself and SIZE is gone from every legend;
  * SEL is the home/away jump (view and placing cursor); L/R stay inert while placing;
  * the plain legend is { PLACE only when can_edit, BACK, JUMP, 0 }; A is gated on can_edit;
  * the S0-MOVE strings of the page fit the 240 px screen at 8 px a glyph in their worst case.
  * part B (Gen-2 map lists): START in the view closes it (the view never runs the lists); the lists run from the entry
    only after the arena tail is released; a jump reopens the view view-only; the flag flip is gated on can_edit, behind
    the one-time CAUTION, mirrored into the touched mask; ONE gbs_finish per visit at close, gb_rollback on a refusal,
    gb_hold_commit("map flags") on success, nothing for a net-zero visit; what a visit located is cached on the stack.
Usage: host_p472m1_sites_test.py [pdna_gbmap.c [pdna_gbmap2.c [pdna_gbmaplist.c]]]  (paths for the mutant runs)."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
P1 = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "source" / "pdna_gbmap.c"
P2 = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "source" / "pdna_gbmap2.c"
PI = ROOT / "source" / "pdna_gbmapinfo.c"
PL = Path(sys.argv[3]) if len(sys.argv) > 3 else ROOT / "source" / "pdna_gbmaplist.c"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", m.group(0), flags=re.S) if m else ""   # comments excluded


def before(text, first, second):
    a = text.find(first)
    return a >= 0 and text.find(second, a + len(first)) > a


def gen(tag, path, n, zoom, jumpfn, jump_t, pan, follow, lists=False, zcall=None, zscale="zoom_in == (gb_scale_mode != 0)"):
    print(f"{tag}:")
    src = path.read_text()
    entry, view = body(f"pdna_gbmap_gen{n}", src), body(f"gbmap{n}_view", src)
    zfn = body(zoom, src)
    check(all((entry, view, zfn)), "entry, view and zoom helper all exist")

    # page first
    i_info = entry.find(f"gbmap{n}_info(")
    i_page = entry.find("gbmapinfo_page(")
    i_view = entry.find(f"gbmap{n}_view(")
    i_place = entry.find("_do_place(")
    check(0 <= i_info < i_page < i_view < i_place, "entry order: info fill, info page, view, place tail")
    if lists:
        check(re.search(r"else if \(ans != GBMAPINFO_VIEW\) (\{\s*)?return;", entry) is not None,
              "only a VIEW or LISTS answer goes on; B on the page leaves")
    else:
        # P472-M2-B: the Gen-1 info page also answers LISTS (dispatched in the loop, then back to the page), so the
        # "B leaves" guard is the loop form there; Gen-1's own pins live in host_p472m2_sites_test.py.
        check(re.search(r"if \(gbmapinfo_page\(&info\) != GBMAPINFO_VIEW\) return;", entry) is not None
              or re.search(r"else if \(ans != GBMAPINFO_VIEW\) (\{\s*)?return;", entry) is not None,
              "only a VIEW answer opens the view; B on the page leaves")
    check("for (int visit = 0; visit < 1000; visit++)" in entry, "the page/view loop is bounded")
    check(re.search(r"if \(pick\.want\)\s*\n?\s*gbmap\w*_do_place", entry) is not None
          or re.search(r"if \(pick\.want\) \{ gbmap1_flips_commit\(s, &fl\); (?:placed = )?gbmap_do_place\(s, &pick, &vc\); \}", entry) is not None  # P472-B1-B: marker flips commit first
          or re.search(r"if \(pick\.want\) \{ gbmap2_flips_commit\(s, &fl\); (?:placed = )?gbmap2_do_place\(s, &pick, &vc\); \}", entry) is not None,  # P472-B2-B
          "the place tail runs only on a pick")
    check("_do_place(" not in view, "the view itself never runs the place tail (its frame is gone first)")

    # zoom
    zcall = zcall or (r"if \(k & \(KEY_L \| KEY_R\)\) \{ " + zoom + r"\(&gs, \(k & KEY_R\) != 0\); continue; \}")
    check(re.search(zcall, view) is not None, "L/R call the zoom helper, R = in")
    check("gbscr_toggle_scale" not in view, "the view never toggles the scale itself")
    check("snd_deny()" in zfn and "gbscr_toggle_scale(gs)" in zfn and zscale in zfn,
          "the zoom helper refuses at an end and otherwise steps the scale")
    check("PDNA_GBSCR_ACT_SIZE" not in src, "SIZE is in no legend")
    check("if (k & (KEY_L | KEY_R)) continue;" in view and before(view, "placing = true;", "if (k & (KEY_L | KEY_R)) continue;"),
          "L/R are inert while placing")

    # SEL jump
    # P472-B1-B: Gen 1 keeps a cursor in both modes (markers sit under it, as on Gen 3), so its SEL moves the cursor
    # in both modes and the view follows; the other gens jump the view while not placing.
    check(re.search(r"if \(k & KEY_SELECT\) \{\s*int tx, ty;\s*if \(" + jumpfn + r"\(&jump, st\.vbx, st\.vby, &tx, &ty\)\) (?:\(void\))?" + jump_t, view)
          is not None or "gbmap2_sel_jump(&gs, &st, &jump, &away_mid, home_mid, st.vbx, st.vby, &tx, &ty)" in view   # P472-B2-A: the seam-aware SEL
          or (n == 1 and len(re.findall(r"if \(k & KEY_SELECT\) \{\s*int tx, ty;\s*if \(" + jumpfn + r"\(&cjump, cur_bx, cur_by", view)) == 1 and "&jump, st.vbx" not in view)
          or (n == 2 and view.count("gbmap2_sel_jump(&gs, &st, &cjump, &caway_mid, home_mid, cur_bx, cur_by, &tx, &ty)") == 1 and "&jump, st.vbx" not in view),   # P472-B2-B
          "SEL jumps the view home/away (Gen 1: the cursor, in both modes)")
    check(re.search(r"if \(k & KEY_SELECT\) \{[^}]*" + jumpfn + r"\(&cjump, cur_bx, cur_by[^}]*" + follow, view, re.S)
          is not None or re.search(r"if \(k & KEY_SELECT\) \{[^}]*gbmap2_sel_jump\(&gs, &st, &cjump, &caway_mid, home_mid, cur_bx, cur_by[^}]*" + follow, view, re.S)
          is not None, "SEL while placing jumps the cursor and the view follows")

    # legend + can_edit
    check(re.search(r"kLegendPlain\[4\]\s*=\s*\{\s*can_edit \? PDNA_GBSCR_ACT_PLACE : 0,\s*PDNA_GBSCR_ACT_BACK,\s*PDNA_GBSCR_ACT_JUMP,\s*" + ("PDNA_GBSCR_ACT_LISTS" if lists else "0") + r" \}", view)
          is not None, "plain legend = { PLACE only when can_edit, BACK, JUMP, " + ("LISTS" if lists else "0") + " }")
    check(re.search(r"kLegendPlacing\[4\]\s*=\s*\{\s*PDNA_GBSCR_ACT_PLACE,\s*PDNA_GBSCR_ACT_BACK,\s*0,\s*0 \}", view)
          is not None, "placing legend unchanged (PLACE, BACK)")
    check(re.search(r"if \(k & KEY_A\) \{\s*if \(!can_edit\) \{ snd_deny\(\); continue; \}\s*placing = true;", view)
          is not None, "A enters placing only after the can_edit gate")
    check("PDNA_GBMAP_HINT_ZOOM" in src, "the L/R ZOOM hint is painted beside the pan hint")


gen("Gen 1", P1, 1, "gbmap_zoom", "gbjump_next", "gbmap_jump_to", "pan", "gbmap_follow", lists=True,  # B1-B: START LISTS in the view
    zcall=r"if \(k & \(KEY_L \| KEY_R\)\) \{ gbmap_zoom\(&gs, &st, maptiles, \(k & KEY_R\) != 0, cur_bx, cur_by\); continue; \}",  # P472-Z1-B
    zscale="gb_scale_mode != 0")
# P472-Z1-A: Gen 2's zoom helper also steps the screen-local 1/2 and 1/4 levels (pinned in host_p472z1_sites_test.py)
gen("Gen 2", P2, 2, "gbmap2_zoom", "gbjump2_next", "gbmap2_pan_to", "pan", "gbmap2_follow", lists=True,
    zcall=r"if \(k & \(KEY_L \| KEY_R\)\) \{[^}]*gbmap2_zoom\(&gs, &st, meta_cache, \(k & KEY_R\) != 0, cur_bx, cur_by\);[^}]*continue;",
    zscale="gb_scale_mode != 0")

print("page:")
pg = PI.read_text()
fmts = {
    "k_gbi_here1": ("map %u  at (%u,%u)", ["255", "255", "255"]),
    "k_gbi_here2": ("map %u.%u  at (%u,%u)", ["255"] * 4),
    "k_gbi_foot2": ("B back", []),
    "k_gbi_fused": ("(built in)", []),
    "k_gbi_nomap": ("Could not read this map.", []),
}
for name, (text, args) in fmts.items():
    m = re.search(name + r'\[\]\s*=\s*"([^"]*)"', pg)
    check(m is not None and m.group(1) == text, f"{name} is {text!r}")
    worst = text
    for a in args:
        worst = worst.replace("%u", a, 1)
    check(4 + 8 * len(worst) <= 240, f"{name} worst case ({len(worst)} glyphs) fits 240 px")
check(re.search(r"if \(in->ok\) return GBMAPINFO_VIEW;\s*snd_deny\(\);", pg) is not None, "A without a readable map is refused")
check(re.search(r"if \(in->lists && in->ok\) return GBMAPINFO_LISTS;\s*snd_deny\(\);", pg) is not None,
      "START opens lists only when offered and readable, else refused")


print("part B (Gen-2 map lists):")
src2 = P2.read_text()
v2, ent2, lst2, inf2 = body("gbmap2_view", src2), body("pdna_gbmap_gen2", src2), body("gbmap2_lists", src2), body("gbmap2_info", src2)
check(all((v2, ent2, lst2, inf2)), "view, entry, lists wrapper and info all exist")
check(re.search(r"if \(k & KEY_START\) \{.*?if \(m\) \{ snd_deny\(\); continue; \}[^\n]*\n\s*panel_now = true;[^\n]*\n\s*continue;", v2, re.S) is not None
      and before(v2, "if (!placing) {", "KEY_START"),   # P472-B2-B: START on nothing opens the lists; on a marker it switches or goes through the door
      "START in the plain view closes it (not while placing)")
check("pick->lists = want_lists;" in v2 and "gbmaplist_run" not in v2 and "gbmap2_lists(" not in v2,
      "the view only reports START; the lists never run inside it (its shell and tail are still held)")
check(re.search(r"gbmap2_view\(s, can_edit && !vonly, &pick, aim\.set \? &aim : 0, &fl, &vc\);", ent2) is not None,
      "a lists jump reopens the view with PLACE off (can_edit && !vonly; W5A: a region pick keeps PLACE)")
check("if (aim && aim->set) { group = aim->group;" in src2, "the view takes the aimed map and cell over the save's own position")
check(before(ent2, "gbmap2_view(", "gbmap2_lists(") and ent2.count("gbmap2_lists(") == 1,
      "the full-screen lists run from the entry in one place (the panel's FULL, P472-PN1: START opens the panel, not the lists) and never from the view")
rel = [m.start() for m in re.finditer(r"gb12_arena_tail_release\(\);", lst2)]
runs = [m.start() for m in re.finditer(r"gbmaplist_run\(", lst2)]
check(len(runs) == 1 and len(rel) >= 1 and all(any(r < u for r in rel) for u in runs),
      "the scratch tail is released before gbmaplist_run (B524-H2: one path for the fused and the SD ROM)")
check(inf2.find("gbmap2_title_matches(") < inf2.find("gbj2_visit_open(") and "gbj2_open(" not in src2.replace("gbj2_visit_open(", ""),
      "the places are reused only through the visit cache (keyed in rom_gbjoin.c), and the title check runs first on every open")
check(re.search(r"Gbj2Visit vc; memset\(&vc, 0, sizeof vc\);", ent2) is not None and "static Gbj2Visit" not in src2,
      "the visit cache is a stack local of the entry (no static, dead when the screen leaves)")

lp = PL.read_text()
flip, comm, run = body("gml_flip", lp), body("gml_close_commit", lp), body("gbmaplist_run", lp)
check(all((flip, comm, run)), "flip, close-commit and run all exist")
cl = re.sub(r"/\*.*?\*/|//[^\n]*", "", lp, flags=re.S)
check(cl.count("gbs_finish(") == 1 and cl.count("gb_hold_commit(") == 1 and cl.count("gb_rollback()") == 3,
      "ONE gbs_finish and one gb_hold_commit in the file; gb_rollback three times (a refusal, a declined confirm, a refused flip)")
check("gbs_finish" not in flip and "gb_hold_commit" not in flip and "gb_persist" not in cl,
      "a flip commits nothing (no per-flip finish or write)")
check(re.search(r'gb_hold_commit\("map flags"\)', comm) is not None, 'the step is named "map flags"')
check(re.search(r"GbsStatus st = gbs_finish\(c->s\);\s*if \(st != GBS_OK\) \{\s*gb_rollback\(\);\s*snd_error\(\);\s*msg_wait\(k_gml_edit_t, UI_WARN, gbs_status_text\(st\), PDNA_GBFLIP_NOCHANGE_L2\);",
                comm) is not None, "a refused finish rolls back, errors and says nothing was changed")
check(comm.find("if (!ml_mask_any(c->L.mask)) return;") == comm.find("if (") and comm.find("ml_mask_any") < comm.find("gbs_finish"),
      "a net-zero visit (empty mask) returns before any finish")
check(re.search(r"if \(!gb_hold_live\(\) && !app_confirm\([^)]*\)\) \{ gb_rollback\(\); ml_mask_clear", comm) is not None,
      "a declined plain-write confirm rolls the image back")
check(comm.rstrip().endswith("ml_mask_clear(c->L.mask);\n}") or "ml_mask_clear(c->L.mask);\n}" in comm, "the mask is cleared once the visit is committed")
i_can = flip.find("if (!c->can_edit) return false;")
i_set = flip.find("gbml2_key_set(")
i_cau = flip.find("PDNA_GBFLIP_CAUTION_L1")
i_mask = flip.find("ml_mask_flip(")
check(0 <= i_can < i_cau < i_set < i_mask, "flip order: can_edit gate, one-time CAUTION, gbml2_key_set (B509-L2: region-aware), mask flip")
check("c->warned = true" in flip and "if (!c->warned)" in flip, "the CAUTION shows once per visit")
check(re.search(r"if \(!ml_mask_flip\(c->L\.mask, r->flag\)\) \{[^}]*gbml2_key_set\(c->s, c->game, r->flag, was\)", flip) is not None,
      "a flip the mask cannot track is put back at once")
check("c.can_edit = can_edit;" in run, "the lists take the screen's can_edit, never a constant")
check(re.search(r"pdna_gbmap_gen2\(gs, ed && app_can_edit\(\)\)", (ROOT / "source" / "pdna_gen12.c").read_text()) is not None,
      "the GB map is opened with ed && app_can_edit()")
check(re.search(r"if \(gbml2_key_set\(c->s, c->game, r->flag, !was\) != GBS_OK\) \{ gb_rollback\(\); ml_mask_clear\(c->L\.mask\); snd_deny\(\); return false; \}", flip) is not None,
      "a refused gbml2_key_set rolls the image back before it denies (M1-4)")
check("PDNA_GBFLIP_NOSAVE_L1" in flip and flip.find("c->region_ok") < flip.find("gbml2_key_set(c->s, c->game, r->flag, !was)"),
      "an unreadable flag region gives the could-not-read screen and no flip")
i_tail, i_open, i_commit, i_rel = (run.find(x) for x in ("gb12_arena_tail(GB12_ARENA_TAIL_SLACK)", "maplist_open(", "gml_close_commit(&c)", "gb12_arena_tail_release()"))
check(0 <= i_tail < i_open < i_commit < i_rel, "run order: borrow the tail, lists, commit, release the tail")
check(len(re.findall(r"^static (?!const|bool|int|void|uint16_t|__attribute__)\w", lp, re.M)) == 0 and
      len(re.findall(r"^static (?:uint|int|char|bool|GbMl2|Gml|MlRow)\w*\s+\w+\s*(?:\[[^\]]*\])?\s*(?:=|;)", lp, re.M)) == 0,
      "the lists file holds no mutable file-scope state")
# S0-MOVE strings: text pinned, worst-case width pinned
def lit(name):
    m = re.search(r"k_" + name + r'\[\]\s*=\s*"([^"]*)";', lp)
    return m.group(1) if m else None
for name, text, args, maxch in (("gml_trainer_fmt", "Trainer %u-%u", ["255", "255"], 15), ("gml_person_fmt", "Person %u", ["256"], 10),
                                ("gml_item_fmt", "ITEM-%u", ["255"], 10), ("gml_place_fmt", "Map %u.%u", ["255", "255"], 11)):
    t = lit(name)
    check(t == text, f"k_{name} is {text!r}")
    worst = t or ""
    for a in args:
        worst = worst.replace("%u", a, 1)
    check(len(worst) <= maxch, f"k_{name} worst case ({len(worst)} glyphs) <= {maxch}")
check(lp.count("/* S0-MOVE") >= 11, "every file-local string carries its S0-MOVE tag")

print("host_p472m1_sites_test:", "all checks passed" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
