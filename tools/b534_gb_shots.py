#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b534_gb_shots.py -- the Game Boy map owes of P472 W5/Z1/M1 (sweep B534), shot headlessly in mGBA.

Per game (red, yellow, gold, crystal) it drives the map screen of a single-ROM fused delta-artless image
(`tools/fuse_gb.py <vehicle> ROM SAV -o DIR/<Game>.gba`, the same images tools/pdna_states_seed.py uses) and shoots:

  edge     RIGHT until the map's east edge, then one more RIGHT: the frame must not change (a map with no
           connection stops the cursor; the HUD is unchanged)                          -> *_edge_*
  zoom     SEL jump, L zoom out, move, SEL while zoomed, START while zoomed (the lists panel) -> *_zoom_*
  warn     the region (Town Map) view, the places list, a pick, A for the placing cursor, A to place:
           the Gen-1 "not joined to your map by a road" ask and every dialog after it   -> *_warn_*

Every screen is reached through the save-state library (PDNA_STATES_DIR; set the same folder for every run):
the recipe is replayed from boot once per image and the state kept.  Usage:
    PDNA_STATES_DIR=DIR/states python3 tools/b534_gb_shots.py --img-dir DIR/img --out DIR/shots [--only red gold]
Not reachable here (flagged in the report): the LASTMAP-unknown warning (needs an indoor *_COPY map the places list does
not offer), a real SD write (the emulator build cannot persist), the cart's glide feel."""
from __future__ import annotations

import pdna_paths  # noqa: F401, E402
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import dgb_shots  # noqa: E402
import gb_shots  # noqa: E402
import pdna_states as ps  # noqa: E402
import pdna_states_seed as seed  # noqa: E402

COLD = 22500      # frames a cold ROM scan needs (dgb_shots.GB_ART_COLD_SETTLE)
BIG = 40
SET = 12
NAV_MAP = 16      # source/pdna_layout.h PDNA_NAV_ITEMS: Map
DOWNS = {"red": 3, "yellow": 3, "gold": 14, "crystal": 14}   # places-list rows below the cursor: Red/Yellow Lavender/Indigo, Gold/Crystal Goldenrod
GAMES = ("red", "yellow", "gold", "crystal")
SET_NAME = "gb-map"


def map_recipe(which: str, image: Path) -> ps.Recipe:
    return seed.gb_recipe(which, image, *seed._nav(NAV_MAP, COLD), ps.tap("A", COLD))


class Run:
    """One game's session plus a numbered-shot helper (every frame is looked at by a human, so each is allow_same)."""

    def __init__(self, core, image, img: Path, out: Path, which: str):
        self.which, self.img = which, img
        (out / which).mkdir(parents=True, exist_ok=True)
        self.s = gb_shots.Session(core, image, img, out / which, f"b534_{which}_")
        self.n = 0
        self.log: list[tuple[str, str]] = []

    def shot(self, tag: str, caption: str) -> None:
        self.n += 1
        name = f"{self.n:02d}_{tag}"
        self.s.shot(name, caption, settle=30, allow_same=True)
        self.log.append((name, caption))

    def map_state(self) -> None:
        res = ps.start_from(self.s, "gb-map", f"{self.which}-map-view", map_recipe(self.which, self.img),
                            what=f"{self.which.capitalize()} map view at the boot position (B534 build)")
        print(f"  [state] gb-map/{self.which}-map-view: {'loaded' if res.loaded else 'made (' + res.reason + ')'}")

    def save_here(self, set_name: str, name: str, what: str, recipe_text: str) -> None:
        """Keep the screen the session is on now as a state (a recipe from the map-view state: load it, then keys)."""
        import datetime
        path = ps.state_path(set_name, name)
        ps.atomic_write(path, bytes(self.s.core.save_raw_state()))
        ps.write_map_row(set_name, {"name": name, "what it shows": what, "kind": "own-rom",
                                    "fits": ps.fingerprint("own-rom", self.img), "recipe": recipe_text.replace("|", "/"),
                                    "mGBA": ps.mgba_version(), "made": datetime.date.today().isoformat()})
        print(f"  [state] {set_name}/{name}: made")


