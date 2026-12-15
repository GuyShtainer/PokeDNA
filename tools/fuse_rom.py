#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""fuse_rom.py — append a Pokemon ROM onto a PokeDNA build so both live in one
cartridge image, and patch the locator record so the running code can find it.

WHY THIS EXISTS
---------------
On real hardware PokeDNA reads the player's game ROM as a *file* off the
flashcart's microSD. An emulated GBA has no flashcart and no microSD: mGBA
hands the program exactly one cartridge and nothing else. So under an emulator
the map viewer (and anything else that needs to read tilesets/maps out of the
commercial game) has no file to open and simply cannot work.

Fusing sidesteps that. The Pokemon ROM is appended to the end of the PokeDNA
image, and a small locator record inside PokeDNA is patched with where it
landed. The GBA maps the whole cartridge at 0x08000000, so at run time the
appended ROM is readable as plain memory at

    0x08000000 + offset

and "load a chunk of the game ROM" collapses from an SD/FatFs transaction into
a memcpy. Same code path works in mGBA and on hardware (on hardware the fused
image is just a bigger .gba), which is exactly what makes automated emulator
testing of ROM-reading features possible.

THE FILE (P451, docs/FUSE-DESIGN.md section 2; the C twin is source/fuse_core.c)

    [0, B)           the PokeDNA image, byte-exact except the locator record
    [B, O)           0xFF to a 256-byte boundary (O = the game offset)
    [O, O+16 MiB)    the game ROM, unchanged
    [O+16 MiB, +64)  the trailer: "PDNAFTR1", fmt, len, game code + revision, ROM size,
                     canonical CRC32 and sampled FNV of the game, CRC32 of [0,O) with
                     the record zeroed, tail pad length, total length, self-CRC
    [.., +16 KiB)    0xFF tail pad (keeps the flashcart kernel's tail patch off game data)

B524-D: the base may already carry a fused Game Boy payload set (fuse_gb.py --for-rom,
run FIRST): [0, O) then includes those payloads and their directory, so the base CRC
covers them, and the 20 MiB limit is checked on the total. fuse_gb.py refuses a file
this tool already fused.
The whole file must end below 20 MiB. The game is hashed CANONICALLY: every 4-aligned
word equal to 0x03007FFC or 0x03FFFFFC counts as 0x03007FF4 and word 0 counts as zero
(the Omega kernel rewrites those words when it loads the file).

THE LOCATOR RECORD (16 bytes, 4-byte aligned, defined by the C side)

    offset  size  field
    +0       8    magic  : ASCII "PDNAFUSE", no NUL terminator
    +8       4    offset : u32 little-endian, byte offset of the appended ROM
                           from the START of the fused file
    +12      4    size   : u32 little-endian, byte length of the appended ROM

In an unfused PokeDNA build both offset and size are 0, which is how the C side
knows there is no fused ROM and falls back to the SD path.

    python3 tools/fuse_rom.py <pokedna.gba> <pokemon.gba> [--yes]
    python3 tools/fuse_rom.py --check <fused.gba>

The file is written to the current folder as PokeDNA-<CODE>-r<rev>-<8hex>.gba, where <rev>
is the game's header revision and <8hex> the CRC32 of the PokeDNA part (so the name says
nothing about the game's own bytes). Never rename a fused file (do not use -o for a custom
name): the flashcart kernel's /PATCH cache keys on the name.

