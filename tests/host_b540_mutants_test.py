#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B540 mutation runner: recompile host_chord_test.c / host_umode_test.c against copies of chord.c / umode.c with ONE rule
removed; every mutant must fail at least one check, and the unmutated build must pass. A replacement that does not apply is an error
(a stale mutant would pass silently)."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CC = ["cc", "-std=c11", "-Wall", "-Wextra", "-I", str(ROOT / "source")]

CHORD = [
    ("chord: drop the SELECT check in chord_held",
     "if (!(curr & CHORD_KEY_SELECT) || !(curr & sh))", "if (!(curr & sh))"),
    ("chord: drop the shoulder check",
     "if (!(curr & CHORD_KEY_SELECT) || !(curr & sh))", "if (!(curr & CHORD_KEY_SELECT))"),
    ("chord: >= becomes >",
     "< CHORD_HOLD_TICKS) return CHORD_NONE", "<= CHORD_HOLD_TICKS) return CHORD_NONE"),
    ("chord: no disarm on the SELECT release in chord_frame",
     "if (hit || !(curr & CHORD_KEY_SELECT)) c->arm = CHORD_NONE;", "if (hit) c->arm = CHORD_NONE;"),
    ("chord: no disarm on a fresh key",
     "if (hit || !(curr & CHORD_KEY_SELECT)) c->arm = CHORD_NONE;", "if (!(curr & CHORD_KEY_SELECT)) c->arm = CHORD_NONE;"),
    ("chord: fires every poll (no once-only disarm)",
     "  ev = c->arm;\n  c->arm = CHORD_NONE;\n", "  ev = c->arm;\n"),
]
UMODE = [
    ("umode: drop the crossed test (undo)", "if (rows[p].crossed) {", "if (0 && rows[p].crossed) {"),
    ("umode: drop the crossed test (redo)", "if (rows[k].crossed) {", "if (0 && rows[k].crossed) {"),
    ("umode: drop the swap snap", "static int um_half(const JaHist* r) {", "static int um_half(const JaHist* r) {\n  if (1) return 0;"),
    ("umode: count fork rows in net", "if (um_action(rows, st->n, i)) c++", "c++"),
    ("umode: net counts swap halves (MINOR-2, undo side)", "if (um_action(rows, st->n, i)) c++; st->net", "if (um_step(rows, st->n, i)) c++; st->net"),
    ("umode: net counts swap halves (MINOR-2, redo side)", "for (i = st->mark; i < st->cur; i++) if (um_action(rows, st->n, i)) c++;", "for (i = st->mark; i < st->cur; i++) if (um_step(rows, st->n, i)) c++;"),
    ("umode: toast count counts halves (MINOR-2, undo)", "c += um_action(rows, st->n, i); left--; } }\n  else", "c += 1; left--; } }\n  else"),
    ("umode: pre search by seq alone", "if (pre_seq == 0) {", "if (0) {"),
    ("umode: SAVED on every saved row", "if (s == i) return UM_W_SAVED;", "if (rows[i].saved) return UM_W_SAVED;"),
    ("umode: just rows never shown", "return UM_W_JUST;", "return UM_W_STAYS;"),
    ("umode: deep window allowed", "if (st->cur < 0) return UM_DENY_DEEP;", ""),
]


def run(srcname, testname, mutants, tmp):
    src = (ROOT / "source" / srcname).read_text()
    fails = []
    def build(text, label, tag):
        d = Path(tmp) / tag
        d.mkdir()
        (d / srcname).write_text(text)
        exe = d / "t"
        r = subprocess.run(CC + [str(ROOT / "tests" / testname), str(d / srcname), "-o", str(exe)], capture_output=True, text=True)
        if r.returncode != 0:
            return None, r.stderr
        return subprocess.run([str(exe)], capture_output=True, text=True).returncode, ""
    rc, err = build(src, "base", srcname + "-base")
    if rc != 0:
        fails.append("%s: unmutated build fails (rc=%s) %s" % (testname, rc, err[:300]))
    for i, (label, old, new) in enumerate(mutants):
        if src.count(old) < 1:
            fails.append("%s: replacement does not apply" % label)
            continue
        rc, err = build(src.replace(old, new, 1), label, "%s-%d" % (srcname, i))
        if rc is None:
            fails.append("%s: mutant does not compile: %s" % (label, err[:200]))
        elif rc == 0:
            fails.append("%s: SURVIVED" % label)
        else:
            print("  RED   %s" % label)
    return fails


def main():
    with tempfile.TemporaryDirectory() as tmp:
        fails = run("chord.c", "host_chord_test.c", CHORD, tmp) + run("umode.c", "host_umode_test.c", UMODE, tmp)
    r = subprocess.run([sys.executable, str(ROOT / "tests" / "host_umode_sites_test.py"), "--mutants"], capture_output=True, text=True)
    print(r.stdout.strip())
    if r.returncode != 0:
        fails.append("host_umode_sites_test.py --mutants failed")
    for f in fails:
        print("FAIL", f)
    print("host_b540_mutants_test: %d mutants, %d failed" % (len(CHORD) + len(UMODE), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
