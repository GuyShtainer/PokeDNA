#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""pdna_states_seed.py -- fill <MAIN>/states/ with the screens the P472 lanes test (docs/kb/save-state-library.md).

Own-ROM states (gb-*, g3-twins) are made on single-ROM fused images built from the artless delta vehicle
(`make delta-artless NOPLANT=1`) plus the corpus saves; they fit one image sha1 and are remade by running this
script again after a rebuild.  Retail states (retail/) boot the real ROM through gb_roundtrip's GbDriver and are
keyed by the ROM's sha1.

    python3 -I tools/pdna_states_seed.py --img-dir DIR [--only SET[/NAME] ...] [--list] [--force]

--img-dir holds Gold.gba Crystal.gba Red.gba Yellow.gba (tools/fuse_gb.py <vehicle> ROM.gb[c] SAV -o ...) and
Emerald.gba (fuse_sav.py then fuse_rom.py).  Each state also gets a first-frame PNG beside it (<name>.png)."""
from __future__ import annotations

import pdna_paths  # noqa: E402
import argparse
import functools
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pdna_states as ps  # noqa: E402

CORPUS = pdna_paths.roms_dir()
COLD = 22500          # frames a cold ROM scan needs (dgb_shots.GB_ART_COLD_SETTLE)
BIG = 40              # gb_shots.BIG_SETTLE
SET = 12              # gb_shots.SETTLE
NAV_MAP, NAV_BAG, NAV_FLAGS, NAV_DAYCARE = 16, 7, 8, 2   # source/pdna_layout.h PDNA_NAV_ITEMS, GB mounts
G3_DEX = 6
G3_MAP = 16
GB_ROMS = {"gold": CORPUS / "gb" / "Gold.gbc", "crystal": CORPUS / "gb" / "Crystal.gbc",
           "red": CORPUS / "gb" / "Red.gb", "yellow": CORPUS / "gb" / "Yellow.gb"}
GB_SAVES = {k: CORPUS / "gb" / f"{k.capitalize()}.sav" for k in GB_ROMS}


def _gb_boot(session, image: Path, which: str) -> None:
    import dgb_shots
    dgb_shots.boot_to_gb_session(session, image, which=which)


def _g3_boot(session) -> None:
    """Gen-3 fused image: the 'Items waiting unreadable' notice, A, then the box grid."""
    session.run(300)
    session.tap("A", settle=300)
    session.run(200)


def gb_recipe(which: str, image: Path, *steps: ps.Step) -> ps.Recipe:
    return ps.Recipe(save=f"{which.capitalize()}.sav (fused {image.name})", steps=steps,
                     fn=functools.partial(_gb_boot, image=image, which=which),
                     text="boot_to_gb_session, then " + ", ".join(ps.Recipe("", steps).describe().split(": ", 1)[1:]))


def g3_recipe(image: Path, *steps: ps.Step) -> ps.Recipe:
    return ps.Recipe(save=f"Emerald.sav+Emerald.gba (fused {image.name})", steps=steps, fn=_g3_boot,
                     text="run 300, A (boot notice), run 200, then " + ps.Recipe("", steps).describe().split(": ", 1)[1])


def _nav(index: int, a_settle: int) -> "tuple[ps.Step, ...]":
    return (ps.tap("START", BIG), ps.press("DOWN", index, SET), ps.tap("A", a_settle))


def gb_bag_state(which: str, image: Path) -> "tuple[str, str, ps.Recipe]":
    """(state name, what, recipe) of the bag screen -- shared with dgb_shots.run_u4_bag's --from-states path."""
    label = "pack, ITEMS pocket" if which in ("gold", "crystal") else "bag, ITEMS list"
    return (f"{which}-bag-items", f"{which.capitalize()} {label}, cursor on row 1",
            gb_recipe(which, image, *_nav(NAV_BAG, COLD)))


