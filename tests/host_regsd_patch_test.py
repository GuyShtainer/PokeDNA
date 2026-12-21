#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_regsd_patch_test.py -- B536 review D2: the private EMU vehicle patch must keep applying.

tools/perf_vsd/regsd_vehicle.patch turns the artless SD-registration legs back on in the delta build
(EMU_REGSD). Nobody ships it, so nothing noticed when it rotted at 50758356. This test runs
`git apply --check` of it on a scratch copy of the patched files (never touching the work tree), and a
mutant (one context line changed in a copy of the patch) must be REFUSED, so a green result is not vacuous."""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PATCH = ROOT / "tools" / "perf_vsd" / "regsd_vehicle.patch"


def files_in(patch_text: str) -> list[str]:
    return re.findall(r"^diff --git a/(\S+) b/", patch_text, re.M)


def apply_check(patch: Path, work: Path) -> subprocess.CompletedProcess:
    return subprocess.run(["git", "apply", "--check", str(patch)], cwd=work,
                          capture_output=True, text=True, check=False)


def mutate(text: str) -> str:
    """Change the first unchanged context line (a line starting with one space) of the first hunk."""
    out, done = [], False
    in_hunk = False
    for line in text.split("\n"):
        if line.startswith("@@"):
            in_hunk = True
        elif in_hunk and not done and line.startswith(" ") and len(line.strip()) > 3:
            line = line + " MUTANT"
            done = True
        out.append(line)
    if not done:
        raise SystemExit("FAIL: no context line to mutate")
    return "\n".join(out)


def main() -> int:
    text = PATCH.read_text()
    names = files_in(text)
    if not names:
        print("FAIL: patch names no files")
        return 1
    with tempfile.TemporaryDirectory() as td:
        work = Path(td) / "tree"
        for rel in names:
            dst = work / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / rel, dst)
        subprocess.run(["git", "init", "-q", str(work)], check=True)
        real = apply_check(PATCH, work)
        mut = Path(td) / "mutant.patch"
        mut.write_text(mutate(text))
        bad = apply_check(mut, work)
    ok = True
    if real.returncode != 0:
        print("FAIL: regsd_vehicle.patch no longer applies:\n" + real.stderr)
        ok = False
    else:
        print(f"ok   regsd_vehicle.patch applies to {len(names)} files")
    if bad.returncode == 0:
        print("FAIL: the mutant (a changed context line) was accepted, so the check cannot fail")
        ok = False
    else:
        print("ok   mutant patch (one context line changed) is refused")
    print("host_regsd_patch_test: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
