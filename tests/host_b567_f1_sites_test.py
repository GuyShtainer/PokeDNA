#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b567_f1_sites_test.py -- lane B567-F1's source pins and compile mutants. Every pin is checked on the real source
and on an in-memory MUTANT; a pin green on its mutant is a defect.

  f1-1  tests/host_box_keys_test.c passes as is and FAILS built with -DMUT_ORDER, -DMUT_ON or -DMUT_PREV"""
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOX = (ROOT / "source" / "pdna_box.c").read_text(encoding="utf-8")
fails = []


def compile_mutants(test, sources, defines):
    """Build tests/<test> plain (must pass) and once per define (must fail)."""
    with tempfile.TemporaryDirectory() as d:
        for define in [None, *defines]:
            exe = str(Path(d) / (define or "plain"))
            cmd = ["cc", "-std=c11", "-Wall", "-Wextra", "-I", str(ROOT / "source"), str(ROOT / "tests" / test),
                   *[str(ROOT / s) for s in sources], "-o", exe]
            if define:
                cmd.insert(1, "-D" + define)
            if subprocess.run(cmd, capture_output=True).returncode:
                fails.append(f"{test} {define or 'plain'}: does not build")
                continue
            ran = subprocess.run([exe], capture_output=True).returncode
            if not define and ran:
                fails.append(f"{test}: RED on real source")
            elif define and not ran:
                fails.append(f"{test}: mutant {define} SURVIVED")
            elif define:
                print(f"  mutant {define}: RED")


compile_mutants("host_box_keys_test.c", [], ["MUT_ORDER", "MUT_ON", "MUT_PREV"])

if fails:
    print("FAIL host_b567_f1_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_b567_f1_sites_test: all pins green and every mutant red")
