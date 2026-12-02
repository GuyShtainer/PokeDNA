#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_delta_build_test.py -- P470-ENDFIX-B (B467): the private emulator vehicle (`make delta-artless`) must keep compiling.

The gate builds artless only, so a symbol that exists only inside `#ifndef PDNA_DELTA` but is called at top level
(app_iconrom_log_drain, B457) broke the delta vehicle on main unseen for a day.  This compiles source/pdna_main.c
(the file with all the PDNA_DELTA splits) as the delta-artless build does, `-fsyntax-only -Wall`: any error, an implicit
declaration or a used-but-never-defined static fails it (other pre-existing warnings are not this test's business).  Also asserts the delta stub of app_iconrom_log_drain is still there.
SKIPs only when arm-none-eabi-gcc is absent.  Override PDNA_DELTA_SRC to run the mutant on a scratch copy.
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = Path(os.environ.get("PDNA_DELTA_SRC", ROOT / "source" / "pdna_main.c"))


def main() -> int:
    gcc = shutil.which("arm-none-eabi-gcc") or "/opt/devkitpro/devkitARM/bin/arm-none-eabi-gcc"
    if not os.path.exists(gcc):
        print("SKIP: arm-none-eabi-gcc absent")
        return 0
    cmd = [gcc, "-fsyntax-only", "-Wall", "-mcpu=arm7tdmi", "-mthumb", "-mthumb-interwork", "-O2",
           "-DFLASHCARTIO_ED_ENABLE=1", "-DFLASHCARTIO_EZFO_ENABLE=1", "-fno-strict-aliasing",
           "-I", str(ROOT / "source"), "-I", str(ROOT / "lib"), "-I", str(ROOT / "lib/fatfs"),
           "-I", str(ROOT / "lib/ezflashomega"), "-I", str(ROOT / "lib/everdrivegbax5"),
           "-I", "/opt/devkitpro/libtonc/include", "-I", str(ROOT / "build-delta-artless"),
           "-DPDNA_DELTA", "-DPDNA_HAND_ART_COMPILED=0", "-DPDNA_MON_ICONS_ART_COMPILED=0", "-DPDNA_CARD_ART_COMPILED=0",
           "-DPDNA_POKEBLOCK_ART_COMPILED=0", "-DPDNA_BAG_ART_COMPILED=0", "-DPDNA_DESC_TEXT_COMPILED=0",
           "-DPDNA_NO_DAYCARE_BG=1", "-DPDNA_ARTLESS=1", "-DPDNA_PERF=1", "-DNDEBUG", str(SRC)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    fails = 0
    bad = [l for l in r.stderr.splitlines() if "never defined" in l or "implicit declaration" in l]
    if r.returncode != 0 or bad:
        print("FAIL: delta-artless pdna_main.c does not compile:\n" + "\n".join(bad or r.stderr.splitlines()[-12:]))
        fails += 1
    else:
        print("ok   delta-artless pdna_main.c compiles, no undefined static / implicit call")
    if "static void app_iconrom_log_drain(void) { }" not in SRC.read_text():
        print("FAIL: the PDNA_DELTA stub of app_iconrom_log_drain is gone")
        fails += 1
    print(f"{fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
