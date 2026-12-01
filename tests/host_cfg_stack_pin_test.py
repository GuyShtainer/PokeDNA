#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_cfg_stack_pin_test.py -- P470-FF1: pin the stack relief of the cfg_save_ex split.

cfg_save_ex used to keep its 1,976 B config buffer live in the frame that descends into cfg_read_old_dirkeys > f_open (the deepest
chain of the whole program).  The buffer now lives in the noinline callee cfg_write_file.  This test runs the real post-link walker

    tools/stack_budget.py --elf PokeDNA-artless.elf --builddir build-artless --root cfg_save_ex --top 1 --artless

and asserts (1) cfg_save_ex still exists as a root (inlined away or renamed = RED) and (2) its worst chain is no deeper than the
measured MEASURED_TOTAL + SLACK.  Measured on the split (lane p470-ff1): 4,768 B; before the split on main: 5,424 B (5,488 with ISR).
Override the inputs for a mutant run: PDNA_STACK_ELF, PDNA_STACK_BUILDDIR.  SKIPs only when the ELF is absent.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MEASURED_TOTAL = 4768   # B, `#1 total` from --root cfg_save_ex after the split (without the +64 B ISR)
SLACK = 16
TOTAL_RE = re.compile(r"#1\s+total\s+([\d,]+)\s+B")


def run_walker(elf, builddir):
    cmd = [sys.executable, "-I", str(ROOT / "tools" / "stack_budget.py"), "--elf", str(elf), "--builddir", str(builddir),
           "--root", "cfg_save_ex", "--top", "1", "--artless"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=300)


def judge(result):
    """Return (ok, message) for one walker run."""
    text = result.stdout + result.stderr
    m = TOTAL_RE.search(text)
    if m is None:
        return False, "cfg_save_ex is not a root in the ELF (inlined away or renamed) or the walker failed: " + text.strip()[-300:]
    total = int(m.group(1).replace(",", ""))
    limit = MEASURED_TOTAL + SLACK
    if total > limit:
        return False, f"--root cfg_save_ex total {total:,} B exceeds the pinned {MEASURED_TOTAL:,} + {SLACK} B (the split regressed)"
    return True, f"--root cfg_save_ex total {total:,} B <= {limit:,} B (pinned {MEASURED_TOTAL:,} + {SLACK} slack)"


def main():
    elf = Path(os.environ.get("PDNA_STACK_ELF", ROOT / "PokeDNA-artless.elf"))
    builddir = Path(os.environ.get("PDNA_STACK_BUILDDIR", ROOT / "build-artless"))
    if not elf.is_file():
        print(f"host_cfg_stack_pin_test: SKIP (no {elf})")
        return 0
    ok, msg = judge(run_walker(elf, builddir))
    print(("host_cfg_stack_pin_test: OK -- " if ok else "host_cfg_stack_pin_test: FAIL -- ") + msg)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
