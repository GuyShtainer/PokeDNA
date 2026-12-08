#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_delta_link_test.py -- P471 BFIX-B F3: the private emulator vehicle (`make delta-artless`) must LINK, not just compile.

host_delta_build_test.py only runs `gcc -fsyntax-only` on pdna_main.c, so it stayed green while the delta-artless link
overflowed EWRAM by 8 B (the P471 parcel buffer + item-home request landed on a build with no spare). This runs the real
`make delta-artless` (own build dir and output name, never touches the artless products; ~1 min) and demands exit 0 plus
the EWRAM guard's `EWRAM ok: N bytes free` line.  SKIPs only when arm-none-eabi-gcc is absent.
PDNA_DELTA_LINK_ROOT overrides the tree (to run a mutant on a scratch copy).
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(os.environ.get("PDNA_DELTA_LINK_ROOT", Path(__file__).resolve().parent.parent))


def main() -> int:
    dk = "/opt/devkitpro"
    if not (shutil.which("arm-none-eabi-gcc") or os.path.exists(dk + "/devkitARM/bin/arm-none-eabi-gcc")):
        print("SKIP: arm-none-eabi-gcc absent")
        return 0
    env = dict(os.environ, DEVKITPRO=dk, DEVKITARM=dk + "/devkitARM")
    env["PATH"] = f"{dk}/devkitARM/bin:{dk}/tools/bin:" + env.get("PATH", "")
    r = subprocess.run(["make", "-C", str(ROOT), "delta-artless"], capture_output=True, text=True, env=env, timeout=900)
    m = re.search(r"EWRAM ok: (\d+) bytes free", r.stdout)
    if r.returncode != 0 or not m:
        tail = [l for l in (r.stdout + r.stderr).splitlines() if "FATAL" in l or "OVERFLOW" in l or "rror" in l][-6:]
        print("FAIL: `make delta-artless` does not link (rc=%d):\n%s" % (r.returncode, "\n".join(tail)))
        print("1 failed")
        return 1
    print("ok   make delta-artless links, EWRAM ok: %s bytes free" % m.group(1))
    print("0 failed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
