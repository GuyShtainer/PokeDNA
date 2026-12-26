#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_gift_sites_test.py -- B577: the listed event and Colosseum/XD check stays inside its walls.

  S1  only source/gift_check.c includes source/gift_rows.inc (the rows are compiled once)
  S2  every row table is `static const` (cartridge, never RAM)
  S3  the exports are named only by gift_check.c/.h, gen3_legality2.c/.h and origin_pick.c; the checker's
      move rows (gen3_legality_hooks.c) may name pk2_gift_egg_move and no other
  S4  they are the only exports, and each returns bool or const char*
  S5  no .pk3 / .ck3 / .xk3 file is tracked
  S6  the number table, README and CHANGELOG say where the numbers come from and what a match means,
      and claim nothing more
  Each pin is also run on a broken copy of the tree and must go RED there.
"""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CODE = (".c", ".h", ".inc", ".py", ".sh")
EXPORTS = {"pk2_hook_gift": "bool", "pk2_gift_pick_line": "const char*", "pk2_gift_egg_move": "bool"}
ALSO = {"source/gen3_legality_hooks.c": {"pk2_gift_egg_move"}}
NAMERS = {"source/gift_check.c", "source/gift_check.h", "source/gen3_legality2.c", "source/gen3_legality2.h",
          "source/origin_pick.c"}


PCNY_CREDIT = ("The species, levels and special moves of the Pokemon Center New York gifts come from Serebii.net; "
               "their trainer ids, game and machine letters, and the event-egg moves, come from PKHeX "
               "(GPL-3.0-or-later). They were not checked against the original gifts.")

# S6 (docs/B577-lanes/ip-legal-answer.md): words that must be there, and claims that must not. Compared
# with runs of spaces and line breaks folded to one space, in any letter case.
NEEDED = {
    "source/gift_rows.inc": ("Kaphotics", "393742353e7f679f5be8838b30acfd362e05bf98", "Modified", "Serebii.net",
                              "Distribution3NY.cs", "EncounterGift3NY.cs", "EncountersWC3.cs"),
    "README.md": (
        "PokeDNA compares event and Colosseum/XD Pokémon with a list of its own. The list is not complete and not "
        "from Nintendo. A match means the data fits; it does not prove where a Pokémon came from, and a copy fits too.",
        "The numbers for event Pokémon and for Colosseum and XD Pokémon come from PKHeX (GPL-3.0-or-later). No "
        "PKHeX program code is included. They were not checked against the original gifts or games.",
        "event Pokémon as numbers with their trainer names, and Colosseum and XD Pokémon numbers",
        PCNY_CREDIT,
    ),
    "CHANGELOG.md": ("The legitimacy check now knows many event Pokémon and those from Colosseum and XD. It only "
                     "checks; it cannot make them.", PCNY_CREDIT),
}
BANNED = ("official event database", "clean room", "clean-room", "same as PKHeX", "detects fakes",
          "safe to trade or sell", "all numbers are our own")


def code_files(root: Path):
    for top in ("source", "lib", "tools"):
        for p in sorted((root / top).rglob("*")):
            if p.suffix in CODE and p.is_file():
                yield p.relative_to(root).as_posix(), p.read_text(errors="replace")


def no_comments(text: str) -> str:
    return re.sub(r"/\*.*?\*/|//[^\n]*", " ", text, flags=re.S)


def problems(root: Path, tracked: list[str]) -> list[str]:
    bad: list[str] = []
    for name, text in code_files(root):
        if re.search(r'#\s*include\s*["<][^">]*gift_rows\.inc', text) and name != "source/gift_check.c":
            bad.append(f"S1 {name} includes gift_rows.inc")
        if name not in NAMERS:
            for x in EXPORTS:
                if x not in ALSO.get(name, ()) and re.search(rf"\b{x}\b", text):
                    bad.append(f"S3 {name} names {x}")

    tables = 0
    for name in ("source/gift_rows.inc", "source/gift_check.c"):
        for line in no_comments((root / name).read_text()).splitlines():
            if re.match(r"\S.*\bk_\w+\s*(\[[^\]]*\])+\s*=", line):
                tables += 1
                if not line.startswith("static const "):
                    bad.append(f"S2 {name}: {line[:60]}")
    if tables < 6:
        bad.append(f"S2 only {tables} tables seen, the pin is blind")

    src = no_comments((root / "source" / "gift_check.c").read_text())
    found = {}
    for m in re.finditer(r"^(?!typedef|_Static|enum|struct|#)(?![^\n(]*\bstatic\b)([A-Za-z_][^\n(;={}]*?)\b(\w+)\([^;{}]*\)\s*\{", src, re.M):
        ret = m.group(1).replace("SMALL_FRAME", "").strip()
        found[m.group(2)] = re.sub(r"\s*\*", "*", ret)
    if found != EXPORTS:
        bad.append(f"S4 the exports are {found}")

    for name, needed in NEEDED.items():
        text = " ".join((root / name).read_text().split())
        bad += [f"S6 {name} lacks: {w[:40]}" for w in needed if w not in text]
        bad += [f"S6 {name} says: {w}" for w in BANNED if w.lower() in text.lower()]

    bad += [f"S5 {p} is tracked" for p in tracked if p.lower().endswith((".pk3", ".ck3", ".xk3"))]
    return bad


# (what, file, old, new): each must be refused by the pin named first.
MUT = [
    ("S1 a second includer", "source/gen3_gen.c", "#include", '#include "gift_rows.inc"\n#include'),
    ("S2 a table in RAM", "source/gift_rows.inc", "static const GiftEv k_gift_events", "GiftEv k_gift_events"),
    ("S3 a call from the viewer", "source/pdna_pk.c", "#include", "void x(void) { pk2_hook_gift(0, 0, 0, 0); }\n#include"),
    ("S4 a new export", "source/gift_check.c", "static bool gc_listed", "int gift_extra(void) { return 0; }\nstatic bool gc_listed"),
    ("S6 the holder's name gone", "source/gift_rows.inc", "Kaphotics", "somebody"),
    ("S6 the commit gone", "source/gift_rows.inc", "393742353e7f679f5be8838b30acfd362e05bf98", "0"),
    ("S6 the change mark gone", "source/gift_rows.inc", "Modified", "Kept"),
    ("S6 README without the list's limits", "README.md", "and a copy fits", "and nothing else fits"),
    ("S6 README without the source", "README.md", "No PKHeX", "Some PKHeX"),
    ("S6 README without what ships", "README.md", "trainer names, and Colosseum", "names, and Colosseum"),
    ("S6 CHANGELOG without check-only", "CHANGELOG.md", "it cannot make them", "it can make them"),
    ("S3 the checker names another export", "source/gen3_legality_hooks.c", "#include",
     "void x(void) { pk2_hook_gift(0, 0, 0, 0); }\n#include"),
    ("S6 README without the New York credit", "README.md", "come from Serebii.net", "come from a site"),
    ("S6 CHANGELOG without the New York credit", "CHANGELOG.md", "come from Serebii.net", "come from a site"),
    ("S6 the source site gone", "source/gift_rows.inc", "Serebii.net", "a site"),
    ("S6 a banned claim", "README.md", "## Known limitations", "## Known limitations\nPokeDNA detects fakes."),
    ("S4 a status code out", "source/gift_check.c", "const char* pk2_gift_pick_line", "int pk2_gift_pick_line"),
]


def main() -> int:
    tracked = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.splitlines()
    fails = 0

    def check(name: str, ok: bool, detail: object = "") -> None:
        nonlocal fails
        fails += not ok
        print(f"  {'ok  ' if ok else 'FAIL'} {name}" + ("" if ok else f"  [{detail}]"))

    now = problems(ROOT, tracked)
    check("the tree keeps S1-S6", not now, now)
    check("S5m a tracked .ck3 is refused", any(p.startswith("S5") for p in problems(ROOT, tracked + ["tests/a.CK3"])))
    for what, path, old, new in MUT:
        with tempfile.TemporaryDirectory(prefix="pdna_gift-") as d:
            for top in ("source", "lib", "tools"):
                shutil.copytree(ROOT / top, Path(d) / top, ignore=shutil.ignore_patterns("__pycache__"))
            for doc in ("README.md", "CHANGELOG.md"):
                shutil.copy(ROOT / doc, Path(d) / doc)
            p = Path(d) / path
            text = p.read_text(errors="replace")
            if old not in text:
                check(what + " -> RED", False, "the anchor is gone")
                continue
            p.write_text(text.replace(old, new, -1 if what.startswith("S6") else 1))
            got = problems(Path(d), tracked)
            check(what + " -> RED", any(g.startswith(what.split()[0]) for g in got), got)
    print(f"{fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
