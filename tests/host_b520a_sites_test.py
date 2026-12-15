#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B520-A pin: long panel names slide, twins keep " N", Emerald rival overrides. Source pins on pdna_maplist.c (the code the host cannot
compile) plus, with --mutants, every named mutant of the real sources applied to a scratch copy: the C pins are rebuilt with the host
tests named in their kind and must go RED; the source mutants must fail this file's pins.
Usage: host_b520a_sites_test.py [source-dir]   |   --mutants"""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"


def fn_body(txt, sig):
    i = txt.index(sig)
    j = txt.index("\n}\n", i)
    return txt[i:j]


def pins(src):
    """Return the failure strings of the source pins on the source dir `src`."""
    f = []
    ml = (Path(src) / "pdna_maplist.c").read_text()
    def check(ok, msg):
        if not ok: f.append(msg)
    check(re.search(r"static __attribute__\(\(noinline\)\) void ml_twins\(MlScreen\* m, int n\)", ml) is not None, "ml_twins is noinline")
    tw = fn_body(ml, "void ml_twins(")
    check("uint32_t h[ML_TWIN_MAX];" in tw and "k < n && k < ML_TWIN_MAX" in tw, "ml_twins: the fill loop keeps the ML_TWIN_MAX bound")
    check("if (n > ML_TWIN_MAX) { memset(m->twin, 0, sizeof m->twin); return; }" in tw and tw.index("if (n > ML_TWIN_MAX) { memset(m->twin, 0, sizeof m->twin); return; }") < tw.index("uint32_t h[ML_TWIN_MAX];"), "ml_twins zeroes m->twin and returns first when n > ML_TWIN_MAX (no stale ords)")
    check("mlf_twin_ords(h, n < 0 ? 0 : n, m->twin" in tw and "ml_ascii_fold(name)" in tw and "mlf_name_hash(name, place)" in tw, "ml_twins hashes the folded name and place")
    check(len(re.findall(r"\bml_twins\(m, n\);", ml)) == 2, "ml_twins is called exactly twice")
    lscr = fn_body(ml, "static bool list_screens(")
    pan = fn_body(ml, "int maplist_panel(")
    check(len(re.findall(r"\bml_twins\(m, n\);", lscr)) == 1 and "n = m->ops->open_list(" in lscr.split("ml_twins(m, n);")[0].rsplit("if (!keep)", 1)[-1], "list_screens calls ml_twins right after open_list")
    check(len(re.findall(r"\bml_twins\(m, n\);", pan)) == 1 and pan.index("ml_twins(m, n);") < pan.index("ops->idx_buf(") + 400, "maplist_panel calls ml_twins once, in the n block")
    check("ml_twins" not in fn_body(ml, "static int pnl_open(") and "ml_twins" not in fn_body(ml, "static int pnl_counts("), "never in pnl_open / pnl_counts")
    row = fn_body(ml, "static __attribute__((noinline)) void pnl_row(")
    check("mlf_row(out, (int)sizeof out, name, word, mlf_twin_get(m->twin, k), -1);" in row, "pnl_row passes the row's twin ord and a static cut")
    check("sl1" not in ml, "no Mode-3 slide window state (MlScreen.sl1 is gone)")
    lr = fn_body(ml, "static void list_row(")
    check("mlf_twin_get(m->twin, k)" in lr and "ui_ptext_w(suf)" in lr and "PDNA_ML_NAME_W - sw" in lr, "list_row fits the name before the pinned suffix")
    sl = fn_body(ml, "void pnl_slide(")
    check(sl.count("pnl_put(") == 1 and "PDNA_A2_ROW0 + pos" in sl and "PDNA_A2_NAME" in sl, "pnl_slide draws only the cursor row's name cells")
    check("pnl_all(" not in sl and "pnl_lines(" not in sl and "pnl_clear(" not in sl and "env->erase(" not in sl and "pnl_slfill(" not in sl, "pnl_slide has no whole-screen repaint (no erase, no swkind, no gift-script walk)")
    # B520-FIX2: the Mode-3 stage (VRAM hole), snapshot before the name ink, restore (not repaint) in the slide step
    check("#define ML_SLIDE_STAGE_OFF 0x13B00u" in ml and "(MEM_VRAM + ML_SLIDE_STAGE_OFF)" in ml, "stage address 0x06013B00 (named constant)")
    check("#define ML_SLIDE_PX    (PDNA_A2_NAME * 8)" in ml and "#define ML_SLIDE_BYTES (ML_SLIDE_PX * 8 * 2)" in ml, "stage size = 9 cells x 8 rows x 2 B = 1,152")
    check("_Static_assert(ML_SLIDE_STAGE_OFF + ML_SLIDE_BYTES <= 0x14000u" in ml and "_Static_assert(ML_SLIDE_STAGE_OFF >= 0x12C00u + 3840u" in ml, "static asserts: below the OBJ tiles, above LZBLOB_STAGE")
    lz = (Path(src) / "lzblob.c").read_text()
    check("#define LZBLOB_STAGE ((uint16_t*)(MEM_VRAM + 240 * 160 * 2))" in lz and "3840" in ml, "LZBLOB_STAGE is still 0x12C00 (the hole's lower bound)")
    check("if (sel && env->erase) pnl_snap(pos);" in row and row.index("pnl_snap(pos)") < row.index("pnl_put(env, m->ctx, 1, cy, out + 1"), "pnl_row snapshots the cursor row's backdrop before the name ink")
    check("if (env->erase) pnl_unsnap(pos);" in sl and sl.index("pnl_unsnap(pos)") < sl.index("pnl_put("), "pnl_slide restores the field from the stage, then inks")
    check("memcpy16(ML_SLIDE_STAGE + y * ML_SLIDE_PX, fb + y * 240, ML_SLIDE_PX)" in fn_body(ml, "void pnl_snap(") and "memcpy16(fb + y * 240, ML_SLIDE_STAGE + y * ML_SLIDE_PX, ML_SLIDE_PX)" in fn_body(ml, "void pnl_unsnap("), "snap/unsnap copy the 72 px field row by row")
    # the tick: after pnl_vsync, behind the reading guard, draws only when the offset changes
    a = pan.index("pnl_vsync(env, ctx);\n      if (")
    tick = pan[a:pan.index("u16 hit = key_hit(")]
    check("!flashcartio_is_reading && sl.len > sl.fld" in tick, "the tick is behind !flashcartio_is_reading")
    check("env->erase" not in tick, "the tick runs on every view (Mode-3 slides too)")
    check("sl.t++;" in tick and "mlf_slide_off(sl.len, sl.fld, sl.t, PDNA_A2_SLIDE_PAUSE, PDNA_A2_SLIDE_STEP)" in tick, "the tick advances t and reads the slide offset")
    check("if (o != sl.off) { sl.off = o; pnl_slide(m, env, cur - top, &sl); }" in tick, "the tick draws only on an offset change")
    # every redraw refills sl (t = off = 0)
    lines = pan.split("\n")
    nred = 0
    for i, ln in enumerate(lines):
        if re.search(r"\bpnl_(all|lines)\(m, env", ln):
            nred += 1
            check(any("pnl_slfill(m, cur, n, &sl);" in x for x in lines[max(0, i - 3):i]), f"redraw line {i}: pnl_slfill precedes the redraw")
    check(nred == 5, f"maplist_panel has 5 redraw sites (got {nred})")
    fill = fn_body(ml, "void pnl_slfill(")
    check("sl->fld -= sl->ord > 9 ? 3 : 2;" in fill, "pnl_slfill: the field is 3 cells narrower for a two-digit ord, 2 for one digit")
    check("sl->t = 0" in fill and "sl->off = 0" in fill, "pnl_slfill resets t and off")
    lay = (Path(src) / "pdna_layout.h").read_text()
    check("PDNA_A2_SLIDE_PAUSE     60" in lay and "PDNA_A2_SLIDE_STEP      12" in lay and "PDNA_A2_NAME            9 " in lay, "layout: name 9, pause 60, step 12")
    check("uint8_t      twin[ML_TWIN_MAX / 2];" in ml and ml.index("twin[ML_TWIN_MAX / 2]") > ml.index("started;"), "MlScreen.twin sits at the end")
    # B520 finisher: gml_place / gml_name (siprintf ignores the cap) must format into a local and copy at most cap - 1, or a 4-byte caller
    # buffer ("10.15" is 6 bytes) smashes the panel's saved registers on the Game Boy views (the DOWN-key hang)
    gm = (Path(src) / "pdna_gbmaplist.c").read_text()
    gp = fn_body(gm, "static void gml_place(")
    gn = fn_body(gm, "static void gml_name(")
    check("siprintf(dst" not in gp and "siprintf(t, k_gml_place_fmt" in gp and "memcpy(dst, t, n);" in gp and "if (n > (size_t)cap - 1) n = (size_t)cap - 1;" in gp, "gml_place formats into a local, copies at most cap - 1 (memcpy, explicit length)")
    check(gp.endswith("\n  dst[cap - 1] = 0;"), "gml_place ends dst at cap - 1")
    check("siprintf(dst" not in gn and gn.count("siprintf(t,") == 3 and "strncpy(dst, t, (size_t)cap - 1)" in gn, "gml_name formats into a local, copies cap - 1")
    check(gn.endswith("\n  dst[cap - 1] = 0;"), "gml_name ends dst at cap - 1")
    g1 = (Path(src) / "pdna_gbmaplist1.c").read_text()
    g1p = fn_body(g1, "static void g1l_place(")
    g1n = fn_body(g1, "static void g1l_name(")
    check("siprintf(dst" not in g1p and "siprintf(t, k_g1l_place_fmt" in g1p and "memcpy(dst, t, n);" in g1p and "if (n > (size_t)cap - 1) n = (size_t)cap - 1;" in g1p, "g1l_place formats into a local, copies at most cap - 1 (memcpy, explicit length)")
    check(g1p.endswith("\n  dst[cap - 1] = 0;"), "g1l_place ends dst at cap - 1")
    check("siprintf(dst" not in g1n and g1n.count("siprintf(t,") == 3 and "strncpy(dst, t, (size_t)cap - 1)" in g1n, "g1l_name formats into a local, copies cap - 1")
    check(g1n.endswith("\n  dst[cap - 1] = 0;"), "g1l_name ends dst at cap - 1")
    return f


# name, file, old, new, kind  (kind: 'src' -> this file's pins; else the host test that must go RED)
MUT = [
 ("a singletons numbered", "ml_panelfmt.c", "    if (!twin) continue;\n", "", "mlpanelfmt"),
 ("b hash ignores place", "ml_panelfmt.c", "for (int i = 0; place && place[i] && i < 64; i++) { h ^= (uint8_t)place[i]; h *= 16777619u; }", "", "mlpanelfmt"),
 ("c ords not zeroed for n > 64", "ml_panelfmt.c", "n > ML_TWIN_MAX || ", "", "mlpanelfmt"),
 ("d call removed from maplist_panel", "pdna_maplist.c", "    if (n > cap) n = cap;\n    ml_twins(m, n);\n", "    if (n > cap) n = cap;\n", "src"),
 ("e call removed from list_screens", "pdna_maplist.c", "      ml_twins(m, n);\n    }\n    keep = false;", "    }\n    keep = false;", "src"),
 ("f pnl_row passes ord 0", "pdna_maplist.c", "name, word, mlf_twin_get(m->twin, k), -1)", "name, word, 0, -1)", "src"),
 ("g ml_twins inlined", "pdna_maplist.c", "static __attribute__((noinline)) void ml_twins(", "static void ml_twins(", "src"),
 ("h rival mask includes Ruby", "obj_role.c", "{ 1u << OG_T_EMERALD,", "{ 3u,", "obj_role"),
 ("j twin_get off by one", "ml_panelfmt.c", "return (nib[k >> 1] >> ((k & 1) * 4)) & 15;", "return (nib[(k + 1) >> 1] >> ((k & 1) * 4)) & 15;", "mlpanelfmt"),
 ("k cut ignores suffix length", "ml_panelfmt.c", "  nf = field - sl;", "  nf = field;", "mlpanelfmt"),
 ("l fill loop drops the 64 bound", "pdna_maplist.c", "k < n && k < ML_TWIN_MAX", "k < n", "src"),
 ("m slide stops at span-1", "ml_panelfmt.c", "if (t < p) return (int)span;", "if (t < p) return (int)span - 1;", "mlpanelfmt"),
 ("n no end pause", "ml_panelfmt.c", "if (t < p) return (int)span;", "if (0) return (int)span;", "mlpanelfmt"),
 ("o window overwrites the suffix", "ml_panelfmt.c", "for (; n < nf && name[off + n]; n++)", "for (; n < field && name[off + n]; n++)", "mlpanelfmt"),
 ("p offset not reset on cursor move", "pdna_maplist.c", "          pnl_slfill(m, cur, n, &sl);                 /* B520: the new row's slide state first, so the paint below never cuts it with the old row's offset */\n", "", "src"),
 ("s Mode-3 views never slide", "pdna_maplist.c", "      if (!flashcartio_is_reading && sl.len > sl.fld) {", "      if (!env->erase && !flashcartio_is_reading && sl.len > sl.fld) {", "src"),
 ("fa stage runs into the OBJ tiles", "pdna_maplist.c", "#define ML_SLIDE_STAGE_OFF 0x13B00u", "#define ML_SLIDE_STAGE_OFF 0x13E00u", "src"),
 ("fb stage overlaps LZBLOB_STAGE", "pdna_maplist.c", "#define ML_SLIDE_STAGE_OFF 0x13B00u", "#define ML_SLIDE_STAGE_OFF 0x13000u", "src"),
 ("fc snapshot after the name ink", "pdna_maplist.c", "  if (sel && env->erase) pnl_snap(pos);          /* B520-FIX2: backdrop only, before the name ink */\n  pnl_put(env, m->ctx, 1, cy, out + 1, PDNA_A2_NAME + 1, sel ? MLF_C_AMBER : MLF_C_WHITE);", "  pnl_put(env, m->ctx, 1, cy, out + 1, PDNA_A2_NAME + 1, sel ? MLF_C_AMBER : MLF_C_WHITE);\n  if (sel && env->erase) pnl_snap(pos);", "src"),
 ("fd slide step does not restore", "pdna_maplist.c", "  if (env->erase) pnl_unsnap(pos);\n", "", "src"),
 ("ff snap copies half a row (memcpy16 counts halfwords)", "pdna_maplist.c", "fb + y * 240, ML_SLIDE_PX);\n}\nstatic", "fb + y * 240, ML_SLIDE_PX / 2);\n}\nstatic", "src"),
 ("fg unsnap restores half a row", "pdna_maplist.c", "ML_SLIDE_STAGE + y * ML_SLIDE_PX, ML_SLIDE_PX);\n}\n\n", "ML_SLIDE_STAGE + y * ML_SLIDE_PX, ML_SLIDE_PX / 2);\n}\n\n", "src"),
 ("fe slide step repaints everything", "pdna_maplist.c", "  if (env->erase) pnl_unsnap(pos);\n", "  if (env->erase) pnl_all(m, env, (PnlPlace){0,0,0}, 0, 0, 0);\n", "src"),
 ("x slfill after the redraw (old order)", "pdna_maplist.c", "        pnl_slfill(m, cur, n, &sl);\n        pnl_all(m, env, pnl_place(env, ctx), top, cur, n);\n      }\n    }", "        pnl_all(m, env, pnl_place(env, ctx), top, cur, n);\n        pnl_slfill(m, cur, n, &sl);\n      }\n    }", "src"),
 ("y ml_twins keeps stale ords for n > 64", "pdna_maplist.c", "  if (n > ML_TWIN_MAX) { memset(m->twin, 0, sizeof m->twin); return; }   /* more rows than the hash array: no twin marks, never stale ones */\n", "", "src"),
 ("z slfill field ignores two-digit ords", "pdna_maplist.c", "sl->fld -= sl->ord > 9 ? 3 : 2;", "sl->fld -= 2;", "src"),
 ("aa gml_name drops the end guard", "pdna_gbmaplist.c", "{ strncpy(dst, t, (size_t)cap - 1); }\n  dst[cap - 1] = 0;\n}\n\nstatic void gml_place", "{ strncpy(dst, t, (size_t)cap - 1); }\n}\n\nstatic void gml_place", "src"),
 ("ab gml_place drops the end guard", "pdna_gbmaplist.c", "  dst[n] = 0;\n  dst[cap - 1] = 0;\n", "  dst[n] = 0;\n", "src"),
 ("ac g1l_name drops the end guard", "pdna_gbmaplist1.c", "  dst[cap - 1] = 0;\n}\n\nstatic void g1l_place", "}\n\nstatic void g1l_place", "src"),
 ("ad g1l_place drops the end guard", "pdna_gbmaplist1.c", "  dst[n] = 0;\n  dst[cap - 1] = 0;\n", "  dst[n] = 0;\n", "src"),
 ("q guard removed", "pdna_maplist.c", "!flashcartio_is_reading && sl.len > sl.fld", "sl.len > sl.fld", "src"),
 ("t gml_place writes dst unbounded", "pdna_gbmaplist.c", "siprintf(t, k_gml_place_fmt", "siprintf(dst, k_gml_place_fmt", "src"),
 ("u gml_name person writes dst unbounded", "pdna_gbmaplist.c", "siprintf(t, k_gml_person_fmt", "siprintf(dst, k_gml_person_fmt", "src"),
 ("v g1l_place writes dst unbounded", "pdna_gbmaplist1.c", "siprintf(t, k_g1l_place_fmt", "siprintf(dst, k_g1l_place_fmt", "src"),
 ("w g1l_name person writes dst unbounded", "pdna_gbmaplist1.c", "siprintf(t, k_g1l_person_fmt", "siprintf(dst, k_g1l_person_fmt", "src"),
 ("r redraw every frame", "pdna_maplist.c", "if (o != sl.off) { sl.off = o;", "if (1) { sl.off = o;", "src"),
]
CC = {
 "mlpanelfmt": "cc -std=c11 -Wall -Wextra -I {s} {t}/host_mlpanelfmt_test.c {s}/ml_panelfmt.c {s}/rom_script.c {s}/rom_map.c {s}/rom_trainer.c {s}/rom_maplist.c {s}/rom_gift.c {s}/obj_group.c {s}/obj_role.c {s}/ml_tabs.c {s}/data_tables.c {s}/gen3_flags.c {s}/gen3_items.c -o {o}",
 "obj_role": "cc -std=c11 -Wall -Wextra -I {s} {t}/host_obj_role_test.c {s}/obj_role.c {s}/obj_group.c -o {o}",
}


def run_c(kind, s, t, tmp):
    o = os.path.join(tmp, "bin_" + kind)
    r = subprocess.run(CC[kind].format(s=s, t=t, o=o), shell=True, capture_output=True, text=True)
    if r.returncode != 0:
        return False, "compile error"
    r = subprocess.run([o], capture_output=True, text=True)
    return r.returncode == 0 and " 0 failed" in r.stdout, r.stdout.strip().splitlines()[-1] if r.stdout else ""


def mutants():
    bad = 0
    tmp = tempfile.mkdtemp(prefix="b520mut_")
    try:
        sc = os.path.join(tmp, "source")
        os.makedirs(sc)
        for p in SRCDIR.iterdir():
            if p.is_file() and p.suffix in (".c", ".h"):
                shutil.copy(p, sc)
        for name, fl, old, new, kind in MUT:
            fp = Path(sc) / fl
            orig = fp.read_text()
            if orig.count(old) < 1:
                print(f"  mutant {name}: pattern not found FAIL"); bad += 1; continue
            fp.write_text(orig.replace(old, new))
            if kind == "src":
                red = bool(pins(sc))
                note = ""
            else:
                ok, note = run_c(kind, sc, str(ROOT / "tests"), tmp)
                red = not ok
            fp.write_text(orig)
            print(f"  mutant {name}: {'RED' if red else 'SURVIVED'} {note}")
            bad += 0 if red else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return bad


if "--mutants" in sys.argv:
    sys.exit(1 if mutants() else 0)
fl = pins(SRCDIR)
for m in fl:
    print("  FAIL", m)
print("host_b520a_sites_test:", "FAIL" if fl else "all checks passed")
sys.exit(1 if fl else 0)
