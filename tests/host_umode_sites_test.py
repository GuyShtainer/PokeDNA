#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B540 sites pin: the undo mode's source shape (pdna_hist.c), its two wrappers, and the two caller branches.

  * ONE app_history_jump in the mode, inside the A branch, after the net == 0 early return
  * no commit / savefile / cfg_save / app_step_begin / jrnapp_step call anywhere in the mode
  * every return after an acquire releases (Gen 3 wrapper and Game Boy wrapper)
  * the entry-key mask (held snapshot, cleared on release, applied to hit and repeat)
  * s_um.done assigned only under rc == AUR_DONE || rc == AUR_FLOOR
  * pdna_main.c: the r == 6 line byte-identical, the start_box line before it, the r == 7 call after it
  * pdna_gen12.c: r == 7 before the catch-all else; pdna_gen12_undo_mode noinline and declared in pdna_gen12.h

Usage: host_umode_sites_test.py [source-dir]   |   --mutants   (each named mutant, on a scratch copy, must go RED)."""
import re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
R6 = "    if (r == 6) pdna_history_screen();           /* #234 s3: SEL+L/R found the history diverged -> the History screen (the box screen released its borrow) */"


def strip(t):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)


def body(name, text):
    m = re.search(r"^[A-Za-z_][^\n;{]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", text, re.M)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(text) and d:
        d += (text[i] == "{") - (text[i] == "}")
        i += 1
    return strip(text[m.start():i])


def check(src):
    bad = []
    hist = (src / "pdna_hist.c").read_text()
    main = (src / "pdna_main.c").read_text()
    g12 = (src / "pdna_gen12.c").read_text()
    g12h = (src / "pdna_gen12.h").read_text()
    mode = body("pdna_undo_mode_rows", hist)
    wrap = body("pdna_undo_mode", hist)
    um = mode + body("um_row", hist) + body("um_paint", hist) + body("um_wait", hist) + wrap
    if not mode or not wrap:
        return ["pdna_undo_mode_rows / pdna_undo_mode not found"]
    # 1. one jump, in the A branch, after the net == 0 return
    jumps = len(re.findall(r"\bapp_history_jump\s*\(", um))
    if jumps != 1:
        bad.append("expected exactly 1 app_history_jump in the mode, found %d" % jumps)
    a = re.search(r"if \(k & KEY_A\) \{", mode)
    j = mode.find("app_history_jump(")
    z = mode.find("if (umode_net(&st) == 0) return;")
    if not (a and z >= 0 and j >= 0 and a.start() < z < j):
        bad.append("app_history_jump must sit in the A branch after `if (umode_net(&st) == 0) return;`")
    # 1b. B540-fix1 NIT-6: the mode's fork row names a discarded branch as History does
    row = body("um_row", hist)
    if not re.search(r'"\+ %u %s branch%s".*r->disc \? PDNA_HIST_DISC : "other"', row):
        bad.append("um_row's fork row must show PDNA_HIST_DISC when r->disc (as pdna_hist.c's History does)")
    # 1c. B540-fix1 MINOR-2: the apply toast counts whole actions (umode_whole), never the engine's raw step count
    if not re.search(r"const int whole = umode_whole\(&st, rows, moved\);", mode):
        bad.append("the apply toast must count whole actions via umode_whole")
    # 2. no write calls
    for fn in ("commit", "savefile", "cfg_save", "app_step_begin", "jrnapp_step", "app_commit", "f_write", "f_open"):
        if re.search(r"\b" + fn + r"\w*\s*\(", um):
            bad.append("the mode calls %s" % fn)
    # 3. releases
    m = re.search(r"app_box_swap_acquire\([^;]*;(.*)", wrap, re.S)
    if not m:
        bad.append("Gen-3 wrapper does not acquire")
    else:
        rest = m.group(1)
        k = rest.find("if (!rows)")
        e = rest.find("}", k)
        after = rest[e + 1:] if k >= 0 else rest
        if "return" in after:
            bad.append("Gen-3 wrapper: a return between the acquire and the release")
        if not re.search(r"pdna_undo_mode_rows\([^;]*;\s*app_box_swap_release\(\);", after):
            bad.append("Gen-3 wrapper: the rows call is not followed by app_box_swap_release()")
    if "app_box_swap_release" in mode or "gb12_arena_tail_release" in mode:
        bad.append("the screen releases a borrow it does not own")
    gw = body("pdna_gen12_undo_mode", g12)
    if not re.search(r"gb12_arena_tail\(", gw) or not re.search(r"pdna_undo_mode_rows\([^;]*;\s*gb12_arena_tail_release\(\);\s*\}$", gw.strip()):
        bad.append("Game Boy wrapper: arena_tail ... rows call ... arena_tail_release")
    if gw.count("return") != 1 or not re.search(r"if \(!rows\) return;", gw):
        bad.append("Game Boy wrapper: the only return must be the null-rows one before the borrow is held")
    # 4. entry-key mask
    if not re.search(r"u16 held = \(u16\)key_curr_state\(\);", mode):
        bad.append("entry-key snapshot missing")
    w = body("um_wait", hist)
    if not (re.search(r"\*held = \(u16\)\(\*held & key_curr_state\(\)\);", w) and "key_hit(" in w and w.count("& ~*held") == 2):
        bad.append("um_wait must clear released keys and mask both key_hit and key_repeat with ~*held")
    if "um_wait(&held)" not in mode:
        bad.append("the mode must wait through um_wait(&held)")
    # 5. toast only for DONE / FLOOR
    assigns = re.findall(r"s_um\.done\s*=\s*([^;]*);", mode)
    for rhs in assigns:
        if rhs.strip() != "0" and not rhs.strip().startswith("(rc == AUR_DONE || rc == AUR_FLOOR) ?"):
            bad.append("s_um.done assigned outside the DONE/FLOOR guard: %s" % rhs[:60])
    if not any("AUR_DONE || rc == AUR_FLOOR" in r for r in assigns):
        bad.append("the guarded s_um.done assignment is missing")
    # 6. pdna_main.c
    lines = main.split("\n")
    idx = [i for i, l in enumerate(lines) if l == R6]
    if len(idx) != 1:
        bad.append("the r == 6 line is not byte-identical (found %d)" % len(idx))
    else:
        i = idx[0]
        if not re.match(r"    if \(r == 6 \|\| r == 7\) pcs\.start_box", lines[i - 1]) is None:
            bad.append("the start_box refresh must not be conditional on r (MINOR-5)")
        if not re.match(r"    if \(r == 7\) pdna_undo_mode\(\);", lines[i + 1]):
            bad.append("`if (r == 7) pdna_undo_mode();` must sit just after the r == 6 line")
    # 6b. B540-fix1 MINOR-5: the box is refreshed unconditionally, immediately before the pdna_box call of the home loop
    sb = "    pcs.start_box = g_pc_last_box;"
    call = "    int r = g_have_pc ? pdna_box(&pcs) : party_list();"
    ms = [i for i, l in enumerate(lines) if l.startswith(sb)]
    if len(ms) != 1 or not lines[ms[0] + 1].startswith(call):
        bad.append("`pcs.start_box = g_pc_last_box;` must occur once, unconditionally, right before the home loop's pdna_box call")
    # 7. gen12
    k7 = g12.find("else if (r == 7) pdna_gen12_undo_mode();")
    kel = g12.find("    else app_box_start_set(1);\n    s = pdna_gen12_source(m);")
    if not (0 <= k7 < kel):
        bad.append("pdna_gen12.c: r == 7 must come before the catch-all else")
    if not re.search(r"void __attribute__\(\(noinline\)\) pdna_gen12_undo_mode\(void\) \{", g12):
        bad.append("pdna_gen12_undo_mode must be noinline")
    if not re.search(r"^void pdna_gen12_undo_mode\(void\);", g12h, re.M):
        bad.append("pdna_gen12_undo_mode not declared in pdna_gen12.h")
    return bad


MUTANTS = [
    ("fork row ignores r->disc", "pdna_hist.c", 'siprintf(buf, "+ %u %s branch%s", (unsigned)r->nsib, r->disc ? PDNA_HIST_DISC : "other", r->nsib == 1 ? "" : "es");', 'siprintf(buf, "+ %u other branch%s", (unsigned)r->nsib, r->nsib == 1 ? "" : "es");'),
    ("toast counts engine halves, not whole actions", "pdna_hist.c", "const int whole = umode_whole(&st, rows, moved);", "const int whole = moved;"),
    ("second jump in the mode", "pdna_hist.c", "      { const int whole =", "      (void)app_history_jump(0, stop, &moved);\n      { const int whole ="),
    ("jump before the net == 0 return", "pdna_hist.c", "      if (umode_net(&st) == 0) return;\n", ""),
    ("a commit call in the mode", "pdna_hist.c", "      if (rc != AUR_DONE) h_say(rc, moved, stop);", "      cfg_save(); if (rc != AUR_DONE) h_say(rc, moved, stop);"),
    ("an early return after the acquire", "pdna_hist.c", "  pdna_undo_mode_rows(rows, HH_MAX);\n  app_box_swap_release();", "  if (!jrnapp_cursor()) return;\n  pdna_undo_mode_rows(rows, HH_MAX);\n  app_box_swap_release();"),
    ("the Gen-3 wrapper forgets the release", "pdna_hist.c", "  pdna_undo_mode_rows(rows, HH_MAX);\n  app_box_swap_release();", "  pdna_undo_mode_rows(rows, HH_MAX);"),
    ("the GB wrapper forgets the release", "pdna_gen12.c", "  pdna_undo_mode_rows(rows, GB_HIST_ROWS);\n  gb12_arena_tail_release();\n}\n\n/* The session opened", "  pdna_undo_mode_rows(rows, GB_HIST_ROWS);\n}\n\n/* The session opened"),
    ("no entry-key snapshot", "pdna_hist.c", "u16 held = (u16)key_curr_state();", "u16 held = 0;"),
    ("repeat not masked", "pdna_hist.c", "(key_repeat(KEY_L | KEY_R | KEY_UP | KEY_DOWN) & ~*held)", "key_repeat(KEY_L | KEY_R | KEY_UP | KEY_DOWN)"),
    ("toast on any rc", "pdna_hist.c", "(rc == AUR_DONE || rc == AUR_FLOOR) ? (int16_t)(umode_net(&st) < 0 ? -whole : whole) : 0", "(int16_t)(umode_net(&st) < 0 ? -whole : whole)"),
    ("r == 6 line edited", "pdna_main.c", R6, R6.replace("pdna_history_screen();", "pdna_history_screen(); /* x */")),
    ("start_box refresh removed", "pdna_main.c", "    pcs.start_box = g_pc_last_box;", "    (void)g_pc_last_box;"),
    ("start_box refresh only after History / undo mode (the pre-fix shape)", "pdna_main.c", "    pcs.start_box = g_pc_last_box;", "    if (r == 6 || r == 7) pcs.start_box = g_pc_last_box;"),
    ("r == 7 call missing", "pdna_main.c", "    if (r == 7) pdna_undo_mode();", "    if (r == 77) pdna_undo_mode();"),
    ("gen12 r == 7 after the catch-all", "pdna_gen12.c", "    else if (r == 7) pdna_gen12_undo_mode();", "    else if (r == 77) pdna_gen12_undo_mode();"),
    ("gen12 wrapper not noinline", "pdna_gen12.c", "void __attribute__((noinline)) pdna_gen12_undo_mode(void) {", "void pdna_gen12_undo_mode(void) {"),
    ("gen12 wrapper not declared", "pdna_gen12.h", "void pdna_gen12_undo_mode(void);", ""),
]


def mutants():
    rc = 0
    for label, fn, old, new in MUTANTS:
        with tempfile.TemporaryDirectory() as d:
            for f in ("pdna_hist.c", "pdna_main.c", "pdna_gen12.c", "pdna_gen12.h"):
                shutil.copy(SRCDIR / f, Path(d) / f)
            t = (Path(d) / fn).read_text()
            if old not in t:
                print("FAIL  mutant does not apply: %s" % label); rc = 1; continue
            (Path(d) / fn).write_text(t.replace(old, new, 1))
            bad = check(Path(d))
            print("  %s  %s" % ("RED" if bad else "SURVIVED", label))
            if not bad:
                rc = 1
    return rc


def main():
    bad = check(SRCDIR)
    for b in bad:
        print("FAIL", b)
    rc = 1 if bad else 0
    if "--mutants" in sys.argv:
        rc |= mutants()
    print("host_umode_sites_test: %s" % ("FAIL" if rc else "ok"))
    return rc


if __name__ == "__main__":
    sys.exit(main())
