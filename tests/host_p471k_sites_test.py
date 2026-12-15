#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p471k_sites_test.py -- P471 K structural pins (pure text, brace-scanned bodies: the older body() helpers
cannot parse `__attribute__((noinline))`). Each pin is checked on the real source and on an in-memory MUTANT; a
pin green on its mutant is a defect.

  3410  render_full's repaint polls into the key latch (rp_sample) and the box main loop ORs the latch into `fresh`
  2810  gbpc_restore_up has no SAVENOW string and no app_xfer_save_now( (the offer arm is gone)
  A-6   draw_box_banner counts protected (Bad Egg / damaged) cells in its occupancy"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = (ROOT / "source" / "pdna_box.c").read_text(encoding="utf-8")
fails = []


def func_body(text, name):
    """Brace-scan the body of the function DEFINITION `name(` (line starting with the name or `static ... name(`)."""
    for m in re.finditer(r"^(?:static [^\n;]*?)?\b" + re.escape(name) + r"\([^;{]*?\)\s*\{", text, re.M | re.S):
        i = m.end()
        depth = 1
        while depth and i < len(text):
            c = text[i]
            depth += (c == "{") - (c == "}")
            i += 1
        return text[m.start():i]
    return ""


def pin(name, pred, mutate):
    if not pred(SRC):
        fails.append("RED on real source: " + name)
    m = mutate(SRC)
    if m == SRC:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


def latch_polled(t):
    rf = func_body(t, "render_full")
    return (rf.count("rp_sample();") >= 4 and "s_rp_latch = 0" in rf
            and "key_hit(KEY_FULL) | s_rp_latch" in t and "s_rp_latch = 0;" in t.split("key_hit(KEY_FULL) | s_rp_latch", 1)[1][:40]
            and "REG_KEYINPUT" in func_body(t, "rp_edges")
            and "~((u16)key_curr_state() & s_rp_cont)" in func_body(t, "rp_sample")   # B540-fix1: only keys held CONTINUOUSLY are masked
            and "key_curr_state()" not in func_body(t, "rp_sample_polled")
            and t.count("s_vsync(); rp_sample_polled();") == 2)


def restore_up_clean(t):
    b = func_body(t, "gbpc_restore_up")
    return (len(b) > 500 and "SAVENOW" not in b and "app_xfer_save_now" not in b
            and "PDNA_XFER_SAVEFIRST_GB_L1" in b)


def banner_counts_protected(t):
    b = func_body(t, "draw_box_banner")
    return bool(re.search(r"g_box\[s\]\.species\s*\|\|\s*box_cell_protected\(s\)\)\s*occ\+\+", b))


pin("render_full polls rp_sample into the latch; the main loop ORs and clears it", latch_polled,
    lambda t: t.replace("fresh = key_hit(KEY_FULL) | s_rp_latch;", "fresh = key_hit(KEY_FULL);", 1))
pin("render_full's wallpaper/stage polls remain (second mutant: strip render_full's samples)", latch_polled,
    lambda t: t.replace("  era_cells();                  /* each cell in the art of the era it came from */\n  rp_sample();\n",
                        "  era_cells();                  /* each cell in the art of the era it came from */\n", 1)
               .replace("  rp_sample();\n  artless_cells();\n  rp_sample();\n", "  artless_cells();\n", 1)
               .replace("  rp_sample();                  /* the cell passes above are the long ones; banner/footer below are short */\n", "", 1))
pin("rp_sample masks keys tonc already saw down (modal dismiss press is not re-latched)", latch_polled,
    lambda t: t.replace("(e & (u16)~((u16)key_curr_state() & s_rp_cont))", "e", 1))
pin("the place-anim samples use the unmasked rp_sample_polled", latch_polled,
    lambda t: t.replace("s_vsync(); rp_sample_polled();", "s_vsync(); rp_sample();"))
pin("gbpc_restore_up has no SAVENOW / app_xfer_save_now and uses the GB SAVE FIRST lines", restore_up_clean,
    lambda t: t.replace("  GbscEntry e;\n  XrRestorePick pick = XR_PICK_NONE;",
                        "  GbscEntry e;\n  XrRestorePick pick = XR_PICK_NONE;\n  (void)PDNA_XFER_SAVENOW_L1; /* SAVENOW */\n", 1))
pin("gbpc_restore_up has no app_xfer_save_now(", restore_up_clean,
    lambda t: t.replace("  GbscEntry e;\n  XrRestorePick pick = XR_PICK_NONE;",
                        "  GbscEntry e;\n  XrRestorePick pick = XR_PICK_NONE;\n  (void)app_xfer_save_now();\n", 1))
pin("draw_box_banner counts protected cells", banner_counts_protected,
    lambda t: t.replace("if (g_box[s].species || box_cell_protected(s)) occ++;", "if (g_box[s].species) occ++;", 1))

if fails:
    print("FAIL host_p471k_sites_test:")
    for f in fails:
        print("  " + f)
    raise SystemExit(1)
print("host_p471k_sites_test: all pins green and every mutant red")
