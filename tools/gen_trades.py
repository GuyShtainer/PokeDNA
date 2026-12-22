#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate source/ingame_trades.c, the in-game trade table (numbers only), from the retail dumps.

    python3 tools/gen_trades.py                 # reads <roms>/<Game>.gba, writes source/ingame_trades.c
    python3 tools/gen_trades.py --check         # find and print, write nothing

WHAT IS READ
  The five games each carry one table of 60-byte trade rows (gen-3 "InGameTrade").  Only the
  numbers that identify the Pokemon you receive are kept; no name or text of any kind:

      @12 u16 species   @14 six IVs (ROM order: HP, Atk, Def, Spe, SpA, SpD)
      @24 u32 OT id (trainer id low 16 bits, secret id high 16 bits)   @36 u32 personality (PID)
      shape only (not stored): @0..10 nickname ends in 0xFF, @20 ability 0/1, @43..53 OT name ends
      in 0xFF, @54 OT gender 0/1, @56 requested species 1..411, @58..59 zero.

HOW IT IS FOUND
  By shape, never by address: every 4-aligned offset is tested as a row; a hit is a maximal run
  of two or more consecutive valid rows.  A ROM must give exactly ONE hit and exactly the row
  count its game code is known to have (Emerald 4, Ruby/Sapphire 3, FireRed/LeafGreen 9).
  Anything else is an error and nothing is written: an unknown build must never produce a table
  that looks complete but is not (a missing row would turn a real traded Pokemon into a
  "cannot be matched" one). Before that, a dump whose SHA-1 is not the retail one
  (tools/retail_roms.py) is refused.

ALL OR NOTHING
  The table has no game column (equal rows of two games are stored once), so a table built from
  only some of the five ROMs would answer "no such trade" for the missing games.  If any ROM is
  missing the output holds zero rows and pk_trades_have_data() is false.

