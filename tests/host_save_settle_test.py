#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""B567 L2: a save that is on the card settles what waited for it (the transfer record, the queued Bank originals), so
"no" at a later "Save changes?" cannot leave a second copy in the Bank; a failed save touches neither.
Cuts the real app_save_finalize (its emulator-flash arm), app_save_and_settle, the exit prompt, save-now and the Bank's deletion flush out of
the sources and drives them on a RAM card (tests/host_save_settle.c). PDNA_MAIN_C / PDNA_BANK_C test other files."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from cut_c_fns import cut  # noqa: E402

MAIN_FUNCTIONS = [
    "app_journal_cross", "app_stage_sections", "app_step_begin", "app_step_end", "app_mark_pc_dirty", "app_stage_sb1",
    "app_xfer_pending", "app_xfer_pending_set", "app_xfer_pending_drop", "app_xfer_promote", "app_bank_defer_delete",
    "app_journal_after_save", "app_save_finalize", "app_save_and_settle", "app_commit_block", "app_xfer_save_now", "flush_on_exit",
    "reload_saveblocks", "app_journal_rederive", "aur_from_rc", "app_undo_redo",
]
SOURCES = ("img_stage gen3_save gen3_box gen3_mon gen3_edit gen3_clip gen3_daycare journal journal_undo journal_fs "
           "jrn_app savefile data_tables gen3_dex gen3_flags").split()


def main():
    main_src = Path(os.environ.get("PDNA_MAIN_C", ROOT / "source" / "pdna_main.c")).read_text(errors="replace")
    bank_src = Path(os.environ.get("PDNA_BANK_C", ROOT / "source" / "pdna_bank.c")).read_text(errors="replace")
    # every whole-file write must pass the wrapper that settles (both arms of app_save_finalize return through it)
    calls = len(re.findall(r"(?<!bool )\bapp_save_finalize\(\)(?!;\s*/\*)", re.sub(r"/\*.*?\*/", "", main_src, flags=re.S)))
    wrapped = "if (!app_save_finalize()) return false;" in cut(main_src, "app_save_and_settle")
    bypass = calls != 1 or not wrapped
    if bypass:
        print("FAIL app_save_finalize must be called once, by app_save_and_settle (calls %d)" % calls)
    parts = []
    if re.search(r"^static void[^;{}=\n]*\bapp_save_settle\(void\)\s*\{", main_src, re.M):
        parts.append("static void app_save_settle(void);")
    parts += [cut(bank_src, n) for n in ("pdna_bank_defer_pop", "pdna_bank_defer_delete", "pdna_bank_clear_deletions",
                                        "pdna_bank_cancel_deletions", "pdna_bank_has_deletions", "pdna_bank_flush_deletions")]
    parts += ["static bool app_save_finalize(void);", "static bool app_commit_block(int, int, uint8_t*);"]
    parts += [cut(main_src, n) for n in MAIN_FUNCTIONS]
    if parts[0].startswith("static void app_save_settle"):
        parts.append(cut(main_src, "app_save_settle"))
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp, "cut.inc").write_text("\n\n".join(parts) + "\n")
        exe = str(Path(tmp, "save_settle"))
        cmd = ["cc", "-std=gnu11", "-O1", "-g", "-w", "-DPDNA_DELTA", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf",
               "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf", "-Itests/hostfat", "-Itests", "-Ilib/fatfs", "-Isource",
               "-I" + tmp, "tests/host_save_settle.c"]
        cmd += ["source/%s.c" % n for n in SOURCES if (ROOT / "source" / (n + ".c")).exists()]
        cmd += ["lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c", "tests/hostfat/xcheck.c", "-o", exe]
        r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-6000:])
            return 1
        r = subprocess.run([exe], cwd=ROOT)
        return 1 if r.returncode or bypass else 0


if __name__ == "__main__":
    sys.exit(main())
