#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""make_r1_fixture.py -- rebuild the image tools/dgb_shots.py --r1-xfer needs (BACKLOG #237).

run_r1_xfer() (the KEEP AS IS / MAKE LEGAL choice, BACKLOG #104 R1) needs ONE bespoke image: the
artless delta vehicle fused with (1) an ordinary Gen-3 .sav (boot picker row 0), (2) an 80-byte
raw Gen-3 box record, a CHARIZARD (species 6) at LEVEL 20 (pk_evo_min_level(6) == 36), fused
with fuse_sav.py --clip, and (3) one Game Boy ROM + save (Gold) via fuse_gb.py.

The old recipe had no generator: extract_gen3_record.c's plain mode only picks the first corpus
slot that has a held item and < 4 moves, which is never a Charizard. This tool builds the seed
from a real corpus record instead of hand-building 80 encrypted bytes:

  1. copy the corpus Gen-3 save into the work dir (the corpus is never opened read-write);
  2. build tools/extract_gen3_record.c and run it with --item 0: it dumps the first real,
     checksummed Gen 1-251 box record it finds (the donor);
  3. a small helper (C source embedded below, built against the same source/ files) loads the
     donor with gen3_edit_load, then em_set_species(6), em_set_level(20), the four Charmeleon-
     era moves, no held item, nickname CHARIZARD, ability slot 0, and gen3_edit_commit;
     it re-decodes the result and fails unless species == 6, level == 20 and the checksum holds.
     Every other field (PID, OT id/name, IVs, EVs, met data) is the donor's own, unchanged.

STATUS (lane p470-endfix-b, 2026-12-02): dgb_shots.py --r1-xfer is now a BANK-DROP chain (BACKLOG #246 retired the
PASTE HERE route): it plants this seed as /PokeDNA/bank/box02.box slot 0 in a --vsd image, carries it from the Bank onto a
Gold box and reaches KEEP AS IS / MAKE LEGAL through gb_bank_down_g3. It needs only the seed (`--seed-only`, `--level 40`
builds the sweep's L40 mutant seed); the fused image (Gold + Emerald row) is the vehicle.

THE FUSE COMMANDS (fuse_sav.py first, then fuse_gb.py: fuse_gb appends its directory last):

    python3 tools/fuse_sav.py <pokedna-delta-artless.gba> <work>/Emerald.sav \
        --clip <work>/r1_seed80.bin -o <work>/r1-sav.gba
    python3 tools/fuse_gb.py  <work>/r1-sav.gba <roms>/gb/Gold.gbc <roms>/gb/Gold.sav \
        -o <out>/r1-xfer.gba

(This script runs exactly those two commands.) The result embeds personal save data: never commit
or publish it. Only this recipe is committed, never the image or the seed.

Usage:
    python3 -I tools/make_r1_fixture.py --vehicle pokedna-delta-artless.gba \
        --emerald-sav ROMS/Emerald.sav --gold-rom ROMS/gb/Gold.gbc --gold-sav ROMS/gb/Gold.sav \
        --work /tmp/r1-work --out /tmp/r1-xfer.gba
Prints the SHA-256 of the seed and of the image, so a rebuild can be compared.
"""
from __future__ import annotations

import argparse
import hashlib
import shutil
import subprocess
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
SOURCE = TOOLS.parent / "source"
CORE_SOURCES = ["gen3_mon.c", "gen3_save.c", "gen3_box.c", "gen3_clip.c", "gen3_edit.c",
                "gen3_daycare.c", "data_tables.c"]

CHARIZARD = 6
LEVEL = 20
# Scratch, Growl, Ember, Smokescreen: a plausible Charmeleon-era set (Gen-3 move ids).
MOVES = (10, 45, 52, 108)

HELPER_C = r"""
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gen3_mon.h"
#include "gen3_edit.h"
#include "data_tables.h"

/* helper in80.bin out80.bin species level move0 move1 move2 move3 */
int main(int argc, char** argv) {
  if (argc != 9) { fprintf(stderr, "usage: helper in out species level m0 m1 m2 m3\n"); return 2; }
  uint8_t rec[80];
  FILE* f = fopen(argv[1], "rb");
  if (!f || fread(rec, 1, 80, f) != 80) { fprintf(stderr, "cannot read 80 bytes from %s\n", argv[1]); return 1; }
  fclose(f);
  uint16_t species = (uint16_t)strtol(argv[3], NULL, 10);
  uint8_t level = (uint8_t)strtol(argv[4], NULL, 10);
  EditMon e;
  gen3_edit_load(rec, false, &e);
  em_set_species(&e, species);
  em_set_level(&e, level);
  for (int i = 0; i < 4; i++) em_set_move(&e, i, (uint16_t)strtol(argv[5 + i], NULL, 10));
  em_set_item(&e, 0);
  em_set_nickname(&e, "CHARIZARD");
  em_set_ability(&e, 0);
  gen3_edit_commit(&e, rec);
  PkMon m;
  if (!pk_decode_mon(rec, false, &m) || m.isBadEgg || m.isEgg || m.species != species) {
    fprintf(stderr, "re-decode failed (species %u, badEgg %d)\n", (unsigned)m.species, (int)m.isBadEgg);
    return 1;
  }
  uint8_t got = pk_level_from_exp(pk_species_growth(species), m.experience);
  if (got != level) { fprintf(stderr, "level check failed: exp %lu -> L%u, wanted L%u\n",
                              (unsigned long)m.experience, (unsigned)got, (unsigned)level); return 1; }
  f = fopen(argv[2], "wb");
  if (!f || fwrite(rec, 1, 80, f) != 80) { fprintf(stderr, "cannot write %s\n", argv[2]); return 1; }
  fclose(f);
  fprintf(stderr, "seed: species %u level %u exp %lu held item %u\n", (unsigned)m.species, (unsigned)got,
          (unsigned long)m.experience, (unsigned)m.heldItem);
  return 0;
}
"""


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(cmd: list[str]) -> None:
    print("+ " + " ".join(cmd))
    subprocess.run(cmd, check=True)


def cc(out: Path, main_c: Path) -> None:
    run(["cc", "-std=c11", "-O2", "-I", str(SOURCE), str(main_c)]
        + [str(SOURCE / name) for name in CORE_SOURCES] + ["-o", str(out)])


def build_seed(work: Path, emerald_sav: Path, level: int = LEVEL) -> Path:
    save_copy = work / "Emerald.sav"
    shutil.copyfile(emerald_sav, save_copy)
    extract = work / "extract_gen3_record"
    cc(extract, TOOLS / "extract_gen3_record.c")
    helper_c = work / "r1_seed_helper.c"
    helper_c.write_text(HELPER_C)
    helper = work / "r1_seed_helper"
    cc(helper, helper_c)
    donor = work / "donor80.bin"
    run([str(extract), str(save_copy), str(donor), "--item", "0"])
    seed = work / "r1_seed80.bin"
    run([str(helper), str(donor), str(seed), str(CHARIZARD), str(level)] + [str(m) for m in MOVES])
    if seed.stat().st_size != 80:
        sys.exit(f"{seed}: expected exactly 80 bytes")
    return seed


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--vehicle", type=Path, help="pokedna-delta-artless.gba (UNFUSED); not needed with --seed-only")
    ap.add_argument("--emerald-sav", type=Path, required=True, help="any ordinary Gen-3 .sav (copied, never opened rw)")
    ap.add_argument("--gold-rom", type=Path)
    ap.add_argument("--gold-sav", type=Path)
    ap.add_argument("--work", type=Path, required=True, help="scratch dir (created)")
    ap.add_argument("--out", type=Path, help="the fused r1-xfer.gba to write")
    ap.add_argument("--level", type=int, default=LEVEL, help="seed level (default 20; 40 is the sweep's L40 mutant)")
    ap.add_argument("--seed-only", action="store_true", help="write only <work>/r1_seed80.bin (the Bank-drop chain plants it)")
    a = ap.parse_args(argv)
    need = [a.emerald_sav] if a.seed_only else [a.vehicle, a.emerald_sav, a.gold_rom, a.gold_sav]
    for p in need:
        if p is None or not p.is_file():
            sys.exit(f"{p}: not a file")
    if not a.seed_only and a.out is None:
        sys.exit("--out is required unless --seed-only")
    a.work.mkdir(parents=True, exist_ok=True)
    seed = build_seed(a.work, a.emerald_sav, a.level)
    if a.seed_only:
        print(f"seed  sha256 {sha256(seed)}  ({seed})")
        return 0
    mid = a.work / "r1-sav.gba"
    run([sys.executable, "-I", str(TOOLS / "fuse_sav.py"), str(a.vehicle), str(a.work / "Emerald.sav"),
         "--clip", str(seed), "-o", str(mid)])
    run([sys.executable, "-I", str(TOOLS / "fuse_gb.py"), str(mid), str(a.gold_rom), str(a.gold_sav),
         "-o", str(a.out)])
    print(f"seed  sha256 {sha256(seed)}  ({seed})")
    print(f"image sha256 {sha256(a.out)}  ({a.out})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
