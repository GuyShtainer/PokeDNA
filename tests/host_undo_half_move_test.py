#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""B567 L1: one undo press takes back a WHOLE move, one redo puts the whole move back, a refused move records no step.
Cuts the real move functions out of source/pdna_main.c, links them with the real img_stage, jrn_app and journal and drives
them on a RAM card (tests/host_undo_half_move.c). PDNA_MAIN_C=<file> tests another pdna_main.c (mutants)."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from cut_c_fns import cut  # noqa: E402

FUNCTIONS = [
    "app_journal_cross", "app_stage_sections", "app_step_begin", "app_step_end", "app_step_name", "app_mark_pc_dirty",
    "app_stage_sb1", "app_xfer_pending_set", "app_dex_register_rec", "app_register_dex_deferred", "app_bank_defer_delete",
    "reload_saveblocks", "app_journal_rederive", "aur_from_rc", "app_undo_redo", "app_history_jump", "app_history_branch",
    "app_commit_named", "app_item_commit", "app_take_item", "app_give_item",
    "app_commit_with_dex", "app_commit_dex_step", "app_hatch", "dc_layout", "dc_first_free",
    "dc_clear_slot_aux", "dc_clear_egg", "box_to_party", "party_to_box", "g3_party_rec_has_mail", "box_free_slot",
    "app_inject_to_game_deferred", "party_place_held", "app_bank_togame_native", "app_to_daycare", "app_party_n",
    "app_party_full_deposit_offer", "app_party_deposit_undo", "app_party_remove_at", "dc_withdraw",
    "app_journal_offer", "app_journal_cutoff_note",
]
SOURCES = ("img_stage gen3_save gen3_box gen3_mon gen3_edit gen3_clip gen3_daycare journal journal_undo journal_fs "
           "jrn_app savefile data_tables gen3_dex gen3_flags").split()


def main():
    main_c = Path(os.environ.get("PDNA_MAIN_C", ROOT / "source" / "pdna_main.c"))
    src = main_c.read_text(errors="replace")
    # B567 f7: Create (two returns) and the two summary-browser edits go through the same one-step wrapper as Hatch.
    for want, n in (('app_commit_dex_step("Create", ', 2), ('app_commit_dex_step("Edit mon", ', 2)):
        if src.count(want) != n:
            print("FAIL %s: %d call(s), want %d" % (want, src.count(want), n))
            return 1
    box = Path(os.environ.get("PDNA_BOX_C", ROOT / "source" / "pdna_box.c")).read_text(errors="replace")
    gb = (ROOT / "source" / "pdna_gen12.c").read_text(errors="replace")
    hist = Path(os.environ.get("PDNA_HIST_C", ROOT / "source" / "pdna_hist.c")).read_text(errors="replace")
    # The box's item cursor writes only through item_put with these names; a Game Boy save's Bank visit asks about the hand.
    pins = [(box, r'item_put\(src, recs, cur, 0, "Take item"\)', 1), (box, r'item_put\([^;]*old \? "Swap item" : "Give item"\)', 1),
            (box, r'item_put\(src, recs, home, [^;]*"Give item"\)', 1), (gb, r"while \(g_ed && !app_item_close_ok\(\)\)", 1),
            (src, r"return app_take_item\(rec, is_party, is_bank, commit\);", 1), (src, r"return app_give_item\(rec, is_party, is_bank, commit\);", 1)]
    for rx, n in [(p[1], p[2]) for p in pins if len(re.findall(p[1], p[0])) != p[2]]:
        print("FAIL pin %s: want %d" % (rx, n))
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        layout = (ROOT / "source" / "pdna_layout.h").read_text()
        words = re.findall(r"(?m)^#define PDNA_(?:REAPPLY|JRN|UNDO|CARRY|HIST|HALF)_.*$", layout)   # the load dialog's and the chord's own words
        words += re.findall(r"(?m)^enum \{ BCA_NONE.*$", box)
        Path(tmp, "cut.inc").write_text("\n".join(words) + "\n" + "\n\n".join([cut(src, n) for n in FUNCTIONS] + [cut(box, n) for n in ("box_set_held", "item_put", "chord_refuse", "box_chord_action")] + [cut(hist, "h_say")]) + "\n")
        exe = str(Path(tmp, "undo_half"))
        cmd = ["cc", "-std=gnu11", "-O1", "-g", "-w", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf",
               "-Dvsniprintf=vsnprintf", "-Itests/hostfat", "-Itests", "-Ilib/fatfs", "-Isource", "-I" + tmp,
               "tests/host_undo_half_move.c"]
        # B570: jrn_app.c alone, its engine calls renamed to the harness's ut_* (which pass through unless a row injects an answer).
        app = str(Path(tmp, "jrn_app.o"))
        ren = ["-Djrn_%s=ut_jrn_%s" % (n, n) for n in ("undo", "redo", "redo_child", "drops_next")]
        r = subprocess.run(cmd[:cmd.index("tests/host_undo_half_move.c")] + ren + ["-c", "source/jrn_app.c", "-o", app], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-6000:])
            return 1
        cmd += [app] + ["source/%s.c" % n for n in SOURCES if n != "jrn_app" and (ROOT / "source" / (n + ".c")).exists()]
        cmd += ["lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c", "tests/hostfat/xcheck.c", "-o", exe]
        r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-6000:])
            return 1
        return 1 if subprocess.run([exe], cwd=ROOT).returncode else 0


if __name__ == "__main__":
    sys.exit(main())
