#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B514-F sites pin: the fruit-tree write paths (S4).  The ARM-side flips need tonc, so the host C tests cannot reach them; these are
source-text pins on pdna_gbmaplist.c (gml_probe, gml_flip) and pdna_gbmap2.c (gbmap2_flip):

  * a fruit key (>= GBML2_FRUIT_BASE) flips in gml_flip only when BOTH the daily and the fruit-tree fields read (fruit_ok and daily_ok);
    gml_probe fills fruit_ok from GBF_FRUIT_TREES_G2;
  * gbmap2_flip picks its probed field through gbml2_key_field and, for a fruit key, probes the daily field too;
  * gbml2_key_editable stays the one gate in both flips, and the texts the b509l2 / p472m1 sites tests pin are still present.
Usage: host_b514f_sites_test.py [source-dir]   |   --mutants  (each mutant is applied to a scratch copy of the REAL source and must go RED)."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
FILES = ("pdna_gbmaplist.c", "pdna_gbmap2.c")
T = {f: (SRCDIR / f).read_text() for f in FILES}
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", m.group(0), flags=re.S) if m else ""


gf, probe, mf = body("gml_flip", T["pdna_gbmaplist.c"]), body("gml_probe", T["pdna_gbmaplist.c"]), body("gbmap2_flip", T["pdna_gbmap2.c"])
check(bool(gf) and bool(probe) and bool(mf), "gml_flip, gml_probe and gbmap2_flip found")

# gml_probe / Gml
check("GBF_FRUIT_TREES_G2" in probe and re.search(r"c->fruit_ok\s*=\s*ft && gbs_read_field\(c->s, ft, &probe, 1\) == GBS_OK;", probe) is not None,
      "gml_probe fills fruit_ok by reading GBF_FRUIT_TREES_G2")
check(re.search(r"\bbool\s+fruit_ok;", T["pdna_gbmaplist.c"]) is not None, "Gml carries fruit_ok")
# gml_flip: fruit key -> daily_ok && fruit_ok; daily key -> daily_ok; else region_ok
gate = re.search(r"if \(!\((.*?)\)\) \{\n\s*msg_wait\(k_gml_edit_t", gf, re.S)
cond = re.sub(r"\s+", " ", gate.group(1)) if gate else ""
check(cond == "r->flag >= GBML2_FRUIT_BASE ? (c->daily_ok && c->fruit_ok) : r->flag >= GBML2_FLAGS ? c->daily_ok : c->region_ok",
      "gml_flip: fruit key -> daily_ok && fruit_ok; daily key -> daily_ok; else region_ok")
check(0 <= gf.find("c->fruit_ok") < gf.find("gbml2_key_set(c->s, c->game, r->flag, !was)"), "gml_flip: fruit_ok is read before the first gbml2_key_set")
# gbmap2_flip
check("gbml2_key_field(flag)" in mf and "GBF_FIELD_COUNT" in mf, "gbmap2_flip picks the probed field through gbml2_key_field")
check(re.search(r"flag >= \(uint16_t\)GBML2_FRUIT_BASE \? gbf_off\(game, GBF_DAILY_FLAGS_G2\) : fo", mf) is not None and "!fd" in mf,
      "gbmap2_flip: for a fruit key the daily field offset is taken too and must exist")
check(len(re.findall(r"gbs_read_field\(s, f[od], &probe, 1\) != GBS_OK", mf)) == 2, "gbmap2_flip reads BOTH fields (fruit and daily) before any write")
check(0 <= mf.find("gbs_read_field(s, fd, &probe, 1)") < mf.find("gbml2_key_set(s, game, flag, !was)"), "gbmap2_flip: both probes come before gbml2_key_set")
# the one editable gate, and the texts other sites tests pin
check("gbml2_key_editable(game, flag)" in mf, "gbmap2_flip: gbml2_key_editable is its gate")
check(re.search(r"if \(!gbml2_key_editable\(c->game, r->flag\)\) return false;", gf) is not None, "gml_flip: the b509l2 pinned editable line is intact")
msg = re.search(r"PDNA_GBFLIP_NOSAVE_L1", gf)
check(msg is not None and "c->region_ok" in gf and gf.find("c->region_ok") < gf.find("gbml2_key_set(c->s, c->game, r->flag, !was)"),
      "gml_flip: c->region_ok still comes before the first gbml2_key_set (p472m1 pin)")
check(gf.find("gbml2_key_editable(c->game, r->flag)") < gf.find("gbml2_row_kind(c->g, &c->L, r) >= ML_SW_EXPLAIN_FROM") < gf.find("gbml2_key_set"),
      "gml_flip order: key_editable, gift re-check, first key_set")

if "--mutants" not in sys.argv:
    print("host_b514f_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
    sys.exit(1 if fails else 0)

# name: (file, [(old, new)])
MUTANTS = {
    "a-gml-fruit-probe-dropped": ("pdna_gbmaplist.c", [("r->flag >= GBML2_FRUIT_BASE ? (c->daily_ok && c->fruit_ok) : r->flag >= GBML2_FLAGS ? c->daily_ok : c->region_ok",
                                                        "r->flag >= GBML2_FLAGS ? c->daily_ok : c->region_ok")]),
    "b-gml-fruit-without-daily": ("pdna_gbmaplist.c", [("(c->daily_ok && c->fruit_ok)", "c->fruit_ok")]),
    "c-gml-probe-never-reads-fruit": ("pdna_gbmaplist.c", [("c->fruit_ok = ft && gbs_read_field(c->s, ft, &probe, 1) == GBS_OK;", "c->fruit_ok = true;")]),
    "d-flip2-skips-daily-probe": ("pdna_gbmap2.c", [("|| !fo || !fd || gbs_read_field(s, fo, &probe, 1) != GBS_OK ||\n      gbs_read_field(s, fd, &probe, 1) != GBS_OK)",
                                                    "|| !fo || gbs_read_field(s, fo, &probe, 1) != GBS_OK)")]),
    "e-flip2-event-field-for-fruit": ("pdna_gbmap2.c", [("const GbField kf = gbml2_key_field(flag);", "const GbField kf = flag >= (uint16_t)GBML2_FLAGS ? GBF_DAILY_FLAGS_G2 : GBF_EVENT_FLAGS_BASE_G2;")]),
    "f-gml-editable-gate-dropped": ("pdna_gbmaplist.c", [("if (!gbml2_key_editable(c->game, r->flag)) return false;", "")]),
}
print("mutants:")
(ROOT / "tmp").mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
    for name, (f, reps) in MUTANTS.items():
        txt = T[f]
        bad = [o for o, _ in reps if txt.count(o) != 1]
        if bad:
            check(False, f"mutant {name}: target text occurs {[txt.count(o) for o, _ in reps]} times")
            continue
        for o, n in reps:
            txt = txt.replace(o, n)
        d = Path(td) / name
        d.mkdir()
        for g in FILES:
            (d / g).write_text(txt if g == f else T[g])
        rc = subprocess.run([sys.executable, str(Path(__file__)), str(d)], capture_output=True, text=True).returncode
        check(rc == 1, f"mutant {name} -> RED (pins rc={rc})")
print("host_b514f_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
