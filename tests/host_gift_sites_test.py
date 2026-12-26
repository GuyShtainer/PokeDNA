#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_gift_sites_test.py -- B577: the listed event and Colosseum/XD check stays inside its walls.

  S1  only source/gift_check.c includes source/gift_rows.inc (the rows are compiled once)
  S2  every row table is `static const` (cartridge, never RAM)
  S3  the two exports are named only by gift_check.c/.h, gen3_legality2.c/.h and origin_pick.c
  S4  they are the only exports, and each returns bool or const char*
  S5  no .pk3 / .ck3 / .xk3 file is tracked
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
EXPORTS = {"pk2_hook_gift": "bool", "pk2_gift_pick_line": "const char*"}
NAMERS = {"source/gift_check.c", "source/gift_check.h", "source/gen3_legality2.c", "source/gen3_legality2.h",
          "source/origin_pick.c"}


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
                if re.search(rf"\b{x}\b", text):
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

    bad += [f"S5 {p} is tracked" for p in tracked if p.lower().endswith((".pk3", ".ck3", ".xk3"))]
    return bad


# (what, file, old, new): each must be refused by the pin named first.
MUT = [
    ("S1 a second includer", "source/gen3_gen.c", "#include", '#include "gift_rows.inc"\n#include'),
    ("S2 a table in RAM", "source/gift_rows.inc", "static const GiftEv k_gift_events", "GiftEv k_gift_events"),
    ("S3 a call from the viewer", "source/pdna_pk.c", "#include", "void x(void) { pk2_hook_gift(0, 0, 0, 0); }\n#include"),
    ("S4 a new export", "source/gift_check.c", "static bool gc_listed", "int gift_extra(void) { return 0; }\nstatic bool gc_listed"),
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
    check("the tree keeps S1-S5", not now, now)
    check("S5m a tracked .ck3 is refused", any(p.startswith("S5") for p in problems(ROOT, tracked + ["tests/a.CK3"])))
    for what, path, old, new in MUT:
        with tempfile.TemporaryDirectory(prefix="pdna_gift-") as d:
            for top in ("source", "lib", "tools"):
                shutil.copytree(ROOT / top, Path(d) / top, ignore=shutil.ignore_patterns("__pycache__"))
            p = Path(d) / path
            text = p.read_text(errors="replace")
            if old not in text:
                check(what + " -> RED", False, "the anchor is gone")
                continue
            p.write_text(text.replace(old, new, 1))
            got = problems(Path(d), tracked)
            check(what + " -> RED", any(g.startswith(what.split()[0]) for g in got), got)
    print(f"{fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
