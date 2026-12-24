#!/usr/bin/env python3
"""P452-A3 text-level pins (each shown RED on a mutant of the real source every run):
  H1 the box key wait wakes when a hover portrait is owed AND the d-pad is up
  H2 the flush after the wait paints the owed cell (draw_left_owed: the portrait alone, the whole pane if cleared since)
  H3 the three scrolling sites defer (draw_left_defer), and draw_left clears the debt unless deferring
  H4 pdna_box() clears the debt on entry (no stale owed portrait from a previous visit)
  M1 the portrait memo is keyed on artbuf_epoch, species, form, shiny, back, ctx and the ROM-sprite switch
  M2 set_romsprite drops the memo, and the memo is stored only when the pixels are in mon_decomp"""
import os, re, sys
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "source")
rd = lambda n: open(os.path.join(R, n)).read()
box, art, oam = rd("pdna_box.c"), rd("pdna_origin_art.c"), rd("box_oam.c")
def checks(b, a, o=oam):
    return {
     "H1 wait wakes on owed+released": "while (!k && !cev && !hold && !(s_hover_owed && !key_is_down(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)))" in b,
     "H2 flush draws the owed cell": "draw_left_owed(&g_box[s_hover_cur]);\n      continue;" in b and "{ draw_left(p); return; }" in b and "draw_left_portrait(p, &art);\n  s_hover_owed = 0;" in b,
     "H3 three deferring sites": b.count("draw_left_defer(&g_box[cur], cur)") >= 2 and "if (!defer) s_hover_owed = 0;" in b and "if (mon && !defer) draw_left_fetch(p, &art);" in b and "if (mon && !defer) draw_left_portrait(p, &art);" in b,
     "H4 debt cleared on entry": "s_hover_owed = 0;                           /* P452-A3: no portrait owed" in b,
     "M1 memo key": all(x in a for x in ("s_pmemo.epoch == artbuf_epoch", "s_pmemo.species == m->species", "s_pmemo.ctx == ctx", "s_pmemo.back == ((back ? 1u : 0u) | ((s_pframe & 1u) << 1))", "&& s_romsprite_on)", "s_pmemo.form == m->form")),
     "M2 memo dropped on set_romsprite, stored only for mon_decomp": "s_pmemo.on = 0;                                   /* P452-A3: a (re)registered" in a and "if (px == mon_decomp)" in a,
     "E1 wallpaper cache hit keyed on g_rom_epoch (P452-D F4)": "bres_wp_hit(h, g_rom_epoch, (uint16_t)wp," in b,
     "E2 first-load allow keyed on g_rom_epoch (P452-D F4)": "bres_first_load_allow(&s_resume, g_rom_epoch, sum)" in o,
    }
base = checks(box, art)
bad = [k for k, v in base.items() if not v]
for k in bad: print("FAIL", k)
muts = [
 ("H1", "box", "!(s_hover_owed && !key_is_down(", "!(0 && !key_is_down("),
 ("H2", "box", "draw_left_owed(&g_box[s_hover_cur]);\n      continue;", "continue;"),
 ("H3", "box", "if (mon && !defer) draw_left_portrait(p, &art);", "if (mon) draw_left_portrait(p, &art);"),
 ("H4", "box", "  s_hover_owed = 0;                           /* P452-A3", "  /* P452-A3"),
 ("M1", "art", "s_pmemo.epoch == artbuf_epoch", "1"),
 ("E1", "box", "bres_wp_hit(h, g_rom_epoch, (uint16_t)wp,", "bres_wp_hit(h, h->epoch, (uint16_t)wp,"),
 ("E1", "box", "bres_wp_hit(h, g_rom_epoch, (uint16_t)wp,", "bres_wp_hit(h, g_rom_epoch, h->wp,"),
 ("E2", "oam", "bres_first_load_allow(&s_resume, g_rom_epoch, sum)", "bres_first_load_allow(&s_resume, s_resume.epoch, sum)"),
 ("M2", "art", "s_pmemo.on = 0;                                   /* P452-A3", "/* P452-A3"),
]
for tag, which, a, b in muts:
    src = {"box": box, "art": art, "oam": oam}[which]
    if src.count(a) < 1:
        print("FAIL mutant target not found:", tag); bad.append(tag); continue
    m = src.replace(a, b, 1)
    r = checks(m, art) if which == "box" else checks(box, m) if which == "art" else checks(box, art, m)
    red = [k for k, v in r.items() if not v]
    ok = any(k.startswith(tag) for k in red)
    print(("ok   " if ok else "FAIL ") + f"mutant {tag}: red={red}")
    if not ok: bad.append(tag)
if bad: sys.exit(1)
print("host_p452a_sites_test: all pins green on source and red on mutants")
