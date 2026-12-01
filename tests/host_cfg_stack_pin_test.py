#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_cfg_stack_pin_test.py -- P470-FF1: pin the stack relief of the cfg_save_ex split.

cfg_save_ex used to keep its 1,976 B config buffer live in the frame that descends into cfg_read_old_dirkeys > f_open (the deepest
chain of the whole program).  The buffer now lives in the noinline callee cfg_write_file.  This test runs the real post-link walker

    tools/stack_budget.py --elf PokeDNA-artless.elf --builddir build-artless --root cfg_save_ex --top 1 --artless

for both cfg_save_ex and cfg_write_file and asserts (1) both still exist as roots (the split undone, inlined away or renamed = RED)
and (2) cfg_save_ex adds no more than OWN_MAX + SLACK over its callee's chain.  Pinning the difference, not the whole chain, keeps
growth further down (ff.c, sf_alias_heal, ed_sd_dma_to_rom) from reading as "the split regressed" (review D1, 2026-12-01).
Measured on the split (lane p470-ff1): cfg_save_ex 4,768 B, cfg_write_file 4,352 B (own share 416, the .su frame); before the
split cfg_save_ex's own frame was 2,504 B.
Override the inputs for a mutant run: PDNA_STACK_ELF, PDNA_STACK_BUILDDIR.  SKIPs only when the ELF is absent.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OWN_MAX = 416   # B, cfg_save_ex's own share over cfg_write_file's chain after the split (.su 416); 2,504 before it
SLACK = 16
TOTAL_RE = re.compile(r"#1\s+total\s+([\d,]+)\s+B")


def chain_total(elf: Path, builddir: Path, root: str) -> int | None:
    """Return the walker's `#1 total` in bytes for ROOT (without the ISR), or None when ROOT is not a root in the ELF."""
    cmd = [sys.executable, "-I", str(ROOT / "tools" / "stack_budget.py"), "--elf", str(elf), "--builddir", str(builddir),
           "--root", root, "--top", "1", "--artless"]
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    match = TOTAL_RE.search(result.stdout + result.stderr)
    return int(match.group(1).replace(",", "")) if match else None


def judge(total_save: int | None, total_write: int | None) -> tuple[bool, str]:
    """Return (ok, message) for the two walker totals."""
    if total_save is None or total_write is None:
        return False, "cfg_save_ex or cfg_write_file is not a root in the ELF (the split is undone, inlined away or renamed)"
    own = total_save - total_write
    if own > OWN_MAX + SLACK:
        return False, (f"cfg_save_ex adds {own:,} B over cfg_write_file's chain (> {OWN_MAX} + {SLACK} B): "
                       "the config buffer is back in its frame (the split regressed)")
    return True, f"cfg_save_ex adds {own:,} B over cfg_write_file's chain <= {OWN_MAX} + {SLACK} B (totals {total_save:,} / {total_write:,})"


def main():
    elf = Path(os.environ.get("PDNA_STACK_ELF", ROOT / "PokeDNA-artless.elf"))
    builddir = Path(os.environ.get("PDNA_STACK_BUILDDIR", ROOT / "build-artless"))
    if not elf.is_file():
        print(f"host_cfg_stack_pin_test: SKIP (no {elf})")
        return 0
    ok, msg = judge(chain_total(elf, builddir, "cfg_save_ex"), chain_total(elf, builddir, "cfg_write_file"))
    print(("host_cfg_stack_pin_test: OK -- " if ok else "host_cfg_stack_pin_test: FAIL -- ") + msg)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
