#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B548-C ui sites pin: the RELATED FLAGS ask, the write that follows it, the carve, the map side and Oak's caption.

Pins (source text, comments stripped):
  * ml_switch asks (ml_rel_ask) BEFORE the own flip; B (rel_take(false)) on a one-way offer lets the own flip run, on an all-or-nothing offer (a hidden person comes back, B548f3) B opens the second box ONLY THIS ONE? (B556): its A flips the own flag alone, its B cancels; the dialog's prompt is REL_YES;
  * g1l_flip applies the related flags only for the offer's own row (list and k match) and only after the own flip + mask bit;
    a failed apply puts the own bit and its mask bit back; every exit clears the offer;
  * the Gen-1 lists carve the related-flags scratch below the touched mask without overlapping it, and hand the layout what is left;
  * the map side's region table has 7 entries (regions 5/6 reach the flip log);
  * pnl_detail hands the caption its `battled` from row_battled; the glue's read of a STATE byte (rowflag 'beaten' = exactly the value;
    known = any 0/value byte) keeps its shapes (the b548c1 gap U7/U8).
Usage: host_b548c_sites_test.py [--src DIR]   |   --mutants   runs every mutant on a scratch copy of the files (each must go RED)."""
import re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FILES = ("pdna_maplist.c", "pdna_gbmaplist1.c", "pdna_gbmap.c", "pdna_gbmap2.c", "gb_maplist1.h")
SRC = ROOT / "source"
for i, a in enumerate(sys.argv):
    if a == "--src":
        SRC = Path(sys.argv[i + 1])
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
    ml = strip((SRC / "pdna_maplist.c").read_text())
    gl = strip((SRC / "pdna_gbmaplist1.c").read_text())
    gm = strip((SRC / "pdna_gbmap.c").read_text())
    gh = strip((SRC / "gb_maplist1.h").read_text())
    layout = (ROOT / "source" / "pdna_layout.h").read_text()

    sw = squash(body("ml_switch", ml))
    ask = squash(body("ml_rel_ask", ml))
    check(0 <= sw.find("ml_rel_ask(ops, ctx, list, k, env)") < sw.find("if (!ops->flip(ctx, list, k))"),
          "(U1) ml_switch asks the related flags BEFORE the own flip")
    check(sw.find("ml_rel_ask(") > sw.find("PDNA_ML_DLG_SURE_T"), "the ask comes after the GIFT_MON second confirm")
    check("ops->rel_take(ctx, a)" in ask and "const bool a = ml_ask(&d, env, ctx);" in ask and "ops->rel_take(ctx, false)" in ask and "if (a || !must) return true; d.title = PDNA_ML_DLG_REL_T3;" in ask and "return ml_ask(&d, env, ctx);" in ask
          and ask.count("ops->rel_take(") == 2 and "ops->rel_take(ctx, true)" not in ask and "ops->flip" not in ask,
          "(U2) B passes all = false; the second box (B556) is only reached by B on an all-or-nothing offer and takes no rel_take(true); the ask never flips")
    check("d.title = must ? PDNA_ML_DLG_REL_T2 : PDNA_ML_DLG_REL_T; d.yesno = true;" in ask and "!ops->rel_text || !ops->rel_take" in ask, "the ask needs both ops; the title is REL_T and it is yes/no")
    check("PDNA_ML_DLG_REL_T)) return PDNA_ML_DLG_REL_YES;" in squash(body("ml_dlg_yes", ml)) and "PDNA_ML_DLG_REL_T2)) return PDNA_ML_DLG_REL_ALL;" in squash(body("ml_dlg_yes", ml)), "the prompt line for REL_T is REL_YES, REL_T2 is REL_ALL (B548f3)")
    check("PDNA_ML_DLG_REL_T3)) return PDNA_ML_DLG_REL_T3_YES;" in squash(body("ml_dlg_yes", ml)), "(B556) the second box's prompt is REL_T3_YES, on both dialog routes (both call ml_dlg_yes)")
    for nm, val in (("PDNA_ML_DLG_REL_ALL", "A all   B not all"), ("PDNA_ML_DLG_REL_T3", "ONLY THIS ONE?"), ("PDNA_ML_DLG_REL_T3_1", "The people stay hidden."),
                    ("PDNA_ML_DLG_REL_T3_2", "The game can freeze there."), ("PDNA_ML_DLG_REL_T3_YES", "A only this one   B cancel")):
        mm = re.search(r'#define ' + nm + r'\s+"([^"]*)"', layout)
        check(mm is not None and mm.group(1) == val and len(val) <= 28, f"(B556) {nm} reads exactly {val!r}, <= 28 glyphs")
    check("PDNA_ML_DLG_REL_T3_1" in ask and "PDNA_ML_DLG_REL_T3_2" in ask and "d.nl = 2;" in ask, "(B556) the second box has the two lines")

    check(ask.count("d.yesno") == 1, "(B558-F2) box 2 stays a yes/no: d.yesno is set once and never cleared")
    check("static void g1l_rel_take(void* vc, bool all) { ((G1l*)vc)->rel_all = all; }" in gl, "(B558-F2) g1l_rel_take stores the answer it is given")
    check("key_poll(); u16 k = key_hit(KEY_A | KEY_B); if (!k) continue; key_poll(); return (k & KEY_A) != 0;" in squash(body("dlg3", ml)),
          "(B558-F2) dlg3 takes a fresh press, and only A is yes")
    for f in ("pdna_gbmap.c", "pdna_gbmap2.c"):
        check("k = key_hit(KEY_A | KEY_B); } while (!k); s_flush_keys();" in squash(strip((SRC / f).read_text())), "(B558-F2) " + f + ": gb*p_ask takes a fresh press, then its release")

    fl = squash(body("g1l_flip_rel", gl))
    fi = squash(body("g1l_flip", gl))
    check("c->rel_all && c->nrel > 0 && c->rel_list == list && c->rel_k == k" in fl and "g1l_flip(c, list, k, rel)" in fl,
          "(U3) g1l_flip applies only for the offer's own row (rel_all, nrel, list, k all match)")
    check("c->nrel = 0; c->rel_all = false;" in fl and fl.find("g1l_flip(") < fl.find("c->nrel = 0;"), "every exit of g1l_flip clears the offer")
    check("c->nrel = 0; c->rel_all = false;" in squash(body("g1l_rel_text", gl)), "g1l_rel_text clears a stale offer at its top")
    i_own = fi.find("g1l_xm_flip(c->xmask, fs, fl)")
    i_apply = fi.find("gbrel1_apply(")
    check(0 <= i_own < i_apply < fi.find("c->flipped = true;"), "the related flags are written after the own flip and its mask bit, before the repaint flag")
    check("if (rel && !gbrel1_apply(" in fi and "!was)" in fi and "G1L_NFS, c->xmask, G1L_XMASK_BYTES * 8u, c->rel->e, c->nrel" in fi,
          "gbrel1_apply gets the 7 regions, the mask and the offer's entries; target = !was")
    after = fi[i_apply:fi.find("c->flipped = true;")]
    check("g1l_xm_flip(c->xmask, fs, fl)" in after and "gbfl_put_u8_in" in after and "gbfl_set_in" in after and "return false;" in after,
          "a failed apply puts the own bit and its mask bit back (as the 'cannot track it' branch)")
    ops = re.search(r"k_g1l_ops = \{([^}]*)\}", gl, re.S)
    ot = squash(ops.group(1)).strip() if ops else ""
    check(ot.endswith("g1l_count_kind, NULL, g1l_rel_text, g1l_rel_take, g1l_row_battled, g1l_rel_peek, g1l_caution"), "k_g1l_ops: row_tree NULL, then rel_text, rel_take, row_battled")
    check("gbml1_row_battled(" in squash(body("g1l_row_battled", gl)), "g1l_row_battled asks the pure predicate")

    # the carve
    run = squash(body("gbmaplist1_run", gl))
    pan = squash(body("gbmaplist1_panel", gl))
    check("relo = (GB12_ARENA_TAIL_SLACK - G1L_XMASK_BYTES - GBML1_REL_BYTES) & ~3u" in run and "c.rel = (G1lRel*)(void*)(tail + relo);" in run
          and "gbml1_layout(&c.L, tail, relo)" in run, "(U5) run: the scratch sits REL below the mask, 4-aligned; the layout gets the offset")
    check("relo = (memlen - G1L_XMASK_BYTES - GBML1_REL_BYTES) & ~3u" in pan and "c.rel = (G1lRel*)(void*)(mem + relo);" in pan
          and "gbml1_layout(&c.L, mem, relo)" in pan and "memlen <= G1L_XMASK_BYTES + GBML1_REL_BYTES" in pan, "(U5) panel: the same carve; too small an arena fails")
    check("define GBML1_XMASK_BYTES   395u" in gh and "define GBML1_REL_BYTES     384u" in gh and "sizeof(G1lRel) == GBML1_REL_BYTES" in gh,
          "mask 395 B, scratch 384 B (sizeof asserted)")
    check("define G1L_NFS 7u" in gl and "3144, 3152 }" in gl and "GBF_BADGES, GBF_G1_BEAT_GYM }" in gl, "the lists' region table has 7 entries (badge base 3144, gym base 3152)")

    # the map side
    check(re.search(r"k_gbm_fs_field\[7\] = \{[^}]*GBF_G1_MAP_SCRIPTS, GBF_BADGES, GBF_G1_BEAT_GYM \}", gm) is not None,
          "(U4) k_gbm_fs_field has 7 entries, regions 5/6 included")
    check("fs > 3u) return;" in squash(body("gbmap1_flip", gm)), "gbmap1_flip's own guard stays at fs > 3")

    # caption and state read
    pd = squash(body("pnl_detail", ml))
    check("m->ops->row_battled && m->ops->row_battled(m->ctx, m->list, k)" in pd and pd.count("mlf_detail(") == 1,
          "(U6) pnl_detail passes row_battled's answer to mlf_detail")
    rf = squash(body("g1l_rowflag", gl))
    check("g1l_state(c, r) == 1" in rf, "(U7) a STATE row reads beaten only when the byte equals its value")
    kn = squash(body("g1l_known", gl))
    check("fs == GBML1_FS_STATE) return g1l_state(c, r) >= 0;" in kn, "(U8) a STATE row is switchable only while its byte reads 0 or its value")
    for nm in ("PDNA_A2_D_BATTLED", "PDNA_A2_D_WON_LOST"):
        mm = re.search(r'#define ' + nm + r'\s+"([^"]*)"', layout)
        check(mm is not None and len(mm.group(1)) <= 16, f"{nm} fits MLF_COLS 16")


MUT = {
    "U1-ask-after-flip": ("pdna_maplist.c", "  if (!ml_rel_ask(ops, ctx, list, k, env)) return false;\n  if (!ops->flip(ctx, list, k)) { snd_deny(); return false; }",
                          "  if (!ops->flip(ctx, list, k)) { snd_deny(); return false; }\n  (void)ml_rel_ask(ops, ctx, list, k, env);"),
    "U2-B-passes-all": ("pdna_maplist.c", "if (d.nl == 0) { ops->rel_take(ctx, false); return true; }", "if (d.nl == 0) { ops->rel_take(ctx, true); return true; }"),
    "U2b-B-passes-all": ("pdna_maplist.c", "ops->rel_take(ctx, a);", "ops->rel_take(ctx, true);"),
    "B556-box1-B-cancels": ("pdna_maplist.c", "if (a || !must) return true;", "if (a) return true;\n  if (must) return false;\n  if (!must) return true;"),
    "B556-box2-B-flips": ("pdna_maplist.c", "  return ml_ask(&d, env, ctx);                      /* A: rel_take", "  (void)ml_ask(&d, env, ctx); return true;           /* A: rel_take"),
    "B556-box2-A-takes-all": ("pdna_maplist.c", "  return ml_ask(&d, env, ctx);                      /* A: rel_take", "  if (ml_ask(&d, env, ctx)) { ops->rel_take(ctx, true); return true; } return false;   /* A: rel_take"),
    "B556-box2-on-one-way": ("pdna_maplist.c", "if (a || !must) return true;", "if (a) return true;"),
    "U3-no-row-match": ("pdna_gbmaplist1.c", "c->rel_all && c->nrel > 0 && c->rel_list == list && c->rel_k == k;", "c->rel_all && c->nrel > 0;"),
    "U4-map-regions-4": ("pdna_gbmap.c", "k_gbm_fs_field[7] = { GBF_EVENT_FLAGS_BASE, GBF_TOGGLE_OBJ_FLAGS, GBF_HIDDEN_ITEM_FLAGS, GBF_HIDDEN_COIN_FLAGS, GBF_G1_MAP_SCRIPTS, GBF_BADGES, GBF_G1_BEAT_GYM };",
                         "k_gbm_fs_field[4] = { GBF_EVENT_FLAGS_BASE, GBF_TOGGLE_OBJ_FLAGS, GBF_HIDDEN_ITEM_FLAGS, GBF_HIDDEN_COIN_FLAGS };"),
    "U5-carve-overlaps-mask": ("pdna_gbmaplist1.c", "const uint32_t relo = (memlen - G1L_XMASK_BYTES - GBML1_REL_BYTES) & ~3u;", "const uint32_t relo = (memlen - G1L_XMASK_BYTES) & ~3u;"),
    "U6-caption-false": ("pdna_maplist.c", "m->ops->row_battled && m->ops->row_battled(m->ctx, m->list, k));", "false);"),
    "U7-state-mid-way-beaten": ("pdna_gbmaplist1.c", "if (fs == GBML1_FS_STATE) return g1l_state(c, r) == 1;", "if (fs == GBML1_FS_STATE) return g1l_state(c, r) != 0;"),
    "U8-state-known-always": ("pdna_gbmaplist1.c", "if (fs == GBML1_FS_STATE) return g1l_state(c, r) >= 0;", "if (fs == GBML1_FS_STATE) return true;"),
    "F2-rel-take-always-all": ("pdna_gbmaplist1.c", "((G1l*)vc)->rel_all = all; }", "((G1l*)vc)->rel_all = true; }"),
    "F2-box2-no-yesno": ("pdna_maplist.c", "  return ml_ask(&d, env, ctx);                      /* A: rel_take(false)", "  d.yesno = false;\n  return ml_ask(&d, env, ctx);                      /* A: rel_take(false)"),
    "F2-dlg3-B-is-yes": ("pdna_maplist.c", "return (k & KEY_A) != 0;", "return true;"),
    "F2-dlg3-held-key": ("pdna_maplist.c", "u16 k = key_hit(KEY_A | KEY_B);", "u16 k = key_curr_state() & (KEY_A | KEY_B);"),
    "F2-gb1p-held-key": ("pdna_gbmap.c", "do { s_vsync(); k = key_hit(KEY_A | KEY_B); } while (!k);", "do { s_vsync(); k = key_curr_state() & (KEY_A | KEY_B); } while (!k);"),
    "F2-gb2p-no-flush": ("pdna_gbmap2.c", "do { s_vsync(); k = key_hit(KEY_A | KEY_B); } while (!k);\n  s_flush_keys();", "do { s_vsync(); k = key_hit(KEY_A | KEY_B); } while (!k);"),
}

if __name__ == "__main__":
    (ROOT / "tmp").mkdir(exist_ok=True)
    main()
    if "--mutants" in sys.argv:
        print("mutants:")
        for name, (fn, old, new) in MUT.items():
            raw = (SRC / fn).read_text()
            if raw.count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {raw.count(old)} times")
                continue
            with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
                for f in FILES:
                    shutil.copy(SRC / f, Path(td) / f)
                (Path(td) / fn).write_text(raw.replace(old, new))
                rc = subprocess.run([sys.executable, str(Path(__file__)), "--src", td], capture_output=True, text=True).returncode
                check(rc == 1, f"mutant {name} -> RED (rc={rc})")
    print(f"host_b548c_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
    sys.exit(1 if fails else 0)
