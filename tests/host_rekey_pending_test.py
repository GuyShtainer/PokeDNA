#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""B567 L3: after a PID re-key this session's pending transfer is still found (tests/host_rekey_pending.c drives the
real app_xfer_pid_rekey and app_xfer_promote). PDNA_MAIN_C tests another file."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from cut_c_fns import cut  # noqa: E402

SOURCES = ("xfer_chain xfer_io xfer_reconcile gen3_clip gen12_convert xfer_heal xfer_rec gb_sidecar bank_cell gb_edit "
           "gen1_save gen1_write gen2_save gen2_write gen3_edit gen3_mon gen3_box gen3_save gen3_daycare data_tables "
           "item_map_g2g3 savefile log").split()


def main():
    src = Path(os.environ.get("PDNA_MAIN_C", ROOT / "source" / "pdna_main.c")).read_text(errors="replace")
    names = ["app_xfer_pending", "app_xfer_pending_drop", "app_xfer_promote", "app_xfer_pid_rekey"]
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp, "cut.inc").write_text("\n\n".join(cut(src, n) for n in names) + "\n")
        exe = str(Path(tmp, "rekey_pending"))
        cmd = ["cc", "-std=gnu11", "-O1", "-g", "-w", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf",
               "-Dvsniprintf=vsnprintf", "-Itests/hostfat", "-Itests", "-Ilib/fatfs", "-Isource", "-I" + tmp,
               "tests/host_rekey_pending.c"]
        cmd += ["source/%s.c" % n for n in SOURCES] + ["lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c", "-o", exe]
        r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-6000:])
            return 1
        return 1 if subprocess.run([exe], cwd=ROOT).returncode else 0


if __name__ == "__main__":
    sys.exit(main())
