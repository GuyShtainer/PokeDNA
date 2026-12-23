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
MASK = "const uint16_t k = box_keys_take(&s_keys, (uint16_t)(key_curr_state() & KEY_MASK), (uint16_t)key_hit(KEY_MASK), queued);"
RPS = "{ uint16_t cf = rp_take(&queued);"                  # B567 f1-1: one press per turn, from the blind-window latch
RPE = "if (queued) cf = rp_queued_filter(src, cf);"
REP = "if (queued || s_keys.q[0]) rep = 0;"
RPO1 = "  rp_open();                                                   /* B567 f1-1: the repaint"
RPO2 = "        rp_open();                                   /* B567 f1-1: the whole drop is a blind window */"
WAIT = "    do { s_vsync_blind();"


def code(t):
    return re.sub(r"/\*.*?\*/", "", t, flags=re.S)


def pins(src):
    f = []
    t = (Path(src) / "pdna_box.c").read_text()
    c = code(t)
    for tok in (ARM, PRE, CALL, HELD, EXIT, HOVER, MASK, RPS, RPE, REP, WAIT):
        if code(tok).strip() not in c:
            f.append("missing: " + tok.strip()[:60])
    for tok in (RPO1, RPO2):                     # these two are matched with their comment: it names the site
        if tok not in t:
            f.append("missing: " + tok.strip()[:60])
    if not re.search(r"rp_take\(&queued\);\s*if \(queued\) cf = rp_queued_filter\(src, cf\);\s*if \(box_keys_unchorded\(queued, cf\)\) chord\.down = 0;\s*cev = chord_frame\(&chord, \(u16\)key_curr_state\(\), cf,", c):
        f.append("rp_take, the queued filter, then chord_frame, in that order (B567 f1-1)")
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
 ("i the take reads all 16 bits (junk bits reach chord_frame)", "(uint16_t)key_hit(KEY_MASK), queued);", "(uint16_t)key_hit(KEY_FULL), queued);"),
 ("j a queued press is not judged", RPE, ""),
 ("k a queued arrow still held repeats in the same turn", REP, ""),
 ("o a queued L or R keeps the unseen SELECT", "if (box_keys_unchorded(queued, cf)) chord.down = 0;", ""),
 ("l the repaint opens no window", RPO1, "  /* B567 f1-1: the repaint"),
 ("m the drop opens no window", RPO2, "        /* B567 f1-1: the whole drop is a blind window */"),
 ("n the wait loop forgets the latch every turn", WAIT, "    do { s_vsync();"),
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
