#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b470_sites_test.py -- B470 structural pins (pure text). Each pin is checked on the real source and on an
in-memory MUTANT; a pin green on its mutant is a defect.

The session layout is fixed at load: pdna_main.c has no pk_read_party_auto( call, exactly one
pk_party_is_frlg(g_sb1, g_sb2), the nine re-reads use pk_read_party(g_sb1, g_frlg, ...) and never write g_frlg,
and SaveBlock2 is copied into g_sb2 BEFORE that one party read (the FRLG tie-break reads SB2 0xAC)."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []


def rd(n):
    return (ROOT / "source" / n).read_text(encoding="utf-8")


def pin(name, text, pred, mutate):
    if not pred(text):
        fails.append("RED on real source: " + name)
    m = mutate(text)
    if m == text:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


main = rd("pdna_main.c")
mon = rd("gen3_mon.c")
save = rd("gen3_save.c")

pin("pdna_main.c has 0 pk_read_party_auto( calls", main,
    lambda t: t.count("pk_read_party_auto(") == 0,
    lambda t: t.replace("pk_read_party(g_sb1, g_frlg, pm);", "pk_read_party_auto(g_sb1, pm, &g_frlg);", 1))
pin("exactly one pk_party_is_frlg(g_sb1, g_sb2)", main,
    lambda t: t.count("pk_party_is_frlg(g_sb1, g_sb2)") == 1 and t.count("pk_party_is_frlg(") == 1,
    lambda t: t.replace("pk_party_is_frlg(g_sb1, g_sb2)", "pk_party_is_frlg(g_sb1, NULL)", 1))
pin("ten pk_read_party(g_sb1, g_frlg, ...) calls (load + nine re-reads)", main,
    lambda t: len(re.findall(r"pk_read_party\(g_sb1, g_frlg, ", t)) == 10,
    lambda t: t.replace("pk_read_party(g_sb1, g_frlg, out)", "pk_read_party(g_sb1, false, out)", 1))
pin("no write to g_frlg other than the load assignment", main,
    lambda t: len(re.findall(r"&g_frlg\b|^\s+g_frlg\s*=[^=]", t, re.M)) == 1,
    lambda t: t.replace("pk_read_party(g_sb1, g_frlg, pm);", "pk_read_party_auto_x(g_sb1, pm, &g_frlg);", 1))


def sb2_before_party(t):
    base = t.find('stack_report("after parse");')
    i = t.find("memcpy(g_sb2, g_save + (uint32_t)g_vinfo.slot", base)
    j = t.find("g_frlg = pk_party_is_frlg(g_sb1, g_sb2);")
    k = t.find('load_phase_n(6, "party");')
    return 0 < i < k < j and t.find('load_phase_n(8, "saveblock2");') > j


def move_back(t):
    base = t.find('stack_report("after parse");')
    blk = re.compile(r"  int s0 = gen3_find_section\(g_save, g_vinfo\.slot, 0\);\n  if \(s0 >= 0\)\n[^\n]*\n[^\n]*\n").search(t, base)
    t2 = t[:blk.start()] + t[blk.end():]
    return t2.replace('load_phase_n(8, "saveblock2");\n', 'load_phase_n(8, "saveblock2");\n' + blk.group(0), 1)


pin("SaveBlock2 is copied into g_sb2 before the party read (phase 8 label stays after)", main, sb2_before_party, move_back)

pin("gen3_exact_ok_for uses gen3_frlg_marker", save,
    lambda t: "if (frlg && gen3_frlg_marker(sb2))" in t,
    lambda t: t.replace("if (frlg && gen3_frlg_marker(sb2))", "if (frlg)", 1))
pin("the marker is the exact word 1, NULL-safe", save,
    lambda t: "return sb2 != NULL && rd32(sb2 + SB2_OFF_ENCRYPT_KEY) == 1u;" in t,
    lambda t: t.replace("== 1u; }", "!= 0u; }", 1) if "bool gen3_frlg_marker" in t else t)
pin("detector: sane layout wins, marker breaks the tie", mon,
    lambda t: "g_frlg > g_rse && g_frlg > 0" in t and "g_rse > g_frlg && g_rse > 0" in t
    and "return gen3_frlg_marker(sb2_or_null);" in t,
    lambda t: t.replace("g_rse > g_frlg && g_rse > 0", "g_rse > g_frlg", 1))
pin("pk_read_party_auto holds no second 6-mon array", mon,
    lambda t: "PkMon rse[6], frlg[6]" not in t,
    lambda t: t + "\nPkMon rse[6], frlg[6];\n")

if fails:
    print("FAIL host_b470_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_b470_sites_test: all pins green and every mutant red")
