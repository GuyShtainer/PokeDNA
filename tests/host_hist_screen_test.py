#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""B578: the History screen run on pressed keys (tests/host_hist_screen.c says what each case proves). Builds the harness with the
real source/pdna_hist.c (PDNA_HIST_C=<file> tests another) and the app's jump functions cut out of source/pdna_main.c
(PDNA_MAIN_C=<file>), then runs it on a RAM card."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from cut_c_fns import cut  # noqa: E402

FUNCTIONS = ("aur_from_rc", "app_undo_redo", "app_history_jump", "app_history_branch")
SOURCES = "umode img_stage gen3_save journal journal_undo journal_fs savefile".split()
TONC = """#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef uint16_t u16; typedef uint32_t u32; typedef uint8_t u8;
#ifndef EWRAM_BSS
#define EWRAM_BSS
#endif
enum { KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_START = 8, KEY_RIGHT = 16, KEY_LEFT = 32, KEY_UP = 64, KEY_DOWN = 128, KEY_R = 256, KEY_L = 512 };
"""


def main() -> int:
    main_c = Path(os.environ.get("PDNA_MAIN_C", ROOT / "source" / "pdna_main.c"))
    hist_c = Path(os.environ.get("PDNA_HIST_C", ROOT / "source" / "pdna_hist.c"))
    src = main_c.read_text(errors="replace")
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp, "app_cut.inc").write_text("\n\n".join(cut(src, n) for n in FUNCTIONS) + "\n")
        for name in ("snd.h", "ui.h", "pdna_app.h"):
            Path(tmp, name).write_text("#pragma once\n")
        Path(tmp, "tonc.h").write_text(TONC)
        Path(tmp, "hist_copy.c").write_text(hist_c.read_text())   # beside the stubs: its quoted includes must not find source/ui.h
        exe = str(Path(tmp, "hist_screen"))
        cmd = ["cc", "-std=gnu11", "-O2", "-g", "-w", "-pthread", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf",
               "-Dvsniprintf=vsnprintf", "-I" + tmp, "-Itests/hostfat", "-Itests", "-Ilib/fatfs", "-Isource",
               "tests/host_hist_screen.c"]
        cmd += ["source/%s.c" % n for n in SOURCES]
        cmd += ["lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c", "-o", exe]
        r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-6000:])
            return 1
        return 1 if subprocess.run([exe], cwd=ROOT).returncode else 0


if __name__ == "__main__":
    sys.exit(main())
