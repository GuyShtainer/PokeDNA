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
Usage: host_p472m1_sites_test.py [pdna_gbmap.c [pdna_gbmap2.c]]  (paths for the mutant runs)."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
P1 = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "source" / "pdna_gbmap.c"
P2 = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "source" / "pdna_gbmap2.c"
PI = ROOT / "source" / "pdna_gbmapinfo.c"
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


def gen(tag, path, n, zoom, jumpfn, jump_t, pan, follow):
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
    check(re.search(r"if \(gbmapinfo_page\(&info\) != GBMAPINFO_VIEW\) return;", entry) is not None,
          "only a VIEW answer opens the view; B on the page leaves")
    check("for (int visit = 0; visit < 1000; visit++)" in entry, "the page/view loop is bounded")
    check(re.search(r"if \(pick\.want\)\s*\n?\s*gbmap\w*_do_place", entry) is not None,
          "the place tail runs only on a pick")
    check("_do_place(" not in view, "the view itself never runs the place tail (its frame is gone first)")

    # zoom
    check(re.search(r"if \(k & \(KEY_L \| KEY_R\)\) \{ " + zoom + r"\(&gs, \(k & KEY_R\) != 0\); continue; \}", view)
          is not None, "L/R call the zoom helper, R = in")
    check("gbscr_toggle_scale" not in view, "the view never toggles the scale itself")
    check("snd_deny()" in zfn and "gbscr_toggle_scale(gs)" in zfn and "zoom_in == (gb_scale_mode != 0)" in zfn,
          "the zoom helper refuses at an end and otherwise steps the scale")
    check("PDNA_GBSCR_ACT_SIZE" not in src, "SIZE is in no legend")
    check("if (k & (KEY_L | KEY_R)) continue;" in view and before(view, "placing = true;", "if (k & (KEY_L | KEY_R)) continue;"),
          "L/R are inert while placing")

    # SEL jump
    check(re.search(r"if \(k & KEY_SELECT\) \{\s*int tx, ty;\s*if \(" + jumpfn + r"\(&jump, st\.vbx, st\.vby, &tx, &ty\)\) \(void\)" + jump_t, view)
          is not None, "SEL jumps the view home/away")
    check(re.search(r"if \(k & KEY_SELECT\) \{[^}]*" + jumpfn + r"\(&cjump, cur_bx, cur_by[^}]*" + follow, view, re.S)
          is not None, "SEL while placing jumps the cursor and the view follows")

    # legend + can_edit
    check(re.search(r"kLegendPlain\[4\]\s*=\s*\{\s*can_edit \? PDNA_GBSCR_ACT_PLACE : 0,\s*PDNA_GBSCR_ACT_BACK,\s*PDNA_GBSCR_ACT_JUMP,\s*0 \}", view)
          is not None, "plain legend = { PLACE only when can_edit, BACK, JUMP, 0 }")
    check(re.search(r"kLegendPlacing\[4\]\s*=\s*\{\s*PDNA_GBSCR_ACT_PLACE,\s*PDNA_GBSCR_ACT_BACK,\s*0,\s*0 \}", view)
          is not None, "placing legend unchanged (PLACE, BACK)")
    check(re.search(r"if \(k & KEY_A\) \{\s*if \(!can_edit\) \{ snd_deny\(\); continue; \}\s*placing = true;", view)
          is not None, "A enters placing only after the can_edit gate")
    check("PDNA_GBMAP_HINT_ZOOM" in src, "the L/R ZOOM hint is painted beside the pan hint")


gen("Gen 1", P1, 1, "gbmap_zoom", "gbjump_next", "gbmap_pan_to", "pan", "gbmap_follow")
gen("Gen 2", P2, 2, "gbmap2_zoom", "gbjump2_next", "gbmap2_pan_to", "pan", "gbmap2_follow")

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

print("host_p472m1_sites_test:", "all checks passed" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