!!  LEGAL  !!
The output contains a verbatim copy of a commercial Nintendo/Game Freak game
ROM. It is for your own use ONLY. NEVER commit it, never attach it
to a GitHub release, never publish or share it, and keep it out of any repo
(add the fused filename to .gitignore). Distributing it would be straight
copyright infringement — unlike PokeDNA itself, which ships no game data.
"""

from __future__ import annotations

import argparse
import os
import struct
import sys
import zlib

MAGIC = b"PDNAFUSE"                 # 8 bytes, no NUL
RECORD_SIZE = 16                    # magic(8) + offset(4) + size(4)
ALIGN = 256                         # appended ROM starts on a 256-byte boundary
CART_WINDOW = 0x02000000            # 32 MiB — the GBA's cart address space
CART_BASE = 0x08000000

# ---- the fused-file format (mirror of source/fuse_core.h; the host test pins both) ----
TRAILER_MAGIC = b"PDNAFTR1"         # must differ from MAGIC
TRAILER_BYTES = 64
TAIL_PAD = 16384
FUSE_FMT = 1
FUSE_LIMIT = 0x01400000             # the whole file must end below 20 MiB
FUSE_GAME_BYTES = 0x01000000        # the cart and this script accept exactly 16 MiB
FUSE_MIN_GAME = 0x00020000          # the 16 FNV windows must not overlap
FNV_WINDOWS = 16
FNV_WIN_BYTES = 4096
FNV_INIT = 0x811C9DC5
FNV_PRIME = 0x01000193
IRQ_WORDS = (0x03007FFC, 0x03FFFFFC)
IRQ_CANON = 0x03007FF4

NOTICE = ("Use only a ROM you dumped from a cartridge you own. This file contains "
          "that game: do not share or upload it.")

# Gen-3 game codes at header offset 0xAC. 0xB2 == 0x96 is the GBA header's
# mandatory fixed byte.
GEN3_CODES = {b"BPEE": "Emerald", b"AXVE": "Ruby", b"AXPE": "Sapphire",
              b"BPRE": "FireRed", b"BPGE": "LeafGreen"}
HDR_FIXED_OFF = 0xB2
HDR_CODE_OFF = 0xAC


class FuseError(Exception):
    """Anything that should stop the tool with a clear message."""


# --------------------------------------------------------------------------
# record helpers
# --------------------------------------------------------------------------
def find_records(blob: bytes) -> list[int]:
    """Every offset at which MAGIC occurs (any alignment)."""
    hits, start = [], 0
    while True:
        i = blob.find(MAGIC, start)
        if i < 0:
            return hits
        hits.append(i)
        start = i + 1


def locate_record(blob: bytes, what: str) -> int:
    """Offset of THE one locator record; raises unless it occurs exactly once."""
    hits = find_records(blob)
    if not hits:
        raise FuseError(
            f"{what}: no {MAGIC.decode()} locator record found.\n"
            "  This build has no fuse record — the C side must define the\n"
            "  16-byte record (magic + u32 offset + u32 size) and it must not\n"
            "  be optimised away (mark it used/volatile, e.g. \n"
            "  __attribute__((used, section(\".rodata\"), aligned(4)))).")
    if len(hits) > 1:
        listing = ", ".join(f"0x{h:X}" for h in hits)
        raise FuseError(
            f"{what}: {len(hits)} {MAGIC.decode()} records found at {listing}.\n"
            "  Exactly one is required — fusing cannot know which to patch.\n"
            "  Usually the magic string got duplicated (a separate string\n"
            "  literal as well as the record). Build the magic into the record\n"
            "  only, e.g. as a char array initialiser, not a shared literal.")
    off = hits[0]
    if off % 4:
        raise FuseError(
            f"{what}: locator record at 0x{off:X} is not 4-byte aligned.\n"
            "  The C side declares it aligned(4); a misaligned hit means this\n"
            "  is not the real record (stray copy of the magic in data?).")
    return off


def read_record(blob: bytes, rec_off: int) -> tuple[int, int]:
    off = int.from_bytes(blob[rec_off + 8:rec_off + 12], "little")
    size = int.from_bytes(blob[rec_off + 12:rec_off + 16], "little")
    return off, size


def write_record(buf: bytearray, rec_off: int, off: int, size: int) -> None:
    buf[rec_off + 8:rec_off + 12] = off.to_bytes(4, "little")
    buf[rec_off + 12:rec_off + 16] = size.to_bytes(4, "little")


# --------------------------------------------------------------------------
# the canonical game hash, trailer, layout (mirror of source/fuse_core.c)
# --------------------------------------------------------------------------
def canonical_game(game: bytes) -> bytearray:
    """The game as the hash sees it: aligned IRQ words collapsed, word 0 zeroed."""
    out = bytearray(game)
    for word in IRQ_WORDS:
        pat = word.to_bytes(4, "little")
        i = out.find(pat)
        while i >= 0:
            if i % 4 == 0:
                out[i:i + 4] = IRQ_CANON.to_bytes(4, "little")
            i = out.find(pat, i + 1)
    out[0:4] = b"\x00\x00\x00\x00"
    return out


def win_anchor(size: int, w: int) -> int:
    a = (size * w) // FNV_WINDOWS
    if a + FNV_WIN_BYTES > size:
        a = size - FNV_WIN_BYTES
    return a & ~3


def sampled_fnv(canon: bytes) -> int:
    h = FNV_INIT
    for w in range(FNV_WINDOWS):
        a = win_anchor(len(canon), w)
        for b in canon[a:a + FNV_WIN_BYTES]:
            h = ((h ^ b) * FNV_PRIME) & 0xFFFFFFFF
    return h


def game_hashes(game: bytes) -> tuple[int, int]:
    """(canonical CRC32, canonical sampled FNV) of the game."""
    canon = canonical_game(game)
    return zlib.crc32(canon) & 0xFFFFFFFF, sampled_fnv(canon)


def pack_trailer(code: bytes, rev: int, rom_size: int, game_crc: int, game_fnv: int,
                 base_crc: int, total: int) -> bytes:
    t = bytearray(TRAILER_BYTES)
    t[0:8] = TRAILER_MAGIC
    struct.pack_into("<HH", t, 8, FUSE_FMT, TRAILER_BYTES)
    t[12:16] = code
    t[16] = rev
    struct.pack_into("<IIIIII", t, 20, rom_size, game_crc, game_fnv, base_crc,
                     TAIL_PAD, total)
    struct.pack_into("<I", t, 60, zlib.crc32(bytes(t[:60])) & 0xFFFFFFFF)
    return bytes(t)


def unpack_trailer(t: bytes) -> dict | None:
    """The trailer's fields, or None for a wrong magic/fmt/len/reserved byte/self-CRC."""
    if len(t) != TRAILER_BYTES or t[0:8] != TRAILER_MAGIC:
        return None
    if struct.unpack_from("<HH", t, 8) != (FUSE_FMT, TRAILER_BYTES):
        return None
    if zlib.crc32(t[:60]) & 0xFFFFFFFF != struct.unpack_from("<I", t, 60)[0]:
        return None
    if any(t[17:20]) or any(t[44:60]):
        return None
    rom_size, game_crc, game_fnv, base_crc, tail_pad, total = struct.unpack_from("<IIIIII", t, 20)
    return dict(code=bytes(t[12:16]), rev=t[16], rom_size=rom_size, game_crc=game_crc,
                game_fnv=game_fnv, base_crc=base_crc, tail_pad=tail_pad, total=total,
                name_crc=struct.unpack_from("<I", t, 60)[0])


