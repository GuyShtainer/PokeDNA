#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B540 grid sites pin (source/pdna_box.c): the SEL+L/R hold arms only after a DONE/EMPTY chord step while the journal records,
the hold is polled inside the wait loop gated on chord.arm, the hold exit is the first statement after the wait loop (before the
hover branch), and the exit notes the resume position first.
Usage: host_umode_box_sites_test.py [source-dir]   |   --mutants   (each named mutant, on a scratch copy, must go RED).
The default run checks the pins AND that every mutant goes RED."""
import re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"

ARM = "      if ((cr == BCA_DONE || cr == BCA_EMPTY) && app_undo_live()) { chord_arm(&chord, cev, t); pdna_umode_note(pre); }"
PRE = "      uint32_t pre = jrnapp_cursor(); uint32_t t = perf_ticks();"
CALL = "      int cr = box_chord_action(cev, toast, &need_full);"
HELD = "hold = chord.arm ? chord_held(&chord, (u16)key_curr_state(), perf_ticks()) : 0;"
EXIT = "    if (hold) { app_box_resume_note(box, cur); boxoam_exit(); return 7; }"
HOVER = "    if (!k && !cev) {"
MASK = "u16 cf = (u16)(fresh & KEY_MASK);"
RPS = "s_rp_latch |= (u16)(e & (u16)~((u16)key_curr_state() & s_rp_cont));"   # B540-fix1: mask only keys held continuously
RPE = "s_rp_cont &= now;"
RPO1 = "s_rp_prev = (u16)key_curr_state(); s_rp_cont = s_rp_prev; }"
RPO2 = "s_rp_prev = (u16)(~REG_KEYINPUT & KEY_FULL); s_rp_cont = s_rp_prev; s_rp_armed = true;"


def code(t):
    return re.sub(r"/\*.*?\*/", "", t, flags=re.S)


def pins(src):
    f = []
    t = (Path(src) / "pdna_box.c").read_text()
    c = code(t)
    for tok in (ARM, PRE, CALL, HELD, EXIT, HOVER, MASK, RPS, RPE, RPO1, RPO2):
        if code(tok).strip() not in c:
            f.append("missing: " + tok.strip()[:60])
    if not re.search(r"rp_sample\(\);\s*fresh = key_hit\(KEY_FULL\) \| s_rp_latch;", c):
        f.append("a final rp_sample() must sit right before the loop's key_hit (B540-fix1)")
    if f:
        return f
    a = lambda tok: c.index(code(tok).strip())
    if not (a(PRE) < a(CALL) < a(ARM)):
        f.append("pre/t must be captured before the call, the arm after it")
    if "BCA_DONE" not in c.split("box_chord_action(cev")[1].split("continue;")[0]:
        f.append("arm/refetch not under BCA_DONE")
    if not (a(HELD) < c.index("while (!k && !cev && !hold") < a(EXIT) < a(HOVER)):
        f.append("hold poll in the wait loop, then the exit, then the hover branch, in that order")
    mid = c[c.index("while (!k && !cev && !hold"):a(EXIT)]
    if mid.count(";") > 1 or "if" in mid:
        f.append("the hold exit is not the first statement after the do-while")
    if c.count("chord_arm(") != 1 or c.count("pdna_umode_note(") != 1:
        f.append("chord_arm / pdna_umode_note must each occur exactly once")
    if "chord.arm ?" not in c:
        f.append("chord_held not gated on chord.arm")
    if re.search(r"return 7;", c) is None or not re.search(r"app_box_resume_note\(box, cur\);\s*boxoam_exit\(\);\s*return 7;", c):
        f.append("return 7 not preceded by app_box_resume_note + boxoam_exit")
    return f


MUTANTS = [
 ("a arm on every code", "if ((cr == BCA_DONE || cr == BCA_EMPTY) && app_undo_live())", "if (app_undo_live())"),
 ("b arm without app_undo_live", "(cr == BCA_DONE || cr == BCA_EMPTY) && app_undo_live()", "(cr == BCA_DONE || cr == BCA_EMPTY)"),
 ("c drop the hold check", HELD, "hold = 0;"),
 ("d hold exit after the hover branch", EXIT, "    if (!k && !cev) {\n      draw_left(&g_box[s_hover_cur]);\n      continue;\n    }\n" + EXIT + "\n    if (0) {"),
 ("e return 7 without the resume note", "if (hold) { app_box_resume_note(box, cur); boxoam_exit(); return 7; }", "if (hold) { boxoam_exit(); return 7; }"),
 ("f drop pdna_umode_note", " pdna_umode_note(pre); }", " }"),
 ("i chord_frame fed the junk bits 10-15 (the hold died on the first frame)", MASK, "u16 cf = (u16)fresh;"),
 ("j repaint catch-up compares the pre-undo snapshot (re-press masked: MAJOR-1)", RPS, "s_rp_latch |= (u16)(e & (u16)~(u16)key_curr_state());"),
 ("k cont never narrowed (a release stays masked)", RPE, ""),
 ("l window open forgets s_rp_cont (plain repaint)", RPO1, "s_rp_prev = (u16)key_curr_state(); }"),
 ("m window open forgets s_rp_cont (drop)", RPO2, "s_rp_prev = (u16)(~REG_KEYINPUT & KEY_FULL); s_rp_armed = true;"),
 ("n no final catch-up sample before key_hit (a press between the last repaint sample and the first poll is lost)", "         rp_sample();                           /* B540-fix1: the press that lands", "         (void)0;                           /* B540-fix1: the press that lands"),
 ("g poll not gated on chord.arm", "chord.arm ? chord_held", "1 ? chord_held"),
 ("h pre,t not captured from the real calls", PRE, "      uint32_t pre = 0; uint32_t t = 0;"),
]


def main():
    f = pins(SRCDIR)
    for m in f: print("FAIL", m)
    if "--mutants" not in sys.argv and f:
        print("host_umode_box_sites: FAIL"); return 1
    bad = 0
    for name, old, new in MUTANTS:
        d = Path(tempfile.mkdtemp())
        shutil.copy(SRCDIR / "pdna_box.c", d / "pdna_box.c")
        t = (d / "pdna_box.c").read_text()
        if old not in t:
            print("  mutant", name, "pattern not found FAIL"); bad += 1; shutil.rmtree(d); continue
        (d / "pdna_box.c").write_text(t.replace(old, new, 1))
        red = bool(pins(d))
        print("  mutant", name, "RED" if red else "SURVIVED"); bad += not red
        shutil.rmtree(d)
    print("host_umode_box_sites: %s (%d mutants, %d not RED)" % ("ok" if not (f or bad) else "FAIL", len(MUTANTS), bad))
    return 1 if (f or bad) else 0

sys.exit(main())
