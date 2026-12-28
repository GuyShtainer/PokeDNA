#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""fuse_gb.py — append N Game Boy / Game Boy Color payloads (ROMs and/or battery
saves) onto a PokeDNA build, with ONE directory block describing all of them.

WHY THIS EXISTS
---------------
fuse_rom.py fuses exactly one Gen-3 ROM; fuse_sav.py fuses exactly one Gen-3 (or
one Gen-1/2) save. BACKLOG #62 wants a "delta" build for Guy's iPhone (Delta
emulator) that carries a WHOLE Game Boy corpus at once — Red.gb + Red.sav,
Gold.gbc + Gold.sav, Crystal.gbc + Crystal.sav — so the GB half of PokeDNA (box
art, menu icons, CREATE's ROM-derived stats/moveset, the GB save picker) has
real data to read under an emulator that has no flashcart and no SD card. One
fixed-shape record per payload would mean a new tool (or a pile of optional
flags) every time the corpus grows; a small typed directory does not.

THE DIRECTORY (found via the SAME locator-record convention as fuse_rom.py /
fuse_sav.py — a unique magic string, declared `const volatile` on the C side so
it survives --gc-sections and cannot be constant-folded away)

    g_pdna_gbd (source/fused_gb.h/.c): magic "PDNAGBD1" + u32 offset + u32 size,
    exactly the same 16-byte shape as PdnaFuseRec/PdnaSavRec. `offset`/`size`
    point at the DIRECTORY BLOCK below (not at any one payload) — the app reads
    the block once at the recorded offset/size and finds every payload inside.

    directory block layout (all fields little-endian, 4-byte aligned). BACKLOG #98
    bumped this to format v2 (52-byte entries, a new `pair` field) -- see below.

        offset  size  field
        +0       8    magic  : ASCII "PDNAGBD2" (the DIRECTORY BLOCK's own magic --
                                deliberately DIFFERENT from the locator record's own
                                "PDNAGBD1" above: this is the entry-format version
                                signal, so a v1 image is never misread through v2
                                field offsets)
        +8       4    count  : number of entries
        +12    52*N   entries[count], each:
                          +0   4   type   : 1=ROM_GEN1  2=ROM_GEN2  3=SAV  4=LOC
                          +4  32   name   : ASCII, NUL-padded (e.g. "Red.gb")
                          +36  4   offset : u32, byte offset from the START of
                                            the fused FILE (not from the
                                            directory) — same convention as
                                            PdnaFuseRec/PdnaSavRec so the app's
                                            existing "CART_BASE + offset" memcpy
                                            reader needs no directory-relative
                                            math
                          +40  4   size   : u32, payload length in bytes
                          +44  4   crc32  : zlib CRC-32 of the payload bytes
                          +48  4   pair   : BACKLOG #98 -- the directory INDEX
                                            (0-based, into this same entries array)
                                            of the ROM entry this one was fused
                                            BESIDE, or NO_PAIR (0xFFFFFFFF). The
                                            command line pairs a ROM with the SAV
                                            that follows it (ROM then SAV) and with
                                            the LOC records generated from it
                                            (immediately after it); a ROM entry's
                                            own `pair` is always NO_PAIR. Lets the
                                            reader resolve "which ROM does THIS
                                            save/LOC belong to" without guessing by
                                            generation alone (two same-generation
                                            ROMs, e.g. Gold.gbc + Crystal.gbc, are
                                            otherwise indistinguishable that way).
        +12+52*N 4    dir_size : u32, total directory-block length INCLUDING
                                  this trailer (i.e. 12 + 52*count + 16) — lets
                                  the app sanity-check its own record's `size`
                                  field before trusting `count`
        +16+52*N 8    magic (again) : ASCII "PDNAGBD2"
        +24+52*N 4    reserved (0)

    The trailing 16 bytes (dir_size + magic + reserved) are ALSO, deliberately,
    exactly the last 16 bytes of the whole fused image (payloads are appended
    strictly before the directory, and the directory is the very last thing in
    the file) — so a caller who does not want to trust the locator record for
    some reason can still find the directory by reading EOF-16, matching this
    tool's own header comment about "the app finds it by reading the last 16
    bytes of the cart image". PokeDNA's own C side uses the locator record
    (cheap, matches the other two tools, no runtime "how big is the ROM"
    problem — see source/fused_gb.h for why EOF-scanning was rejected).

WHERE THE PAYLOADS THEMSELVES LIVE
-----------------------------------
Appended back-to-back, each individually 4-byte aligned (ALIGN below), in the
order given on the command line, BEFORE the directory block. Order does not
matter to the reader — every payload is located by its own directory entry.

USAGE
-----
    python3 tools/fuse_gb.py <pokedna.gba> PAY [PAY ...] -o <out.gba>
    python3 tools/fuse_gb.py --check <fused.gba>
    python3 tools/fuse_gb.py <pokedna.gba> PAY -o <out.gba> --for-rom   # then fuse_rom.py

--for-rom (B524-D): the output will next take a 16 MiB Gen-3 ROM from fuse_rom.py, so the
cap is the projected FINAL size (this file, padded, + 16 MiB + trailer + tail pad), which
must stay below 20 MiB. --limit BYTES overrides the cap. fuse_gb.py refuses an input that
fuse_rom.py already fused: run this tool first, then fuse_rom.py.

PAY is a path whose extension selects its type: .gb -> ROM_GEN1, .gbc ->
ROM_GEN2, .sav -> SAV. Run fuse_sav.py FIRST (the Gen-3 flash-save seed) and
this tool second — same ordering rule as fuse_rom.py/fuse_sav.py compose today
(each appends at the CURRENT end of file and refuses to re-fuse without
--force).

CAP
---
Refuses if the total fused image would exceed the GBA's 32 MiB cartridge
address window (0x08000000..0x09FFFFFF) — nothing past that offset is ever
reachable by any reader that does `0x08000000 + offset`.

LEGAL / PRIVACY
----------------
Every .gb/.gbc payload is a verbatim copy of a commercial Game Boy ROM — same
weight as fuse_rom.py's Gen-3 ROM. Every .sav is personal play data — same
weight as fuse_sav.py's save. NEVER commit, publish, or share the output.
"""

from __future__ import annotations

import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

MAGIC = b"PDNAGBD1"                 # 8 bytes, no NUL — the g_pdna_gbd LOCATOR record's
                                     # own magic (compiled into the binary; what
                                     # locate_record()/locate_record_permissive() search
                                     # the raw file for). NOT the directory block's own
                                     # magic (see DIR_MAGIC, BACKLOG #98) -- kept separate
                                     # on purpose so the two never collide post-fuse.
DIR_MAGIC = b"PDNAGBD2"              # BACKLOG #98: the DIRECTORY BLOCK's own magic (its
                                     # leading 8 bytes and its trailer's restated 8
                                     # bytes) -- the format-v2 version signal. Distinct
                                     # from MAGIC above so a v1-vs-v2 directory can never
                                     # be confused with "which occurrence is the locator".
FUSE_MAGIC = b"PDNAFUSE"            # fuse_rom.py's own record -- used only to disambiguate
SAV_MAGIC = b"PDNASAV1"             # fuse_sav.py's own record -- same purpose
RECORD_SIZE = 16                    # the g_pdna_gbd locator record: magic+offset+size
ENTRY_SIZE = 52                     # BACKLOG #98 format v2: type(4) + name(32) +
                                     # offset(4) + size(4) + crc32(4) + pair(4)
NAME_SIZE = 32
NO_PAIR = 0xFFFFFFFF                 # BACKLOG #98: mirrors source/fused_gb.h's
                                     # FUSED_GB_NO_PAIR -- "this entry has no paired ROM"
# #68b review D1: mirrors source/fused_gb.h's FUSED_GB_MAX_ENTRIES -- same posture as
# MAGIC/ENTRY_SIZE/RECORD_SIZE above (kept in sync by hand, not generated). The C reader
# caches only the first FUSED_GB_MAX_ENTRIES directory entries; a directory built with
# more than that would silently lose payloads at runtime with no error anywhere (the
# exact bug the review caught: 14 entries against an unnoticed 12-entry cap dropped
# Crystal's own save). fuse() below REFUSES to write such a directory.
FUSED_GB_MAX_ENTRIES = 24
TRAILER_SIZE = 16                   # dir_size(4) + magic(8) + reserved(4)
ALIGN = 256                         # every payload (and the directory) starts aligned
CART_WINDOW = 0x02000000            # 32 MiB — the GBA cartridge address window
CART_BASE = 0x08000000
# B524-D (plan D9): the cart image is Emerald + ONE Game Boy ROM, fused in this order:
# fuse_gb.py first, then fuse_rom.py. These mirror tools/fuse_rom.py (kept in sync by hand;
# tests/host_fuse_compose_test.py pins every one against fuse_rom.py).
FOR_ROM_LIMIT = 0x01400000          # fuse_rom.py FUSE_LIMIT: the final file ends below 20 MiB
FUSE_GAME_BYTES = 0x01000000        # fuse_rom.py FUSE_GAME_BYTES: the Gen-3 ROM is exactly 16 MiB
FUSE_TRAILER_BYTES = 64             # fuse_rom.py TRAILER_BYTES
FUSE_TAIL_PAD = 16384               # fuse_rom.py TAIL_PAD
FUSE_TRAILER_MAGIC = b"PDNAFTR1"    # fuse_rom.py TRAILER_MAGIC

TYPE_ROM_GEN1 = 1
TYPE_ROM_GEN2 = 2
TYPE_SAV = 3
TYPE_LOC = 4                         # BACKLOG #68b: a fused rom_gb*_open_loc() record,
                                      # see LOC_HDR_* below for the payload's own header
TYPE_NAMES = {TYPE_ROM_GEN1: "ROM_GEN1", TYPE_ROM_GEN2: "ROM_GEN2", TYPE_SAV: "SAV",
              TYPE_LOC: "LOC"}

EXT_TYPE = {".gb": TYPE_ROM_GEN1, ".gbc": TYPE_ROM_GEN2, ".sav": TYPE_SAV}

# BACKLOG #68b: tools/gbloc_driver.c runs the SHIPPED rom_gbsprite.c/rom_gbicon.c/
# rom_gbui.c locators against a fused ROM at fuse time and writes one of these small
# payloads per locator the ROM satisfies. See gbloc_driver.c's own header comment for
# the exact byte layout; kept in sync here only for --check's independent re-verify.
LOC_HDR_MAGIC = b"PDNALOC1"
LOC_HDR_SIZE = 20                    # magic(8)+kind(1)+gen(1)+rec_size(2)+id_hash(4)+rom_size(4)
LOC_KIND_SPRITE = 1
LOC_KIND_ICON = 2
LOC_KIND_UI = 3
LOC_KIND_NAMES = {LOC_KIND_SPRITE: "sprite", LOC_KIND_ICON: "icon", LOC_KIND_UI: "ui"}


def fnv1a32(data: bytes, h: int = 0x811C9DC5) -> int:
    """The exact FNV-1a rom_gbsprite.c/rom_gbicon.c/rom_gbui.c each define locally
    (`fnv1a`, seed 0x811C9DC5, prime 0x01000193) -- reimplemented here ONLY so
    --check can independently recompute a ROM's id_hash from its own header bytes
    and cross-verify a fused LOC payload's claim, rather than trusting whatever
    gbloc_driver wrote about itself."""
    for b in data:
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def gb_id_hash(rom_bytes: bytes) -> int:
    """id_hash as every rom_gb*.c computes it: FNV-1a over the 0x100..0x14F header
    window (0x50 bytes)."""
    return fnv1a32(rom_bytes[0x100:0x150])


def build_gbloc_driver(bin_path: Path) -> bool:
    """Compiles tools/gbloc_driver.c to `bin_path`. False when this computer has no C
    compiler: the LOC records only save the app a scan, so the fuse goes on without them.
    A compiler that is there but fails is still an error."""
    compiler = shutil.which("cc")
    # `--version` too: a Mac without Xcode's tools has a `cc` that only says to install them.
    if compiler is None or subprocess.run([compiler, "--version"], capture_output=True).returncode != 0:
        return False
    cmd = [compiler, "-std=c11", "-Wall", "-Wextra", "-I", str(ROOT / "source"),
           str(ROOT / "tools" / "gbloc_driver.c"),
           str(ROOT / "source" / "rom_gbsprite.c"),
           str(ROOT / "source" / "rom_gbicon.c"),
           str(ROOT / "source" / "rom_gbui.c"),
           str(ROOT / "source" / "gb_shapescan.c"),
           str(ROOT / "source" / "gb_sprite_codec.c"),
           "-o", str(bin_path)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise FuseError(f"failed to build tools/gbloc_driver.c:\n{r.stdout}\n{r.stderr}")
    return True


def gbloc_payloads(driver_bin: Path, rom_path: str) -> list[bytes]:
    """Runs the compiled gbloc_driver against `rom_path` and splits its combined
    output into individual [header+record] payload chunks, in the order the driver
    wrote them (sprite, then icon if Gen 2, then ui) -- see gbloc_driver.c's own
    header comment for the exact per-payload layout this parses."""
    with tempfile.NamedTemporaryFile(delete=False) as tmp:
        out_path = tmp.name
    try:
        r = subprocess.run([str(driver_bin), rom_path, out_path],
                           capture_output=True, text=True)
        if r.returncode != 0:
            # Not fatal: a ROM the shipped locators cannot place any table in just
            # gets no LOC entries -- the delta build scans it as it does today.
            print(f"  ! gbloc_driver could not locate anything in {rom_path} "
                  f"(rc={r.returncode}); no LOC payload fused for it.")
            return []
        blob = open(out_path, "rb").read()
    finally:
        os.unlink(out_path)

    chunks = []
    pos = 0
    while pos < len(blob):
        if blob[pos:pos + 8] != LOC_HDR_MAGIC:
            raise FuseError(f"gbloc_driver output for {rom_path} is malformed at byte {pos}")
        rec_size = struct.unpack_from("<H", blob, pos + 10)[0]
        total = LOC_HDR_SIZE + rec_size
        chunks.append(blob[pos:pos + total])
        pos += total
    if pos != len(blob):
        raise FuseError(f"gbloc_driver output for {rom_path} has a trailing partial payload")
    return chunks

# Valid GB/GBC ROM sizes: 32 KiB * 2^n, n=0..8 (32 KiB .. 8 MiB), per the cartridge
# header's own ROM-size byte encoding (0x148). Accepted range is generous on purpose —
# this tool does not need to validate a commercial dump's exact banking, only that it
# looks like a whole ROM and not something truncated.
MIN_ROM_SIZE = 0x8000
MAX_ROM_SIZE = 0x800000

# Save sizes: Gen-1 SRAM is up to 0x8000 (32 KiB, MBC1/3); Gen-2 is a fixed 0x8000
# (G2_SAVE_SIZE) optionally plus an MBC3 RTC tail up to 48 bytes some emulators/flash
# carts append (source/gen2_save.h G2_MAX_RTC_TAIL) — accept both, same window
# fuse_sav.py's --gb already validates against.
MIN_SAV_SIZE = 0x2000
MAX_SAV_TAIL = 48
MAX_SAV_SIZE = 0x8000 + MAX_SAV_TAIL


class FuseError(Exception):
    pass


def find_records(blob: bytes, magic: bytes) -> list[int]:
    hits, start = [], 0
    while True:
        i = blob.find(magic, start)
        if i < 0:
            return hits
        hits.append(i)
        start = i + 1


def locate_record(blob: bytes, what: str) -> int:
    hits = find_records(blob, MAGIC)
    if not hits:
        raise FuseError(
            f"{what}: no {MAGIC.decode()} locator record found.\n"
            "  This build predates fused-GB support (source/fused_gb.c must define\n"
            "  g_pdna_gbd, const volatile, __attribute__((used, aligned(4)))).")
    if len(hits) > 1:
        # #62 review D7: filter to (offset,size) == (0,0) candidates FIRST, before the
        # proximity heuristic below -- a never-fused g_pdna_gbd record is DEFINITIONALLY
        # magic+0+0 (the struct's own initializer), so this alone disambiguates the
        # documented collision (a shiny-sprite blob at BACKLOG #62's own real build
        # spelled PDNAGBD1 + a NONzero (0, 43459) pair right after it -- proximity to
        # the fuse_rom.py/fuse_sav.py anchor was the only thing that used to catch it,
        # and only when it happened to land far enough away). If exactly one hit is
        # zero, that IS the record -- no need to even reach for the anchor.
        zero = [h for h in hits if read_record(blob, h) == (0, 0)]
        if zero:
            hits = zero
    if len(hits) > 1:
        # A multi-megabyte PokeDNA image carries several MB of compiled (compressed)
        # art; an 8-byte ASCII sequence coincidentally appearing somewhere in it is
        # rare but confirmed to happen in practice (BACKLOG #62: a shiny-sprite blob
        # spelled PDNAGBD1 + 4 zero bytes at a 4-byte-aligned offset in a real build).
        # Disambiguate using proximity to fuse_rom.py's/fuse_sav.py's OWN locator
        # records: every g_pdna_* record is a tiny dependency-free const-volatile
        # struct, and GCC/ld reliably cluster them together in .rodata, while a
        # coincidental match inside a multi-MB art blob lands far away from that
        # cluster.
        anchor = None
        for m in (FUSE_MAGIC, SAV_MAGIC):
            h2 = find_records(blob, m)
            if len(h2) == 1:
                anchor = h2[0]
                break
        if anchor is not None:
            near = [h for h in hits if abs(h - anchor) < 4096]
            if len(near) == 1:
                print(f"  note         : {len(hits)} {MAGIC.decode()} occurrences found; "
                      f"picked the one at 0x{near[0]:X} (within 4 KiB of the other "
                      f"g_pdna_* locator records, the rest are presumably coincidental "
                      f"art-data matches)")
                hits = near
    if len(hits) > 1:
        listing = ", ".join(f"0x{h:X}" for h in hits)
        raise FuseError(
            f"{what}: {len(hits)} {MAGIC.decode()} occurrences at {listing}.\n"
            "  Exactly one must exist BEFORE any payload is appended (a payload's own\n"
            "  bytes may coincidentally contain the magic once fused — that is fine,\n"
            "  this check runs on the clean input)." )
    off = hits[0]
    if off % 4:
        raise FuseError(f"{what}: locator record at 0x{off:X} is not 4-byte aligned.")
    return off


def read_record(blob: bytes, rec_off: int) -> tuple[int, int]:
    return struct.unpack_from("<II", blob, rec_off + 8)


def write_record(buf: bytearray, rec_off: int, off: int, size: int) -> None:
    struct.pack_into("<II", buf, rec_off + 8, off, size)


def classify(path: str) -> int:
    ext = os.path.splitext(path)[1].lower()
    t = EXT_TYPE.get(ext)
    if t is None:
        raise FuseError(f"{path}: unrecognized extension {ext!r} — expected .gb/.gbc/.sav")
    return t


def validate_payload(path: str, t: int, data: bytes) -> None:
    n = len(data)
    if t in (TYPE_ROM_GEN1, TYPE_ROM_GEN2):
        if not (MIN_ROM_SIZE <= n <= MAX_ROM_SIZE):
            raise FuseError(
                f"{path}: {n} bytes — expected {MIN_ROM_SIZE}..{MAX_ROM_SIZE} for a "
                "Game Boy / Game Boy Color ROM.")
    else:
        if not (MIN_SAV_SIZE <= n <= MAX_SAV_SIZE):
            raise FuseError(
                f"{path}: {n} bytes — expected {MIN_SAV_SIZE}..{MAX_SAV_SIZE} for a "
                "Game Boy battery save (32 KiB, up to +{MAX_SAV_TAIL}-byte RTC tail).")


def pack_name(path: str) -> bytes:
    name = os.path.basename(path).encode("ascii", "replace")
    if len(name) > NAME_SIZE - 1:
        raise FuseError(f"{path}: basename longer than {NAME_SIZE - 1} bytes")
    return name + b"\x00" * (NAME_SIZE - len(name))


def build_directory(entries: list[dict]) -> bytes:
    body = bytearray()
    body += DIR_MAGIC
    body += struct.pack("<I", len(entries))
    for e in entries:
        body += struct.pack("<I", e["type"])
        body += pack_name(e["path"])
        body += struct.pack("<IIII", e["offset"], e["size"], e["crc32"],
                            e.get("pair", NO_PAIR))
    dir_size = len(body) + TRAILER_SIZE
    body += struct.pack("<I", dir_size)
    body += DIR_MAGIC
    body += struct.pack("<I", 0)
    assert len(body) == dir_size
    return bytes(body)


def parse_directory(blob: bytes, dir_off: int, dir_size: int) -> list[dict]:
    if dir_off + dir_size > len(blob):
        raise FuseError("directory record points past the end of the file")
    block = blob[dir_off:dir_off + dir_size]
    if block[:8] != DIR_MAGIC:
        raise FuseError(f"directory block does not start with {DIR_MAGIC.decode()}")
    count = struct.unpack_from("<I", block, 8)[0]
    expect = 12 + ENTRY_SIZE * count + TRAILER_SIZE
    if expect != dir_size:
        raise FuseError(
            f"directory size mismatch: record says {dir_size}, {count} entries "
            f"implies {expect}")
    t_dir_size, t_magic, _ = struct.unpack_from("<I8sI", block, 12 + ENTRY_SIZE * count)
    if t_magic != DIR_MAGIC or t_dir_size != dir_size:
        raise FuseError("directory trailer does not match (size or magic mismatch)")
    # The trailer must also be the literal last 16 bytes of the file (see header doc) --
    # except in a composed image (B524-D), where fuse_rom.py appended the Gen-3 ROM after it.
    if not ends_with_fuse_trailer(blob) and blob[-TRAILER_SIZE:] != block[-TRAILER_SIZE:]:
        raise FuseError("directory trailer is not the last 16 bytes of the file")
    entries = []
    for i in range(count):
        o = 12 + i * ENTRY_SIZE
        typ, name, off, size, crc, pair = struct.unpack_from("<I32sIIII", block, o)
        entries.append({
            "type": typ,
            "name": name.rstrip(b"\x00").decode("ascii", "replace"),
            "offset": off,
            "size": size,
            "crc32": crc,
            "pair": pair,
        })
    return entries


def _append_payload(base: bytearray, entries: list[dict], t: int, name: str, data: bytes,
                    pair: int = NO_PAIR) -> None:
    """Appends one payload (real file bytes or a synthetic LOC chunk -- both are just
    bytes to the fused image) at the current 256-aligned end of `base` and records its
    directory entry. Shared by the real ROM/SAV payloads and the BACKLOG #68b LOC
    payloads below so both go through the identical align/offset/crc bookkeeping.

    `pair` (BACKLOG #98): the directory index of the ROM entry this payload was fused
    beside, or NO_PAIR (the default -- what every ROM entry itself gets). `fuse()`
    below is the only caller that ever passes something else."""
    pad = (-len(base)) % ALIGN
    base.extend(b"\xFF" * pad)
    off = len(base)
    base.extend(data)
    crc = zlib.crc32(data) & 0xFFFFFFFF
    entries.append({"type": t, "path": name, "offset": off, "size": len(data), "crc32": crc,
                    "pair": pair})
    pair_note = f"  pair=#{pair}" if pair != NO_PAIR else ""
    print(f"  + {TYPE_NAMES[t]:9s} {os.path.basename(name):16s} "
          f"{len(data):>9,} B  @ 0x{off:08X}  crc={crc:08X}{pair_note}")


def ends_with_fuse_trailer(blob: bytes) -> bool:
    """True iff fuse_rom.py's PDNAFTR1 trailer + tail pad end this file (a composed image)."""
    t = len(blob) - FUSE_TAIL_PAD - FUSE_TRAILER_BYTES
    return t >= 0 and blob[t:t + 8] == FUSE_TRAILER_MAGIC


def refuse_rom_fused(base: bytes, what: str) -> None:
    """B524-D: fuse_rom.py's trailer (PDNAFTR1 + 16 KiB tail pad) ends a ROM-fused file.
    Appending a GB directory after it would put the directory past the Gen-3 ROM and
    break the exact layout fuse_rom.py's base CRC and the boot check describe."""
    if ends_with_fuse_trailer(base):
        raise FuseError(
            f"{what} already ends with a PDNAFTR1 fuse trailer (fuse_rom.py ran on it): "
            "run fuse_gb.py first, then fuse_rom.py.")


def check_cap(total: int, for_rom: bool, limit: int | None) -> None:
    """Refuse an image over the cap: 32 MiB by default; with for_rom the projected final
    size after fuse_rom.py (256-aligned + 16 MiB + trailer + tail pad) must stay below
    20 MiB, the same rule as fuse_rom.py layout()."""
    if for_rom:
        cap = FOR_ROM_LIMIT if limit is None else limit
        final = total + (-total) % ALIGN + FUSE_GAME_BYTES + FUSE_TRAILER_BYTES + FUSE_TAIL_PAD
        if final >= cap:
            raise FuseError(
                f"fused image would be {total:,} bytes; after fuse_rom.py takes a 16 MiB "
                f"Gen-3 ROM the file would be {final:,} bytes, over the {cap:,}-byte "
                f"({cap / 2**20:.0f} MiB) limit. Fuse ONE Game Boy ROM with a Gen-3 ROM; "
                f"the other generation reads from the SD card.")
        return
    cap = CART_WINDOW if limit is None else limit
    if total > cap:
        raise FuseError(
            f"fused image would be {total:,} bytes ({total / 2**20:.2f} MiB) — over the "
            f"{cap // 2**20} MiB GBA cartridge window / limit. Drop a payload.")


def fuse(pokedna_path: str, payload_paths: list[str], out_path: str, force: bool,
        skip_loc: bool = False, for_rom: bool = False, limit: int | None = None) -> int:
    base = bytearray(open(pokedna_path, "rb").read())
    refuse_rom_fused(bytes(base), pokedna_path)
    rec_off = locate_record(bytes(base), pokedna_path)
    cur_off, cur_size = read_record(bytes(base), rec_off)
    if (cur_off or cur_size) and not force:
        raise FuseError(
            f"{pokedna_path} already has a GB directory fused (offset 0x{cur_off:X}, "
            f"size {cur_size:,}). Pass --force to replace it, or fuse into a clean build.")
    if cur_off or cur_size:
        if cur_off + cur_size != len(base):
            raise FuseError(
                "--force: the existing GB payload set is not at the end of the file, "
                "so dropping it would corrupt whatever follows. Re-fuse from a clean "
                "build instead.")
        print(f"  --force      : dropping the previous {cur_size}-byte payload set")
        del base[cur_off:]

    entries = []
    print(f"base image   : {pokedna_path} ({len(base):,} bytes)")

    # BACKLOG #68b: built lazily, once, on the first ROM payload -- payloads with no
    # .gb/.gbc never need it, and --no-loc / a payload list with no ROM in it never pay
    # the compile cost at all.
    driver_bin = None
    driver_tmpdir = None

    # BACKLOG #98: the fuse command line pairs a ROM with whatever SAV/LOC payloads
    # describe it -- a ROM, then (optionally) the SAV that follows it, and its own LOC
    # records (generated immediately after it, below). `last_rom_idx` tracks the
    # directory index of the MOST RECENTLY appended ROM entry; a SAV payload takes
    # whatever that is at the moment it is appended (NO_PAIR if no ROM has been fused
    # yet on this command line). This is recorded once, here, instead of re-derived by
    # "nearest preceding ROM entry" guesswork at read time.
    last_rom_idx: int | None = None

    for p in payload_paths:
        if not os.path.isfile(p):
            raise FuseError(f"{p}: not a file")
        t = classify(p)
        data = open(p, "rb").read()
        validate_payload(p, t, data)

        if t in (TYPE_ROM_GEN1, TYPE_ROM_GEN2):
            _append_payload(base, entries, t, p, data)
            last_rom_idx = len(entries) - 1
        elif t == TYPE_SAV:
            _append_payload(base, entries, t, p, data,
                            pair=last_rom_idx if last_rom_idx is not None else NO_PAIR)
        else:
            _append_payload(base, entries, t, p, data)

        if t in (TYPE_ROM_GEN1, TYPE_ROM_GEN2) and not skip_loc:
            if driver_bin is None:
                driver_tmpdir = tempfile.TemporaryDirectory()
                driver_bin = Path(driver_tmpdir.name) / "gbloc_driver"
                if not build_gbloc_driver(driver_bin):
                    print("  ! no C compiler (cc) found: fusing without the LOC records, as --no-loc "
                          "does.\n    Everything works; PokeDNA finds the Game Boy graphics itself.")
                    skip_loc = True
                    continue
            for chunk in gbloc_payloads(driver_bin, p):
                kind = chunk[8]
                gen = chunk[9]
                name = f"LOC.{LOC_KIND_NAMES.get(kind, kind)}.g{gen}"
                _append_payload(base, entries, TYPE_LOC, name, chunk, pair=last_rom_idx)

    if driver_tmpdir is not None:
        driver_tmpdir.cleanup()

    if not entries:
        raise FuseError("no payloads given")

    # #68b review D1: the C reader (source/fused_gb.c) caches only the first
    # FUSED_GB_MAX_ENTRIES directory entries and has no way to report a drop at
    # runtime (pure-C core, no log.h) -- writing a directory the reader can't fully
    # parse would silently lose payloads with --check still saying "looks consistent"
    # (exactly what happened before this fix: 14 entries against an unbumped 12-entry
    # cap). Refuse here instead, loudly, before any bytes are written.
    if len(entries) > FUSED_GB_MAX_ENTRIES:
        raise FuseError(
            f"{len(entries)} directory entries, but the GBA reader's own "
            f"FUSED_GB_MAX_ENTRIES caps its cache at {FUSED_GB_MAX_ENTRIES} -- entries "
            f"past that limit would be silently invisible at runtime with no error "
            f"anywhere. Drop a payload, or raise FUSED_GB_MAX_ENTRIES in both "
            f"source/fused_gb.h and this constant.")

    dir_pad = (-len(base)) % ALIGN
    base.extend(b"\xFF" * dir_pad)
    dir_off = len(base)
    directory = build_directory(entries)
    base.extend(directory)

    total = len(base)
    check_cap(total, for_rom, limit)

    write_record(base, rec_off, dir_off, len(directory))

    tmp = out_path + ".tmp"
    with open(tmp, "wb") as fh:
        fh.write(base)
    os.replace(tmp, out_path)

    # Verify by re-reading — never trust the in-memory buffer.
    back = open(out_path, "rb").read()
    problems = []
    if len(back) != total:
        problems.append(f"size is {len(back):,}, expected {total:,}")
    # Read the record at the KNOWN offset directly -- do not re-locate by magic here:
    # once payloads are appended the directory's own magic (and possibly a payload's
    # incidental bytes) can make MAGIC occur more than once in the whole file, which
    # locate_record() correctly refuses. rec_off was already established as the one
    # true record location before any payload was appended.
    got_off, got_size = read_record(back, rec_off)
    if got_off != dir_off or got_size != len(directory):
        problems.append(
            f"record reads back as (0x{got_off:X}, {got_size}), expected "
            f"(0x{dir_off:X}, {len(directory)})")
    try:
        back_entries = parse_directory(back, dir_off, len(directory))
    except FuseError as e:
        problems.append(f"directory did not round-trip: {e}")
        back_entries = []
    for want, got in zip(entries, back_entries):
        if (got["type"], got["offset"], got["size"], got["crc32"], got["pair"]) != \
           (want["type"], want["offset"], want["size"], want["crc32"], want["pair"]):
            problems.append(f"entry {want['path']} did not round-trip")
        payload = back[got["offset"]:got["offset"] + got["size"]]
        if (zlib.crc32(payload) & 0xFFFFFFFF) != want["crc32"]:
            problems.append(f"entry {want['path']} payload CRC mismatch on re-read")
    if problems:
        raise FuseError("VERIFY FAILED:\n  - " + "\n  - ".join(problems))

    print(f"\ndirectory    : 0x{dir_off:08X} ({len(directory)} bytes, {len(entries)} entries)")
    print(f"record at    : 0x{rec_off:X} (cart address 0x{CART_BASE + rec_off:08X})")
    print(f"output       : {out_path} ({total:,} bytes, {total / 2**20:.2f} MiB)")
    print("VERIFY: OK — directory round-trips, every payload CRC matches")
    if any(t == TYPE_SAV for t in (e["type"] for e in entries)):
        print("REMINDER: this image embeds personal save data. Do not publish it.")
    if any(t in (TYPE_ROM_GEN1, TYPE_ROM_GEN2) for t in (e["type"] for e in entries)):
        print("REMINDER: this image embeds commercial Game Boy ROM(s). Do not publish it.")
    return 0


def _record_is_valid_directory(blob: bytes, rec_off: int) -> bool:
    """True iff the (offset,size) pair stored AT rec_off itself parses as a
    structurally valid directory (magic/count/trailer all self-consistent -- checked
    against DIR_MAGIC, not MAGIC: parse_directory() does the real checking) -- the one
    positive signal `hits[0]` alone never checked at all (#62 review D7)."""
    try:
        off, size = read_record(blob, rec_off)
        if not size:
            return False
        parse_directory(blob, off, size)
        return True
    except (FuseError, struct.error):
        return False


def locate_record_permissive(blob: bytes, what: str) -> int:
    """Like locate_record(), but for a FUSED file: once a directory is appended, MAGIC
    legitimately occurs at least 3 times (the record itself, the directory block's own
    leading magic, and its trailer's restated magic) -- possibly more if a payload's
    bytes happen to contain it (an art-blob collision, same as locate_record()'s own
    BACKLOG #62 case, is just as possible here).

    #62 review D7: the FIRST occurrence is NOT reliably the true record -- an art
    collision can land anywhere in the file, including before the real record. Prefer
    whichever occurrence's own (offset,size) pair parses as a structurally valid
    directory (_record_is_valid_directory): that is a positive, checkable signal a bare
    first-hit guess never was. Falls back to proximity-to-anchor disambiguation (same
    heuristic locate_record() uses), then the first occurrence, only when no candidate
    validates -- e.g. --check on a not-yet-fused image, where every candidate's size is
    legitimately 0 and none can parse as a directory."""
    hits = find_records(blob, MAGIC)
    if not hits:
        raise FuseError(f"{what}: no {MAGIC.decode()} locator record found.")
    if len(hits) > 1:
        valid = [h for h in hits if _record_is_valid_directory(blob, h)]
        if len(valid) == 1:
            hits = valid
        elif not valid:
            anchor = None
            for m in (FUSE_MAGIC, SAV_MAGIC):
                h2 = find_records(blob, m)
                if len(h2) == 1:
                    anchor = h2[0]
                    break
            if anchor is not None:
                near = [h for h in hits if abs(h - anchor) < 4096]
                if len(near) == 1:
                    hits = near
        else:
            hits = valid   # more than one validates -- keep the first, same as before
    off = hits[0]
    if off % 4:
        raise FuseError(f"{what}: locator record at 0x{off:X} is not 4-byte aligned.")
    return off


def check_only(path: str) -> int:
    blob = open(path, "rb").read()
    rec_off = locate_record_permissive(blob, path)
    off, size = read_record(blob, rec_off)
    print(f"file         : {path} ({len(blob):,} bytes)")
    print(f"record at    : 0x{rec_off:X}")
    if not size:
        print("fused GB dir : none (offset/size are 0)")
        return 0
    print(f"dir offset   : 0x{off:08X}  dir size: {size}")
    try:
        entries = parse_directory(blob, off, size)
    except FuseError as e:
        print(f"PROBLEMS: {e}")
        return 1
    over_cap = len(entries) > FUSED_GB_MAX_ENTRIES
    print(f"entries      : {len(entries)} / {FUSED_GB_MAX_ENTRIES} (FUSED_GB_MAX_ENTRIES)"
          + ("  *** OVER CAP -- the GBA reader would silently drop the rest ***"
             if over_cap else ""))
    bad = 0
    for idx, e in enumerate(entries):
        payload = blob[e["offset"]:e["offset"] + e["size"]]
        crc = zlib.crc32(payload) & 0xFFFFFFFF
        ok = crc == e["crc32"]
        extra = ""
        pair = e["pair"]

        def pair_ident(p=pair) -> str:
            """BACKLOG #98: resolves e['pair'] to a human-readable identity string
            for --check's output -- 'none' (NO_PAIR), 'entry #N (OUT OF RANGE / not a
            ROM)', or 'name.ext (id_hash=0x........)' for a ROM the id actually
            recomputes against (same fnv1a32 every rom_gb*.c/this tool itself use)."""
            if p == NO_PAIR:
                return "none"
            if p >= len(entries) or entries[p]["type"] not in (TYPE_ROM_GEN1, TYPE_ROM_GEN2):
                return f"entry #{p} (OUT OF RANGE / not a ROM)"
            rom = entries[p]
            rom_bytes = blob[rom["offset"]:rom["offset"] + rom["size"]]
            return f"{rom['name']} (id_hash=0x{gb_id_hash(rom_bytes):08X})"

        # BACKLOG #98: a SAV or LOC entry's `pair` is RECORDED at fuse time (see
        # fuse()'s last_rom_idx tracking), not re-derived by "nearest preceding ROM
        # entry" guesswork -- print what it resolves to for both types, so `--check`
        # answers "which save goes with which ROM" the same way the C reader now
        # will at runtime (fused_gb_set_active_save()).
        if e["type"] == TYPE_SAV:
            extra = f"  pair -> {pair_ident()}"
        elif ok and e["type"] == TYPE_LOC:
            if len(payload) < LOC_HDR_SIZE or payload[:8] != LOC_HDR_MAGIC:
                ok = False
                extra = " (malformed LOC header)"
            else:
                kind, gen = payload[8], payload[9]
                rec_size = struct.unpack_from("<H", payload, 10)[0]
                claimed_hash, claimed_size = struct.unpack_from("<II", payload, 12)
                if LOC_HDR_SIZE + rec_size != len(payload):
                    ok = False
                    extra = " (rec_size does not match payload length)"
                else:
                    rom_type = TYPE_ROM_GEN1 if gen == 1 else TYPE_ROM_GEN2
                    match = (entries[pair] if pair != NO_PAIR and pair < len(entries)
                             and entries[pair]["type"] == rom_type else None)
                    if match is None:
                        ok = False
                        extra = f" (pair -> {pair_ident()}, not a gen-{gen} ROM entry)"
                    elif match["size"] != claimed_size:
                        ok = False
                        extra = (f" (size mismatch vs paired ROM {match['name']}: "
                                 f"claimed {claimed_size}, actual {match['size']})")
                    else:
                        rom_bytes = blob[match["offset"]:match["offset"] + match["size"]]
                        real_hash = gb_id_hash(rom_bytes)
                        if real_hash != claimed_hash:
                            ok = False
                            extra = f" (id_hash mismatch vs {match['name']})"
                        else:
                            extra = (f" ({LOC_KIND_NAMES.get(kind, kind)} gen={gen} "
                                     f"-> {match['name']})")
        bad += not ok
        print(f"  {TYPE_NAMES.get(e['type'], '?'):9s} {e['name']:16s} "
              f"{e['size']:>9,} B  @ 0x{e['offset']:08X}  crc={e['crc32']:08X}  "
              f"{'OK' if ok else 'CRC MISMATCH'}{extra}")
    if bad:
        print(f"PROBLEMS: {bad} payload(s) failed CRC")
        return 1
    if over_cap:
        print(f"PROBLEMS: {len(entries)} entries exceeds FUSED_GB_MAX_ENTRIES="
              f"{FUSED_GB_MAX_ENTRIES} -- the GBA reader would silently drop the rest")
        return 1
    print("looks consistent")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("pokedna", nargs="?")
    ap.add_argument("payloads", nargs="*")
    ap.add_argument("-o", "--output")
    ap.add_argument("--check", metavar="FUSED.GBA")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--no-loc", action="store_true",
                    help="BACKLOG #68b: skip computing/fusing rom_gb*_open_loc() records "
                         "for the fused ROM(s) -- used to build the cold-start comparison "
                         "image for tools/dgb_shots.py")
    ap.add_argument("--for-rom", action="store_true",
                    help="B524-D: the output will next take a Gen-3 ROM from fuse_rom.py; "
                         "cap the projected final size below 20 MiB (default cap: 32 MiB)")
    ap.add_argument("--limit", type=lambda v: int(v, 0), metavar="BYTES",
                    help="override the size cap (with --for-rom: the cap on the FINAL file)")
    a = ap.parse_args(argv)

    try:
        if a.check:
            return check_only(a.check)
        if not (a.pokedna and a.payloads and a.output):
            ap.error("need <pokedna.gba> PAY [PAY ...] -o <out.gba>, or --check FILE")
        if not os.path.isfile(a.pokedna):
            sys.exit(f"{a.pokedna}: not a file")
        return fuse(a.pokedna, a.payloads, a.output, a.force, skip_loc=a.no_loc,
                    for_rom=a.for_rom, limit=a.limit)
    except FuseError as e:
        sys.exit(str(e))


if __name__ == "__main__":
    sys.exit(main())
