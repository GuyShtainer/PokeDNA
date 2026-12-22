#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B548f2 (F2 honest un-beat, F4 dialog wording/order): source pins, plus mutants of the pure core run through the C host test.

Pins (source text, comments stripped):
  * g1l_rel_build cuts the walk's list with gbrel1_keep (direction = !was; masked_only = the row is beaten AND its own mask bit is set,
    i.e. this visit's "beat with A" made it), recomputes the totals with gbml1_rel_resum; rel_text and rel_peek both go through it;
  * ml_switch calls ops->caution BEFORE ml_rel_ask, and ml_rel_ask stays before the own flip; the STORY warning takes rel_peek's answer;
  * the warning's parenthesis words: READY_3 (both) / 3B / 3G / 2N (neither); g1l_rel_peek says unknown (-1) when the walk found nothing;
  * k_g1l_ops ends with rel_peek, caution; the layout strings fit (host_textfit_test.c pins them: HEAD_CHANGE is checked there).
The C behaviour (count == changed flags, beat then un-beat in one visit is the identity, the 'Change' header) is in
tests/host_gbmaplist1_test.c (needs the Red/Yellow corpus). --mutants: pure-core mutants compile that test and must FAIL it; source mutants must go RED here.
Usage: host_b548f2_sites_test.py [--src DIR] | --mutants"""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
for i, a in enumerate(sys.argv):
    if a == "--src":
        SRC = Path(sys.argv[i + 1])
fails = 0
FILES = ("pdna_maplist.c", "pdna_gbmaplist1.c", "gb_rel1.c", "gb_maplist1.c", "rom_maplist.h")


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
    layout = (ROOT / "source" / "pdna_layout.h").read_text()

    rb = squash(body("g1l_rel_build", gl))
    check("gbrel1_keep(c->s, G1L_RAM_GAME, k_fs_field, k_fs_base, G1L_NFS, c->xmask, G1L_XMASK_BYTES * 8u, c->rel->e, nw, !was, own)" in rb,
          "(F2a) g1l_rel_build cuts the list with gbrel1_keep: direction !was, the entries of the walk")
    check("const bool own = g1l_xm_get(c->xmask, ML_ROW_FS(r), fl);" in rb,
          "(F2b) masked_only = the row's own mask bit is set (this visit's beat OR un-beat: B548f3 dropped 'was &&')")
    check("gbml1_rel_resum(&c->L, r, c->rel->e, n, sum)" in rb and rb.find("gbrel1_keep(") < rb.find("gbml1_rel_resum("),
          "(F2a) the totals are recomputed over the kept entries")
    check("!was && gbml1_row_battled(&c->L, r)" in rb and "b != (gbml1_is_yellow(c->g) ? 22u : 18u)) return 0;" in rb and "GBF_G1_MAP_SCRIPTS, 0u, &b" in rb,
          "(B548f3-F1) Oak's Lab: no offer unless the lab script is at its last step (22 Yellow / 18 Red), as the host model in host_gbmaplist1_test replays")
    check("(was || own) && ML_ROW_FS(r) == GBML1_FS_EVENT && ML_ROW_CLASS(r) == ML_C_STORY" in rb and "p->map != r->map || p->idx != r->idx || ML_ROW_FS(p) != GBML1_FS_TOGGLE" in rb,
          "(B548f3-F4) an event story row adds its own person's toggle (same map and object), as the host model replays")
    check("if (!have) { c->rel->e[nw].fs = GBREL1_TOG; c->rel->e[nw].on = 1u; c->rel->e[nw].bit = p->flag; nw++; }" in rb, "(B548f4-F2) the own person is added once, as hidden by the win (on = 1)")
    ra = squash(body("ml_rel_ask", ml))
    check("const bool must = d.nl < 0; if (must) d.nl = -d.nl;" in ra and "if (a || !must) return true;" in ra, "(B548f4-F2) all-or-nothing ask: the sign is decoded, B goes to the second box (B556), a one-way B does not")
    check("if (!ml_rel_ask(ops, ctx, list, k, env)) return false;" in squash(body("ml_switch", ml)), "(B548f4-F2) B on an all-or-nothing ask stops before the flip")
    rt = squash(body("g1l_rel_text", gl))
    check("g1l_rel_build(c, k, &sum, &walked) == 0) return 0;" in rt and "sum.tog_on ? -nl : nl" in rt and "c->nrel = sum.n;" in rt, "(F2a) g1l_rel_text offers only what the cut left; 0 kept = no ask")
    rp = squash(body("g1l_rel_peek", gl))
    check("g1l_rel_build(c, k, &sum, &walked)" in rp and "if (walked == 0) return -1;" in rp and "sum.badge ? 1 : 0" in rp and "sum.gym ? 2 : 0" in rp,
          "(F4i) rel_peek answers badge/gym from the cut sum, unknown when the walk found nothing")
    check("c->nrel = 0; c->rel_all = false;" in rp, "a peek leaves no offer behind")
    fi = squash(body("g1l_flip", gl))
    check("gbrel1_apply(c->s" in fi and "c->rel->e, c->nrel, !was)" in fi, "the flip applies the same kept entries it offered")
    ca = squash(body("g1l_caution", gl))
    check("if (c->warned || !c->can_edit" in ca and "c->warned = true;" in ca and "PDNA_GBFLIP_CAUTION_T" in ca and "g1l_region_ok(c, ML_ROW_FS(r))" in ca,
          "(F4iii) g1l_caution: once per visit, only when the flip will go ahead")
    ops = re.search(r"k_g1l_ops = \{([^}]*)\}", gl, re.S)
    ot = squash(ops.group(1)).strip() if ops else ""
    check(ot.endswith("g1l_rel_take, g1l_row_battled, g1l_rel_peek, g1l_caution"), "k_g1l_ops ends with rel_peek, caution")

    sw = squash(body("ml_switch", ml))
    i_c = sw.find("ops->caution(ctx, list, k);")
    i_a = sw.find("ml_rel_ask(ops, ctx, list, k, env)")
    i_f = sw.find("if (!ops->flip(ctx, list, k))")
    i_w = sw.find("dlg_text_ex(&d, kind, shared")
    check(0 <= i_w < i_c < i_a < i_f, "(F4iii) ml_switch order: STORY warning, CAUTION, the A/B ask, the flip")
    check("ops->rel_peek(ctx, list, k)" in sw and "ML_SW_WARN_TRAINER_READY || kind == ML_SW_WARN_TRAINER_BEATEN" in sw, "(F4i) the trainer warning asks rel_peek")
    dt = squash(body("dlg_text_ex", ml))
    check("peek == 0) { d->line[1] = PDNA_ML_DLG_READY_2N; d->line[2] = \"\"; }" in dt and "peek == 1) d->line[2] = PDNA_ML_DLG_READY_3B;" in dt
          and "peek == 2) d->line[2] = PDNA_ML_DLG_READY_3G;" in dt and "peek == 0) d->line[1] = PDNA_ML_DLG_BEATEN_2N;" in dt,
          "(F4i) the warning's words follow peek: neither / badge / gym; -1 keeps the old words")
    check("d->line[1] = ml_people_line(done, 2); d->line[2] = ml_people_line(done, 3);" in dt and "ml_state_marked(state)" in squash(body("ml_row_done", ml)),
          "(B548f4-F4) the People dialog takes its words from ml_people_line(done) and done reads the state word with its +N tail")
    check("done ? PDNA_ML_DLG_PEOPLE_2 : PDNA_ML_DLG_PEOPLE_2H" in squash(strip((SRC / "rom_maplist.h").read_text())), "(B548f4-F4) hidden -> shown keeps the old words, shown -> hidden warns")
    rel = squash(strip((SRC / "gb_rel1.c").read_text()))
    check("(on1 != 0u && on0 != 0u) rel_fmt(lines[0], GBREL1_LINE_LEN, PDNA_ML_REL_HEAD_CHANGE" in rel, "(F4ii) a mixed list says Change")
    for nm in ("PDNA_ML_DLG_READY_3B", "PDNA_ML_DLG_READY_3G", "PDNA_ML_DLG_READY_2N", "PDNA_ML_DLG_BEATEN_2N", "PDNA_ML_REL_HEAD_CHANGE"):
        check(re.search(r"#define " + nm + r"\s+\"", layout) is not None, f"{nm} is in pdna_layout.h")
    tf = (ROOT / "tests" / "host_textfit_test.c").read_text()
    check("PDNA_ML_REL_HEAD_CHANGE" in tf and "PDNA_ML_DLG_READY_3B" in tf, "the new strings are fit-checked by host_textfit_test.c")


# source mutants: (file, old, new) -> this test must go RED
MUT = {
    "F2b-ignore-xmask": ("pdna_gbmaplist1.c", "const bool own = g1l_xm_get(c->xmask, ML_ROW_FS(r), fl);", "const bool own = false;"),
    "F1-oak-guard-wrong-step": ("pdna_gbmaplist1.c", "gbml1_is_yellow(c->g) ? 22u : 18u", "gbml1_is_yellow(c->g) ? 22u : 10u"),
    "F4-person-only-when-beaten": ("pdna_gbmaplist1.c", "if ((was || own) && ML_ROW_FS(r) == GBML1_FS_EVENT", "if (was && ML_ROW_FS(r) == GBML1_FS_EVENT"),
    "F2a-no-cut": ("pdna_gbmaplist1.c", "c->rel->e, nw, !was, own);", "c->rel->e, 0, !was, own);"),
    "F4iii-caution-after-ask": ("pdna_maplist.c", "  if (ops->caution) ops->caution(ctx, list, k);   /* B548f2-F4: the soft-lock CAUTION first, then the ask */\n  if (!ml_rel_ask(ops, ctx, list, k, env)) return false;",
                                "  if (!ml_rel_ask(ops, ctx, list, k, env)) return false;\n  if (ops->caution) ops->caution(ctx, list, k);"),
    "B548f4-b-still-flips": ("pdna_maplist.c", "  if (!ml_rel_ask(ops, ctx, list, k, env)) return false;", "  (void)ml_rel_ask(ops, ctx, list, k, env);"),
    "B548f4-own-person-on0": ("pdna_gbmaplist1.c", "c->rel->e[nw].on = 1u; c->rel->e[nw].bit = p->flag;", "c->rel->e[nw].on = 0u; c->rel->e[nw].bit = p->flag;"),
    "B548f4-no-have-check": ("pdna_gbmaplist1.c", "if (!have) { c->rel->e[nw].fs", "if (1) { c->rel->e[nw].fs"),
    "B548f4-sign-not-decoded": ("pdna_maplist.c", "  if (must) d.nl = -d.nl;\n", "\n"),
    "B548f4-people-always-old": ("pdna_maplist.c", "ml_people_line(done, 2)", "ml_people_line(true, 2)"),
    "F4i-peek-ignored": ("pdna_maplist.c", "ops->rel_peek(ctx, list, k) : -1;", "-1 : -1;"),
}
# pure-core mutants: compile tests/host_gbmaplist1_test.c with the mutated gb_rel1.c; the run must report failures
CMUT = {
    "F2a-keep-skips-filter": ("gb_rel1.c", "    if (gbfl_get_in(s, g, fld[e[i].fs], e[i].bit) == want) continue;      /* already there: nothing to change */\n", ""),
    "F2b-keep-ignores-xmask": ("gb_rel1.c", "    if (masked_only && !((xmask[k >> 3] >> (k & 7u)) & 1u)) continue;", "    if (0) continue;"),
    "F4ii-never-change": ("gb_rel1.c", "if (on1 != 0u && on0 != 0u) rel_fmt(", "if (0) rel_fmt("),
}
CC_SRCS = "gb_maplist1 gb_rel1 gb_flags_rw rom_gbmap obj_group obj_role gb_bag gb_item_names gb_fields gb_session gb_edit gen1_save gen1_write gen2_save gen2_write data_tables item_map_g2g3 item_map_g1g2 gen3_to_gb gb_sidecar bank_cell gen3_edit gen3_mon gen3_box gen3_save gen3_daycare".split()


def run_c(td, repl_name, repl_path):
    exe = Path(td) / "t"
    srcs = [str(repl_path) if n + ".c" == repl_name else str(SRC / (n + ".c")) for n in CC_SRCS]
    roms = os.environ.get("PDNA_ROMS") or str(ROOT.parents[4] / "roms")
    cc = ["cc", "-std=c11", "-w", f'-DPDNA_ROMS="{roms}"', "-I", str(SRC), "-I", str(ROOT / "tests"), str(ROOT / "tests" / "host_gbmaplist1_test.c")] + srcs + ["-o", str(exe)]
    r = subprocess.run(cc, capture_output=True, text=True, cwd=str(ROOT))
    if r.returncode != 0:
        return None, r.stderr[-300:]
    out = subprocess.run([str(exe)], capture_output=True, text=True, cwd=str(ROOT)).stdout
    m = re.search(r"(\d+) checks, (\d+) failed", out)
    return (int(m.group(1)), int(m.group(2))) if m else None, out[-200:]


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
        for name, (fn, old, new) in CMUT.items():
            raw = (SRC / fn).read_text()
            if raw.count(old) != 1:
                check(False, f"C mutant {name}: the target text occurs {raw.count(old)} times")
                continue
            with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
                p = Path(td) / fn
                p.write_text(raw.replace(old, new))
                res, tail = run_c(td, fn, p)
                check(res is not None and res[0] > 0 and res[1] > 0, f"C mutant {name} -> host_gbmaplist1_test RED ({res})")
    print(f"host_b548f2_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
    sys.exit(1 if fails else 0)
