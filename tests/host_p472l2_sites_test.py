#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p472l2_sites_test.py -- P472 L2 site pins (row AU1-13: the legality box sweep is sized to the box).
Text-level (pdna_main.c / pdna_gen12.c do not build on the host). Optional argv[1] = a tree root (mutation runs).
`--mutants` also runs every named mutant on a scratch tree under tmp/ (each must go RED)."""
import re, shutil, subprocess, sys, tempfile
from pathlib import Path
_ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
HERE = Path(__file__).resolve().parent.parent
ROOT = Path(_ARGS[0]) if _ARGS else HERE
R = ROOT / "source"
def code(p):
    s = (R / p).read_text()
    s = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)
def func(src, head):
    i = src.index(head); j = src.index("{", i); d = 0
    for k in range(j, len(src)):
        d += (src[k] == "{") - (src[k] == "}")
        if d == 0: return src[i:k + 1]
    raise SystemExit("unbalanced " + head)
def norm(s): return re.sub(r"\s+", " ", s)
fails = []
leg, main, g12, app, hdr = (code(f) for f in ("pdna_legality.c", "pdna_main.c", "pdna_gen12.c", "pdna_app.h", "pdna_legality.h"))
# 1. the sweep and its help take the cell count; no literal 30 / BOX_SLOTS bound is left in them
sw = func(leg, "static int sweep_screen(")
if "int ncells" not in sw.split("{")[0]: fails.append("sweep_screen has no ncells parameter")
if not re.search(r"for \(int s = 0; s < ncells; s\+\+\)", sw): fails.append("sweep_screen: the cell loop is not bounded by ncells")
for bad in ("BOX_SLOTS",):
    if re.search(r"\b%s\b" % bad, re.sub(r"SwHit hit\[BOX_SLOTS\];", "", sw)): fails.append("sweep_screen still mentions " + bad)
for want in ('"Checking %d of %d...", s + 1, ncells', "(s + 1) * 176 / ncells", '"%d of %d flagged", nhit, ncells', '"%d checked, all passed the fast checks.", nchecked'):
    if want not in sw: fails.append("sweep_screen: missing " + want)
# B560: the sweep counts CANNOT TELL, and a sweep that opens another Pokemon drops the old pick.
if "== pk2_grade_rank(PK2_CANNOT_TELL)) ncant++" not in sw: fails.append("sweep_screen: CANNOT TELL cells are not counted")
opens = leg[leg.find("sweep_screen(block, box"):]
if "picked = false;" not in opens[:1000]: fails.append("the sweep opens another Pokemon but keeps the old pick")
hf = func(leg, "static void help_screen(")
if "int ncells" not in hf.split("{")[0] or "R sweeps all %d cells of this box" not in hf or "ncells);" not in hf: fails.append("help_screen does not print ncells")
# 1b. B560 A2 / B562 S3: the sweep picks each cell's source BEFORE any Gen-3 decode (call order pinned)
if "cell_native(" not in sw or sw.index("cell_native(") > sw.index("pk_decode_mon("): fails.append("sweep_screen: cell_native must come before pk_decode_mon")
if re.search(r"\b30 cells\b", leg): fails.append("pdna_legality.c: a literal '30 cells' is left in code")
# 2. the _n entry point; the old one is a wrapper passing 30
if "int pdna_legality_show_box_n(const PkMon* m, const uint8_t* block, int box, int slot, int ncells);" not in norm((R / "pdna_legality.h").read_text()):
    fails.append("pdna_legality.h: show_box_n prototype missing")
wf = norm(func(leg, "int pdna_legality_show_box("))
if "return pdna_legality_show_box_n(m, block, box, slot, BOX_SLOTS);" not in wf: fails.append("show_box is not the BOX_SLOTS wrapper (Gen 3 must stay 30)")
nf = func(leg, "int pdna_legality_show_box_n(")
if "sweep_screen(block, box, cur_slot, &R, ncells)" not in nf or "help_screen(has_box ? ncells : 0)" not in nf: fails.append("show_box_n does not hand ncells to sweep and help")
if not re.search(r"ncells < 1 \|\| ncells > BOX_SLOTS\) ncells = BOX_SLOTS", nf): fails.append("show_box_n does not clamp ncells to 1..30")
if "SwHit hit[BOX_SLOTS];" not in sw: fails.append("hit[] is no longer sized for the Gen-3 maximum")
# 3. the getter: only the GB page buffer answers; the Bank's g_bankbuf / PC / NULL answer 0
gf = norm(func(g12, "int app_gb_block_capacity("))
if "if (!g_m || !block || block != g_m->recs) return 0;" not in gf: fails.append("app_gb_block_capacity: not guarded to block == g_m->recs (the Bank must stay 30)")
if "gb_list_capacity(" not in gf or "g_m->loaded" not in gf or "return cap > 0 ? cap : 0;" not in gf: fails.append("app_gb_block_capacity: not gb_list_capacity of the loaded box, 0 on failure")
if "int app_gb_block_capacity(const uint8_t* block);" not in norm(app): fails.append("pdna_app.h: prototype missing")
if g12.index("int app_gb_block_capacity(") < g12.index("uint8_t app_gb_session_gen(") or g12.index("int app_gb_block_capacity(") > g12.index("static bool gbsrc_can_boxops(int box)"):
    fails.append("getter is not next to app_gb_session_gen in the GBA-only section")
ps = g12.index("#ifndef PDNA_GEN12_HOST", g12.index("static const BoxXferOps k_gb_xfer = "))
# 4. the caller: GB capacity for a GB block, 30 otherwise; party and native keep their single report
af = norm(func(main, "case A_LEGAL:") if False else main[main.index("case A_LEGAL:"):main.index("case A_ORIGINAL:")])
if "if (native) { pdna_legality_show_cell(&m0, rec); return false; }" not in af: fails.append("A_LEGAL: the native single report (#271) is gone")
if "int cap = is_party ? 0 : app_gb_block_capacity(block);" not in af: fails.append("A_LEGAL: cap is not app_gb_block_capacity(block) (0 for a party mon)")
if "pdna_legality_show_box_n(&m0, is_party ? NULL : block, is_party ? -1 : box, slot, cap > 0 ? cap : G3_IN_BOX)" not in af: fails.append("A_LEGAL: not show_box_n with cap or G3_IN_BOX")
# 4b. the GB read-only path (the one a mounted GB session really takes: g_src_ro): the context is set, read by RO_LEGAL, cleared
if not re.search(r"static const uint8_t\* g_ro_leg_block;\s*static int\s+g_ro_leg_box, g_ro_leg_slot;", main): fails.append("pdna_main.c: the RO_LEGAL context statics are missing")
mf = norm(func(main, "bool app_mon_menu("))
i = mf.find("g_ro_leg_block = is_party ? 0 : block; g_ro_leg_box = box; g_ro_leg_slot = slot;")
j = mf.find("bool ro_changed = app_mon_menu_readonly(rec, is_party, &m0, false);")
if j < 0: j = mf.find("bool ro_changed = app_mon_menu_readonly(rec, is_party, &m0, RO_M_MON);")   # B562: the menu takes a mode
k = mf.find("g_ro_leg_block = 0; return ro_changed;")
if not (0 <= i < j < k): fails.append("app_mon_menu: context is not set, then the read-only call, then cleared (in that order)")
# B562: two more callers hand the box over the same way (a glitch cell; a read-only cart's Game Boy cell)
for set_, call in (("g_ro_leg_block = block; g_ro_leg_box = box; g_ro_leg_slot = slot;", "RO_M_GLITCH);"),
                   ("g_ro_leg_block = is_party ? 0 : block; g_ro_leg_box = box; g_ro_leg_slot = slot;", "RO_M_LOOK);")):
    if not re.search(re.escape(set_) + r" \(void\)app_mon_menu_readonly\(rec, is_party, &m0, " + re.escape(call) + r" g_ro_leg_block = 0;", mf):
        fails.append("app_mon_menu: %s not set, called, cleared" % call[:-2])
if mf.count("g_ro_leg_block = ") != 6: fails.append("app_mon_menu: g_ro_leg_block is assigned somewhere other than the three set/clear pairs")
rl = norm(main[main.index("case RO_LEGAL:"):main.index("case RO_G3ORIG:")])
if "int cap = (g_ro_leg_block && !ro_native) ? app_gb_block_capacity(g_ro_leg_block) : 0;" not in rl: fails.append("RO_LEGAL: cap is not guarded by context, non-native, app_gb_block_capacity")
if "if (cap > 0) (void)pdna_legality_show_box_n(m0, g_ro_leg_block, g_ro_leg_box, g_ro_leg_slot, cap); else pdna_legality_show(m0);" not in rl: fails.append("RO_LEGAL: not show_box_n(cap) else the single report")
# 5. a GB box is 20 on both generations; the Bank/Gen-3 constant is 30 (the numbers the arm relies on)
ge = (R / "gb_edit.c").read_text()
if "return gen == GB_GEN1 ? gen1_list_capacity(box) : g2_list_capacity(box);" not in ge: fails.append("gb_list_capacity changed")
if not re.search(r"#define G3_IN_BOX\s+30\b", (R / "gen3_box.h").read_text()):
    fails.append("G3_IN_BOX is not 30")
MUTANTS = {
    # name: (file, old, new); each is a key line of the sweep and must go RED
    "sweep-loop-fixed-30": ("pdna_legality.c", "for (int s = 0; s < ncells; s++) {", "for (int s = 0; s < BOX_SLOTS; s++) {"),
    "show_box-wrapper-not-30": ("pdna_legality.c", "return pdna_legality_show_box_n(m, block, box, slot, BOX_SLOTS);", "return pdna_legality_show_box_n(m, block, box, slot, 20);"),
    "ncells-clamp-removed": ("pdna_legality.c", "if (ncells < 1 || ncells > BOX_SLOTS) ncells = BOX_SLOTS;", ""),
    "capacity-getter-unguarded": ("pdna_gen12.c", "if (!g_m || !block || block != g_m->recs) return 0;", "if (!g_m || !block) return 0;"),
    "a_legal-cap-ignores-party": ("pdna_main.c", "int cap = is_party ? 0 : app_gb_block_capacity(block);", "int cap = app_gb_block_capacity(block);"),
    "ro_legal-ignores-native": ("pdna_main.c", "int cap = (g_ro_leg_block && !ro_native) ? app_gb_block_capacity(g_ro_leg_block) : 0;", "int cap = g_ro_leg_block ? app_gb_block_capacity(g_ro_leg_block) : 0;"),
}
if "--mutants" in sys.argv:
    print("mutants:")
    NEED = ("pdna_legality.c", "pdna_legality.h", "pdna_main.c", "pdna_gen12.c", "pdna_app.h", "gb_edit.c", "gen3_box.h")
    (HERE / "tmp").mkdir(exist_ok=True)
    bad = 0
    with tempfile.TemporaryDirectory(dir=str(HERE / "tmp")) as td:
        for name, (f, old, new) in MUTANTS.items():
            txt = (R / f).read_text()
            if txt.count(old) != 1:
                print(f"  mutant {name}: target occurs {txt.count(old)} times FAIL"); bad += 1; continue
            d = Path(td) / name / "source"
            d.mkdir(parents=True)
            for g in NEED:
                (d / g).write_text(txt.replace(old, new) if g == f else (R / g).read_text())
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(d.parent)], capture_output=True, text=True).returncode
            print(f"  mutant {name} -> {'RED' if rc == 1 else 'SURVIVED'} (rc={rc}) {'ok' if rc == 1 else 'FAIL'}")
            bad += rc != 1
    if bad:
        sys.exit(1)
if fails:
    print("FAIL"); [print(" -", f) for f in fails]; sys.exit(1)
print("host_p472l2_sites_test: ok")
