#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_fuse_sites_test.py -- P451 lane A structural pins for the fused-image readers (pure text, no build).

Each pin is checked on the real source and then against an in-memory MUTANT of the same text
(the revert of the change); a pin that stays green on its mutant is reported as a defect.
"""
import re
import sys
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
        fails.append("mutant is a no-op (pin cannot be proved): " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


main, mp, ics, rf, fr = rd("pdna_main.c"), rd("pdna_map.c"), rd("icon_store.c"), rd("pdna_romfull.c"), rd("fused_rom.c")

pin("app_era_roms marks the fused game's era", main,
    lambda t: re.search(r"switch \(fused_rom_kind\(\)\) \{[^}]*SE_ERA_G3_RS[^}]*SE_ERA_G3_EM[^}]*SE_ERA_G3_FRLG", t, re.S) is not None,
    lambda t: t.replace("switch (fused_rom_kind())", "switch (ROM_NONE)"))
pin("app_any_rom_registered is true for a validated fused game", main,
    lambda t: "return fused_rom_present(0);\n}" in t,
    lambda t: t.replace("return fused_rom_present(0);\n}", "return false;\n}"))
pin("the fused verdict is computed once at boot, right after the boot ROM check", main,
    lambda t: re.search(r"pdna_romcheck_boot\(\);\s*/\*[^;]*?\*/\s*\{ const FuseVerdict fv = fused_rom_verdict\(\);", t, re.S) is not None,
    lambda t: t.replace("const FuseVerdict fv = fused_rom_verdict();\n    if (fv != FUSE_NONE) {", "const FuseVerdict fv = FUSE_NONE;\n    if (fv != FUSE_NONE) {", 1))
pin("the failed-fused notice shows once, and only for a non-OK non-NONE verdict", main,
    lambda t: re.search(r"static bool fuse_told = false;.*?if \(!fuse_told && fv != FUSE_OK && fv != FUSE_NONE\) \{\s*fuse_told = true;", t, re.S) is not None,
    lambda t: t.replace("if (!fuse_told && fv != FUSE_OK && fv != FUSE_NONE)", "if (fv != FUSE_OK && fv != FUSE_NONE)"))
pin("the Settings row says 'fused <Game>' for the fused reader", main,
    lambda t: "s_iconrom_ctx.read == fused_rom_read" in t and "PDNA_SET_ROM_FUSED_FMT" in t,
    lambda t: t.replace("s_iconrom_ctx.read == fused_rom_read", "0"))
pin("the map falls through to the SD ROM through fused_map_plan", mp,
    lambda t: "fused_map_plan(true, rom_game(rc.kind) == game, app_rom_path(game)[0] != 0)" in t and "case FUSED_MAP_WRONG:" in t,
    lambda t: t.replace("app_rom_path(game)[0] != 0)", "false)"))
pin("icon_store skips the SD cache rung when the fused ROM rung can serve", ics,
    lambda t: "!(s_rm && fused_rom_present(0))" in t,
    lambda t: t.replace("!(s_rm && fused_rom_present(0))", "1"))
pin("fused_rom_present is true only for FUSE_OK", fr,
    lambda t: re.search(r"bool fused_rom_present\(uint32_t\* size\) \{\s*if \(fused_rom_verdict\(\) != FUSE_OK\) return false;", t) is not None,
    lambda t: t.replace("fused_rom_verdict() != FUSE_OK) return false;", "fused_rom_verdict() == FUSE_NONE) return false;", 1))
pin("the gated reader refuses unless the verdict is OK", fr,
    lambda t: re.search(r"bool fused_rom_read\(.*?if \(!fused_rom_present\(&sz\)\) return false;", t, re.S) is not None,
    lambda t: t.replace("if (!fused_rom_present(&sz)) return false;", "", 1))
pin("the image check's A key runs the full fused game check", rf,
    lambda t: "fused_rom_check_begin(&fst)" in t and "if (key_hit(KEY_A)) {" in t,
    lambda t: t.replace("fused_rom_check_begin(&fst)", "FUSED_CHK_NONE"))

# The firmware must hold the record magic exactly ONCE (the g_pdna_fuse initialiser): tools/fuse_rom.py refuses an
# image with two. fuse_rec_pack's copy once slipped in as a plain array and made every real build unfusable.
def magic_free(text):
    return re.search(r"'F',\s*'U',\s*'S',\s*'E'|PDNAFUSE", text) is None
core = rd("fuse_core.c")
pin("fuse_core.c carries no plain copy of the record magic", core, magic_free,
    lambda t: t.replace("static const volatile uint8_t k_fuse_rec_magic_x[8]", "static const char k_dup[8] = { 'P', 'D', 'N', 'A', 'F', 'U', 'S', 'E' };\nstatic const volatile uint8_t k_fuse_rec_magic_x[8]", 1))
for other in ("pdna_main.c", "pdna_map.c", "icon_store.c", "pdna_romfull.c", "fuse_write.c"):
    if not magic_free(rd(other)):
        fails.append("plain record magic in source/" + other)

if fails:
    for f in fails:
        print("FAIL:", f)
    sys.exit(1)
print("host_fuse_sites_test: all pins green on source and red on mutants")
