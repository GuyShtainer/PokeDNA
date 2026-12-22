#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b561_sites_test.py -- B561-L1 wiring pins in pdna_main.c's battle record part, each shown to FAIL on a mutant.

  S1 the facility line (name + level mode) is printed only inside the Frontier-bit test (bit 8 or bits 16-21);
     the else branch says "Link battle" (bit 25 without 23) or "Battle"          mutant: the test becomes `if (1)`
  S2 the page order summary -> teams -> streaks -> files, and the D-pad is in wait_keys only on the teams page
                                                                                  mutant: D-pad always listened to
  S3 on the teams page A and SELECT do nothing (the `continue` sits before the SELECT import)  mutant: line removed
  S4 the Frontier names are fetched only for a TRAINER opponent below 300; with none the ROM is not opened, and the
     name needs the Emerald kind + the shape check before it is read              mutant: early return removed
  S5 the file preview: A opens the teams over the loaded blob, B returns to the redrawn summary   mutant: key mask without KEY_A
  S6 the import refuses a record the game would not replay (id, flags) before the save's sector is overwritten
                                                                                  mutant: the check removed
  S7 the file preview's summary does not say "A exports"                          mutant: the preview draws the live text
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = (ROOT / "source" / "pdna_main.c").read_text(errors="replace")
n_checks, fails = 0, []


def strip_comments(t: str) -> str:
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(text: str, fn: str) -> str:
    t = strip_comments(text)
    m = re.search(r"(?m)^[A-Za-z_][^;{}\n]*\b" + re.escape(fn) + r"\s*\([^;{]*\)\s*\{", t)
    if not m:
        return ""
    i, d = m.end() - 1, 0
    for j in range(i, len(t)):
        d += (t[j] == "{") - (t[j] == "}")
        if d == 0:
            return t[i:j + 1]
    return ""


def ok_s1(t: str) -> bool:
    b = body(t, "render_record_summary")
    m = re.search(r"if \(bf & \(\(1u << 8\) \| \(0x3Fu << 16\)\)\) \{(.*?)\} else \{(.*?)\}", b, re.S)
    return bool(m and "g3_record_facility_name" in m.group(1) and "g3_record_facility_name" not in b.replace(m.group(1), "")
                and "Link battle" in m.group(2) and "(1u << 25)" in m.group(2) and "!(bf & (1u << 23))" in m.group(2)
                and '"Battle"' in m.group(2))


def ok_s2(t: str) -> bool:
    c = strip_comments(t)
    e = re.search(r"enum \{ RECPAGE_SUMMARY, RECPAGE_TEAMS, RECPAGE_STREAKS, RECPAGE_FILES, RECPAGE_COUNT \};", c)
    b = body(t, "pdna_battle_record")
    m = next((x for x in re.finditer(r"wait_keys\(([^;]*)\);", b) if "KEY_L" in x.group(1)), None)
    if not (e and m):
        return False
    mask = [x.strip() for x in re.split(r"[|\s]+", m.group(1).replace("(", " ").replace(")", " ").replace("?", " ").replace(":", " ")) if x.strip()]
    dpad = {"KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT"}
    # whole tokens: the d-pad names appear once, behind the teams-page test, and nowhere else in the call
    return dpad <= set(mask) and "page == RECPAGE_TEAMS" in m.group(1) and m.group(1).index("page == RECPAGE_TEAMS") < m.group(1).index("KEY_UP")


def ok_s3(t: str) -> bool:
    b = body(t, "pdna_battle_record")
    i, j = b.find("if (page == RECPAGE_TEAMS) continue;"), b.find("if (k & KEY_SELECT)")
    return 0 <= i < j


def ok_s4(t: str) -> bool:
    n = body(t, "rec_ftr_names")
    r = body(t, "rec_ftr_read")
    i, j, k = n.find("if (ida < 0 && idb < 0) return;"), n.find("fused_rom_present"), n.find("app_rom_path(PK_EMERALD)")
    return (0 <= i < j < k and "G3_OPP_TRAINER" in n and "ROM_FTRAINER_COUNT" in n
            and "rc->kind != ROM_EMERALD" in r and "rom_ftrainer_table_ok" in r
            and r.find("rc->kind != ROM_EMERALD") < r.find("rom_ftrainer_name"))


def ok_s5(t: str) -> bool:
    b = body(t, "rec_files_page")
    return ("u16 pk = wait_keys(KEY_A | KEY_B);" in b and "rec_file_teams(blob, t)" in b
            and b.find("rec_file_teams(blob, t)") < b.rfind("render_record_summary(&fi, blob, opp, true)"))


def ok_s6(t: str) -> bool:
    b = body(t, "rec_import")
    i, j = b.find("!g3_record_replayable(flags, (uint16_t)mpid)"), b.find("g_save + G3_REC_SECTOR_OFF")
    return 0 <= i < j


def ok_s7(t: str) -> bool:
    b, r = body(t, "render_record_summary"), body(t, "rec_files_page")
    return ('file ? "This file is in /PokeDNA/battles/."' in b
            and r.count("render_record_summary(") == 2 == r.count("render_record_summary(&fi, blob, opp, true)"))


CASES = [("S1", ok_s1, lambda s: s.replace("if (bf & ((1u << 8) | (0x3Fu << 16))) {", "if (1) {", 1)),
         ("S2", ok_s2, lambda s: s.replace("| (page == RECPAGE_TEAMS ? (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT) : 0)", "| (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)", 1)),
         ("S3", ok_s3, lambda s: s.replace("if (page == RECPAGE_TEAMS) continue;", "", 1)),
         ("S4", ok_s4, lambda s: s.replace("if (ida < 0 && idb < 0) return;", "", 1)),
         ("S5", ok_s5, lambda s: s.replace("u16 pk = wait_keys(KEY_A | KEY_B);", "u16 pk = wait_keys(KEY_B);", 1)),
         ("S6", ok_s6, lambda s: s.replace(" || !g3_record_replayable(flags, (uint16_t)mpid)", "", 1)),
         ("S7", ok_s7, lambda s: s.replace("render_record_summary(&fi, blob, opp, true)", "render_record_summary(&fi, blob, opp, false)", 1))]

for name, ok, mut in CASES:
    n_checks += 2
    real = ok(SRC)
    m = mut(SRC)
    changed = m != SRC
    red = changed and not ok(m)
    print(f"  {'ok  ' if real else 'FAIL'} {name} real source passes")
    print(f"  {'ok  ' if red else 'FAIL'} {name} mutant goes RED" + ("" if changed else " (mutation did not apply)"))
    if not real:
        fails.append(name)
    if not red:
        fails.append(name + "-mutant")
print(f"{'FAIL' if fails else 'OK'}: {n_checks} checks, {len(fails)} failed")
sys.exit(1 if fails else 0)
