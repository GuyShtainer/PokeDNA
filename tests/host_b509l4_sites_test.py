#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B509-L4 pin: the one-time gift re-give. Source pins on the code the host cannot compile (pdna_map.c: the panel's kind and the
flip's re-check; the one write path) and on rom_maplist.c (the extras dedupe/lock). With --mutants every behaviour has a named
mutant applied to a scratch copy of the REAL source: the C ones are rebuilt with tests/host_gift_test.c against every ROM found
and must go RED; the pdna_map.c / source ones must fail this file's pins.
Usage: host_b509l4_sites_test.py [source-dir]   |   --mutants"""
import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402
import glob, os, re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
ROMS = sorted(glob.glob(str(pdna_paths.roms_dir()) + "/*.gba"))
FILES = ("pdna_map.c", "rom_maplist.c", "rom_gift.c")
T = {f: (SRCDIR / f).read_text() for f in FILES}
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(f, sig, n=1500):
    i = T[f].index(sig)
    return T[f][i:i + n]


pm = T["pdna_map.c"]
flip = body("pdna_map.c", "static bool ml3_flip(")
flip = flip[:flip.index("return true;")]
kind_fn = body("pdna_map.c", "static int ml3_sw_kind(", 500)
gk = body("pdna_map.c", "ml3_gift_kind(const Ml3* c, const MlRow* r) {", 500)
check("ML_ROW_CLASS(r) == ML_C_GIFT && ml3_gift_kind(c, r) >= ML_SW_EXPLAIN_FROM) return false;" in flip
      and flip.index("ml3_gift_kind") < flip.index("map_flag_toggle"), "flip: a refused one-time gift never reaches map_flag_toggle (re-check at the flip)")
check("list == ML_LIST_PEOPLE && ML_ROW_CLASS(r) == ML_C_GIFT) return ml3_gift_kind(c, r);" in kind_fn, "panel: a People GIFT row's kind is the walk's verdict")
check("if (ml_is_daily(c->v->rc->kind, r->flag)) return ML_SW_GIFT_DAILY;" in gk and "rom_gift_row_kind(" in gk and gk.index("rmbl_pause();") < gk.index("rom_gift_row_kind(") < gk.index("rmbl_resume();"),
      "panel: daily stays DAILY; the ROM read is bracketed by rmbl_pause/resume")
check(len(re.findall(r"map_flag_toggle\(", pm)) == 3 and "if (!map_flag_toggle(c->v, c->mask, r->flag)) return false;" in flip,
      "write path: map_flag_toggle is the only flag write (its definition, the old flag view, ml3_flip); no new write path")
check("c->rows[j].flag == tail[i].flag" in pm, "extras dedupe compares the flag too (one person, several gifts)")
mlc = T["rom_maplist.c"]
check("extras_row(&out[n], map_index, i, g[k].flag, ML_C_GIFT, text, grp);" in mlc and "rom_gift_flag_ok(c->kind, g[k].flag, o->flag_id)" in mlc,
      "extras: the row's flag is the gift flag (never the hide flag), and passes rom_gift_flag_ok")

check("k_len" not in T["rom_gift.c"] and "rom_script_cmd_len(c, w, p->pc, op)" in T["rom_gift.c"], "B509-R1: rom_gift.c walks with rom_script.c's one opcode-length table (no copy)")
check("noinline)) walk_path(" in T["rom_gift.c"] and "noinline)) extras_object(" in mlc and "noinline)) extras_map(" in mlc, "B509-R1: the frame cap (160 B): the walker and the extras builders stay out of line")

C_CC = ["source/rom_script.c", "source/rom_map.c", "source/rom_trainer.c", "source/rom_maplist.c", "source/rom_gift.c",
        "source/obj_group.c", "source/obj_role.c", "source/ml_tabs.c", "source/data_tables.c", "source/gen3_flags.c", "source/gen3_items.c"]
G = "rom_gift.c"
# name: (file, [(old, new), ...], kind)   kind c = rebuild host_gift_test and expect RED; s = expect this file's pins to fail
MUTANTS = {
    "hide-flag-chosen-as-lock": ("rom_maplist.c", [("extras_row(&out[n], map_index, i, g[k].flag, ML_C_GIFT, text, grp);", "extras_row(&out[n], map_index, i, o->flag_id ? o->flag_id : g[k].flag, ML_C_GIFT, text, grp);")], "c"),
    "flag-ok-allows-hide-flag": (G, [("(hide == 0 || flag != hide)", "1")], "c"),
    "flag-ok-allows-temp-flag": (G, [("return flag >= 0x20u && flag <", "return flag >= 0u && flag <")], "c"),
    "flag-ok-allows-daily-flag": (G, [("&& !ml_is_daily(kind, flag) && (hide", "&& (hide")], "c"),
    "key-item-gives-once": (G, [("else if (pk_item_pocket(g[i].item) == POCKET_KEY) wy |= RG_W_KEY;", "")], "c"),
    "hm-gives-once": (G, [("else if (g[i].item >= 339u && g[i].item <= 346u) wy |= RG_W_HM;", "")], "c"),
    "unresolved-item-gives-once": (G, [("else if (g[i].item == 0 || g[i].item > 376u) wy |= RG_W_ITEM;", "")], "c"),
    "givemon-is-plain-once": (G, [("else k = ML_SW_GIFT_MON; }", "else k = ML_SW_GIFT_ONCE; }")], "c"),
    "mon-from-var-named": (G, [("if (g[i].item == 0 || g[i].item >= 0x4000u) wy |= RG_W_ITEM; else k", "k")], "c"),
    "var-write-accepted": (G, [("p->taint |= RG_T_VAR;", ";")], "c"),
    "flag-write-accepted": (G, [("p->taint |= RG_T_FLAG;", ";")], "c"),
    "second-give-accepted": (G, [("if (p->gave) { p->taint |= RG_T_MULTI; return; }", "if (p->gave) { return; }")], "c"),
    "set-before-give-counts": (G, [("p->gave && !p->setf && f >= 0x20u", "!p->setf && f >= 0x20u")], "c"),
    "taint-ignored-in-class": (G, [("if (wy) k = ML_SW_NO_GIFT;\n    else if", "if (0) k = ML_SW_NO_GIFT;\n    else if")], "c"),
    "goto-if-target-not-walked": (G, [("if (ok && rom_ptr_ok(c, d) && na < GIFT_ALTS) {", "if (0) {")], "c"),
    "route101-bag-is-a-gift": (G, [("} else if (op == 0x09) {", "} else if (op == 0x09 || op == 0x25) {"), ("(f == p->g0 || f == p->g1)", "1")], "c"),
    "flip-without-recheck": ("pdna_map.c", [("&& ml3_gift_kind(c, r) >= ML_SW_EXPLAIN_FROM) return false;", "&& 0) return false;")], "s"),
    "panel-kind-ignores-walk": ("pdna_map.c", [("list == ML_LIST_PEOPLE && ML_ROW_CLASS(r) == ML_C_GIFT) return ml3_gift_kind(c, r);", "0) return ml3_gift_kind(c, r);")], "s"),
    "dedupe-without-flag": ("pdna_map.c", [("c->rows[j].flag == tail[i].flag", "1")], "s"),
    "rom-read-unbracketed": ("pdna_map.c", [("  rmbl_pause();\n  int kind = rom_gift_row_kind", "  int kind = rom_gift_row_kind")], "s"),
}
if "--mutants" in sys.argv:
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
            if not ROMS:
                print(f"  mutant {name}: SKIP (no ROM)")
                continue
            (d / "source").mkdir()
            for s in glob.glob(str(SRCDIR / "*")):
                os.symlink(s, d / "source" / os.path.basename(s))
            os.remove(d / "source" / f)
            (d / "source" / f).write_text(txt)
            exe = d / "t"
            cc = subprocess.run(["cc", "-std=c11", "-w", "-I", str(d / "source"), str(ROOT / "tests/host_gift_test.c")]
                                + [str(d / c) for c in C_CC] + ["-o", str(exe)], capture_output=True, text=True)
            if cc.returncode:
                check(False, f"mutant {name}: does not build: {cc.stderr[:200]}")
                continue
            r = subprocess.run([str(exe)] + ROMS, capture_output=True, text=True)
            check(r.returncode == 1, f"mutant {name} -> RED (host_gift_test rc={r.returncode})")

print("host_b509l4_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