Output source/ingame_trades.c is git-ignored (generate-locally policy). The API is the committed
source/ingame_trades.h.
"""
import pdna_paths  # noqa: E402
import retail_roms  # noqa: E402
import argparse
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "source", "ingame_trades.c")
ROW = 60
MAX_SPECIES = 411                       # Chimecho; matches gen_statics.py / gen_encounters.py
ROM_SIZE = 16 * 1024 * 1024

# game name -> (header game code @0xAC, expected row count)
GAMES = [
    ("Sapphire", "AXPE", 3),
    ("Ruby", "AXVE", 3),
    ("Emerald", "BPEE", 4),
    ("FireRed", "BPRE", 9),
    ("LeafGreen", "BPGE", 9),
]


class TradeError(Exception):
    pass


def text_ok(b):
    """1..10 characters then 0xFF, then zero padding (a gen-3 string field of 11 or 12 bytes)."""
    if 0xFF not in b:
        return False
    end = b.index(0xFF)
    return end >= 1 and not any(b[end + 1:])


def row_ok(r):
    species = struct.unpack_from("<H", r, 12)[0]
    wanted = struct.unpack_from("<H", r, 56)[0]
    checks = (
        1 <= species <= MAX_SPECIES,
        1 <= wanted <= MAX_SPECIES,
        max(r[14:20]) <= 31,
        r[20] <= 1,
        r[54] <= 1,
        r[58] == 0 and r[59] == 0,
        text_ok(r[0:11]),
        text_ok(r[43:54]),
    )
    return all(checks)


def find_runs(d):
    """Maximal runs (offset, rows) of two or more consecutive valid rows, 4-aligned."""
    runs = []
    pos = 0
    limit = len(d) - ROW
    while pos <= limit:
        n = 0
        while pos + (n + 1) * ROW <= len(d) and row_ok(d[pos + n * ROW:pos + (n + 1) * ROW]):
            n += 1
        if n >= 2:
            runs.append((pos, n))
            pos += n * ROW
        else:
            pos += 4
    return runs


def read_rows(path, code, want):
    with open(path, "rb") as f:
        d = f.read()
    if len(d) != ROM_SIZE or d[0xB2] != 0x96:
        raise TradeError("%s: not a 16 MiB retail image" % path)
    got = d[0xAC:0xB0].decode("ascii", "replace")
    if got != code:
        raise TradeError("%s: game code %s, expected %s" % (path, got, code))
    runs = find_runs(d)
    if len(runs) != 1 or runs[0][1] != want:
        raise TradeError("%s: %d shape hit(s) %s; need exactly one of %d rows"
                         % (path, len(runs), [(hex(a), n) for a, n in runs], want))
    off = runs[0][0]
    rows = []
    for i in range(want):
        r = d[off + i * ROW:off + (i + 1) * ROW]
        pid = struct.unpack_from("<I", r, 36)[0]
        otid = struct.unpack_from("<I", r, 24)[0]
        species = struct.unpack_from("<H", r, 12)[0]
        rows.append((pid, otid, species, tuple(r[14:20])))
    return off, rows


def collect(roms):
    """All five ROMs -> (sorted distinct rows, per-game log); [] when any ROM is missing."""
    rows, log = set(), []
    for name, code, want in GAMES:
        path = os.path.join(roms, name + ".gba")
        if not os.path.exists(path):
            log.append("%-10s MISSING -> empty table (all or nothing)" % name)
            return [], log
        off, got = read_rows(path, code, want)
        log.append("%-10s run at %06X, %d rows" % (name, off, len(got)))
        rows.update(got)
    by_pid = {}
    for r in rows:
        if r[0] in by_pid:
            raise TradeError("two different rows share PID %08X" % r[0])
        by_pid[r[0]] = r
    return sorted(rows), log


def emit(rows, out_path):
    with open(out_path, "w") as c:
        c.write("/* GENERATED by tools/gen_trades.py - do not edit.\n"
                " * In-game trade rows (PID, OT id, species, IVs) read from the user's own cartridge\n"
                " * dumps; %d distinct rows, numbers only. See source/ingame_trades.h. */\n" % len(rows))
        c.write("#define PK_TRADES_IMPL\n#include \"ingame_trades.h\"\n\n")
        if rows:
            c.write("static const PkTradeRow s_trades[%d] = {\n" % len(rows))
            for pid, otid, species, iv in rows:
                c.write("  {0x%08Xu, 0x%08Xu, %d, {%s}},\n"
                        % (pid, otid, species, ",".join(str(v) for v in iv)))
            c.write("};\n#define NTRADES %d\n\n" % len(rows))
        else:
            c.write("#define NTRADES 0\n\n")
        c.write("bool pk_trades_have_data(void){ return NTRADES > 0; }\n\n"
                "int pk_trades_count(void){ return NTRADES; }\n\n"
                "const PkTradeRow* pk_trade_by_pid(uint32_t pid){\n")
        if rows:
            c.write("  for (int i = 0; i < NTRADES; i++) if (s_trades[i].pid == pid) return &s_trades[i];\n")
        else:
            c.write("  (void)pid;\n")
        c.write("  return 0;\n}\n\n"
                "const PkTradeRow* pk_trade_at(int i){\n")
        if rows:
            c.write("  return (i >= 0 && i < NTRADES) ? &s_trades[i] : 0;\n}\n")
        else:
            c.write("  (void)i;\n  return 0;\n}\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--roms", default=str(pdna_paths.roms_dir()), help="directory holding <Game>.gba")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--check", action="store_true", help="find and print only; write nothing")
    args = ap.parse_args()
    bad = retail_roms.wrong_dumps(args.roms)
    if bad:
        for line in bad:
            print("gen_trades: " + line + " -> refusing to write", file=sys.stderr)
        return 1
    try:
        rows, log = collect(args.roms)
    except TradeError as e:
        print("gen_trades: " + str(e), file=sys.stderr)
        return 1
    for line in log:
        print("  " + line)
    print("  %d distinct row(s)" % len(rows))
    if not args.check:
        emit(rows, args.out)
        print("  wrote " + args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
