#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p471k_sites_test.py -- P471 K structural pins (pure text, brace-scanned bodies: the older body() helpers
cannot parse `__attribute__((noinline))`). Each pin is checked on the real source and on an in-memory MUTANT; a
pin green on its mutant is a defect.

  3410  a press in a blind window is latched (B567 f1-1: box_keys.h fed by the VBlank handler): s_vsync forgets, the
        animations that act on no key wait blind, render_full opens the window outside every `if`, a popup forgets
  2810  gbpc_restore_up has no SAVENOW string and no app_xfer_save_now( (the offer arm is gone)
  A-6   draw_box_banner counts protected (Bad Egg / damaged) cells in its occupancy"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = (ROOT / "source" / "pdna_box.c").read_text(encoding="utf-8")
OAM = (ROOT / "source" / "box_oam.c").read_text(encoding="utf-8")
fails = []


def func_body(text, name):
    """Brace-scan the body of the function DEFINITION `name(` (line starting with the name or `static ... name(`)."""
    for m in re.finditer(r"^(?:(?:static |void )[^\n;]*?)?\b" + re.escape(name) + r"\([^;{]*?\)\s*\{", text, re.M | re.S):
        i = m.end()
        depth = 1
        while depth and i < len(text):
            c = text[i]
            depth += (c == "{") - (c == "}")
            i += 1
        return text[m.start():i]
    return ""


def pin(name, pred, mutate, src=None):
    src = SRC if src is None else src
    if not pred(src):
        fails.append("RED on real source: " + name)
    m = mutate(src)
    if m == src:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


def top_level(body, stmt):
    """stmt stands in the function body itself (brace depth 1), not inside any if/loop."""
    i = body.find(stmt)
    if i < 0:
        return False
    head = re.sub(r"/\*.*?\*/", "", body[:i], flags=re.S)
    line = head.rsplit("\n", 1)[-1].strip()
    return head.count("{") - head.count("}") == 1 and line == ""


def latch_polled(t):
    blind = ("cursor_slide", "play_grab_anim", "play_item_grab_anim")
    return (re.search(r"static void s_vsync\(void\) \{ rp_forget\(\); s_vsync_blind\(\); \}", t) is not None
            and all("s_vsync_blind();" in func_body(t, f) and "s_vsync();" not in func_body(t, f)
                    and top_level(func_body(t, f), "rp_open();") for f in blind)
            and all("s_vsync_blind();" in func_body(t, f) and "s_vsync();" not in func_body(t, f)
                    for f in ("play_place_anim_down", "play_place_anim_up"))
            and top_level(func_body(t, "render_full"), "rp_open();")
            and "irq_add(II_VBLANK, box_keys_isr);" in func_body(t, "rp_open")
            and "box_keys_step(&s_keys," in t.split("IWRAM_CODE void box_keys_isr", 1)[-1][:120]
            and "cf = rp_take(&queued);" in t and "rp_sample" not in t)


def popups_forget(t):
    return ("rp_forget();" in func_body(t, "boxoam_suspend")
            and "rp_forget();" in func_body(t, "boxoam_exit")
            and "irq_add(II_VBLANK, NULL);" in func_body(t, "boxoam_exit"))


def restore_up_clean(t):
    b = func_body(t, "gbpc_restore_up")
    return (len(b) > 500 and "SAVENOW" not in b and "app_xfer_save_now" not in b
            and "PDNA_XFER_SAVEFIRST_GB_L1" in b)


def banner_counts_protected(t):
    b = func_body(t, "draw_box_banner")
    return bool(re.search(r"g_box\[s\]\.species\s*\|\|\s*box_cell_protected\(s\)\)\s*occ\+\+", b))


pin("the blind window: s_vsync forgets, the animations wait blind, render_full opens it", latch_polled,
    lambda t: t.replace("static void s_vsync(void) { rp_forget(); s_vsync_blind(); }",
                        "static void s_vsync(void) { s_vsync_blind(); }", 1))
pin("cursor_slide waits blind (a plain s_vsync would forget the A behind a queued arrow)", latch_polled,
    lambda t: t.replace("    boxoam_commit(); s_vsync_blind();\n    /* Bail", "    boxoam_commit(); s_vsync();\n    /* Bail", 1))
pin("render_full opens the window outside every if", latch_polled,
    lambda t: t.replace("  rp_open();                                                   /* B567 f1-1: the repaint",
                        "  if (clear) rp_open();                                        /* B567 f1-1: the repaint", 1))
pin("rp_open installs the handler every time", latch_polled,
    lambda t: t.replace("  irq_add(II_VBLANK, box_keys_isr);", "  (void)0;", 1))
pin("boxoam_suspend forgets", popups_forget,
    lambda t: t.replace("void boxoam_suspend(void) { rp_forget(); ", "void boxoam_suspend(void) { ", 1), src=OAM)
pin("boxoam_exit forgets and takes the handler away", popups_forget,
    lambda t: t.replace("  irq_add(II_VBLANK, NULL);", "  (void)0;", 1), src=OAM)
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
