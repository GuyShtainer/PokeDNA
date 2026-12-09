#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-W5D sites pin: place names on the Game Boy map HUD and panel header, small-map centring, the cursor frame clipped
above the hint row, and the Gold/Crystal PN1 tail-layout font fix.

Pins (each has a named mutant that must go RED):
  * the place name is resolved once per map (switch_map / open) into st->pl by gbplace_name; the HUD paint and the panel
    place hook only read st->pl; paint never calls the ROM helpers (no ROM read while drawing);
  * the number stays the fallback (siprintf of the HUD format when gbplace_name fails);
  * a truncated name ends in the "." glyph cell (the GB font has no "~");
  * Gen 2's PN1 meta cache sits past the shell font (tail + shell_need - scratch_len), never at tail[0];
  * small maps are centred (vmin is negative when the map is narrower than the zoomed screen) and switch_map starts at vmin;
  * the cursor/player frames stop at the top of the hint row.
Usage: host_p472w5d_sites_test.py [source-dir]   |   host_p472w5d_sites_test.py --mutants"""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
FILES = ("pdna_gbmap.c", "pdna_gbmap2.c", "pdna_gbplace.c")
T = {f: (SRCDIR / f).read_text() for f in FILES}
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text):
    m = re.search(r"^(?:static |void |bool |int )[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return m.group(0) if m else ""


def nocomment(text):
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


for gen, f, pre, sw, paint in (("Gen 1", "pdna_gbmap.c", "gbmap", "gbmap_switch_map", "gbmap_paint"),
                               ("Gen 2", "pdna_gbmap2.c", "gbmap2", "gbmap2_switch_map", "gbmap2_paint")):
    print(f"{gen} ({f}):")
    t = T[f]
    ps = nocomment(body(pre + "_place_set", t))
    swb = nocomment(body(sw, t))
    pb = nocomment(body(paint, t))
    check(bool(ps) and "gbplace_name(" in ps and "siprintf(st->pl" in ps, f"{gen}: place_set resolves via gbplace_name with the number as fallback")
    check(pre + "_place_set(st);" in swb, f"{gen}: switch_map resolves the name once per map")
    check(t.count(pre + "_place_set(&st);") >= 1 or t.count(pre + "_place_set(&st)") >= 1, f"{gen}: the open path resolves the first map's name")
    pb = pb or nocomment(t)   # Gen 2's paint function has another name; the whole file is then searched
    check("gbscr_text(gs, 0, 0, st->pl)" in pb, f"{gen}: the HUD paints st->pl")
    pbody = nocomment(body(paint, t))
    check(not pbody or not re.search(r"gbplace_name|rgt_|rgt1_|rgt2_|gbrgn2_|f_read|->read\(", pbody), f"{gen}: paint makes no ROM or name-table call")
    check("'~'" in pb and "0xE8u" in pb, f"{gen}: a truncated name ends in the dot glyph cell")
    check(re.search(r"gbscr_text_cols\(PDNA_GEN\d, st->pl\) - 1, 0, GBSCR_SRC_FONT, 0xE8u", pb) is not None, f"{gen}: the dot overwrites the '~' blank cell (no gap)")
    check(re.search(r"gbplace_name\([^;]*, GBSCR_COLS, st->pl\)", ps) is not None, f"{gen}: the HUD asks for its whole 20-cell row")
    check(re.search(r"return h->st->pl;", t) is not None, f"{gen}: the panel place hook returns st->pl")
    check(f"{pre}_vmin_x" in swb or f"{pre}_vmin_x(st)" in t[t.find(sw):t.find(sw) + 6000], f"{gen}: switch_map starts the viewport at vmin")
    check(re.search(pre + r"_vmin_x\(const \w+\* st\) \{ return st->zlv > 0 && st->\w+\.width\s*< st->bw \? -\(\(st->bw - st->\w+\.width\)\s*/ 2\) : 0; \}", t) is not None,
          f"{gen}: a map narrower than the zoomed screen is centred (negative vmin)")
    check(len(re.findall(r"y1 = hy0;", t)) >= (2 if gen == "Gen 1" else 1), f"{gen}: the frames are clipped above the hint row (hy0)")
    check("clampi(nvbx, 0," not in t, f"{gen}: no clamp of the viewport to 0 remains")

print("Gen 2 tail layout:")
g2 = T["pdna_gbmap2.c"]
check("uint8_t* meta_cache = tail + (shell_need - scratch_len);" in g2 and "uint8_t* meta_cache = tail;" not in g2, "meta_cache is past the shell font")
check("GBMAP2_META_CACHE_BYTES <= ROM_GBUI_SCRATCH_MIN" in g2, "the static assert pins the cache size to the scratch")
print("Helper:")
H = (SRCDIR / "pdna_gbplace.h").read_text()
check("#define GBPLACE_GLYPHS 20" in H, "GBPLACE_GLYPHS is the HUD row (20)")
check(re.search(r"#define GBPLACE_BUF\s+(\d+)", H) is not None and int(re.search(r"#define GBPLACE_BUF\s+(\d+)", H).group(1)) >= 24, "GBPLACE_BUF holds 20 glyphs plus accents")
check("room" in T["pdna_gbplace.c"] and "bool cut = n > room;" in T["pdna_gbplace.c"] and "n = (uint8_t)(room - 1u)" in T["pdna_gbplace.c"], "the cut is at the caller's room, not a fixed 12")
check("n > GBPLACE_GLYPHS" not in T["pdna_gbplace.c"], "no fixed 12-glyph cut remains")
check("0x7F" in T["pdna_gbplace.c"] and "0x1F" in T["pdna_gbplace.c"], "gbplace_name maps the Gold word gap 0x1F to a blank cell")

MUTANTS = {
    "gen1-no-place-resolve-on-switch": ("pdna_gbmap.c", "gbmap_place_set(st);", "(void)0;"),
    "gen2-no-place-resolve-on-switch": ("pdna_gbmap2.c", "gbmap2_place_set(st);", "(void)0;"),
    "gen1-hud-reads-rom-in-paint": ("pdna_gbmap.c", "gbscr_text(gs, 0, 0, st->pl)", "gbscr_text(gs, 0, 0, (gbplace_name(&st->tn, 0, 1, st->hdr.map_id, 0, GBSCR_COLS, st->pl), st->pl))"),
    "gen1-no-number-fallback": ("pdna_gbmap.c", "siprintf(st->pl, k_gbm_hud_fmt, (unsigned)st->hdr.map_id)", "(void)0"),
    "gen2-meta-cache-over-font": ("pdna_gbmap2.c", "uint8_t* meta_cache = tail + (shell_need - scratch_len);", "uint8_t* meta_cache = tail;"),
    "gen2-no-centring": ("pdna_gbmap2.c", "static int gbmap2_vmin_x(const GbMap2State* st) { return st->zlv > 0 && st->map.width  < st->bw ? -((st->bw - st->map.width)  / 2) : 0; }",
                         "static int gbmap2_vmin_x(const GbMap2State* st) { return 0; }"),
    "gen1-no-centring": ("pdna_gbmap.c", "static int gbmap_vmin_x(const GbMapState* st) { return st->zlv > 0 && st->hdr.width  < st->bw ? -((st->bw - st->hdr.width)  / 2) : 0; }",
                         "static int gbmap_vmin_x(const GbMapState* st) { return 0; }"),
    "gen2-no-hint-clip": ("pdna_gbmap2.c", "if (y1 > hy0 && y0 < hy0) y1 = hy0;", ""),
    "gen1-no-hint-clip-cursor": ("pdna_gbmap.c", "if (cy1 > hy0 && cy0 < hy0) cy1 = hy0;", ""),
    "gen1-dot-after-gap": ("pdna_gbmap.c", "gbscr_text_cols(PDNA_GEN1, st->pl) - 1, 0, GBSCR_SRC_FONT", "gbscr_text_cols(PDNA_GEN1, st->pl), 0, GBSCR_SRC_FONT"),
    "gen2-dot-after-gap": ("pdna_gbmap2.c", "gbscr_text_cols(PDNA_GEN2, st->pl) - 1, 0, GBSCR_SRC_FONT", "gbscr_text_cols(PDNA_GEN2, st->pl), 0, GBSCR_SRC_FONT"),
    "gen1-hud-asks-12": ("pdna_gbmap.c", "st->hdr.map_id, 0, GBSCR_COLS, st->pl)", "st->hdr.map_id, 0, 12, st->pl)"),
    "gen2-hud-asks-12": ("pdna_gbmap2.c", "st->map.number, GBSCR_COLS, st->pl)", "st->map.number, 12, st->pl)"),
    "helper-fixed-cut": ("pdna_gbplace.c", "bool cut = n > room;", "bool cut = n > 12u;"),
    "gen2-no-tilde-dot": ("pdna_gbmap2.c", "if (strchr(st->pl, '~')) gbscr_cell(gs, gbscr_text_cols(PDNA_GEN2, st->pl) - 1, 0, GBSCR_SRC_FONT, 0xE8u);", ""),
}
if "--mutants" in sys.argv:
    print("mutants:")
    (ROOT / "tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (f, old, new) in MUTANTS.items():
            if T[f].count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {T[f].count(old)} times")
                continue
            d = Path(td) / name
            d.mkdir()
            for g in FILES:
                (d / g).write_text(T[g].replace(old, new) if g == f else T[g])
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(d)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")

print("host_p472w5d_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