def fused_name(code: bytes, rev: int, base_crc: int) -> str:
    """PokeDNA-<CODE>-r<rev>-<8hex of the BASE CRC>.gba: never a function of the game's hash."""
    text = code.decode("ascii", "replace")
    if len(code) != 4 or not all(c.isascii() and (c.isupper() or c.isdigit()) for c in text):
        raise FuseError(f"game code {code!r} is not four characters A-Z / 0-9, so it "
                        "cannot be used in a file name")
    return f"PokeDNA-{text}-r{rev}-{base_crc:08X}.gba"


def layout(base_len: int, game_len: int) -> tuple[int, int, int]:
    """(offset O, pad, total) or a FuseError when the file would not end below 20 MiB."""
    pad = (-base_len) % ALIGN
    off = base_len + pad
    total = off + game_len + TRAILER_BYTES + TAIL_PAD
    if total >= FUSE_LIMIT:
        raise FuseError(
            f"fused image would be {total:,} bytes ({total / 2**20:.2f} MiB) - it must "
            f"end below {FUSE_LIMIT / 2**20:.0f} MiB.\n"
            "  The Omega kernel's FPGA registers overlay the cartridge window above "
            "that.")
    return off, pad, total


def build_fused(base: bytes, game: bytes, force: bool = False,
                game_bytes: int = FUSE_GAME_BYTES) -> tuple[bytes, dict]:
    """The fused file for (base, game): a pure function of ([0,O) with the record zeroed,
    game). `game_bytes` exists for the host tests (a small synthetic game); the command
    line always requires 16 MiB. Returns (bytes, info)."""
    if len(game) != game_bytes or game_bytes < FUSE_MIN_GAME or game_bytes % 4:
        raise FuseError(f"the game ROM must be exactly {game_bytes:,} bytes "
                        f"(got {len(game):,})")
    if MAGIC in game:
        raise FuseError(
            f"the game ROM itself contains the bytes {MAGIC.decode()} at "
            f"0x{game.find(MAGIC):X}.\n"
            "  Fusing would create two locator records and the C side could "
            "not tell them apart.")
    if base[0xA0:0xA7] != b"PokeDNA":
        raise FuseError("Not a usable PokeDNA .gba. (the header title does not start with PokeDNA)")
    buf = bytearray(base)
    rec_off = locate_record(bytes(buf), "PokeDNA image")
    cur_off, cur_size = read_record(bytes(buf), rec_off)
    dropped = 0
    if cur_off or cur_size:
        if not force:
            raise FuseError(
                f"the PokeDNA image is ALREADY fused (record says offset "
                f"0x{cur_off:X}, size {cur_size:,}).\n"
                "  Fuse from the clean unfused PokeDNA build, or pass --force "
                "to truncate the old payload and re-append.")
        if cur_off > len(buf) or cur_off < rec_off + RECORD_SIZE or cur_off % ALIGN:
            raise FuseError(
                f"--force: recorded offset 0x{cur_off:X} is not a sane payload start "
                f"in a {len(buf):,}-byte file - record is corrupt.")
        dropped = len(buf) - cur_off
        del buf[cur_off:]
    write_record(buf, rec_off, 0, 0)                 # the base hash covers a zero record
    off, pad, total = layout(len(buf), len(game))
    buf.extend(b"\xff" * pad)
    base_crc = zlib.crc32(bytes(buf)) & 0xFFFFFFFF
    game_crc, game_fnv = game_hashes(game)
    code, rev = bytes(game[HDR_CODE_OFF:HDR_CODE_OFF + 4]), game[0xBC]
    if code not in GEN3_CODES:
        raise FuseError(f"game code {code!r} is not one of the five Gen-3 games "
                        f"({', '.join(c.decode() for c in GEN3_CODES)}); the cart refuses it too")
    trailer = pack_trailer(code, rev, len(game), game_crc, game_fnv, base_crc, total)
    t = unpack_trailer(trailer)
    name = fused_name(code, rev, base_crc)
    buf.extend(game)
    buf.extend(trailer)
    buf.extend(b"\xff" * TAIL_PAD)
    write_record(buf, rec_off, off, len(game))
    assert len(buf) == total
    return bytes(buf), dict(rec_off=rec_off, offset=off, pad=pad, total=total,
                            name=name, dropped=dropped, code=code, rev=rev, **{
                                k: t[k] for k in ("game_crc", "game_fnv", "base_crc",
                                                  "name_crc")})


