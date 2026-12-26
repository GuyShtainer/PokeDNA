#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_zb_tree_pin_test.py -- BACKLOG #304 (the History TREE, display only), pins WITH TEETH.

The data half (jrnapp_history_tree: summary rows, opened siblings, the 48-row window, the counts) is pinned at RUN time by
tests/host_jrn_funnel_test.c (t_tree_*); the walk itself by tests/host_jrn_kids_test.c. THIS file pins what the host cannot
compile -- the GBA screen source/pdna_hist.c -- as SOURCE TEXT, and proves each pin (and the funnel's tree checks) RED against a named mutant:

  U1  the screen builds its rows with jrnapp_view_rows (the paged tree).
  U2  A on a SIBLING row or a fork row opens (h_fork_press -> jrnapp_branch_open -> h_branch) and never jumps directly; that branch of the key
      handler sits BEFORE the jump branch.
  U3  h_wait takes the deny flag and plays snd_deny (never snd_ok); the main list denies the "not shown" row, the opened branch every row
      nothing can rest on, and the opened branch's A needs the same predicate.
  U4  a fork row toggles only with TWO or more other branches (8 siblings at a time, closing after the last), a lone one opens.
  U5  the jump target: START is jrnapp_tip() (row 0 can be a fork row), A on a step is rows[sel].seq (the root line: 0).
  U6  the footer strings (both lists) fit ui_text's fixed 8x8 grid at x=4: <= 29 characters.
  U7  the summary row renders the count it was given (nsib) and the open/closed glyph; the sibling row shows FLOOR and SAVED marks.
  U8  app_history_branch returns after a first leg that did not arrive, BEFORE the redo tip is re-aimed.
  U9  undo mode still calls jrnapp_history_tree with no open set and no view.
  T1..  (run time) mutants of source/jrn_app.c: the summary miscounts; the branch child counts as its own sibling; an opened fork lists the WRONG
        fork's rows; the window overruns its budget; a sibling is not set off from the branch.  Each must turn host_jrn_funnel_test RED by NAME.

Run: python3 tests/host_zb_tree_pin_test.py   (exit 0 = every pin holds on the real tree AND every mutant is caught)
"""
from __future__ import annotations

import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
S = ROOT / "source"
ROMS = Path(str(pdna_paths.roms_dir()))
SAVES = sorted(ROMS.glob("*.sav")) or sorted((ROOT / "tests" / "fixtures").glob("*.sav"))
fails: list[str] = []

_TOK = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])\'|/\*.*?\*/|//[^\n]*', re.S)


def strip_comments(t: str) -> str:
    return _TOK.sub(lambda m: m.group(0) if m.group(0)[0] in "\"'" else " ", t)


def body(text: str, name: str) -> str | None:
    t = strip_comments(text)
    for m in re.finditer(r"\b" + re.escape(name) + r"\s*\(", t):
        i = m.end()
        depth = 1
        while i < len(t) and depth:
            depth += (t[i] == "(") - (t[i] == ")")
            i += 1
        j = i
        while j < len(t) and t[j] in " \t\r\n":
            j += 1
        if j < len(t) and t[j] == "{":
            depth = 0
            k = j
            while k < len(t):
                depth += (t[k] == "{") - (t[k] == "}")
                k += 1
                if depth == 0:
                    return t[j:k]
    return None


def before(b: str, a: str, c: str) -> bool:
    ia, ic = b.find(a), b.find(c)
    return ia >= 0 and ic >= 0 and ia < ic


def pins(src: dict[str, str]) -> list[tuple[str, bool]]:
    h = src["pdna_hist.c"]
    out: list[tuple[str, bool]] = []
    scr = body(h, "pdna_history_screen_rows") or ""
    fetch = body(h, "h_fetch") or ""
    press = body(h, "h_fork_press") or ""
    branch = body(h, "h_branch") or ""
    hc = strip_comments(h)
    out.append(("U1 the screen builds its rows with jrnapp_view_rows (the paged tree)",
                "jrnapp_view_rows(v, rows, max, &pg->more, &pg->floor_hit)" in fetch and "h_fetch(&v, rows, max, &pg);" in scr
                and "jrnapp_history" not in scr + fetch))
    out.append(("U2a A on a sibling or fork row opens the branch and never jumps directly",
                "app_history_jump" not in press and "app_history_branch" not in press
                and 'jrnapp_branch_open(&b, r->parent, skip, r->kind == JH_SIB ? r->seq : 0u, &steps)' in press
                and "return h_branch(&b, rows, max, steps, note);" in press))
    out.append(("U2c a refused jump that made this branch the current line leaves the branch (the list is rebuilt, never the old line's pages)",
                0 <= branch.find("tip0 = jrnapp_tip();") < branch.find("app_history_branch(") < branch.find("if (moved || jrnapp_tip() != tip0) return 1;")))
    i_open = scr.find("(k & KEY_A) && sel < pg.n && rows[sel].kind != JH_STEP")
    i_jump = scr.find("app_history_jump(")
    out.append(("U2b the fork/sibling branch comes BEFORE the jump (a sibling never falls through into a jump)",
                0 <= i_open < i_jump and scr.count("app_history_jump(") == 1 and "h_fork_press(&v, rows, max, &sel, &note)" in scr))
    out.append(("U3a h_wait(mask, deny_a) plays snd_deny for A when denied and snd_ok otherwise",
                re.search(r"if \(fresh & KEY_A\) \{ if \(deny_a\) snd_deny\(\); else snd_ok\(\); \}", hc) is not None))
    out.append(("U3b both lists hand their deny to h_wait and the jump needs it",
                "deny = sel < pg.n && h_is_cut(&rows[sel]);" in scr and "h_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B | KEY_START, deny)" in scr
                and "((k & KEY_A) && !deny)" in scr
                and "h_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B, !h_branch_can(v, rows, &pg, sel))" in branch
                and "else if ((k & KEY_A) && h_branch_can(v, rows, &pg, sel)) {" in branch
                and "return sel < pg->n && rows[sel].kind == JH_STEP && !rows[sel].open && v->w;" in (body(h, "h_branch_can") or "")))
    out.append(("U4a the toggle is only for two or more other branches (a lone fork opens) and is keyed by the FORK POINT",
                "if (r->kind == JH_FORK && r->nsib > 1) {" in press and "v->open[v->nopen++] = r->parent;" in press
                and "else h_fetch(&v, rows, max, &pg);" in scr and "if (v->open[q] == r->parent) return q;" in (body(h, "h_open_at") or "")))
    out.append(("U4b ... an open fork steps to its next 8, then closes",
                "if (at >= 0 && h_first(v, r) + (int)JA_SIB_SHOW < (int)r->nsib) { v->first[at] = (uint16_t)(h_first(v, r) + JA_SIB_SHOW); return 0; }" in press
                and "for (int q = at >= 0 ? at : 0; q + 1 < v->nopen; q++) { v->open[q] = v->open[q + 1]; v->first[q] = v->first[q + 1]; }" in press
                and "if (at < 0) { v->first[v->nopen] = 0;" in press))
    out.append(("U5 the jump target: START -> jrnapp_tip(), A -> rows[sel].seq on a step (0 on the root line)",
                "const uint32_t target = (k & KEY_START) ? jrnapp_tip() : (sel < pg.n ? rows[sel].seq : 0u);" in scr))
    flat = [x for x in re.findall(r'"([^"]*)"', body(h, "h_hint") or "") if x]
    flat += re.findall(r'(?m)^#define PDNA_HIST_FOOT_\w+\s+"([^"]*)"', src["pdna_layout.h"])
    out.append(("U6 every footer string fits ui_text's 8x8 grid (<= 29 chars): " + ", ".join(str(len(x)) for x in flat),
                len(flat) >= 7 and all(len(x) <= 29 for x in flat)))
    row = body(h, "h_row") or ""
    out.append(("U7a the summary row prints the count it was given and an open/closed glyph",
                """r->open ? '-' : '+', (unsigned)r->nsib, r->disc ? PDNA_HIST_DISC : "other", r->nsib == 1 ? "" : "es");""" in row and "r->kind == JH_FORK" in row))
    out.append(("U7b the sibling row shows FLOOR and SAVED, is set off (bar + dim) and says 'other branch'",
                "r->kind == JH_SIB" in row and "r->crossed" in row and '"SAVED" : (r->disc ? PDNA_HIST_DISC : "other branch")' in row and 'ui_ptext(15, y, ink, "|")' in row))
    two = body(src["pdna_main.c"], "app_history_branch") or ""
    out.append(("U8 a first leg that did not arrive returns before the aim",
                re.search(r"rc = app_history_jump\(q, stop, &n1\);\s*\*moved = n1;\s*if \(rc != AUR_DONE\) return rc;\s*rc = jrnapp_branch_aim\(w\);", two) is not None))
    um = body(h, "pdna_undo_mode_rows") or ""
    out.append(("U9 undo mode calls the tree with no open set and no view",
                "jrnapp_history_tree(rows, max, &more, &floor_hit, 0, 0)" in um and "jrnapp_view_rows" not in um and "h_fetch" not in um))
    return out


def load() -> dict[str, str]:
    return {n: (S / n).read_text() for n in ("pdna_hist.c", "jrn_app.c", "pdna_main.c", "pdna_layout.h")}


def mut(src: dict[str, str], f: str, old: str, new: str) -> dict[str, str]:
    assert old in src[f], f"mutant anchor missing in {f}: {old[:70]!r}"
    d = dict(src)
    d[f] = src[f].replace(old, new, 1)
    return d


UI_MUTANTS: list[tuple[str, str, str, str, str]] = [
    ("M1 the screen builds the unpaged tree", "pdna_hist.c", "pg->n = jrnapp_view_rows(v, rows, max, &pg->more, &pg->floor_hit);",
     "pg->n = jrnapp_history_tree(rows, max, &pg->more, &pg->floor_hit, v->open, v->nopen);", "U1"),
    ("M2 the sibling row becomes JUMPABLE (opening jumps)", "pdna_hist.c", "    return h_branch(&b, rows, max, steps, note);",
     "    app_history_jump(r->seq, 0, 0);\n    return h_branch(&b, rows, max, steps, note);", "U2a"),
    ("M3 the fork/sibling key branch is gone (a sibling falls into the jump)", "pdna_hist.c",
     "(k & KEY_A) && sel < pg.n && rows[sel].kind != JH_STEP", "(k & KEY_A) && 0", "U2b"),
    ("M4 the denied A still plays the CONFIRM blip", "pdna_hist.c", "if (deny_a) snd_deny(); else snd_ok();", "snd_ok();", "U3a"),
    ("M5 the opened branch never denies", "pdna_hist.c", "return sel < pg->n && rows[sel].kind == JH_STEP && !rows[sel].open && v->w;",
     "return sel < pg->n;", "U3b"),
    ("M6 the fork toggle keys on the wrong field (the step seq, 0 on a summary)", "pdna_hist.c", "v->open[v->nopen++] = r->parent;",
     "v->open[v->nopen++] = r->seq;", "U4a"),
    ("M7 the fork toggle never closes (no removal)", "pdna_hist.c",
     "for (int q = at >= 0 ? at : 0; q + 1 < v->nopen; q++) { v->open[q] = v->open[q + 1]; v->first[q] = v->first[q + 1]; }", "", "U4b"),
    ("M8 the fork toggle does not refetch (the rows would stay stale)", "pdna_hist.c", "      else h_fetch(&v, rows, max, &pg);", "", "U4a"),
    ("M9 START jumps to row 0", "pdna_hist.c", "(k & KEY_START) ? jrnapp_tip() :", "(k & KEY_START) ? rows[0].seq :", "U5"),
    ("M10 the look hint overflows the 29-char footer", "pdna_layout.h", '"A look  START newest  B back"', '"A look  START newest  B back!!"', "U6"),
    ("M11 the summary prints one more than it was given", "pdna_hist.c", "(unsigned)r->nsib, r->disc ?", "(unsigned)r->nsib + 1u, r->disc ?", "U7a"),
    ("M12 the sibling row drops its SAVED/other-branch mark", "pdna_hist.c", 'r->saved ? "SAVED" : (r->disc ? PDNA_HIST_DISC : "other branch")', '"recorded"', "U7b"),
    ("M13 a failed first leg goes on to the aim and the redo", "pdna_main.c", "  if (rc != AUR_DONE) return rc;                       /* never aim",
     "  (void)rc;                                            /* never aim", "U8"),
    ("M14 undo mode takes the paged view", "pdna_hist.c", "n = jrnapp_history_tree(rows, max, &more, &floor_hit, 0, 0);",
     "n = jrnapp_view_rows(0, rows, max, &more, &floor_hit);", "U9"),
    ("M15 a lone fork toggles instead of opening", "pdna_hist.c", "if (r->kind == JH_FORK && r->nsib > 1) {", "if (r->kind == JH_FORK) {", "U4a"),
    ("M16 the main list's not-shown row jumps (to before the first step)", "pdna_hist.c", "deny = sel < pg.n && h_is_cut(&rows[sel]);", "deny = false;", "U3b"),
    ("M17 a jump that moved nothing but switched the line stays (the list keeps the old line's pages)", "pdna_hist.c", "if (moved || jrnapp_tip() != tip0) return 1;", "if (moved) return 1;", "U2c"),
]

# (name, edits, the RED line that must appear) -- mutants of source/jrn_app.c run against the REAL funnel test
APP_MUTANTS: list[tuple[str, list[tuple[str, str]], str]] = [
    ("T1 the summary miscounts (+1)", [("f->kind = JH_FORK; f->parent = par[i]; f->nsib = cnt[i];", "f->kind = JH_FORK; f->parent = par[i]; f->nsib = (uint16_t)(cnt[i] + 1u);")], "FORK-2: the summary names the fork point"),
    ("T2 the branch child counts as its own sibling (skip dropped)", [("for (i = 0; i < nb; i++) { par[i] = rows[i].parent; skip[i] = rows[i].seq; }", "for (i = 0; i < nb; i++) { par[i] = rows[i].parent; skip[i] = 0; }")], "FORK-2: the summary names the fork point"),
    ("T3 an opened fork lists the WRONG fork's rows (the first fork's siblings under every fork)", [("jrn_kid_list(&s_j, rows[i].parent, i ? rows[i - 1].seq : 0u,", "jrn_kid_list(&s_j, rows[1].parent, rows[0].seq,")], "TWO opened forks, each with ITS OWN sibling"),
    ("T4 the window overruns its budget (trim off by one)", [("while (total > max && nb > 1) {", "while (total > max + 1 && nb > 1) {")], "never over the budget"),
    ("T5 the branch's marks move when a fork is opened (a sibling row is a JH_STEP)", [("sb->kind = JH_SIB; sb->parent = par[i];", "sb->kind = JH_STEP; sb->parent = par[i];")], "OPEN: NEW, summary(open), one sibling"),
    ("T6 a fork directly above a SAVED branch row loses the mark below it (saved cleared on the row after a summary)", [("    if (dest != i) memmove(&rows[dest], &rows[i], sizeof rows[0]);", "    if (dest != i) { memmove(&rows[dest], &rows[i], sizeof rows[0]); rows[dest].saved = 0; }")], "a fork directly above a SAVED mark"),
    ("T7 the sibling's SAVED mark is never set", [("sb->saved = (kid[k].seq == s_saved) ? 1 : 0;", "sb->saved = 0;")], "a sibling that IS the saved step shows SAVED"),
    ("T8 the open set is ignored (an opened fork stays collapsed)", [("static int ja_is_open(const uint32_t* open_forks, int nopen, uint32_t p) {\n  int i;", "static int ja_is_open(const uint32_t* open_forks, int nopen, uint32_t p) {\n  int i;\n  if (p != 0xFFFFFFFFu) return 0;")], "OPEN: NEW, summary(open), one sibling"),
]


def check(label: str, ok: bool) -> None:
    print(("ok   " if ok else "FAIL ") + label)
    if not ok:
        fails.append(label)


def funnel(core: Path, tag: str) -> tuple[int, str]:
    exe = Path(tempfile.gettempdir()) / f"hjf_zbtree_{tag}_{os.getpid()}"
    cmd = ["cc", "-std=c11", "-w", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf",
           "-I", str(core), "-I", str(ROOT / "tests" / "hostfat"), "-I", str(ROOT / "lib" / "fatfs"), "-I", str(S),
           str(ROOT / "tests" / "host_jrn_funnel_test.c"), str(S / "img_stage.c"), str(S / "gen3_save.c"), str(S / "journal.c"),
           str(S / "journal_undo.c"), str(S / "journal_fs.c"), str(core / "jrn_app.c"), str(S / "savefile.c"),
           str(ROOT / "lib" / "fatfs" / "ff.c"), str(ROOT / "lib" / "fatfs" / "ffunicode.c"), str(ROOT / "tests" / "hostfat" / "ramdisk.c"), "-o", str(exe)]
    b = subprocess.run(cmd, capture_output=True, text=True)
    if b.returncode != 0:
        return 99, b.stderr[-300:]
    r = subprocess.run([str(exe), str(SAVES[0])], capture_output=True, text=True)
    exe.unlink(missing_ok=True)
    return r.returncode, r.stdout


def main() -> int:
    src = load()
    for label, ok in pins(src):
        check(label, ok)
    for name, f, old, new, pin in UI_MUTANTS:
        m = pins(mut(src, f, old, new))
        red = [lb for lb, ok in m if not ok]
        check(f"{name} -> RED by {pin}: {red[0][:60] if red else '(SURVIVED)'}", any(lb.startswith(pin) for lb in red))
    if not SAVES:
        print("SKIP (no corpus .sav: the funnel mutants need one)")
        return 1 if fails else 0
    # Each funnel build is independent: the control + every app mutant gets its own scratch dir and
    # exe tag and they run concurrently (HOST_INNER_JOBS workers, default CPU count); the checks are
    # reported in the original order.
    jobs: list[tuple[str, str]] = [("T0", (S / "jrn_app.c").read_text())]
    for _name, edits, _want in APP_MUTANTS:
        text = (S / "jrn_app.c").read_text()
        for old, new in edits:
            assert text.count(old) == 1, f"mutant anchor missing/duplicated: {old[:70]!r}"
            text = text.replace(old, new, 1)
        jobs.append((f"M{len(jobs)}", text))

    def run_job(job: tuple[str, str]) -> tuple[int, str]:
        tag, text = job
        with tempfile.TemporaryDirectory(prefix="zbtree-") as td:
            core = Path(td)
            (core / "jrn_app.c").write_text(text)
            return funnel(S if tag == "T0" else core, tag)

    workers = max(1, int(os.environ.get("HOST_INNER_JOBS", "0") or 0) or (os.cpu_count() or 1))
    with ThreadPoolExecutor(max_workers=workers) as ex:
        results = list(ex.map(run_job, jobs))
    rc, out = results[0]
    check("T0 the real funnel (tree checks included) is green", rc == 0)
    for (name, _edits, want), (rc, out) in zip(APP_MUTANTS, results[1:]):
        line = next((ln for ln in out.splitlines() if want in ln and ln.startswith("FAIL")), "")
        check(f"{name} -> RED: {line[:90] if line else '(rc %d, no matching FAIL line)' % rc}", rc != 0 and bool(line))
    print("FAILED: " + "; ".join(fails) if fails else "host_zb_tree_pin_test: every pin holds and every mutant is caught")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
