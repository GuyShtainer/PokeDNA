#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b515_wife_proof.py -- B515-T (S9c): emulator proof that PokeDNA's panel flip of the Berry Master's WIFE row makes retail
Emerald hand over the berry again, driving the Easy Chat phrase screen with keys.

    /usr/local/bin/python3 tools/b515_wife_proof.py OUTDIR      (needs ./pokedna-delta-artless.gba from `make delta-artless`)

Steps: (1) control: retail Emerald, pinned RTC, today's flag 0x931 set, talk to her: no berry; (2) PokeDNA panel flip of her
People row + exit save (the vehicle's verified flash write); (3) retail talk on that flash: Easy Chat opens, two words are
entered (group POKeMON, first word, twice), OK, A through the text: berry given, flag 0x931 set again; (4) the save diff.
Frame + diff output goes under OUTDIR (never the repo tree).  Reuses tools/b509_retail_proofs.py (driver, diff, vehicle).
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import b509_retail_proofs as b   # noqa: E402

WIFE = (31, 0, 7, 5)             # Route123_BerryMastersHouse (group 31, num 0); (7,5) = the tile below her (object at 7,4)
FLAG_WIFE = 0x931
EC_KEYS = "A,w40,A,w40,A,w60,RIGHT,w20,A,w40,A,w40,A,w60,START,w40"   # word 1, word 2 (group POKeMON, first word), then OK


def base_save() -> bytes:
    sav = (b.CORPUS / "Emerald.sav").read_bytes()
    sav = b.show_at(b.warp_to(sav, *WIFE[:2], *WIFE[2:]), *WIFE[:2], *WIFE[2:])
    return b.flag_set(sav, FLAG_WIFE, 1)


def wife_talk(sav: bytes, out: Path, tag: str, ec: bool) -> dict:
    """Continue `sav` in retail Emerald, face UP, talk to the wife; with ec=True drive the Easy Chat entry when it opens."""
    r = b.Retail(b.CORPUS / "Emerald.gba", sav, out, b.RTC_PIN, tag + "_")
    r.script(b.BOOT)
    ev = {"tag": tag, "berries_before": r.berry_total(), "flag_before": r.flag(FLAG_WIFE), "VAR_DAYS": r.var(0x4040)}
    r.script("s01_loaded,UP,w20,A,w120,s02_talk")
    for _ in range(3):
        r.tap("A", settle=70)
    r.script("w60,s03_after_text")
    if ec:
        r.script(EC_KEYS + ",s04_phrase")
    for _ in range(12):
        r.tap("A", settle=70)
    r.script("w120,s05_end")
    ev.update(berries_after=r.berry_total(), flag_after=r.flag(FLAG_WIFE))
    ev["berry_delta"] = ev["berries_after"] - ev["berries_before"]
    return ev


def main(argv: "list[str]") -> int:
    out = Path(argv[0])
    out.mkdir(parents=True, exist_ok=True)
    base = base_save()
    ctl = wife_talk(base, out, "control", ec=False)
    print("CONTROL", ctl)
    flash = b.dna_flip(base, out / "work", out, "wifedna", downs=1)
    (out / "after_flip.sav").write_bytes(flash)
    lines, diffs = b.diff_report(base, flash)
    print("FLIP DIFF\n" + "\n".join(lines))
    got = wife_talk(flash, out, "regive", ec=True)
    print("REGIVE", got)
    print("VERDICT", "PASS" if (ctl["berry_delta"] == 0 and got["berry_delta"] >= 1 and got["flag_before"] == 0 and got["flag_after"] == 1) else "FAIL")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
