#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b567_f1_sites_test.py -- lane B567-F1's source pins and compile mutants. Every pin is checked on the real source
and on an in-memory MUTANT; a pin green on its mutant is a defect.

  f1-1  tests/host_box_keys_test.c passes as is and FAILS built with -DMUT_ORDER, -DMUT_ON or -DMUT_PREV"""
import re
import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOX = (ROOT / "source" / "pdna_box.c").read_text(encoding="utf-8")
fails = []


def compile_mutants(test, sources, defines):
    """Build tests/<test> plain (must pass) and once per define (must fail)."""
    with tempfile.TemporaryDirectory() as d:
        for define in [None, *defines]:
            exe = str(Path(d) / (define or "plain"))
            cmd = ["cc", "-std=c11", "-Wall", "-Wextra", "-I", str(ROOT / "source"), str(ROOT / "tests" / test),
                   *[str(ROOT / s) for s in sources], "-o", exe]
            if define:
                cmd.insert(1, "-D" + define)
            if subprocess.run(cmd, capture_output=True).returncode:
                fails.append(f"{test} {define or 'plain'}: does not build")
                continue
            ran = subprocess.run([exe], capture_output=True).returncode
            if not define and ran:
                fails.append(f"{test}: RED on real source")
            elif define and not ran:
                fails.append(f"{test}: mutant {define} SURVIVED")
            elif define:
                print(f"  mutant {define}: RED")


compile_mutants("host_box_keys_test.c", [], ["MUT_ORDER", "MUT_ON", "MUT_PREV"])



# f1-2: the bank-map memo. The checks live in host_gbscan_test.c (part_b_f1_memo, D2); each mutant must turn it red.
GBSCAN = ["source/rom_gbicon.c", "source/rom_gbui.c", "source/gb_sprite_codec.c", "lib/fatfs/ff.c",
          "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c"]
COPY = "memcpy(gs->bank_map, s_bank_memo.bank_map, sizeof gs->bank_map);"


def gbscan_mutant(tag, name, old, new):
    with tempfile.TemporaryDirectory() as d:
        for f in ("rom_gbsprite.c", "rom_gbsprite.h", "rom_gbsprite_known.h"):
            text = (ROOT / "source" / f).read_text()
            if f == name:
                if text.count(old) != 1:
                    fails.append(f"gbscan mutant {tag}: its text is not in {name} exactly once")
                    return
                text = text.replace(old, new)
            (Path(d) / f).write_text(text)
        exe = str(Path(d) / "t")
        cmd = ["cc", "-std=c11", "-DFF_USE_MKFS=1", "-DROM_GBSPRITE_JOB_COUNTERS=1", "-Dsiprintf=sprintf",
               "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf", "-I", d, "-I", str(ROOT / "tests" / "hostfat"),
               "-I", str(ROOT / "tests"), "-I", str(ROOT / "lib" / "fatfs"), "-I", str(ROOT / "source"),
               str(ROOT / "tests" / "host_gbscan_test.c"), str(Path(d) / "rom_gbsprite.c"),
               *[str(ROOT / s) for s in GBSCAN], "-o", exe]
        roms = os.environ.get("PDNA_ROMS")
        if roms:
            cmd.insert(1, f'-DPDNA_ROMS="{roms}"')
        if subprocess.run(cmd, capture_output=True).returncode:
            fails.append(f"gbscan mutant {tag}: does not build")
        elif not subprocess.run([exe], capture_output=True, cwd=str(ROOT)).returncode:
            fails.append(f"gbscan mutant {tag} SURVIVED")
        else:
            print(f"  mutant {tag}: RED")


roms_dir = Path(os.environ.get("PDNA_ROMS") or ROOT.parent.parent / "roms")
if (roms_dir / "gb" / "Gold.gbc").exists() and (roms_dir / "gb" / "Crystal.gbc").exists():
    gbscan_mutant("memo ignores id_hash", "rom_gbsprite.c",
                  "s_bank_memo.id_hash == gs->id_hash)", "s_bank_memo.id_hash)")
    gbscan_mutant("memo copies bank_ok", "rom_gbsprite.c", COPY, "{ " + COPY + " gs->bank_ok = 0xFFFFFFFFu; }")
    gbscan_mutant("Gold row 0x13 back to 0x13", "rom_gbsprite_known.h", "18,31,32,", "18,19,32,")
    gbscan_mutant("old .loc keeps its default map", "rom_gbsprite.c",
                  "memcpy(gs->bank_map, row->bank_map, sizeof gs->bank_map);", ";")
else:
    print("  f1-2 gbscan mutants: SKIP (no Gold/Crystal dump)")


# f1-4: the pane asks for the portrait with the slot's generation, the same hint the icon path uses.
BOX = (ROOT / "source" / "pdna_box.c").read_text()
ART = (ROOT / "source" / "pdna_origin_art.c").read_text()


def pin(name, ok_on):
    """ok_on(text) -> bool, checked on the real source and once on the mutant given with it."""
    text, mutate, check = ok_on
    if not check(text):
        fails.append(f"pin {name}: RED on real source")
        return
    bad = mutate(text)
    if bad == text or check(bad):
        fails.append(f"pin {name}: mutant SURVIVED")
    else:
        print(f"  pin {name}: green, mutant RED")


pin("pane portrait is hinted", (BOX, lambda t: t.replace("portrait_hint(p, 0, hint,", "portrait_hint(p, 0, 0,"),
                                lambda t: "pdna_origin_art_portrait_hint(p, 0, hint, &art, 0);" in t and
                                "pdna_origin_box_gen((int)(p - g_box))" in t))
pin("the hint reaches the router", (ART, lambda t: t.replace("m ? hint_gen : 0, o);", "0, o);"),
                                    lambda t: "pdna_origin_of_hint(m, m ? hint_gen : 0, o);" in t))

if fails:
    print("FAIL host_b567_f1_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_b567_f1_sites_test: all pins green and every mutant red")
