#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B540-proof mutants: recompile tests/host_umode_jump_test.c (its own cc line) against copies of umode.c with one rule removed, and once
with --off1 (the jump goes to rows[mark+1]). The unmutated build must pass; every mutant must fail. A replacement that does not apply is an error."""
import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402
import glob
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TEST = ROOT / "tests" / "host_umode_jump_test.c"
SAVES = sorted(glob.glob(str(pdna_paths.roms_dir() / "*.sav"))) or sorted(glob.glob(str(ROOT / "tests/fixtures/*.sav")))
MUTANTS = [
    ("no swap snap (copy of umode.c without the k/n rule)", "static int um_half(const JaHist* r) {", "static int um_half(const JaHist* r) {\n  if (1) return 0;", []),
    ("no floor check (copy of umode.c without the crossed test, undo)", "if (rows[p].crossed) {", "if (0 && rows[p].crossed) {", []),
    ("no redo floor check (copy of umode.c without the crossed test, redo)", "if (rows[k].crossed) {", "if (0 && rows[k].crossed) {", []),
    ("off by one: jump to rows[mark + 1].seq", None, None, ["--off1"]),
]


def cc_cmd(umode_src, out):
    head = TEST.read_text().split("\n")[:30]
    buf, on = [], False
    for ln in head:
        t = re.sub(r"^\s*\*?\s?", "", ln)
        if not on and "cc -std=c11" in t:
            on, t = True, t[t.index("cc -std=c11"):]
        elif not on:
            continue
        cont = t.rstrip().endswith("\\")
        buf.append(t.rstrip().rstrip("\\").strip())
        if not cont:
            break
    cmd = " ".join(buf).split("&&")[0].split()
    cmd = [umode_src if a == "source/umode.c" else a for a in cmd]
    return cmd + ["-o", out]


def build_run(umode_src, out, extra):
    r = subprocess.run(cc_cmd(umode_src, out), cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr[:300]
    return subprocess.run([out, *extra, *SAVES], capture_output=True, text=True).returncode, ""


def main():
    fails = []
    src = (ROOT / "source" / "umode.c").read_text()
    with tempfile.TemporaryDirectory() as tmp:
        t = Path(tmp)
        rc, err = build_run("source/umode.c", str(t / "base"), [])
        if rc != 0:
            fails.append("unmutated build fails (rc=%s) %s" % (rc, err))
        for i, (label, old, new, extra) in enumerate(MUTANTS):
            msrc = "source/umode.c"
            if old is not None:
                if src.count(old) < 1:
                    fails.append("%s: replacement does not apply" % label)
                    continue
                (t / ("um%d.c" % i)).write_text(src.replace(old, new, 1))
                msrc = str(t / ("um%d.c" % i))
            rc, err = build_run(msrc, str(t / ("m%d" % i)), extra)
            if rc is None:
                fails.append("%s: does not compile: %s" % (label, err))
            elif rc == 0:
                fails.append("%s: SURVIVED" % label)
            else:
                print("  RED   %s" % label)
    for f in fails:
        print("FAIL", f)
    print("host_umode_jump_mutants_test: %d mutants, %d failed" % (len(MUTANTS), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
