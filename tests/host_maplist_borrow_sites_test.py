#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_maplist_borrow_sites_test.py -- source pins for P450-S5a, the map lists' borrow of g_entries.

  B1  map_view takes the borrow AFTER the "MAP LOAD FAILED" return and releases it AFTER moam_shutdown().
  B2  no `return`/goto/longjmp/SoftReset sits between the acquire and the release (a return there would leak the borrow).
  B3  every function that names g_entries in code, other than the borrow pair, bumps g_box_swap_gen
      (the reuse check trusts the counter: a writer that forgets it lets stale rows be reused).
  B4  app_box_swap_acquire bumps the counter too (a box-screen borrow in between must kill the reuse).
  C1  a tripped canary at the release clears the header (the next visit rescans, never trusts the rows).
  C2  "List full" in ml3_prepare drops v->ml_buf (START lists stops offering, no rescan per press).
  C3  map_view's main loop stops at v->fatal (a failed rebuild from the info-page START).
  C4  the fastseek table is disarmed whenever the ROM handle is open, not only when ml_armed says so.
  M13 the list screens take KEY_START as an exit key and branch on it (ask-4504).
  M1  the lists menu hands pick_rows_ex exactly PDNA_ML_LISTS rows (the title shows the row count; the dim
      People note is painted under the last row, never a cursor stop).
Each pin carries a self-mutation that must turn it red.

    python3 tests/host_maplist_borrow_sites_test.py
