#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-M2-B sites pin: the Gen-1 map lists screen (source/pdna_gbmaplist1.c) and its entry (source/pdna_gbmap.c).

Pins what a review would otherwise re-derive by reading:
  * the flip is gated on can_edit, refuses a "?" trainer (no flag located) before anything is written or warned, shows
    the one-time CAUTION before the first write, writes through gbfl_set_in in the ROW'S region (never the event-only
    gbfl_set), mirrors into the touched mask, and rolls back (gb_rollback + mask clear + snd_deny) on a set failure;
  * ONE gbs_finish per visit at close, gb_rollback + snd_error + EDIT REFUSED on a refusal, gb_hold_commit("map flags")
    on success, nothing for a net-zero visit, the plain-write confirm unless gb_hold_live;
  * the entry refuses a non-Gen-1 session, lends the arena tail once and releases it after the commit;
  * the info page offers START (info.lists = true) and pdna_gbmap_gen1 dispatches GBMAPINFO_LISTS to the lists;
  * the Show filter is applied per row with its own region (ml_filter's callback has no region);
  * the S0-MOVE row strings fit the 240 px screen at 8 px a glyph in their worst case.
Usage: host_p472m2_sites_test.py [pdna_gbmaplist1.c [pdna_gbmap.c]]  (paths for the mutant runs)."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PL = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "source" / "pdna_gbmaplist1.c"
P1 = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "source" / "pdna_gbmap.c"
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


lsrc, esrc = PL.read_text(), P1.read_text()
flip, close, run = body("g1l_flip", lsrc), body("g1l_close_commit", lsrc), body("gbmaplist1_run", lsrc)
opn = body("g1l_open_list", lsrc)
entry, lists, info = body("pdna_gbmap_gen1", esrc), body("gbmap1_lists", esrc), body("gbmap1_info", esrc)
check(all((flip, close, run, opn, entry, lists, info)), "every function the pins read exists")

print("flip:")
check("if (!c->can_edit) return false;" in flip and flip.find("can_edit") < flip.find("gbfl_set_in"),
      "the flip is gated on can_edit before anything is written")
check(before(flip, "g1l_known(c, r)", "msg_wait(PDNA_GBFLIP_CAUTION_T"), "a '?' trainer is refused before the CAUTION")
check("return false;" in flip.split("g1l_known(c, r)")[1].split("\n")[0] and "gbfl_set_in" not in flip.split("g1l_known(c, r)")[1].split("\n")[0],
      "the '?' refusal is a plain return, no write")
check(flip.count("PDNA_GBFLIP_CAUTION_T") == 1 and "if (!c->warned)" in flip and "c->warned = true;" in flip,
      "the CAUTION shows once per visit")
check(before(flip, "PDNA_GBFLIP_CAUTION_T", "gbfl_set_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag, !was)"),
      "the CAUTION comes before the first write")
check("gbfl_set(" not in flip and "gbfl_get(" not in lsrc, "the lists never use the event-only gbfl_set / gbfl_get")
check("k_fs_field[fs]" in flip and "k_fs_field[fs]" in body("g1l_rowflag", lsrc), "read and write both go through the row's region")
check(re.search(r"!= GBS_OK\) \{\s*gb_rollback\(\); g1l_xm_clear\(c->xmask\); snd_deny\(\); return false;\s*\}", flip) is not None,
      "a set failure rolls the image back, clears the mask, then denies")
check(before(flip, "gbfl_set_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag, !was)", "g1l_xm_flip(c->xmask, fs, fl)"),
      "the flip is mirrored into the mask after the write")
check(re.search(r"if \(!g1l_xm_flip\(c->xmask, fs, fl\)\) \{[^}]*gbfl_set_in\(c->s, G1L_RAM_GAME, k_fs_field\[fs\], r->flag, was\)",
                flip, re.S) is not None, "an untrackable flip is put back at once")

print("close:")
check(close.count("gbs_finish(") == 1, "exactly ONE gbs_finish at close")
check("gbs_finish" not in flip and "gbs_finish" not in body("g1l_prepare", lsrc), "no other function finishes the save")
check("if (!g1l_xm_any(c->xmask)) return;" in close and before(close, "g1l_xm_any", "gbs_finish("), "a net-zero visit writes nothing")
check("!gb_hold_live() && !app_confirm(" in close and before(close, "app_confirm(", "gbs_finish("),
      "the plain-write confirm comes before the finish unless the journal is live")
check(re.search(r"st != GBS_OK\) \{\s*gb_rollback\(\);\s*snd_error\(\);\s*msg_wait\(k_g1l_edit_t", close) is not None,
      "a refusal rolls back, errors, and says EDIT REFUSED")
check('gb_hold_commit("map flags")' in close, 'success commits with the journal tag "map flags"')
check(re.search(r"app_confirm\([^)]*\)\) \{ gb_rollback\(\);", close) is not None, "a declined confirm rolls back")

print("entry:")
check("s->gen != GB_GEN1" in run and "!x->ok" in run, "the screen refuses a non-Gen-1 session and unlocated tables")
check(run.count("gb12_arena_tail(GB12_ARENA_TAIL_SLACK)") == 1 and run.count("gb12_arena_tail_release()") == 1, "the tail is lent once, released once")
check(before(run, "maplist_open(", "g1l_close_commit(&c)") and before(run, "g1l_close_commit(&c)", "gb12_arena_tail_release()"),
      "open, then the commit, then the tail is released")
check("c.can_edit = can_edit;" in run,
      "the lists take the screen's can_edit, never a constant")
check(re.search(r"pdna_gbmap_gen1\(gs, ed && app_can_edit\(\)\)", (ROOT / "source" / "pdna_gen12.c").read_text()) is not None,
      "the GB map is opened with ed && app_can_edit()")
check("out->lists = true" in info, "the info page offers START on Gen 1")
check("if (ans == GBMAPINFO_LISTS) first_panel = true;" in entry and re.search(r"else if \(ans != GBMAPINFO_VIEW\) return;", entry) is not None   # P472-PN1: START on the page opens the view with the panel up
      and "pick.open_panel = first_panel;" in entry and "bool jumped = gbmap1_lists(" in entry,
      "START opens the lists (the panel first); only VIEW goes on; B on the page leaves")
check("gbmaplist1_run(" in lists and before(lists, "gb12_arena_tail_release()", "gbmaplist1_run("),
      "the lists run after the locate scratch is released")
check("for (int visit = 0; visit < 1000; visit++)" in entry, "the page loop is bounded")

print("filter + strings:")
check("all.show = ML_SHOW_ALL;" in opn and "g1l_rowflag(c, r)" in opn, "Show is applied per row with its own region")
strs = {m.group(1): m.group(2) for m in re.finditer(r'static const char (k_g1l_\w+)\[\]\s*=\s*"([^"]*)";', lsrc)}
worst = {"k_g1l_trainer_fmt": "Trainer 255-255", "k_g1l_person_fmt": "Person 255", "k_g1l_item_fmt": "ITEM-255",
         "k_g1l_place_fmt": "Map 255"}
for k, v in strs.items():
    if k in ("k_g1l_log_flip", "k_g1l_log_rel"):          # a log line, never drawn
        continue
    w = worst.get(k, v)
    check(len(w) * 8 <= 240 and "S0-MOVE" in lsrc.split(k)[1].split("\n")[0], f"{k} fits and is marked S0-MOVE ({len(w)} glyphs)")
print(f"{fails} failed")
sys.exit(1 if fails else 0)
