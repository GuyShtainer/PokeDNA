#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b509_shots.py -- mGBA shots and saved states for the B509 People groups and the A2 panel (lane B509-R2A).

Every group boots a fused delta-artless image (tools/fuse_sav.py + fuse_rom.py for Gen 3, tools/fuse_gb.py for Gold,
Crystal, Red), drives the map view with START (the list panel), and writes 240x160 frames to <out>/<group>/ plus one
3x contact sheet per group.  New screens are saved as states in the library (tools/pdna_states.py).

    python3 tools/b509_shots.py --img-dir DIR --out DIR [--only GROUP ...]

Groups: berry (Emerald Berry Master's house, this map), tabs-em / tabs-fr (Pokemon, Dolls, Trees, Other tabs),
gold / crystal (A2 panel + DAILY row), red (People, Other, header, Viridian), once (ONCE / mon gift / key item),
whole (WHOLE GAME row dots), a2 (all four views).  Uses gb_shots.Session (Gen 3 keys: START nav, DOWN x16 = Map).
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import g3_shots  # noqa: E402
import pdna_states as ps  # noqa: E402
import gb_contact_sheet  # noqa: E402
import gb_claims  # noqa: E402
import dgb_shots  # noqa: E402

BIG, SET = gb_shots.BIG_SETTLE, gb_shots.SETTLE
OFF_GROUP, OFF_NUM, OFF_CX, OFF_CY = 9, 10, 68, 72     # s_mv offsets (tools/g3_shots.py run_maplists_panel)
NAV_MAP = 16                                           # source/pdna_layout.h PDNA_NAV_ITEMS, Gen 3
PANEL_FIRST = 2200                                     # frames the first panel open needs (ROM scan + progress line)


class Rig:
    """One booted session on one image, with the map-panel moves every group needs."""

    def __init__(self, core_mod, image_mod, image: Path, out: Path, prefix: str) -> None:
        self.image = image
        out.mkdir(parents=True, exist_ok=True)
        self.s = gb_shots.Session(core_mod, image_mod, image, out, prefix)
        self.out = out
        self.frames: list[tuple[Path, str]] = []

    # ---- boot --------------------------------------------------------------------------
    def boot_gen3_map(self) -> None:
        s = self.s
        s.run(300); s.tap("A", settle=300); s.run(200)
        s.tap("START", settle=BIG); s.press_n("DOWN", NAV_MAP, settle=SET)
        s.tap("A", settle=BIG); s.run(200); s.tap("A", settle=BIG); s.run(300)

    # ---- readings ----------------------------------------------------------------------
    def _mv(self, off: int, size: int) -> int:
        base = g3_shots.sym_addr(self.image, "s_mv")[0]
        mem = self.s.core.memory.u8
        return sum((mem[base + off + i] & 0xFF) << (8 * i) for i in range(size))

    def here(self) -> tuple:
        return (self._mv(OFF_GROUP, 1), self._mv(OFF_NUM, 1))

    def cell(self) -> tuple:
        return (self._mv(OFF_CX, 4), self._mv(OFF_CY, 4))

    def has(self, text: str) -> bool:
        return bool(gb_claims.find(self.s.screen.to_pil().convert("RGB"), text))

    # ---- shots -------------------------------------------------------------------------
    def shot(self, name: str, caption: str, **kw) -> Path:
        p = self.s.shot(name, caption, **kw)
        self.frames.append((p, caption))
        return p

    def sheet(self, title: str) -> Path:
        out = self.out / f"sheet-{title}.png"
        gb_contact_sheet.render_sheet(self.frames, out, scale=3, cols=3)
        return out

    # ---- panel moves -------------------------------------------------------------------
    def open_panel(self) -> None:
        self.s.tap("START", settle=2); self.s.run(PANEL_FIRST)

    def chooser_where(self, line: int = 4) -> None:
        """SELECT, DOWN to the Where line (4 on a Gen-3 chooser), A flips it, B applies."""
        s = self.s
        s.tap("SEL", settle=BIG); s.press_n("DOWN", line, settle=SET); s.tap("A", settle=20); s.tap("B", settle=60)
        s.run(300)

    def reopen(self) -> None:
        """Close the panel at the row (START stays), step the cursor off whatever stands there, reopen (START)."""
        s = self.s
        s.tap("START", settle=BIG); s.run(100)
        c0 = self.cell()
        for k in ("DOWN", "UP", "LEFT", "RIGHT"):
            s.tap(k, settle=SET); s.run(30)
            if self.cell() != c0 and self.has("START lists"):
                break
        else:
            raise RuntimeError("reopen: no free tile next to the row")
        s.tap("START", settle=2); s.run(300)

    def goto_map(self, want: tuple, max_pages: int = 80) -> None:
        """WHOLE GAME list open: page with R until the row's map is >= want, then walk back with UP to the first row of it."""
        s = self.s
        for _ in range(max_pages):
            s.run(120)
            if self.here() >= want:
                break
            s.tap("R", settle=2)
        s.run(120)
        for _ in range(40):
            if self.here() <= want:
                break
            s.tap("UP", settle=2); s.run(80)
        if self.here() != want:
            raise RuntimeError(f"goto_map: wanted {want}, landed on {self.here()}")


def save_state(rig: Rig, set_name: str, name: str, what: str, recipe_text: str) -> None:
    """Write the live core's state + first-frame PNG + MAP row (recipe = this tool's group, then the keys)."""
    s = rig.s
    s.run(2)
    path = ps.state_path(set_name, name)
    ps.atomic_write(path, bytes(s.core.save_raw_state()))
    ps.write_map_row(set_name, {
        "name": name, "what it shows": what, "kind": "own-rom",
        "fits": ps.fingerprint("own-rom", rig.image),
        "recipe": f"{rig.image.stem}.sav (fused {rig.image.name}, delta-artless): {recipe_text}".replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    img = s.screen.to_pil().convert("RGB")
    img.save(path.with_suffix(".png"))
    print(f"  [state] {set_name}/{name}")


def enter_this_map(rig: Rig, want: tuple) -> None:
    """From the open panel: WHOLE GAME, page to map `want`, close at its row (START), step off the person's tile,
    reopen (START), flip Where back to THIS MAP."""
    s = rig.s
    rig.chooser_where()                                # this map -> whole game
    rig.goto_map(want)
    rig.reopen()
    rig.chooser_where()                                # whole game -> this map


def run_berry(core_mod, image_mod, img_dir: Path, out: Path) -> Rig:
    """Emerald Berry Master's house (map 31.0), THIS MAP: both people, the wife's daily gift marked, the lock reset."""
    rig = Rig(core_mod, image_mod, img_dir / "Emerald.gba", out / "berry", "berry_")
    s = rig.s
    rig.boot_gen3_map()
    rig.open_panel()
    enter_this_map(rig, (31, 0))
    rig.shot("01_thismap", "Emerald Berry Master's house (31.0), THIS MAP 2 here: both people listed, cursor on the Berry Master")
    save_state(rig, "g3-twins", "emerald-berry-thismap", "Emerald Berry Master's house: People panel on THIS MAP, both people listed, cursor row 1",
               "tools/b509_shots.py berry: boot, Map view, START (panel), chooser Where=whole game, R pages to map 31.0, START, DOWN, START, chooser Where=this map")
    s.tap("DOWN", settle=2); s.run(60)
    rig.shot("02_wife", "the wife's row selected (detail: Daily gift, ready to give; A=mark given)")
    s.tap("A", settle=BIG)
    rig.shot("03_dialog_set", "A on the ready wife: the amber DAILY GIFT dialog (the wife is ready: 'Its gift shows as given.')")
    s.tap("A", settle=BIG); s.run(40)
    rig.shot("04_given", "after A: the wife's row says today; detail 'Daily gift: given today.' and A=give again")
    save_state(rig, "g3-twins", "emerald-berry-given", "Emerald Berry Master's house panel: wife's row 'today' (given today), A=give again",
               "tools/b509_shots.py berry: emerald-berry-thismap, DOWN, A (DAILY GIFT dialog), A")
    s.tap("A", settle=BIG)
    rig.shot("05_dialog_reset", "A on the given wife: the DAILY GIFT dialog again (the wife shows given: 'They give again today.')")
    s.tap("A", settle=BIG); s.run(40)
    rig.shot("06_reset", "after the reset: the wife's row is ready again, A=mark given")
    rig.sheet("berry")
    return rig


def run_tabs(core_mod, image_mod, img_dir: Path, out: Path, game: str) -> Rig:
    """Whole-game People panel: the Pokemon, Trees+rocks, Dolls and Other tabs (5 Other rows for Guy to judge)."""
    rig = Rig(core_mod, image_mod, img_dir / f"{game}.gba", out / f"tabs-{game.lower()}", f"{game.lower()}_")
    s = rig.s
    g = game.lower()
    rig.boot_gen3_map()
    rig.open_panel()
    rig.shot("01_first_open", f"{game}: the first panel open (People, THIS MAP at the start tile)")
    rig.chooser_where()
    rig.shot("02_whole_people", f"{game}: Where=whole game right after the chooser, People tab (do rows carry a dot and a state word?)", allow_same=True)
    names = ("pokemon", "trees", "dolls", "other")
    for i, nm in enumerate(names):
        s.tap("RIGHT", settle=BIG); s.run(100)
        raw = rig.shot(f"{3 + 2 * i:02d}_{nm}_raw", f"{game}: tab {i + 5}/8 {nm}, whole game, straight after RIGHT (ink lost?)")
        rig.reopen()
        again = rig.shot(f"{4 + 2 * i:02d}_{nm}", f"{game}: the same tab after START close and START reopen", allow_same=True)
        # B509-F1 (F1): since mlp_follow re-sets the ink, the raw frame IS the reopened frame; a difference is the old defect
        same = raw.read_bytes() == again.read_bytes()
        print(f"  [F1] {game} {nm}: raw frame {'==' if same else '!='} reopened frame")
        if not same:
            rig.s.any_claim_failed = True
        if nm in ("pokemon", "other"):
            save_state(rig, "g3-twins", f"{g}-tab-{nm}", f"{game} map panel, whole game, {nm} tab (reopened: inked)",
                       f"tools/b509_shots.py tabs-{g}: boot, Map view, START (panel), chooser Where=whole game, RIGHT x{i + 1}, START, step off the tile, START")
    s.tap("DOWN", settle=2); s.run(60)
    rig.shot("11_other_row2", f"{game}: Other tab, cursor on row 2 (detail lines)", allow_same=True)
    rig.sheet(f"tabs-{g}")
    return rig


COLD = dgb_shots.GB_ART_COLD_SETTLE


def gb_chooser_where(rig: Rig) -> None:
    s = rig.s
    s.tap("SEL", settle=BIG); s.press_n("DOWN", 4, settle=SET); s.tap("A", settle=20); s.tap("B", settle=60); s.run(300)


def run_gb(core_mod, image_mod, img_dir: Path, out: Path, game: str) -> Rig:
    """Gen-1/2 map view -> START: the A2 panel as the Game Boy core draws it (People, this map, then whole game, tabs)."""
    g = game.lower()
    img = img_dir / f"{game}.gba"
    rig = Rig(core_mod, image_mod, img, out / f"gb-{g}", f"{g}_")
    s = rig.s
    dgb_shots.boot_to_gb_session(s, img, which=g)
    s.tap("START", settle=BIG); s.press_n("DOWN", NAV_MAP, settle=SET); s.tap("A", settle=COLD)
    s.tap("A", settle=COLD)
    rig.shot("01_view", f"{game}: map view at the boot position")
    s.tap("START", settle=COLD)
    rig.shot("02_panel", f"{game}: START: the panel, People, THIS MAP (dots, state words, amber cursor row, legend)")
    save_state(rig, "gb-map", f"{g}-a2-panel-people", f"{game} A2 map panel: People, this map, coloured rows with state words",
               "tools/b509_shots.py gold|crystal|red: boot_to_gb_session, START, DOWN x16 (Map), A, A (view), START")
    gb_chooser_where(rig)
    rig.shot("03_whole", f"{game}: chooser Where=whole game, People tab")
    for i in range(1, 5):
        s.tap("RIGHT", settle=BIG); s.run(100)
        rig.shot(f"{3 + i:02d}_right{i}", f"{game}: RIGHT x{i} from People", allow_same=True)
    rig.sheet(f"gb-{g}")
    return rig


def run_once(core_mod, image_mod, img_dir: Path, out: Path, game: str = "Emerald", targets=None) -> Rig:
    """One-time gift rows on THIS MAP: ONCE (amber CAUTION), a Pokemon gift (red CAUTION + REALLY?), a refused key item / HM."""
    rig = Rig(core_mod, image_mod, img_dir / f"{game}.gba", out / f"once-{game.lower()}", f"{game.lower()}_")
    s = rig.s
    rig.boot_gen3_map()
    rig.open_panel()
    for want, idx, tag, taps, cap in targets:
        enter_this_map(rig, want)
        if idx < 0:                                     # scan mode: one frame per row, no key
            for r in range(-idx):
                rig.shot(f"{tag}_r{r:02d}", f"{game} {want[0]}.{want[1]} row {r}", allow_same=True)
                s.tap("DOWN", settle=SET); s.run(40)
            continue
        s.press_n("DOWN", idx, settle=SET); s.run(60)
        rig.shot(f"{tag}_a_row", f"{game} {want[0]}.{want[1]} row {idx}: {cap} (selected, detail line)", allow_same=True)
        for n, k in enumerate(taps):
            s.tap(k, settle=BIG); s.run(60)
            rig.shot(f"{tag}_b{n}", f"{game} {want[0]}.{want[1]} row {idx}: after {k}", allow_same=True)
        s.tap("B", settle=BIG); s.run(60)
        rig.shot(f"{tag}_c_cancel", f"{game} {want[0]}.{want[1]} after B (nothing written)", allow_same=True)
    rig.sheet(f"once-{game.lower()}")
    return rig


EMERALD_SCAN = [((0, 2), -12, "m", [], ""), ((17, 1), -3, "r104", [], ""), ((32, 1), -3, "r119", [], "")]
EMERALD_ONCE = [((0, 2), 11, "01_once", ["A"], "ONCE gift row, 'given', A=give again (amber CAUTION expected)"),
                ((17, 1), 2, "02_story", ["A"], "story-gift row, 'no switch' (refusal expected)"),
                ((32, 1), 2, "03_mon", ["A", "A"], "one-time gift row (Castform?) (CAUTION, then REALLY?)")]

# ---- B513-R: the `names` group -- People panels for the games lane N did not shoot -------------------------------
# One case = one image in --img-dir (Gen 2 cases are fused from a surgery-warped save), one panel, one full-screen People page.
NAMES_CASES = {
    "crystal-merchant": dict(img="Crystal-merchant.gba", gb=True, what="Crystal Goldenrod Underground (3,53): the 'Merchant' override"),
    "crystal-gate": dict(img="Crystal-gate.gba", gb=True, what="Crystal Route 35 National Park gate (10,15): 'Gate officer' override"),
    "yellow-boot": dict(img="Yellow.gba", gb=True, pre=("DOWN", "DOWN", "DOWN"), what="Yellow at the save's own position: plain Yellow roles"),
    "ruby-berry": dict(img="Ruby.gba", gb=False, want=(31, 0), what="Ruby Berry Master's house 31.0: Berry Master / Berry wife"),
    "ruby-boot": dict(img="Ruby.gba", gb=False, want=None, what="Ruby at the save's own position (RS table)"),
    "firered-boot": dict(img="FireRed.gba", gb=False, want=None, what="FireRed at the save's own position"),
    "leafgreen-boot": dict(img="LeafGreen.gba", gb=False, want=None, what="LeafGreen at the save's own position"),
}


def run_names(core_mod, image_mod, img_dir: Path, out: Path, case: str) -> Rig:
    c = NAMES_CASES[case]
    img = img_dir / c["img"]
    rig = Rig(core_mod, image_mod, img, out / case, case + "_")
    s = rig.s
    if c["gb"]:
        g = "crystal" if case.startswith("crystal") else "yellow"
        dgb_shots.boot_to_gb_session(s, img, which=g)
        s.tap("START", settle=BIG); s.press_n("DOWN", NAV_MAP, settle=SET); s.tap("A", settle=COLD)
        s.tap("A", settle=COLD); s.run(3000)
        for k in c.get("pre", ()):                     # step the cursor off a tile that has something on it (START there shows the tile)
            s.tap(k, settle=SET); s.run(30)
        s.tap("START", settle=2); s.run(PANEL_FIRST)
        keys = "boot_to_gb_session, START, DOWN x16 (Map), A, A (view), run 3000, " + "".join(k + ", " for k in c.get("pre", ())) + "START (panel)"
    else:
        rig.boot_gen3_map()
        rig.open_panel()
        keys = "boot_gen3_map, START (panel)"
        if c.get("want"):
            enter_this_map(rig, c["want"])
            keys += f", chooser Where=whole game, R pages to map {c['want'][0]}.{c['want'][1]}, START, step off, START, Where=this map"
    rig.shot("01_panel", f"{case}: {c['what']}: People panel, THIS MAP", allow_same=True)
    save_state(rig, "map-names", f"{case}-panel", f"{c['what']}: People panel, this map", f"tools/b509_shots.py names {case}: {keys}")
    for i in range(3):
        s.tap("DOWN", settle=SET); s.run(40)
        rig.shot(f"02_row{i + 1}", f"{case}: cursor on row {i + 2}", allow_same=True)
    s.tap("SEL", settle=BIG); s.tap("A", settle=20); s.tap("B", settle=60); s.run(2500)
    s.press_n("DOWN", 3, settle=SET); s.tap("A", settle=BIG); s.run(2500)
    rig.shot("03_list", f"{case}: full-screen People list page", allow_same=True)
    rig.sheet(f"names-{case}")
    return rig


GROUPS = {"scan-emerald": lambda c, i, d, o: run_once(c, i, d, o, "Emerald", EMERALD_SCAN),
          "once-emerald": lambda c, i, d, o: run_once(c, i, d, o, "Emerald", EMERALD_ONCE),
          "gold": lambda c, i, d, o: run_gb(c, i, d, o, "Gold"),
          "crystal": lambda c, i, d, o: run_gb(c, i, d, o, "Crystal"),
          "red": lambda c, i, d, o: run_gb(c, i, d, o, "Red"),
          "berry": run_berry,
          **{f"names-{k}": (lambda c, i, d, o, k=k: run_names(c, i, d, o, k)) for k in NAMES_CASES},
          "tabs-emerald": lambda c, i, d, o: run_tabs(c, i, d, o, "Emerald"),
          "tabs-firered": lambda c, i, d, o: run_tabs(c, i, d, o, "FireRed")}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--img-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[])
    a = ap.parse_args(argv)
    core_mod, image_mod = gb_shots.load_mgba()
    a.out.mkdir(parents=True, exist_ok=True)
    for name in (a.only or list(GROUPS)):
        print(f"== {name} ==")
        GROUPS[name](core_mod, image_mod, a.img_dir, a.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