def boot_verdict(blob: bytes, rec_off: int) -> str:
    """The verdict source/fuse_core.c fuse_validate() gives this image at boot (with the
    on-cart rom_open kind check approximated by 'a known Gen-3 code and header byte')."""
    off, size = read_record(blob, rec_off)
    if off == 0 and size == 0:
        return "NONE"
    end = off + size + TRAILER_BYTES + TAIL_PAD
    if (off % ALIGN or off < rec_off + RECORD_SIZE or size != FUSE_GAME_BYTES
            or end >= FUSE_LIMIT):
        return "BAD_RECORD"
    t = (unpack_trailer(blob[off + size:off + size + TRAILER_BYTES])
         if off + size + TRAILER_BYTES <= len(blob) else None)
    if t is None or t["rom_size"] != size or t["tail_pad"] != TAIL_PAD or t["total"] != end:
        return "BAD_TRAILER"
    game = blob[off:off + size]
    ok, _ = describe_gba_header(game)
    if game[HDR_CODE_OFF:HDR_CODE_OFF + 4] != t["code"] or game[0xBC] != t["rev"] or not ok:
        return "WRONG_HEADER"
    if sampled_fnv(canonical_game(game)) != t["game_fnv"]:
        return "BAD_HASH"
    return "OK"


# --------------------------------------------------------------------------
# sanity checks
# --------------------------------------------------------------------------
def describe_gba_header(blob: bytes) -> tuple[bool, str]:
    """(looks_like_gen3, human description) for a .gba image."""
    if len(blob) < 0xC0:
        return False, "shorter than a GBA header (192 bytes)"
    fixed = blob[HDR_FIXED_OFF]
    code = bytes(blob[HDR_CODE_OFF:HDR_CODE_OFF + 4])
    title = bytes(blob[0xA0:0xAC]).rstrip(b"\x00 ").decode("ascii", "replace")
    ok_fixed = fixed == 0x96
    game = GEN3_CODES.get(code)
    desc = (f"title={title!r} code={code.decode('ascii', 'replace')!r} "
            f"fixed[0xB2]=0x{fixed:02X}"
            + (f" -> Pokemon {game}" if game else ""))
    return (ok_fixed and game is not None), desc