"""
import functools
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN = (ROOT / "source" / "pdna_main.c").read_text()
MAP = (ROOT / "source" / "pdna_map.c").read_text()
ML = (ROOT / "source" / "pdna_maplist.c").read_text()

# functions that name g_entries but only read it (the canary check), or are the borrow itself
READERS_OK = {"app_box_swap_canary_ok"}


@functools.lru_cache(maxsize=None)
def strip(t):
    """Blank comments, string and char literals (keeps newlines) so a pin never matches prose."""
    out, i, n = [], 0, len(t)
    while i < n:
        if t.startswith("/*", i):
            j = t.index("*/", i + 2) + 2
            out.append(re.sub(r"[^\n]", "", t[i:j]))
            i = j
        elif t.startswith("//", i):
            j = t.find("\n", i)
            i = n if j < 0 else j
        elif t[i] in "\"'":
            q, j = t[i], i + 1
            while t[j] != q:
                j += 2 if t[j] == "\\" else 1
            out.append(q + q)
            i = j + 1
        else:
            out.append(t[i])
            i += 1
    return "".join(out)


@functools.lru_cache(maxsize=None)
def functions(s):
    """[(name, body)] of every top-level function in comment-free text. Cached with strip(): the 12 map/menu
    mutations leave pdna_main.c alone, so its 446 KB is stripped and parsed once, not once per mutation.
    Callers must not mutate the returned list."""
    res, depth, start = [], 0, None
    for k, ch in enumerate(s):
        if ch == "{":
            if depth == 0:
                pre = s[max(0, k - 4000):k].rstrip()      # only the tail: s[:k] per brace made this O(n^2) (4.4 s on pdna_main.c)
                start = None
                if pre.endswith(")"):
                    d = 0
                    for q in range(len(pre) - 1, -1, -1):
                        d += pre[q] == ")"
                        d -= pre[q] == "("
                        if d == 0:
                            break
                    m = re.search(r"(\w+)\s*$", pre[:q])
                    start = (m.group(1) if m else "?", k)
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0 and start:
                res.append((start[0], s[start[1]:k + 1]))
                start = None
    return res


def checks(main_src, map_src, ml_src=None):
    out = []
    ml = strip(ML if ml_src is None else ml_src)
    if not re.search(r"#define\s+MENU_ROWS\s+PDNA_ML_LISTS\b", ml) or "MENU_NOTE" in ml or \
            not re.search(r"pick_rows_ex\(PDNA_ML_TITLE,\s*MENU_ROWS,", ml):
        out.append("M1: the lists menu must pass exactly PDNA_ML_LISTS rows to pick_rows_ex (no note row)")
    if not re.search(r"KEY_LEFT\s*\|\s*KEY_RIGHT\s*\|\s*KEY_START", ml) or not re.search(r"key\s*==\s*KEY_START", ml):
        out.append("M13: the list screens must take KEY_START as an exit key and branch on it (ask-4504: START goes there)")
    ms = strip(map_src)
    mv = dict(functions(ms)).get("map_view", "")
    if not mv:
        return ["B1: map_view not found in pdna_map.c"]
    if not re.search(r"if\s*\(\s*!app_box_swap_canary_ok\(\)[^;]*\)\s*memset\(\s*v->ml_buf,\s*0,\s*sizeof\(MlHeader\)\)", mv):
        out.append("C1: a tripped canary must clear the lists header (memset v->ml_buf, 0, sizeof(MlHeader))")
    pre = dict(functions(ms)).get("ml3_prepare", "")
    if not re.search(r"memset\(buf, 0, sizeof\(MlHeader\)\);[^}]*v->ml_buf = 0;", pre):
        out.append("C2: the List-full branch of ml3_prepare must set v->ml_buf = 0")
    if not re.search(r"memset\(buf, 0, sizeof\(MlHeader\)\);\s*map_flags_stage\(\);\s*v->ml_buf = 0;", pre):
        out.append("C2b: the List-full branch must map_flags_stage() BEFORE v->ml_buf = 0 (P450 S-2: the visit's switches keep their step)")
    # P450 S-3: the app-side save path has an order. Markers let go of the pool, THEN the visit's switches are staged, THEN the
    # borrow goes back (a stage after the release loses them; a stage after a live pool pointer reads a freed mask).
    mp, st, rl = mv.find("moam_set_marker_pool(0)"), mv.find("map_flags_stage()"), mv.find("app_box_swap_release()")
    if not (0 <= mp < st < rl):
        out.append("S3a: map_view must clear the marker pool < map_flags_stage() < app_box_swap_release()")
    fns_ms = dict(functions(ms))
    dd = fns_ms.get("do_drop", "")
    if not (0 <= dd.find("map_flags_stage()") < dd.find("app_hold_sb12(")):
        out.append("S3b: do_drop must flush map_flags_stage() BEFORE app_hold_sb12 (the warp step must not swallow the switches)")
    mfs = fns_ms.get("map_flags_stage", "")
    if not re.search(r"\bok\s*\?\s*0\s*:\s*ml_mask_rollback\(", mfs):
        out.append("S3c: map_flags_stage must ml_mask_rollback() on its !ok arm (a refused stage undoes the in-RAM flips)")
    if "while (!v->fatal)" not in mv:
        out.append("C3: map_view's main loop must be `while (!v->fatal)`")
    if "if (s_rf.open) fastseek_disarm(&s_rf.f);" not in mv:
        out.append("C4: disarm must be gated on s_rf.open, not on ml_armed")
    fail = mv.find("MAP LOAD FAILED")
    acq = mv.find("app_box_swap_acquire(")
    sd = mv.find("moam_shutdown();", acq if acq >= 0 else 0)
    rel = mv.find("app_box_swap_release();")
    # string literals are blanked by strip(), so locate the failure return by its s_msg call
    fmsg = mv.find("s_msg(")
    ret_after_load = mv.find("return;", fmsg if fmsg >= 0 else 0)
    if acq < 0 or rel < 0 or sd < 0:
        out.append("B1: map_view must call app_box_swap_acquire, moam_shutdown and app_box_swap_release")
        return out
    if not (ret_after_load >= 0 and ret_after_load < acq):
        out.append("B1: the acquire must come AFTER the load-failure return")
    if not (sd < rel):
        out.append("B1: the release must come AFTER moam_shutdown()")
    if re.search(r"\breturn\b", mv[acq:rel]):
        out.append("B2: a `return` sits between app_box_swap_acquire and app_box_swap_release")
    held = mv[acq:rel]
    if re.search(r"\b(longjmp|SoftReset)\b", held):
        out.append("B2: a longjmp/SoftReset sits inside the borrow")
    for g in re.finditer(r"\bgoto\s+(\w+)\s*;", mv):             # map_view's own hud_done jumps stay inside
        lab = re.search(r"\b" + g.group(1) + r"\s*:", mv)
        if (acq <= g.start() < rel) != (lab is not None and acq <= lab.start() < rel):
            out.append(f"B2: `goto {g.group(1)}` crosses the borrow boundary")
    if re.search(r"#\s*define\b[^\n]*\b(return|goto|longjmp|SoftReset)\b", ms):
        out.append("B2: a pdna_map.c macro hides a return/goto/longjmp/SoftReset")
    if len(re.findall(r"app_box_swap_acquire\(", mv)) != 1 or len(re.findall(r"app_box_swap_release\(", mv)) != 1:
        out.append("B2: map_view must hold exactly one acquire and one release")
    ss = strip(main_src)
    fns = functions(ss)
    named = [(n, b) for n, b in fns if re.search(r"\bg_entries\b", b)]
    if not named:
        out.append("B3: no function names g_entries (parser broke)")
    for n, b in named:
        if n in READERS_OK:
            continue
        if "g_box_swap_gen++" not in b:
            out.append(f"B3: {n}() names g_entries but does not bump g_box_swap_gen")
    byname = dict(fns)
    for n in ("sort_entries", "scan_dir", "browse_pick", "app_box_swap_acquire"):
        b = byname.get(n, "")
        if "g_box_swap_gen++" not in b:
            out.append(f"B4: {n}() must bump g_box_swap_gen")
    return out


def selftest():
    bad = 0
    mut = [
        ("acquire before the load check", lambda m, s: (m.replace("app_box_swap_acquire(ML_BORROW_BYTES);", "0;", 1).replace("MAP LOAD FAILED", "app_box_swap_acquire(1); MAP LOAD FAILED", 1), s)),
        ("disarm gated on ml_armed", lambda m, s: (m.replace("if (s_rf.open) fastseek_disarm(&s_rf.f);", "if (v->ml_armed) fastseek_disarm(&s_rf.f);", 1), s)),
        ("a tripped canary keeps the rows", lambda m, s: (m.replace("if (!app_box_swap_canary_ok() && v->ml_buf) memset(v->ml_buf, 0, sizeof(MlHeader));", "(void)app_box_swap_canary_ok();", 1), s)),
        ("List full keeps START lists live", lambda m, s: (m.replace("      v->ml_buf = 0; v->hud_dirty = true;                       /* no lists here: START stops offering them */\n", "", 1), s)),
        ("List full drops the visit's mask", lambda m, s: (m.replace("      map_flags_stage();                                        /* P450 S-2: the visit's switches leave with their own step */\n", "", 1), s)),
        ("stage moved below the release", lambda m, s: (m.replace("  map_flags_stage();                                    /* P450-S6: the visit's switches, one \"Map flags\" step, BEFORE the borrow goes back */\n", "", 1).replace("v->ml_held = false; v->ml_buf = 0;", "v->ml_held = false; v->ml_buf = 0; map_flags_stage();", 1), s)),
        ("marker pool cleared after the stage", lambda m, s: (m.replace("  moam_set_marker_pool(0);                              /* P450-S8: the pool is the borrow's; map_oam lets go before it goes back */\n", "", 1).replace("  map_flags_stage();                                    /* P450-S6", "  map_flags_stage(); moam_set_marker_pool(0);           /* P450-S6", 1), s)),
        ("the warp flush dropped", lambda m, s: (m.replace("  map_flags_stage();                            /* P450-S6: the visit's switches first, as their own step */\n", "", 1), s)),
        ("the refusal rollback dropped", lambda m, s: (m.replace("int undone = ok ? 0 : ml_mask_rollback(mask, v->sb1, v->game);", "int undone = 0;", 1), s)),
        ("the loop ignores a fatal map", lambda m, s: (m.replace("while (!v->fatal) {\n    s_vsync();\n    v->frame++;", "for (;;) {\n    s_vsync();\n    v->frame++;", 1), s)),
        ("a goto inside the borrow", lambda m, s: (m.replace("if (open_lists) map_open_panel();", "if (open_lists) map_open_panel(); if (v->fatal) goto ml_out;", 1).replace("  snd_back();\n}", "ml_out:\n  snd_back();\n}", 1), s)),
        ("a macro-hidden goto", lambda m, s: ("#define ML_BAIL goto ml_out\n" + m.replace("if (open_lists) map_open_panel();", "if (open_lists) map_open_panel(); if (v->fatal) ML_BAIL;", 1).replace("  snd_back();\n}", "ml_out:\n  snd_back();\n}", 1), s)),
        ("a goto back into the borrow after the release", lambda m, s: (m.replace("v->ml_held = false; v->ml_buf = 0;", "v->ml_held = false; v->ml_buf = 0; if (v->frame == 3) goto hud_done;", 1), s)),
        ("a return inside the borrow", lambda m, s: (m.replace("v->ml_held = ml_mem != 0;", "v->ml_held = ml_mem != 0; if (!ml_mem) return;", 1), s)),
        ("release before moam_shutdown", lambda m, s: (m.replace("moam_shutdown();\n  mgfx_exit();", "app_box_swap_release();\n  moam_shutdown();\n  mgfx_exit();", 1), s)),
        ("browse_pick forgets the counter", lambda m, s: (m, re.sub(r"g_box_swap_gen\+\+;[^\n]*\n(?=(?:(?!\n}).)*g_entries)", "", s, count=0) if False else s.replace("  g_box_swap_gen++;                                /* P450-S5a: hands g_entries to the browser */", "", 1))),
        ("sort_entries forgets the counter", lambda m, s: (m, s.replace("  g_box_swap_gen++;                                /* P450-S5a: writes the browser entries */", "", 1))),
    ]
    ml_mut = [("START dropped from the list exit keys", lambda t: t.replace(" | KEY_START, &m->top[list]", ", &m->top[list]", 1)),
              ("a fifth (note) row in the menu", lambda t: t.replace("#define MENU_ROWS PDNA_ML_LISTS", "#define MENU_ROWS 5", 1))]
    for label, fn in ml_mut:
        t2 = fn(ML)
        if t2 == ML:
            print(f"SELFTEST BROKEN: mutation '{label}' did not change the source")
            bad += 1
        elif not checks(MAIN, MAP, t2):
            print(f"SELFTEST FAIL: mutation '{label}' stayed green")
            bad += 1
    for label, fn in mut:
        m2, s2 = fn(MAP, MAIN)
        if (m2, s2) == (MAP, MAIN):
            print(f"SELFTEST BROKEN: mutation '{label}' did not change the source")
            bad += 1
        elif not checks(s2, m2):
            print(f"SELFTEST FAIL: mutation '{label}' stayed green")
            bad += 1
    return bad


def main():
    errs = checks(MAIN, MAP)
    for e in errs:
        print("FAIL:", e)
    bad = selftest()
    print(f"host_maplist_borrow_sites_test: {'FAIL' if errs or bad else 'PASS'}")
    return 1 if errs or bad else 0


if __name__ == "__main__":
    sys.exit(main())