def run_game(core, image, img: Path, out: Path, which: str) -> Run:
    g = which.capitalize()
    r = Run(core, image, img, out, which)
    s = r.s
    print(f"== B534 {g}: map screen owes ==")
    # ---- edge stop: RIGHT x9 reaches the east edge of the boot map, the 10th must not move anything
    r.map_state()
    r.shot("map_boot", f"{g}: the map view at the boot position")
    d, n = ("RIGHT", 9) if which in ("red", "yellow") else ("UP", 6)   # Gold/Crystal boot in New Bark Town: east is Route 27, north is no map
    s.press_n(d, n, settle=SET)
    r.shot("edge_reached", f"{g}: {d} x{n}, the cursor at the map's edge")
    s.tap(d, settle=SET)
    r.shot("edge_stop", f"{g}: one more {d} at an edge with no connection: the frame must equal the one before")
    # ---- zoom: SEL jump, L zoom out, move, SEL zoomed, START zoomed
    s.tap("SEL", settle=BIG)
    r.shot("zoom_sel_home", f"{g}: SEL at 1:1 jumps the cursor back to the player's block")
    s.tap("L", settle=60)
    r.shot("zoom_out", f"{g}: L zooms out (1/2)")
    s.press_n("LEFT", 2, settle=SET)
    r.shot("zoom_moved", f"{g}: two LEFT steps while zoomed")
    s.tap("SEL", settle=BIG)
    r.shot("zoom_sel", f"{g}: SEL while zoomed jumps to the other block")
    if which == "yellow":   # the zoomed SEL jump lands on a person: START there acts on the marker, not the lists
        s.tap("START", settle=3000)
        r.shot("zoom_start_marker", f"{g}: START while zoomed ON a person marker (the marker action, not the lists)")
        s.press_n("DOWN", 2, settle=SET)
        r.shot("zoom_off_marker", f"{g}: two DOWN steps, the cursor off the marker")
    s.tap("START", settle=3000)
    r.shot("zoom_start", f"{g}: START while zoomed on an empty tile opens the see-through lists panel")
    # ---- warn: region view, places, pick, placing cursor, place
    r.map_state()   # reloads the kept map-view state: a clean 1:1 start for the region chain
    s.press_n("L", 2, settle=300)
    r.shot("warn_l3", f"{g}: L twice from 1:1, the 1/4 rung")
    s.tap("L", settle=900)
    r.shot("warn_town", f"{g}: L at 1/4: the TOWN MAP label (the rung before the region view)")
    s.tap("L", settle=25000)   # the region view's first paint scans the ROM (a cold Johto scan is ~22k frames)
    r.shot("warn_region", f"{g}: L once more opens the region (Town Map) view")
    r.save_here("gb-region", f"{which}-region-view", f"{g}: the region (Town Map) view, cursor on the player's town (B534)",
                f"gb-map/{which}-map-view, L x4 (B534)")
    s.tap("START", settle=300)
    r.shot("warn_places", f"{g}: START in the region view opens the places list")
    s.press_n("DOWN", DOWNS[which], settle=SET)
    s.tap("A", settle=12000)   # a landing loads the picked map from the ROM
    r.shot("warn_landing", f"{g}: A on a place lands the map view on it")
    s.tap("A", settle=3000)
    r.shot("warn_placing", f"{g}: A again starts the placing cursor")
    s.tap("A", settle=3000)
    r.shot("warn_ask1", f"{g}: A at the cursor asks to place (first dialog)")
    r.save_here("gb-map", f"{which}-warn-ask", f"{g}: the place ask / not-joined dialog, the first ask",
                f"gb-map/{which}-map-view, L x4, START, DOWN xN (3 Red/Yellow, 14 Gold/Crystal), A x3 (B534)")
    s.tap("B", settle=12000)   # the ask's answer starts a long ROM pass; under ~10k frames the dialog is still drawn
    r.shot("warn_no", f"{g}: B = no (back to the placing cursor or the map)")
    r.map_state()
    s.press_n("L", 3, settle=900)
    s.tap("L", settle=25000)
    s.tap("START", settle=900)
    s.press_n("DOWN", DOWNS[which], settle=SET)
    s.tap("A", settle=12000)
    s.tap("A", settle=3000)
    s.tap("A", settle=3000)
    s.tap("A", settle=12000)
    r.shot("warn_yes", f"{g}: A = yes on the not-joined ask (what the build does next)")
    return r


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--img-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", nargs="*", choices=GAMES, default=list(GAMES))
    a = ap.parse_args(argv)
    core, image = gb_shots.load_mgba()
    for which in a.only:
        img = a.img_dir / f"{which.capitalize()}.gba"
        if not img.is_file():
            sys.exit(f"missing image {img}")
        r = run_game(core, image, img, a.out, which)
        for name, cap in r.log:
            print(f"  {name}: {cap}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