# --------------------------------------------------------------------------
# fuse
# --------------------------------------------------------------------------
def confirm_notice(yes: bool) -> None:
    """The ROM notice, then an explicit yes (or --yes). Never proceeds on a closed stdin."""
    print(NOTICE, file=sys.stderr)
    if yes:
        return
    if not sys.stdin or not sys.stdin.isatty():
        raise FuseError("this needs your confirmation of the notice above: run it in a "
                        "terminal, or pass --yes")
    try:
        answer = input("Continue? [y/N] ")
    except EOFError:
        answer = ""
    if answer.strip().lower() not in ("y", "yes"):
        raise FuseError("not confirmed - nothing written")


def fuse(pokedna_path: str, pokemon_path: str, out_path: str | None,
         force: bool = False, yes: bool = False) -> int:
    for p in (pokedna_path, pokemon_path):
        if not os.path.isfile(p):
            raise FuseError(f"input not found: {p}")
    with open(pokedna_path, "rb") as fh:
        base = fh.read()
    with open(pokemon_path, "rb") as fh:
        game = fh.read()
    if not game:
        raise FuseError(f"{pokemon_path} is empty")

    print(f"PokeDNA : {pokedna_path} ({len(base):,} bytes, {len(base)/2**20:.2f} MiB)")
    print(f"Pokemon : {pokemon_path} ({len(game):,} bytes, {len(game)/2**20:.2f} MiB)")
    confirm_notice(yes)

    out, info = build_fused(base, game, force=force)
    if info["dropped"]:
        print(f"  --force: truncated the old payload at 0x{info['offset']:X} "
              f"({info['dropped']:,} bytes dropped)")
    if out_path is None:
        out_path = info["name"]
    elif os.path.basename(out_path) != info["name"]:
        print(f"  NOTE: the loader caches by file name; the suggested name is {info['name']}",
              file=sys.stderr)
    for src in (pokedna_path, pokemon_path):
        if os.path.abspath(out_path) == os.path.abspath(src):
            raise FuseError("the output would overwrite an input file")

    tmp = out_path + ".tmp"
    with open(tmp, "wb") as fh:
        fh.write(out)
    os.replace(tmp, out_path)

    # -------------------------------------------------- verify by re-reading
    with open(out_path, "rb") as fh:
        check = fh.read()
    problems = check_blob(check)
    if check != out:
        problems.append("the file on disk differs from what was built")
    if problems:
        raise FuseError("VERIFY FAILED on the written file:\n  - " + "\n  - ".join(problems))

    print(f"  appended ROM: {describe_gba_header(game)[1]}")
    print()
    print(f"FUSED -> {out_path}")
    print(f"  total size   : {info['total']:,} bytes ({info['total']/2**20:.2f} MiB)")
    print(f"  padding      : {info['pad']} bytes of 0xFF, then a {TRAILER_BYTES}-byte "
          f"trailer and {TAIL_PAD:,} bytes of 0xFF")
    print(f"  ROM offset   : 0x{info['offset']:08X} ({info['offset']:,})")
    print(f"  ROM size     : 0x{len(game):08X} ({len(game):,})")
    print(f"  cart address : 0x{CART_BASE + info['offset']:08X} .. "
          f"0x{CART_BASE + info['total'] - 1:08X}")
    print(f"  file name    : {info['name']}")
    print("  VERIFY: OK - record, trailer, hashes and appended bytes match")
    print(NOTICE, file=sys.stderr)
    return 0