def own_rom_states(img_dir: Path) -> "list[tuple[str, str, str, str, ps.Recipe]]":
    """(set, name, what, image file, recipe) for every own-ROM state."""
    out: list[tuple[str, str, str, str, ps.Recipe]] = []

    def add(set_name: str, name: str, what: str, image: str, recipe: ps.Recipe) -> None:
        out.append((set_name, name, what, image, recipe))

    def gb(which: str) -> Path:
        return img_dir / f"{which.capitalize()}.gba"

    for which in ("gold", "crystal", "red"):                       # gb-map: the map view at the boot position
        add("gb-map", f"{which}-map-view",
            f"{which.capitalize()} map screen (view) at the boot position: player block, legend, D-PAD PAN L/R ZOOM",
            gb(which).name, gb_recipe(which, gb(which), *_nav(NAV_MAP, COLD), ps.tap("A", COLD)))
    menu = (*_nav(NAV_MAP, COLD), ps.tap("A", COLD), ps.tap("START", COLD))
    add("gb-map", "gold-maplists-menu", "Gold Gen-2 map lists menu: Items / Hidden items / Trainers / People with counts",
        gb("gold").name, gb_recipe("gold", gb("gold"), *menu))
    for name, down, label in (("items", 0, "Items"), ("trainers", 2, "Trainers"), ("people", 3, "People")):
        add("gb-map", f"gold-maplists-{name}", f"Gold Gen-2 map lists: the {label} list open, cursor on row 1",
            gb("gold").name,
            gb_recipe("gold", gb("gold"), *menu, *((ps.press("DOWN", down, SET),) if down else ()), ps.tap("A", BIG * 4)))

    for which in ("gold", "red"):
        name, what, recipe = gb_bag_state(which, gb(which))
        add("gb-bag", name, what, gb(which).name, recipe)
    add("gb-bag", "gold-daycare-open", "Gold Day-Care screen entered from BOX13 (first box with a free slot)",
        gb("gold").name, gb_recipe("gold", gb("gold"), ps.press("R", 12, 300), *_nav(NAV_DAYCARE, BIG * 2)))

    for which in ("gold", "red"):
        add("gb-flags", f"{which}-flags-counters", f"{which.capitalize()} Flags & counters, COUNTERS tab, Money row selected",
            gb(which).name, gb_recipe(which, gb(which), *_nav(NAV_FLAGS, BIG * 2)))
        add("gb-flags", f"{which}-flags-tab", f"{which.capitalize()} Flags & counters, FLAGS tab, every section folded",
            gb(which).name, gb_recipe(which, gb(which), *_nav(NAV_FLAGS, BIG * 2), ps.tap("R", BIG)))

    for which, leg_down in (("red", 1), ("gold", 2)):
        add("gb-box", f"{which}-box-cellmenu", f"{which.capitalize()} box grid, A on slot 0: the mon cell menu (VIEW/EDIT first)",
            gb(which).name, gb_recipe(which, gb(which), ps.tap("A", BIG)))
        add("gb-box", f"{which}-box-legality", f"{which.capitalize()} box slot 0 LEGALITY screen",
            gb(which).name,
            gb_recipe(which, gb(which), ps.tap("A", BIG), ps.press("DOWN", leg_down, SET), ps.tap("A", BIG * 4)))

    em = img_dir / "Emerald.gba"
    g3 = (("g3-twins", "emerald-dex", "Emerald Pokedex (Gen-3 twin of the GB dex shots), first frame", (ps.run(200), *_nav(G3_DEX, BIG), ps.run(200))),
          ("g3-twins", "emerald-bag", "Emerald bag screen, first pocket (nav item Bag opens a Bag/Decor chooser; A picks Bag)",
           (*_nav(NAV_BAG, BIG), ps.tap("A", BIG), ps.run(200))),
          ("g3-twins", "emerald-map-view", "Emerald map view (Map -> info page -> A) at the start tile",
           (*_nav(G3_MAP, BIG), ps.run(200), ps.tap("A", BIG), ps.run(300))),
          ("g3-twins", "emerald-flags-counters", "Emerald Flags & counters, COUNTERS tab", (*_nav(NAV_FLAGS, BIG), ps.run(100))),
          ("g3-twins", "emerald-flags-tab", "Emerald Flags & counters, FLAGS tab, sections folded",
           (*_nav(NAV_FLAGS, BIG), ps.tap("R", BIG), ps.run(100))),
          ("g3-twins", "emerald-box-legality", "Emerald box slot 0: LEGALITY screen (mon menu row 3)",
           (ps.tap("A", BIG), ps.run(100), ps.press("DOWN", 2, SET), ps.tap("A", BIG), ps.run(200))))
    for set_name, name, what, steps in g3:
        add(set_name, name, what, em.name, g3_recipe(em, *steps))
    if (img_dir / "EmeraldB577.gba").exists():
        out.extend(b577_states(img_dir))
    return out


