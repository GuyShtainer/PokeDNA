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


def save_in_game(r: "b.Retail") -> None:
    """START, DOWN x5 (POKeDEX, POKeMON, BAG, POKeNAV, PLAYER, SAVE), A (ask), A (YES), A through the overwrite and the save; shots on the way."""
    for _ in range(3):
        r.tap("B", settle=40)
    r.tap("START", settle=40)
    r.shot("s19_menu")
    for _ in range(5):
        r.tap("DOWN", settle=8)
    r.tap("A", settle=60)
    r.shot("s20_save_ask")
    r.tap("A", settle=60)
    r.shot("s21_save_over")
    for i in range(6):
        r.tap("A", settle=140)
        if i == 2:
            r.shot("s22_saving")
    r.shot("s23_saved")
    r.tap("B", settle=30)


def easychat(out: Path) -> int:
    """B513-R B1: the two facts T left open.  (a) a retail-core state on the open Easy Chat 'Good saying' screen;
    (b) the in-game save after the berry, diffed against the pre-talk flash.  The pre-talk flash is T's base save with flag
    0x931 cleared, which is exactly the edit the panel flip made (T's FLIP DIFF, 2026-12-14)."""
    import b514_gb_proofs as gp
    out.mkdir(parents=True, exist_ok=True)
    pre = b.flag_set(base_save(), FLAG_WIFE, 0)
    (out / "pre_talk.sav").write_bytes(pre)
    r = b.Retail(b.CORPUS / "Emerald.gba", pre, out, b.RTC_PIN, "ec_")
    r.script(b.BOOT)
    ev = {"berries_before": r.berry_total(), "flag_before": r.flag(FLAG_WIFE)}
    r.script("s01_loaded,UP,w20,A,w120,s02_talk")
    for _ in range(3):
        r.tap("A", settle=70)
    r.script("w60,s03_ec_open")
    gp.save_retail_state(r.core, "gift-proofs", "emerald-wife-easychat", "Retail Emerald, Berry Master's wife re-give: the Easy Chat 'Good saying' screen open (RTC 2026-01-01 12:00 pinned)",
                         "Emerald.sav (T's base: warp 31.0 (7,5), 0x931 set) with flag 0x931 cleared (the panel flip's edit): boot w600,A,w200,A,w150,A,w200,A,w400, UP, A, A x3, w60",
                         b.CORPUS / "Emerald.gba", out / "ec_03_ec_open.png")
    r.script("A,w40,A,w40,A,w60,RIGHT,w20,A,w40,A,w40,A,w60,s04_phrase,START,w60,s05_confirm")
    for i in range(9):
        r.tap("A", settle=70)
        if i in (1, 3, 5):
            r.shot(f"s06_text{i}")
    r.script("w120,s07_berry")
    ev.update(berries_after=r.berry_total(), flag_after=r.flag(FLAG_WIFE))
    ev["berry_delta"] = ev["berries_after"] - ev["berries_before"]
    print("EC", ev)
    save_in_game(r)
    r.run(60)
    r.vf.seek(0, 0)
    post = r.vf.read_all()
    (out / "post_save.sav").write_bytes(post)
    lines, diffs = b.diff_report(pre, post)
    print("SAVE DIFF (pre-talk flash -> flash after the in-game save)\n" + "\n".join(lines))
    return 0


def control(out: Path) -> int:
    """Control for easychat: the same flipped base, booted and saved in game with NO talk.  The base was never written by
    retail, so its first retail save rewrites map-view/object bytes; the talk-vs-control diff isolates the talk."""
    pre = b.flag_set(base_save(), FLAG_WIFE, 0)
    r = b.Retail(b.CORPUS / "Emerald.gba", pre, out, b.RTC_PIN, "ctl_")
    r.script(b.BOOT)
    r.script("s01_loaded")
    save_in_game(r)
    r.run(60)
    r.vf.seek(0, 0)
    (out / "control_save.sav").write_bytes(r.vf.read_all())
    return 0


def main(argv: "list[str]") -> int:
    if argv and argv[0] == "control":
        return control(Path(argv[1]))
    if argv and argv[0] == "easychat":
        return easychat(Path(argv[1]))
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