# --------------------------------------------------------------------------
# check
# --------------------------------------------------------------------------
def check_blob(blob: bytes) -> list[str]:
    """Every problem with a fused image (empty = fully consistent): the boot check's
    verdict, plus the full canonical CRC32, the base CRC, the tail pad and the length."""
    problems: list[str] = []
    hits = find_records(blob)
    if len(hits) != 1:
        return [f"{len(hits)} locator records found, expected exactly one"]
    rec_off = hits[0]
    verdict = boot_verdict(blob, rec_off)
    if verdict != "OK":
        return [f"boot check verdict {verdict}"]
    off, size = read_record(blob, rec_off)
    t = unpack_trailer(blob[off + size:off + size + TRAILER_BYTES])
    game = blob[off:off + size]
    crc, _ = game_hashes(game)
    if crc != t["game_crc"]:
        problems.append("the game's canonical CRC32 does not match the trailer")
    base = bytearray(blob[:off])
    write_record(base, rec_off, 0, 0)
    if zlib.crc32(bytes(base)) & 0xFFFFFFFF != t["base_crc"]:
        problems.append("the base's CRC32 does not match the trailer")
    tail = blob[off + size + TRAILER_BYTES:]
    if len(blob) < t["total"]:
        problems.append(f"file is {len(blob):,} bytes, the trailer says {t['total']:,}")
    elif tail[:TAIL_PAD] != b"\xff" * TAIL_PAD:
        problems.append("the tail pad is not all 0xFF")
    return problems


def check_only(path: str) -> int:
    if not os.path.isfile(path):
        raise FuseError(f"file not found: {path}")
    with open(path, "rb") as fh:
        blob = fh.read()
    print(f"{path} ({len(blob):,} bytes, {len(blob)/2**20:.2f} MiB)")
    rec_off = locate_record(blob, os.path.basename(path))
    off, size = read_record(blob, rec_off)
    print(f"  locator record at 0x{rec_off:X} (cart address 0x{CART_BASE + rec_off:08X})")
    if off == 0 and size == 0:
        print("  offset=0 size=0 -> NOT FUSED (clean PokeDNA build)")
        return 0
    print(f"  offset : 0x{off:08X} ({off:,})  -> cart 0x{CART_BASE + off:08X}")
    print(f"  size   : 0x{size:08X} ({size:,} bytes, {size/2**20:.2f} MiB)")
    verdict = boot_verdict(blob, rec_off)
    print(f"  boot check (as PokeDNA runs it): {verdict}")
    if verdict == "OK":
        t = unpack_trailer(blob[off + size:off + size + TRAILER_BYTES])
        ok, desc = describe_gba_header(blob[off:off + size])
        print(f"  payload: {desc}")
        print(f"  trailer: code {t['code'].decode('ascii', 'replace')} rev {t['rev']} "
              f"total {t['total']:,}, name {fused_name(t['code'], t['rev'], t['base_crc'])}")
    problems = check_blob(blob)
    if problems:
        raise FuseError("fused image is INCONSISTENT:\n  - " + "\n  - ".join(problems))
    print("  full check: game CRC32, base CRC32, tail pad and length all match the trailer")
    print("  image is CONSISTENT")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0],
        epilog=NOTICE + "\nNever rename a fused file (the loader caches by name).",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pokedna", nargs="?", help="the PokeDNA .gba build")
    ap.add_argument("pokemon", nargs="?", help="the Pokemon .gba to append")
    ap.add_argument("-o", "--output",
                    help="output path (tests/tools only; leave it off so the file gets its proper name)")
    ap.add_argument("--check", metavar="FUSED.GBA",
                    help="verify a fused image: record, trailer and every hash")
    ap.add_argument("--force", action="store_true",
                    help="re-fuse an already-fused image (drops the old payload)")
    ap.add_argument("--yes", action="store_true",
                    help="confirm the ROM notice without asking")
    a = ap.parse_args(argv)

    try:
        if a.check:
            if a.pokedna or a.pokemon or a.output:
                ap.error("--check takes no other arguments")
            return check_only(a.check)
        if not (a.pokedna and a.pokemon):
            ap.error("need <pokedna.gba> <pokemon.gba> "
                     "(or --check <fused.gba>)")
        return fuse(a.pokedna, a.pokemon, a.output, force=a.force, yes=a.yes)
    except FuseError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
