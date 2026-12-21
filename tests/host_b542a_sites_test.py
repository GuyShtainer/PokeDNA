#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B542a sites pin: the Gen-1 map checks the ROM title on BOTH arms (gb_romtitle_gen1_class) and opens view-only
(GB1RC_RO) when the ROM is another Gen-1 game; a ROM that is not Red/Blue/Yellow (GB1RC_WRONG) is refused everywhere.

Pins (source/pdna_gbmap.c, pdna_gbmapinfo.c, gb_romtitle.c):
  * both arms of gbmap_rom_open classify through gb_romtitle_gen1_class; the SD arm is not served untitled;
  * gbmap_xbuild (a save write) proceeds only on == GB1RC_OK;
  * gbmap1_view maps on OK or RO only, and on RO drops can_edit AND st.ed and sets pick->ro_rom before the legend;
  * gbmap1_lists runs on OK or RO and passes can_edit only when cls == GB1RC_OK;
  * the deny body for pick.ro_rom is PDNA_GBMAP1_RO_ROM_WHY; the info page carries the RO note and the WRONG error;
  * the rule itself (the Red-title/YELLOW-want = RO case) is a C run in host_b524h2_sites_test.py; mutant (c) runs it.
Usage: host_b542a_sites_test.py [gbmap.c]   |   --mutants   runs every mutant on a scratch copy (each must go RED)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
args = [a for a in sys.argv[1:] if not a.startswith("--")]
PM = Path(args[0]) if args else SRC / "pdna_gbmap.c"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def strip(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return strip(m.group(0)) if m else ""


def squash(s):
    return re.sub(r"\s+", " ", s)


def main():
    t = strip(PM.read_text())
    ti = strip((SRC / "pdna_gbmapinfo.c").read_text())
    tr = strip((SRC / "gb_romtitle.c").read_text())
    o = squash(body("gbmap_rom_open", t))
    check("scls = gb_romtitle_gen1_class(gbmap_rom_read, r, want)" in o, "(a) the SD arm is classified, never served untitled")
    check("fcls = gb_romtitle_gen1_class(fused_gb_slice_read, &t, fwant)" in o, "the fused arm is classified")
    x = squash(body("gbmap_xbuild", t))
    check("if (cls == GB1RC_OK) {" in x and "GB1RC_NONE" not in x and "GB1RC_WRONG" not in x, "(b,f) gbmap_xbuild proceeds only on == GB1RC_OK")
    v = squash(body("gbmap1_view", t))
    check("bool rom_ok = cls == GB1RC_OK || cls == GB1RC_RO;" in v, "(d) gbmap1_view maps on OK or RO only")
    m = re.search(r"if \(cls == GB1RC_RO\) \{([^}]*)\}", v)
    ro = m.group(1) if m else ""
    check("can_edit = false;" in ro and "st.ed = false;" in ro and "pick->ro_rom = true;" in ro,
          "(g) RO drops can_edit and st.ed and sets pick->ro_rom")
    check(0 <= v.find("if (cls == GB1RC_RO)") < v.find("kLegendPlain") and v.find("kLegendPlain") < v.find("gbmap1_panel_run(")
          < v.find("if (!can_edit) { snd_deny(); continue; }"), "the RO drop comes before the legend, panel and PLACE read can_edit")
    check("cls == GB1RC_WRONG ? PDNA_GBMAP2_WRONG_GAME" in v, "gbmap1_view says WRONG_GAME on a wrong ROM")
    l = squash(body("gbmap1_lists", t))
    check("if (cls == GB1RC_OK || cls == GB1RC_RO) {" in l, "(e) gbmap1_lists runs on OK or RO only")
    check("gbmaplist1_run(s, can_edit && cls == GB1RC_OK," in l, "(h) gbmap1_lists passes can_edit only on OK")
    g = squash(body("pdna_gbmap_gen1", t))
    check("pick.ro_rom ? (gbmap1_unset(s) ? PDNA_GBMAP1_RO_UNSET_WHY : PDNA_GBMAP1_RO_ROM_WHY)" in g, "the deny body for a RO ROM is PDNA_GBMAP1_RO_ROM_WHY")
    i = squash(body("gbmap1_info", t))
    check("out->err = PDNA_GBMAP1_INFO_WRONG" in i and "out->note = gbmap1_unset(s) ? PDNA_GBMAP1_INFO_UNSET : PDNA_GBMAP1_RO_NOTE" in i,
          "gbmap1_info: WRONG sets err, RO sets the note")
    lay = (SRC / "pdna_layout.h").read_text()
    mm = re.search(r'#define PDNA_GBMAP1_INFO_WRONG "([^"]*)"', lay)
    check(mm is not None and len(mm.group(1)) <= 28, "the info-page wrong-game line fits one row (<= 28 chars, no wrap)")
    check('#define PDNA_GBMAP2_WRONG_GAME "That ROM is not this save\'s game."' in lay, "the dialog text is unchanged")
    check("in->note" in squash(body("gbi_rows", ti)) and "UI_WARN" in squash(body("gbi_rows", ti)), "the info drawer shows the note in UI_WARN")
    check("(want == GBRT_YELLOW) ? is_y : is_rb" in squash(tr), "(c) the rule's mismatch decision is the one line")


MUTANTS = {
    "a-sd-arm-untitled": ("scls = gb_romtitle_gen1_class(gbmap_rom_read, r, want);", "scls = GB1RC_OK;"),
    "b-xbuild-accepts-wrong": ("if (cls == GB1RC_OK) {   /* RO and WRONG", "if (cls == GB1RC_OK || cls == GB1RC_WRONG) {   /* RO and WRONG"),
    "d-view-maps-on-wrong": ("bool rom_ok = cls == GB1RC_OK || cls == GB1RC_RO;", "bool rom_ok = cls != GB1RC_NONE;"),
    "e-lists-run-on-wrong": ("if (cls == GB1RC_OK || cls == GB1RC_RO) {\n    located", "if (cls != GB1RC_NONE) {\n    located"),
    "f-ro-reaches-xbuild": ("if (cls == GB1RC_OK) {   /* RO and WRONG", "if (cls != GB1RC_NONE) {   /* RO and WRONG"),
    "g-view-keeps-ed-on-ro": ("can_edit = false; st.ed = false; pick->ro_rom = true;", "pick->ro_rom = true;"),
    "i-info-long-wrong-text": ("out->err = PDNA_GBMAP1_INFO_WRONG;", "out->err = PDNA_GBMAP2_WRONG_GAME;"),
    "h-lists-plain-can-edit": ("gbmaplist1_run(s, can_edit && cls == GB1RC_OK,", "gbmaplist1_run(s, can_edit,"),
}
if __name__ == "__main__":
    main()
    if "--mutants" in sys.argv:
        print("mutants:")
        raw = PM.read_text()
        with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
            for name, (old, new) in MUTANTS.items():
                if raw.count(old) != 1:
                    check(False, f"mutant {name}: the target text occurs {raw.count(old)} times")
                    continue
                f = Path(td) / (name + ".c")
                f.write_text(raw.replace(old, new))
                rc = subprocess.run([sys.executable, str(Path(__file__)), str(f)], capture_output=True, text=True).returncode
                check(rc == 1, f"mutant {name} -> RED (rc={rc})")
            # (c) the rule: a Red title with a YELLOW want returns OK -> the C run in the b524h2 test goes RED
            tr = (SRC / "gb_romtitle.c").read_text()
            old = "((want == GBRT_YELLOW) ? is_y : is_rb) ? GB1RC_OK"
            if tr.count(old) != 1:
                check(False, "mutant c: target missing")
            else:
                f = Path(td) / "gb_romtitle_c.c"
                f.write_text(tr.replace(old, "(is_y || is_rb) ? GB1RC_OK"))
                rc = subprocess.run([sys.executable, str(ROOT / "tests/host_b524h2_sites_test.py"), str(SRC / "pdna_gbmap.c"),
                                     str(SRC / "pdna_gbmap2.c"), str(SRC / "pdna_gen12.c"), str(f)], capture_output=True, text=True).returncode
                check(rc == 1, f"mutant c-rule-ok-for-red-with-yellow-want -> RED (rc={rc})")
    print(f"host_b542a_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
    sys.exit(1 if fails else 0)
