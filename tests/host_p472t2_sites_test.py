#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-T2 sites pin: the Gen-2 map screen's place mode (source/pdna_gbmap2.c) and its one call site.

Pins the order and the gates a review would otherwise have to re-derive by reading:
  * the PLACE legend and the A key are gated on can_edit, and SIZE is inert while placing;
  * gbmap2_do_place: bounds check, then gb2warp_spawn_flag, then the PLACE ANYWAY confirm, then the
    normal confirm, then the ONE gb2warp_apply; nothing writes before both answers;
  * GB2W_ACCEPT_SPAWN is passed only through `accepted`, which is set only after the warning was
    confirmed (the `if (!go) return;` just before it);
  * every gb_rollback (write refused, undo refused), the undo offered only with a valid snapshot;
  * pdna_gen12.c passes `ed && app_can_edit()`.
  * Gb2XMem is never a stack local (it lives in the arena tail; 23 KB would break the stack budget).
Usage: host_p472t2_sites_test.py [pdna_gbmap2.c [pdna_gen12.c]]  (the paths are for the mutant runs)
       host_p472t2_sites_test.py --mutants                         also run every named mutant on a scratch copy (each must go RED)"""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
MAP2 = Path(ARGS[0]) if len(ARGS) > 0 else ROOT / "source" / "pdna_gbmap2.c"
GEN12 = Path(ARGS[1]) if len(ARGS) > 1 else ROOT / "source" / "pdna_gen12.c"
src = MAP2.read_text()
gen12 = GEN12.read_text()
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text=src):
    """The text of function `name` (from its signature line to the closing brace at column 0)."""
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return m.group(0) if m else ""


def before(text, first, second):
    """True when `first` occurs and `second` occurs after it."""
    a = text.find(first)
    return a >= 0 and text.find(second, a + len(first)) > a


place, view, undo, entry = (body("gbmap2_do_place"), body("gbmap2_view"),
                            body("gbmap2_undo_offer"), body("pdna_gbmap_gen2"))
check(all((place, view, undo, entry)), "gbmap2_do_place, gbmap2_view, gbmap2_undo_offer, pdna_gbmap_gen2 all exist")

# --- the can_edit gates -------------------------------------------------------------------------
check(re.search(r"kLegendPlain\[4\]\s*=\s*\{\s*can_edit \? PDNA_GBSCR_ACT_PLACE : 0,", view) is not None,
      "the plain legend carries PLACE only when can_edit (P472-M1: one array, PLACE gated)")
check(re.search(r"if \(k & KEY_A\) \{\s*if \(!can_edit\) \{ snd_deny\(\); continue; \}\s*placing = true;", view)
      is not None, "A enters placing only after the can_edit gate")
check("if (k & (KEY_L | KEY_R)) continue;" in view and
      before(view, "placing = true;", "if (k & (KEY_L | KEY_R)) continue;"),
      "zoom (L/R) is inert while placing")
check("gbscr_set_legend(&gs, kLegendPlacing)" in view and "PDNA_GBSCR_ACT_SIZE" not in
      re.search(r"kLegendPlacing\[4\][^;]*;", view).group(0), "the placing legend drops SIZE")
check(re.search(r"gb2warp_apply|gbs_write_field|gb2warp_restore|gbs_finish", view) is None,
      "the viewer itself never writes (the tail runs after the shell is closed)")
check(re.search(r"if \(pick->want\)|if \(want_place\)", view) is not None and "pick->want = true" in view,
      "a pick leaves the viewer only when A confirmed a cursor block")

# --- the place tail: order (P472-B2-A: the tail is gbmap2_do_place -> gbmap2_warn_state -> gbmap2_place_in / place_cross) -----
warn, pin = body("gbmap2_warn_state"), body("gbmap2_place_in")
check(all((warn, pin)), "gbmap2_warn_state and gbmap2_place_in exist")
i_gate = place.find("app_can_edit()")
i_chk = place.find("gb2warp_check(")
i_warn = place.find("gbmap2_warn_state(")
i_in = place.find("gbmap2_place_in(")
check(0 <= i_gate < i_chk < i_warn < i_in,
      "order: the Omega gate, gb2warp_check, the save-state warnings, then the place")
i_conf = pin.find("app_confirm(PDNA_GBMAP_CONFIRM_TITLE")
i_app = pin.find("gb2warp_apply(")
check(0 <= i_conf < i_app, "in-map: the normal confirm comes before gb2warp_apply")
check(src.count("gb2warp_apply(") == 1, "exactly ONE gb2warp_apply in the screen")
check(re.search(r"gbs_write_field|gbs_finish|gb2warp_restore", pin) is None,
      "the in-map place has no other write (undo lives in gbmap2_undo_offer)")
check(re.search(r"if \(!gbmap2_ask\(PDNA_GBRISK_SPAWN\)\) return false;\s*\*spawn_ok = true;", warn) is not None,
      "accepted (spawn_ok) is set only after the spawn warning was confirmed (No cancels the whole placement)")
check(len(re.findall(r"\*spawn_ok\s*=\s*true", src)) == 1 and len(re.findall(r"\baccepted\s*=\s*true", src)) == 0,
      "the spawn acceptance is assigned true in exactly one place")
check(src.count("GB2W_ACCEPT_SPAWN") == 3 and "accepted ? GB2W_ACCEPT_SPAWN : 0" in pin,
      "GB2W_ACCEPT_SPAWN is passed only as `accepted ? GB2W_ACCEPT_SPAWN : 0` (in-map and cross-map)")
check("if (!yes) return false;" in pin and before(pin, "if (!yes) return false;", "gb2warp_apply("),
      "a No on the normal confirm returns before the write")
check("accepted ? PDNA_GBMAP_PLACED_SPAWN_L1 : PDNA_GBMAP_PLACED_L1" in pin and
      "accepted ? PDNA_GBMAP_PLACED_SPAWN_L2 : PDNA_GBMAP_PLACED_L2" in pin,
      "PLACED says the spawn line only when the warning was accepted")
check(pin.count("s_flush_keys();") >= 3 and undo.count("s_flush_keys();") >= 2,
      "every dialog is followed by a key flush")

# --- rollbacks, commit, undo --------------------------------------------------------------------
check(re.search(r"rc != GB2W_OK\) \{\s*gb_rollback\(\);", pin) is not None,
      "a refused/failed apply rolls the session back")
check(re.search(r"gb2warp_restore\(s, snap, &ust\) != GB2W_OK\) \{\s*gb_rollback\(\);", undo) is not None,
      "a refused undo rolls the session back")
flipfns = body("gbmap2_flips_finish") + body("gbmap2_flips_commit") + body("gbmap2_flip")   # P472-PN1: the commit tail moved into gbmap2_flips_finish (shared with the panel's join)
check(flipfns.count("gb_rollback();") == 3 and src.count("gb_rollback();") - flipfns.count("gb_rollback();") == 4,
      "exactly four place gb_rollback sites (in-map write + undo, cross-map write + undo), plus the marker switch's own three (P472-B2-B: declined confirm, refused finish, unwritable bit)")
check(re.search(r"if \(!gb_hold_commit\(\"gb2 teleport\"\)\) return false;", pin) is not None and
      before(pin, "gb_hold_commit(\"gb2 teleport\")", "gbmap2_undo_offer(s, &snap)"),
      "the write is committed (gb_hold_commit) before the undo is offered")
check(re.search(r"if \(!snap->valid\) return;", undo) is not None and
      before(undo, "if (!snap->valid) return;", "app_confirm(PDNA_GBMAP_UNDO_TITLE"),
      "the undo offer is gated on a valid snapshot")
check("gb_hold_commit(\"gb2 teleport undo\")" in undo, "the undo is committed too")

# --- the one call site ------------------------------------------------------------------------
check("if (gs) pdna_gbmap_gen2(gs, ed && app_can_edit());" in gen12,
      "pdna_gen12.c passes `ed && app_can_edit()` to the Gen-2 map screen")
check(re.search(r"gbmap2_view\(s, can_edit && !vonly, &pick, aim\.set \? &aim : 0, &fl, &vc\);\s*lists_seen = pick\.seen;\s*bool placed = false;\s*if \(pick\.want\) \{ gbmap2_flips_commit\(s, &fl\); placed = gbmap2_do_place\(s, &pick, &vc\); \}", entry)
      is not None, "the entry runs the viewer (view-only after a list jump), then the place tail only on a pick (P472-M1 B)")

# --- Gb2XMem is never a stack local (F5) ----------------------------------------------------------
_code = re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", src, flags=re.S))
check(re.search(r"\bGb2XMem\s+\w+\s*[;=\[]", _code) is None,
      "Gb2XMem is never declared as a variable (no stack local; only the arena-tail pointer)")

MUTANTS = {
    # name: (old, new) applied to pdna_gbmap2.c; every one must go RED
    "gb2xmem-as-stack-local": ("uint8_t* tail = gb12_arena_tail((uint32_t)sizeof(Gb2XMem));",
                               "Gb2XMem tail_local; uint8_t* tail = (uint8_t*)&tail_local;"),
    "app_can_edit-gate-deleted": ("if (!app_can_edit()) {   /* the write-site gate: Omega only, before anything is applied */\n    snd_deny();\n    s_msg(k_gm2_cantwrite_t",
                                  "if (0) {   /* the write-site gate: Omega only, before anything is applied */\n    snd_deny();\n    s_msg(k_gm2_cantwrite_t"),
    "refused-cross-write-not-rolled-back": ("    gb_rollback();   /* a refused write may leave a VALID half-edit resident: discard it, never gbs_finish/save it */\n", ""),
}
if "--mutants" in sys.argv:
    print("mutants:")
    (ROOT / "tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (old, new) in MUTANTS.items():
            if src.count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {src.count(old)} times")
                continue
            f = Path(td) / (name + ".c")
            f.write_text(src.replace(old, new))
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(f), str(GEN12)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")

print(f"host_p472t2_sites_test: {'all checks passed' if not fails else str(fails) + ' FAILED'}")
sys.exit(1 if fails else 0)
