#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B513-N pin: role names for the map lists' people. Source pins on the code the host cannot compile (pdna_gbmaplist*.c call the
role lookup; pdna_map.c passes the row's map) and on rom_maplist.c (ml_row_gfx stays out of line; the retail ident is checked
before the role table). With --mutants every behaviour has a named mutant applied to a scratch copy of the REAL source: the C
ones are rebuilt with the host test named in `kind` (its own header cc line) and must go RED; the source ones must fail this
file's pins.
Usage: host_b513_sites_test.py [source-dir]   |   --mutants"""
import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402
import glob, os, re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
ROMDIR = str(pdna_paths.roms_dir())
ROMS = sorted(glob.glob(ROMDIR + "/*.gba"))
FILES = ("pdna_gbmaplist.c", "pdna_gbmaplist1.c", "pdna_map.c", "rom_maplist.c", "gb_maplist1.c", "gb_maplist2.c")
T = {f: (SRCDIR / f).read_text() for f in FILES}
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(f, sig, n=1600):
    i = T[f].index(sig)
    return T[f][i:i + n]


gml = body("pdna_gbmaplist.c", "static void gml_name(")
g1l = body("pdna_gbmaplist1.c", "static void g1l_name(")
check("else if (!c->L.gtab || !or_gb_person_name((int)c->L.gtab - 1," in gml[:gml.index("\n}\n")], "gml_name calls or_gb_person_name (the person branch)")
check("else if (!c->L.gtab || !or_gb_person_name((int)c->L.gtab - 1," in g1l[:g1l.index("\n}\n")], "g1l_name calls or_gb_person_name (the person branch)")
check("siprintf(t, k_gml_person_fmt" in gml and "siprintf(t, k_g1l_person_fmt" in g1l, "the 'Person N' fallback stays (B520: bounded via a local)")
check(len(re.findall(r"gml_name\(c, r,", T["pdna_gbmaplist.c"])) == 2 and len(re.findall(r"g1l_name\(c, r,", T["pdna_gbmaplist1.c"])) == 2,
      "every gml_name / g1l_name caller (search, row_text) passes its context")
check("static void gml_name(const Gml* c" in T["pdna_gbmaplist.c"] and "static void g1l_name(const G1l* c" in T["pdna_gbmaplist1.c"],
      "gml_name / g1l_name take their context")
pm = T["pdna_map.c"]
check(len(re.findall(r"ml_row_name\(c->v->rc, c->win, r->map < c->nmaps \? &c->maps\[r->map\] : NULL, r,", pm)) == 2 and pm.count("ml_row_name(") == 2,
      "pdna_map.c: ml3_search and ml3_row_text pass the row's map (guarded by nmaps)")
ix = [m.start() for m in re.finditer(r"ml_row_name\(", pm)]
check(len(ix) == 2 and all(pm.rfind("rmbl_pause()", 0, i) > pm.rfind("rmbl_resume()", 0, i) for i in ix),
      "both ml_row_name calls sit inside rmbl_pause/rmbl_resume (the role lookup reads the ROM)")
mlc = T["rom_maplist.c"]
check(re.search(r"__attribute__\(\(noinline\)\)\s*\nbool ml_row_gfx\(", mlc) is not None, "ml_row_gfx is noinline (its frame stays out of ml_row_name)")
nr = body("rom_maplist.c", "static bool name_role(", 900)
nr = nr[:nr.index("\n}\n")]
check("c->ident != ROM_ID_RETAIL" in nr and nr.index("c->ident != ROM_ID_RETAIL") < nr.index("or_named(") < nr.index("or_role("),
      "ml_row_name checks the retail ident before the role table (a hack ROM reads today's text)")
check("ML_C_OBJECT" in nr and "ml_row_gfx(c, m, r, &gfx, &inv) && !inv" in nr, "story balls and invisible objects skip the role")
rn = body("rom_maplist.c", "bool ml_row_name(", 700)
check("(m && name_role(c, m, r, dst, cap)) || name_person(" in rn, "ml_row_name: role first (only with a map), then today's name_person")
g2, g1 = T["gb_maplist2.c"], T["gb_maplist1.c"]
check(g2.count("0x100u | b[0]") == 1 and g2.count("&pid") >= 4 and g2.count("&r->id") == 1, "gb_maplist2: every People / GIFT / extras row sets id = 0x100 | sprite")
check("(uint16_t)(0x100u | ob->obj[i].raw[0])" in g1 and "r->id = (uint16_t)(0x100u | ob->obj[i].raw[0]);" in g1, "gb_maplist1: the People and extras rows set id = 0x100 | sprite")

if "--mutants" not in sys.argv:
    print("host_b513_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
    sys.exit(1 if fails else 0)

# ---- mutants. name: (file, [(old, new)], kind). kind: "s" = this file's pins must fail; otherwise the host test to rebuild + run.
def cc_line(testfile):
    txt = (ROOT / "tests" / testfile).read_text()
    m = re.search(r"^ \*\s+(cc -std.*?)(?:&&|\n \*/)", txt, re.S | re.M)
    line = re.sub(r"\\\n \*\s*", " ", m.group(1))
    return re.sub(r"\s+", " ", line.replace("\\", "")).strip().split()


MUTANTS = {
    "a-crystal-insert-off-by-one": ("obj_role.c", [("#define OR_CRYSTAL_INS_N 7u", "#define OR_CRYSTAL_INS_N 6u")], "host_obj_role_test.c"),
    "b-rs-takes-emerald-95": ("obj_role.c", [("{95, 134}, ", "")], "host_obj_role_test.c"),
    "c-rs-takes-emerald-41": ("obj_role.c", [("{41, 10}, ", "")], "host_obj_role_test.c"),
    "d-hack-rom-uses-roles": ("rom_maplist.c", [("c->ident != ROM_ID_RETAIL || tab < 0", "tab < 0")], "host_maplist_test.c"),
    "e-override-idx-plus-one": ("obj_role.c", [("k_over[i].idx == idx)", "k_over[i].idx == idx + 1)")], "host_obj_role_test.c"),
    "f-gb-row-loses-bit8": ("gb_maplist2.c", [("*pid = (uint16_t)(0x100u | b[0]);", "*pid = (uint16_t)b[0];")], "host_gbmaplist2_test.c"),
    "f2-gb1-row-loses-bit8": ("gb_maplist1.c", [("r->id = (uint16_t)(0x100u | ob->obj[i].raw[0]);", "r->id = (uint16_t)ob->obj[i].raw[0];")], "host_gbmaplist1_test.c"),
    "g-pool-word-collides": ("obj_role.c", [('"Berry wife\\0"', '"Berry Maste\\0"')], "host_obj_role_test.c"),
    "h-gml-name-ignores-roles": ("pdna_gbmaplist.c", [("!or_gb_person_name((int)c->L.gtab - 1,", "1 || !or_gb_person_name((int)c->L.gtab - 1,")], "s"),
    "i-ml-row-gfx-inlined": ("rom_maplist.c", [("__attribute__((noinline))\nbool ml_row_gfx(", "bool ml_row_gfx(")], "s"),
    "j-role-before-ident": ("rom_maplist.c", [("if (c->ident != ROM_ID_RETAIL || tab < 0 || ML_ROW_CLASS(r) == ML_C_OBJECT) return false;\n  const char* w = or_named(tab, m->group, m->num, (uint8_t)r->idx);",
                                                 "const char* w = or_named(tab, m->group, m->num, (uint8_t)r->idx);\n  if (c->ident != ROM_ID_RETAIL || tab < 0 || ML_ROW_CLASS(r) == ML_C_OBJECT) return false;")], "s"),
}
ALL = tuple(FILES) + ("obj_role.c",)
print("mutants:")
(ROOT / "tmp").mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
    for name, (f, reps, kind) in MUTANTS.items():
        txt = (SRCDIR / f).read_text()
        bad = [o for o, _ in reps if txt.count(o) != 1]
        if bad:
            check(False, f"mutant {name}: target text occurs {[txt.count(o) for o, _ in reps]} times")
            continue
        for o, n in reps:
            txt = txt.replace(o, n)
        d = Path(td) / name
        d.mkdir()
        if kind == "s":
            for g in FILES:
                (d / g).write_text(txt if g == f else T[g])
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(d)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (pins rc={rc})")
            continue
        wants_rom = "WANTS_ROM_ARGV" in (ROOT / "tests" / kind).read_text()
        if wants_rom and not ROMS:
            print(f"  mutant {name}: SKIP (no ROM)")
            continue
        (d / "source").mkdir()
        for s in glob.glob(str(SRCDIR / "*")):
            os.symlink(s, d / "source" / os.path.basename(s))
        os.remove(d / "source" / f)
        (d / "source" / f).write_text(txt)
        os.symlink(ROOT / "tests", d / "tests")
        for extra in ("assets",):
            if (ROOT / extra).exists():
                os.symlink(ROOT / extra, d / extra)
        exe = d / "t"
        line = cc_line(kind)
        line[line.index("-o") + 1] = str(exe)
        line = [w if w in ("-o", "-std=c11", "-Wall", "-Wextra") else w for w in line]
        cc = subprocess.run(line + ["-w"], capture_output=True, text=True, cwd=str(d))
        if cc.returncode:
            check(False, f"mutant {name}: does not build: {cc.stderr[:300]}")
            continue
        r = subprocess.run([str(exe)] + (ROMS if wants_rom else []), capture_output=True, text=True, cwd=str(d), env=dict(os.environ, ROMS=ROMDIR))
        check(r.returncode == 1, f"mutant {name} -> RED ({kind} rc={r.returncode})")

print("host_b513_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
