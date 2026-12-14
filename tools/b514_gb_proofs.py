#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b514_gb_proofs.py -- B513-R: Gen-2 fruit-tree wording shots and the Gen-1/2 re-give proofs (mGBA, test tooling only).

The vehicle is a delta-artless image copied to <out>/vehicle/pokedna-delta-artless.gba (so a gate that runs `make clean` in the
tree cannot delete it).  Frames and saves live under <MAIN>/tmp/b513-r-out/ (never the repo).

    /usr/local/bin/python3 tools/b514_gb_proofs.py tree-shots gold|crystal
    /usr/local/bin/python3 tools/b514_gb_proofs.py person-daily          (Crystal: a person DAILY row, text unchanged)
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b514f_shots as f  # noqa: E402
import b509_crystal_proofs as bp  # noqa: E402

MAIN = bp.MAIN
OUT = MAIN / "tmp" / "b513-r-out"
VEHICLE = OUT / "vehicle"
f.ROOT = VEHICLE            # Panel2 fuses ROOT/pokedna-delta-artless.gba
f.OUT = OUT / "shots" / "tree"


def save_state(p: "f.Panel2", set_name: str, name: str, what: str, recipe: str) -> None:
    import b509_shots as b9

    class R:
        pass
    r = R()
    r.s, r.image = p.s, p.out / f"{p.tag}_{p.game}.gba"
    b9.save_state(r, set_name, name, what, recipe)


def save_retail_state(core, set_name: str, name: str, what: str, recipe: str, rom: Path, png=None) -> None:
    """A retail-core state (keyed by the ROM's sha1) + its MAP row; `core` is an mgba core (core.save_raw_state)."""
    import datetime
    import pdna_states as ps
    path = ps.state_path(set_name, name)
    path.parent.mkdir(parents=True, exist_ok=True)
    ps.atomic_write(path, bytes(core.save_raw_state()))
    ps.write_map_row(set_name, {"name": name, "what it shows": what, "kind": "retail", "fits": ps.fingerprint("retail", rom),
                                "recipe": recipe.replace("|", "/"), "mGBA": ps.mgba_version(), "made": datetime.date.today().isoformat()})
    if png is not None:
        import shutil
        shutil.copyfile(png, path.with_suffix(".png"))
    print(f"  [state] {set_name}/{name}")


def cmd_tree_shots(game: str) -> int:
    sav = f.placed_save(game)
    p = f.Panel2(game, sav, f.OUT / game, "n")
    boot = "boot, START, DOWN x16, A, A (view), START (panel)"
    p.open_panel()
    p.key("RIGHT", settle=60)
    p.shot("01_trees_ready", f"{game}: Trees tab, cursor on the Fruit tree row (ready): detail 'Fruit tree: has fruit.' 'A=mark picked'")
    p.key("A", settle=60)
    p.shot("02_dialog_ready", f"{game}: A on the ready tree: the FRUIT TREE dialog, 'Its fruit shows as picked.'")
    save_state(p, "map-names", f"{game}-tree-dialog", f"{game} Route 29 panel, Trees tab: FRUIT TREE dialog open on the ready tree (3M line)",
               boot + ", RIGHT x1, A")
    p.key("A", settle=60)
    p.shot("03_caution", f"{game}: A (YES): the one-per-visit CAUTION")
    p.key("A", settle=60)
    p.s.run(300)
    p.shot("04_trees_picked", f"{game}: the row after the flip: 'today', detail 'picked today.' 'A=fruit again'")
    p.key("A", settle=60)
    p.shot("05_dialog_picked", f"{game}: A on the picked tree: the FRUIT TREE dialog, 'It has fruit again today.'")
    p.key("A", settle=60)
    p.s.run(300)
    p.shot("06_trees_back", f"{game}: after A (YES): the row is ready again")
    p.key("SEL", settle=60)
    p.key("A", settle=40)
    p.key("B", settle=60)
    p.s.run(2500)
    p.key("DOWN", 3)
    p.key("A", settle=60)
    p.s.run(2500)
    p.shot("07_list_tree", f"{game}: full-screen People list, first row Fruit tree")
    p.key("A", settle=60)
    p.shot("08_list_dialog", f"{game}: full-screen dialog on the Fruit tree row (FRUIT TREE, ready: 'Its fruit shows as picked.')")
    return 0


def cmd_person_daily(args: list) -> int:
    """Crystal National Park gate (10,15): the officer's DAILY row; the person dialog text must be unchanged."""
    x, y = (int(args[0]), int(args[1])) if len(args) >= 2 else (4, 5)
    out = f.OUT / "crystal-gate"
    out.mkdir(parents=True, exist_ok=True)
    dst = out / "gate.sav"
    f.surgery("crystal", bp.CORPUS / "Crystal.sav", dst, [["warp2x", "10", "15", str(x), str(y)]])
    p = f.Panel2("crystal", dst, out, "g")
    p.open_panel()
    p.shot("01_people", "crystal: National Park gate (10,15), People, this map")
    p.key("DOWN", 3, settle=40)
    p.shot("02_daily_row", "crystal: the Gate officer DAILY row (ready): detail 'Daily gift:' 'ready to give.' 'A=mark given' (person words)")
    p.key("A", settle=60)
    p.shot("03_daily_dialog", "crystal: A on the person DAILY row: the DAILY GIFT dialog, 'This person gives one gift a day.' (unchanged)")
    p.key("B", settle=60)
    return 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] == "tree-shots":
        sys.exit(cmd_tree_shots(a[1]))
    if a and a[0] == "person-daily":
        sys.exit(cmd_person_daily(a[1:]))
    raise SystemExit(__doc__)