def b577_states(img_dir: Path) -> "list[tuple[str, str, str, str, ps.Recipe]]":
    """B577: the legality screen of listed Pokemon and one hatched one in box 1, and one pick. The image is its own: the save is a
    test copy of Emerald.sav (host_gift_check_test --emit, then tools/b577_save.py), fused as EmeraldB577.gba."""
    img = img_dir / "EmeraldB577.gba"

    def rec(*steps: ps.Step) -> ps.Recipe:
        return ps.Recipe(save=f"b577 test copy of Emerald.sav (fused {img.name} with Emerald.gba)", steps=steps, fn=_g3_boot,
                         text="run 300, A (boot notice), run 200, then " + ps.Recipe("", steps).describe().split(": ", 1)[1])

    def legality(slot: int) -> "tuple[ps.Step, ...]":
        walk = ((ps.press("DOWN", slot // 6, SET),) if slot >= 6 else ()) + \
               ((ps.press("RIGHT", slot % 6, SET),) if slot % 6 else ())
        return (*walk, ps.tap("A", BIG), ps.run(100), ps.press("DOWN", 2, SET), ps.tap("A", BIG), ps.run(200))

    rows = (("b577-jirachi-legal", "B577: WISHMKR Jirachi, LEGAL, the event named", legality(0)),
            ("b577-tanabata-norng", "B577: Japanese event Jirachi with one IV off, CANNOT TELL, RNG does not fit", legality(1)),
            ("b577-xd-legal", "B577: XD shadow Teddiursa, LEGAL, the trainer row", legality(2)),
            ("b577-umbreon-unchecked", "B577: Colosseum Umbreon, CANNOT TELL, RNG not checked", legality(3)),
            ("b577-tanabata-pick", "B577: the Japanese event Jirachi after picking Official event",
             (*legality(1), ps.tap("A", BIG), ps.tap("A", BIG), ps.run(100))),
            ("b577-pcny-legal", "B577: a Pokemon Center New York Absol with Spite, LEGAL", legality(5)),
            ("b577-egg-move", "B577: hatched Exeggcute with Wish, CANNOT TELL, known from event eggs", legality(6)),
            ("b577-renamed-nick", "B577: a WISHMKR Jirachi renamed, CANNOT TELL, nickname not explained", legality(7)),
            ("b577-disc-gift", "B577: a GameCube gift Pikachu, LEGAL, trainer name not checked", legality(8)),
            ("b577-disc-event-pick", "B577: that gift with an unexplained Fly, after picking Official event",
             (*legality(9), ps.tap("A", BIG), ps.tap("A", BIG), ps.run(100))))
    return [("g3-twins", name, what, img.name, rec(*steps)) for name, what, steps in rows]


# ---- retail ---------------------------------------------------------------------------------

class RetailSession:
    """The slice of the Session interface pdna_states needs, over gb_roundtrip's GbDriver."""

    def __init__(self, rom: Path, sav: Path, rtc) -> None:
        import gb_roundtrip
        self.gb = gb_roundtrip.GbDriver(rom, sav, vendor=None, log=None, rtc=rtc)
        self.core = self.gb._core
        self.rom_path = rom

    def run(self, n: int) -> None:
        self.gb.step(n)

    def tap(self, *names: str, settle: int) -> None:
        self.gb.tap("+".join(names))
        self.gb.step(settle)

    def press_n(self, name: str, n: int, settle: int) -> None:
        for _ in range(n):
            self.tap(name, settle=settle)


def _continue_into_overworld(session: RetailSession) -> None:
    """The gb_roundtrip._drive path: mash START to the main menu, A on CONTINUE, mash A until the continue
    info is gone, 180 frames of overworld."""
    import gb_roundtrip as rt
    gb, rep = session.gb, rt.Report()
    out = Path(".")
    rows, _ = rt.boot_to_main_menu(gb, rep, out, log=lambda *a, **k: None)
    rows = gb.settle()
    if not rt.has(rows, "CONTINUE"):
        raise RuntimeError("retail boot: the main menu offers no CONTINUE")
    gb.tap("A")
    gb.wait_for(lambda r: rt.has(r, "PLAYER") or rt.has(r, "BADGES"), timeout_frames=900, what="the continue screen")
    gb.settle()
    _, left = gb.mash("A", lambda r: not rt.has(r, "BADGES"), tries=10, gap=40, what="the game to start")
    if not left:
        raise RuntimeError("retail boot: the continue screen never went away")
    gb.step(180)
    # Gold's save has no valid RTC: the game walks "Please reset the time" -> set-clock -> "Is this OK?" ->
    # "The clock has been reset". Answer with A until that is over so the state is the overworld.
    for _ in range(14):
        text = "\n".join(gb.screen_rows()).lower()
        if not any(k in text for k in ("reset the", "clock", "set with", "confirm", "is this ok")):
            break
        gb.tap("A")
        gb.step(60)
    gb.step(180)


RETAIL_RTC = None     # filled in main(): a fixed datetime keeps Gold/Crystal screens reproducible


def retail_states() -> "list[tuple[str, str, str, Path, Path, ps.Recipe]]":
    out = []
    for which in ("gold", "crystal", "red", "yellow"):
        rec = ps.Recipe(save=f"{GB_SAVES[which].name}", fn=_continue_into_overworld,
                        text="gb_roundtrip boot: START to main menu, A on CONTINUE, A until in the overworld, run 180, A through Gold's set-clock prompts, run 180")
        out.append(("retail", which, f"{which.capitalize()} retail ROM after a real Continue, standing where the save left off",
                    GB_ROMS[which], GB_SAVES[which], rec))
    return out


def save_preview(path: Path, pil_image) -> None:
    tmp = path.with_name(path.name + ".tmp")
    pil_image.convert("RGB").save(tmp, format="PNG")
    tmp.replace(path)


def wanted(only: "list[str]", set_name: str, name: str) -> bool:
    return not only or any(o == set_name or o == f"{set_name}/{name}" for o in only)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--img-dir", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[], metavar="SET[/NAME]")
    ap.add_argument("--list", action="store_true", help="print the plan and exit")
    ap.add_argument("--force", action="store_true", help="remake even when the stored state fits")
    a = ap.parse_args(argv)

    own = own_rom_states(a.img_dir)
    retail = retail_states()
    if a.list:
        for s_, n_, what, image, _ in own:
            print(f"{s_}/{n_}\town-rom\t{image}\t{what}")
        for s_, n_, what, rom, _sav, _ in retail:
            print(f"{s_}/{n_}\tretail\t{rom.name}\t{what}")
        return 0

    import gb_shots
    core_mod, image_mod = gb_shots.load_mgba()
    ver = ps.mgba_version()
    ps.states_root().mkdir(parents=True, exist_ok=True)
    root = ps.states_root()
    for set_name, name, what, image, recipe in own:
        if not wanted(a.only, set_name, name):
            continue
        t0 = time.time()
        if a.force:
            ps.state_path(set_name, name).unlink(missing_ok=True)
        img = a.img_dir / image
        s = gb_shots.Session(core_mod, image_mod, img, root / "_unused", f"{name}_")
        res = ps.get_or_make(s, set_name, name, recipe, what=what, kind="own-rom", mgba_ver=ver)
        s.run(2)
        save_preview(ps.state_dir(set_name) / f"{name}.png", s.screen.to_pil())
        print(f"{set_name}/{name}: {'loaded' if res.loaded else 'made (' + res.reason + ')'} "
              f"{res.path.stat().st_size} B {time.time() - t0:.1f}s")
    rtc = None   # gb_roundtrip's default (host clock): a pinned clock sends Gold to its 'reset the time' menu
    for set_name, name, what, rom, sav, recipe in retail:
        if not wanted(a.only, set_name, name):
            continue
        t0 = time.time()
        if a.force:
            ps.state_path(set_name, name).unlink(missing_ok=True)
        s = RetailSession(rom, sav, rtc)
        res = ps.get_or_make(s, set_name, name, recipe, what=what, kind="retail", rom=rom, mgba_ver=ver)
        s.run(2)
        save_preview(ps.state_dir(set_name) / f"{name}.png", _retail_frame(s))
        print(f"{set_name}/{name}: {'loaded' if res.loaded else 'made (' + res.reason + ')'} "
              f"{res.path.stat().st_size} B {time.time() - t0:.1f}s")
    return 0


def _retail_frame(session: RetailSession):
    """A PIL image of the GbDriver's current frame (its own rgb_array(), cropped like screenshot())."""
    from PIL import Image
    return Image.fromarray(session.gb.rgb_array())


if __name__ == "__main__":
    sys.exit(main())
