#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b575_sites_test.py -- B575: every place that must let go of a refused sector does (f_drop_window, lib/fatfs/ff.c).

  M1-M6  tests/host_logjrn_card_test.c rebuilt against a copy with ONE of those calls taken out -> RED, each. (The unchanged tree is that
         test's own row of the suite, so it is not run again here.)
  P1     source/jrn_app.c: both sf_write_verified calls (the owner record, the path record) let go after a failure; P1m = the pin has teeth.
"""
from __future__ import annotations

import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ["source/log.c", "source/journal_fs.c", "source/journal.c", "source/journal_undo.c", "source/savefile.c", "lib/fatfs/ff.c",
       "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c", "tests/hostfat/xcheck.c"]
MUT = [
    ("M1 the sector is never forgotten", "lib/fatfs/ff.c", "\tfs->wflag = 0;\n\tfs->winsect = (LBA_t)0 - 1;\n}", "}"),
    ("M2 a failed log line keeps it", "source/log.c", "if (r != 0) { f_drop_window(); s_last = r;", "if (r != 0) { s_last = r;"),
    ("M3 a failed rotation keeps it", "source/log.c", "  fr = rot_move(path, p1);\n  f_drop_window();", "  fr = rot_move(path, p1);\n"),
    ("M4 a failed journal write keeps it", "source/journal_fs.c", "if (!ok) f_drop_window();", ""),
    ("M5 a failed journal removal keeps it", "source/journal_fs.c", "if (fr != FR_OK) f_drop_window();", ""),
    ("M6 it is forgotten without one more try", "lib/fatfs/ff.c", "|| sync_window(fs) == FR_OK) return;", "|| !fs->wflag) return;"),
]
fails: list[str] = []


def check(name: str, ok: bool, detail: str = "") -> None:
    print(f"  {'ok  ' if ok else 'FAIL'} {name}" + (f"  [{detail}]" if detail and not ok else ""))
    if not ok:
        fails.append(name)


def mutant(row: tuple[str, str, str, str]) -> tuple[str, bool, str]:
    name, path, old, new = row
    text = (ROOT / path).read_text()
    if text.count(old) != 1:
        return name, False, f"the anchor is there {text.count(old)} times"
    with tempfile.TemporaryDirectory(prefix="pdna_b575-") as d:
        bad = Path(d) / Path(path).name
        bad.write_text(text.replace(old, new))
        exe = str(Path(d) / "t")
        cmd = ["cc", "-std=c11", "-w", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf",
               "-I", "tests/hostfat", "-I", "lib/fatfs", "-I", "source", "tests/host_logjrn_card_test.c"]
        b = subprocess.run(cmd + [str(bad) if s == path else s for s in SRC] + ["-o", exe], cwd=ROOT, capture_output=True, text=True)
        if b.returncode:
            return name, False, "does not build: " + b.stderr[-300:]
        r = subprocess.run([exe], capture_output=True, text=True, timeout=120)
        return name, r.returncode == 1 and "!! FAIL" in r.stdout, f"exit {r.returncode}: {r.stdout[-200:]}"


def lets_go(text: str) -> bool:
    calls = [m.start() for m in re.finditer(r"sf_write_verified\(", text)]
    return len(calls) == 2 and all("f_drop_window();" in text[c:c + 220] for c in calls)


def main() -> int:
    with ThreadPoolExecutor(3) as ex:
        for name, ok, detail in ex.map(mutant, MUT):
            check(name + " -> RED", ok, detail)
    ja = (ROOT / "source" / "jrn_app.c").read_text()
    check("P1 both record writes let go after a failure", lets_go(ja))
    check("P1m the pin sees either one missing", not lets_go(ja.replace("f_drop_window();", "", 1)) and
          not lets_go("".join(ja.rpartition("f_drop_window();")[::2])))
    print(f"{len(fails)} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
