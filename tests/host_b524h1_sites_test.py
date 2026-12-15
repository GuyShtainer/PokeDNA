#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""B524-H1 sites pin for the cart build's fused-first Game Boy art reader.

Pins, by reading source/gb_art_source.c and source/gb_art_pick.c as text:
  1. no f_write / disk_write argument anywhere in gb_art_source.c derives from a fused_gb_* pointer
     (fused_gb.h: a fused pointer is a raw cart address, unmapped during an SD transfer);
  2. no gbf_* function (the fused leg) reaches the .loc writers or a file write;
  3. the fused leg exists (the pin is not vacuous) and is tried BEFORE any SD token in the dispatchers.

Then it proves the pin and the C host test are not vacuous: each mutant of the sources is applied to a
COPY in a temp dir and the check that owns it must go RED:
  M1 SD-first order           (C host test)
  M2 dropped miss fallback    (C host test)
  M3 dropped title check      (C host test)
  M4 fused LOC hit written to the .loc cache   (sites pin)
  M5 a fused pointer given to f_write          (sites pin)
  M6 SD tried before the fused pick in a dispatcher (sites pin)

    python3 tests/host_b524h1_sites_test.py
"""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE_REL = Path("source/gb_art_source.c")
PICK_REL = Path("source/gb_art_pick.c")
HOST_TEST_REL = Path("tests/host_b524h1_test.c")
LOC_WRITERS = ("gb_art_save_loc", "gb_icon_save_loc")
FILE_WRITES = ("f_write", "disk_write", "f_lseek")
SD_TOKENS = ("gb_art_open_and_identify", "gb_art_resolve_path", "f_open", "gb_art_locate")
DISPATCHERS = ("gb_art_have", "gb_art_fetch", "gb_art_fetch_icon")


def function_body(text: str, name: str) -> list[str]:
    """Every body of a top-level function `name` (the file has an SD and a delta half)."""
    bodies: list[str] = []
    for match in re.finditer(rf"^[^\n;{{}}]*\b{re.escape(name)}\s*\([^;{{]*\)\s*\{{", text, re.M):
        depth = 0
        for end in range(match.end() - 1, len(text)):
            depth += text[end] == "{"
            depth -= text[end] == "}"
            if depth == 0:
                bodies.append(text[match.start():end + 1])
                break
    return bodies


def check_sites(source: str) -> list[str]:
    """Return the list of violated pins (empty = all hold)."""
    problems: list[str] = []
    fused_fns = sorted(set(re.findall(r"\b(gbf_[a-z_]+)\s*\(", source)))
    for required in ("gbf_pick", "gbf_fetch", "gbf_fetch_icon"):
        if not function_body(source, required):
            problems.append(f"vacuous: {required} not found")
    for name in fused_fns:
        for body in function_body(source, name):
            for token in LOC_WRITERS + FILE_WRITES:
                if re.search(rf"\b{token}\s*\(", body):
                    problems.append(f"{name} calls {token}")
    for call in re.finditer(r"\b(f_write|disk_write)\s*\(([^;]*)\)\s*;", source):
        if re.search(r"fused_gb_|\bslice\b|\bfs\b|\bsl\b|->base|\bfslice\b", call.group(2)):
            problems.append(f"{call.group(1)} argument looks fused: {call.group(2).strip()[:60]}")
    for name in DISPATCHERS:
        for body in function_body(source, name):
            if "gbf_pick" not in body:
                continue
            first_pick = body.index("gbf_pick")
            for token in SD_TOKENS:
                at = body.find(token)
                if 0 <= at < first_pick:
                    problems.append(f"{name}: {token} precedes gbf_pick")
    return problems


def run_host_test(tree: Path) -> bool:
    """Compile and run the C host test inside `tree`; True = all OK."""
    exe = tree / "host_b524h1_exe"
    build = subprocess.run(
        ["cc", "-std=c11", "-Wall", "-Wextra", "-DFUSED_GB_TEST", "-I", "source", str(HOST_TEST_REL),
         str(PICK_REL), "source/fused_gb.c", "source/pdna_romver.c", "-o", str(exe)],
        cwd=tree, capture_output=True, text=True, check=False)
    if build.returncode != 0:
        print(build.stderr[-600:])
        return False
    return subprocess.run([str(exe)], cwd=tree, capture_output=True, check=False).returncode == 0


def mutate(path: Path, old: str, new: str) -> None:
    text = path.read_text()
    if text.count(old) < 1:
        raise SystemExit(f"mutant anchor missing in {path.name}: {old[:50]!r}")
    path.write_text(text.replace(old, new, 1))


def make_copy() -> Path:
    tree = Path(tempfile.mkdtemp(prefix="b524h1-mut-"))
    for rel in ("source", "tests"):
        shutil.copytree(ROOT / rel, tree / rel, ignore=shutil.ignore_patterns("*.o", "__pycache__"))
    return tree


def run_mutants() -> int:
    survived = 0
    host_mutants = {
        "M1 SD-first order": (PICK_REL,
            "  if (gbas_fused_pick(gen, want_hash, &s->slice)) { s->fused = 1; return true; }",
            "  if (sd) { s->sd = sd; s->sd_ctx = sd_ctx; return true; }\n"
            "  if (gbas_fused_pick(gen, want_hash, &s->slice)) { s->fused = 1; return true; }"),
        "M2 dropped miss fallback": (PICK_REL, "  if (!sd) return false;\n", "  return false;\n"),
        "M3 dropped title check": (PICK_REL,
            "  if (want_hash != 0 && gbas_title_hash(base + GBAS_TITLE_OFF) != want_hash) return false;\n", ""),
    }
    for label, (rel, old, new) in host_mutants.items():
        tree = make_copy()
        try:
            mutate(tree / rel, old, new)
            red = not run_host_test(tree)
        finally:
            shutil.rmtree(tree, ignore_errors=True)
        print(f"  {label}: {'RED' if red else 'SURVIVED'}")
        survived += 0 if red else 1
    site_mutants = {
        "M4 fused LOC written to .loc cache": ("uint8_t* out_w, uint8_t* out_h) {\n  RomGbSpriteLoc loc;",
            "uint8_t* out_w, uint8_t* out_h) {\n  RomGbSpriteLoc loc; gb_art_save_loc(gen, &loc);"),
        "M5 fused pointer to f_write": ("static bool gbf_pick(uint8_t gen, FusedGbSlice* sl) {",
            "static bool gbf_pick(uint8_t gen, FusedGbSlice* sl) { UINT bw; f_write(0, sl->base, 4, &bw);"),
    }
    for label, (old, new) in site_mutants.items():
        tree = make_copy()
        try:
            mutate(tree / SOURCE_REL, old, new)
            red = bool(check_sites((tree / SOURCE_REL).read_text()))
        finally:
            shutil.rmtree(tree, ignore_errors=True)
        print(f"  {label}: {'RED' if red else 'SURVIVED'}")
        survived += 0 if red else 1
    tree = make_copy()
    try:
        text = (tree / SOURCE_REL).read_text()
        bodies = function_body(text, "gb_art_fetch")
        pick_line = next(b for b in bodies if "gbf_pick" in b)
        swapped = pick_line.replace("{ FusedGbSlice fs; if (gbf_pick(gen, &fs))",
                                    "{ gb_art_open_and_identify(0,0,0,0,0); } { FusedGbSlice fs; if (gbf_pick(gen, &fs))", 1)
        if swapped == pick_line:
            raise SystemExit("M6 anchor missing")
        red = bool(check_sites(text.replace(pick_line, swapped, 1)))
    finally:
        shutil.rmtree(tree, ignore_errors=True)
    print(f"  M6 SD before the fused pick: {'RED' if red else 'SURVIVED'}")
    survived += 0 if red else 1
    return survived


def main() -> int:
    problems = check_sites((ROOT / SOURCE_REL).read_text())
    for problem in problems:
        print(f"FAIL: {problem}")
    if problems:
        return 1
    print("host_b524h1_sites: the fused leg never writes the SD and is tried first: OK")
    survived = run_mutants()
    if survived:
        print(f"FAIL: {survived} mutant(s) SURVIVED")
        return 1
    print("host_b524h1_sites_test: ALL OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
