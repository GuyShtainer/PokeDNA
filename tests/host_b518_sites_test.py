#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B518-B sites pin: the Mirage finder's pick list (pdna_mirfind_sav.c, needs tonc so the host C tests cannot reach it)
and the walker that reads only the ticked saves. Style of host_b512_sites_test.py: pins + `--mutants` (every mutant runs
on in-memory copies of the sources and each must go RED).
Usage: host_b518_sites_test.py [--mutants]"""
import re, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_b512_sites_test import strip, body, WRITE, DRAW  # noqa: E402  (the shared source-pin helpers)

SRC = Path(__file__).resolve().parent.parent / "source"


def load():
    return {"mf": (SRC / "pdna_mirfind.c").read_text(), "sav": (SRC / "pdna_mirfind_sav.c").read_text(),
            "tree": (SRC / "mf_tree.c").read_text(), "hdr": (SRC / "pdna_mirfind.h").read_text()}


def tokens(call_body, fn):
    """The whole `|`-split tokens of the first fn( ... ) argument list in call_body that contains KEY_UP."""
    for m in re.finditer(re.escape(fn) + r"\(([^;]*?)\);", call_body):
        if "KEY_UP" in m.group(1):
            return [x.strip() for x in m.group(1).split("|")]
    return []


def checks(T):
    out = []
    def ck(name, ok): out.append((name, bool(ok)))
    mf, sav, tree, hdr = T["mf"], T["sav"], T["tree"], T["hdr"]
    run, wk, cm, pk, pd = body("mf_run", mf), body("mf_sav_walk", sav), body("sv_commit", sav), body("mf_sav_pick", sav), body("pk_draw", sav)
    st = strip(sav)
    sw = (re.search(r"static bool sv_stop\(void\) \{[^}]*\}", st) or [""])[0]
    ls = body("mf_sav_list", sav)
    ck("bodies found", all((run, wk, cm, pk, pd, sw, ls)))
    # (a) SELECT
    s0 = run.find("if (k & KEY_SELECT)")
    sel = run[s0:] if s0 >= 0 else ""
    p, c, w, t = (sel.find(x) for x in ("mf_sav_pick(s)", "mf_collect(s, sb1, pc)", "mf_sav_walk(s, MF_MODE_COLLECT)", "mf_table(s, sb1, pc)"))
    ck("(a) SELECT: mf_sav_pick gates mf_collect, then the COLLECT walk, then mf_table", 0 <= p < c < w < t and "if (mf_sav_pick(s)) {" in sel)
    ck("(a) SELECT: sav_n and sav_skip are zeroed before the walk", re.search(r"s->sav_n = 0;\s*s->sav_skip = 0;\s*s->sav_n = mf_sav_walk", sel) is not None)
    # (b) tick test before sv_file
    tk = "!(s->list.tick & (1u << i)) || !p) continue;"
    ck("(b) the tick test precedes sv_file in mf_sav_walk", 0 <= wk.find(tk) < wk.find("sv_file("))
    ck("(b) the walk loop is bounded by list.n and MFT_MAX", re.search(r"i < s->list\.n && i < MFT_MAX; i\+\+\) \{\s*const char\* p", wk) is not None)
    # (c) pick walks only when not listed
    ck("(c) mf_sav_pick lists only when !s->list.listed", "if (!s->list.listed && !mf_sav_list(s)) return 0;" in pk)
    # (d) the walk never steps the tree
    ck("(d) mf_sav_walk never calls mft_step/mft_begin", "mft_step(" not in wk and "mft_begin(" not in wk)
    # (e) the overlay assert
    ck("(e) _Static_assert(sizeof(MftWalk) <= MF_WORK_BYTES)", re.search(r"_Static_assert\(sizeof\(MftWalk\) <= MF_WORK_BYTES,", st) is not None)
    # (f) sv_commit label cap
    ck("(f) sv_commit labels with cap 14 from the list index", "mft_label(&s->list, s->sav.cur, 14, s->sav_owner[i]);" in cm)
    ck("(f) cap 14 + NUL fits sav_owner (MF_SAVNAME_BYTES 24)", re.search(r"#define MF_SAVNAME_BYTES 24u", T["hdr"]) is not None)
    # (g) rows
    ck("(g) pick rows print %.23s from a cap-23 label", '"%c [%c] %.23s"' in pd and "mft_label(&s->list, i, 23, lb)" in pd)
    # (h) stop
    ck("(h) sv_stop: key_poll then key_is_down(KEY_B)", re.search(r"key_poll\(\);\s*return key_is_down\(KEY_B\) != 0;", sw) is not None)
    ck("(h) sv_stop is called in mf_sav_list's loop and mf_sav_walk's loop", "sv_stop()" in ls and "sv_stop()" in wk
       and wk.find("sv_stop()") < wk.find("sv_file(") and ls.find("sv_stop()") > ls.find("mft_step("))
    # (i) pick mask
    tk_p = tokens(pk, "mf_wait")
    ck("(i) pick mask: whole tokens KEY_UP KEY_DOWN KEY_A KEY_L KEY_R KEY_START KEY_B", sorted(tk_p) == sorted(["KEY_UP", "KEY_DOWN", "KEY_A", "KEY_L", "KEY_R", "KEY_START", "KEY_B"]))
    ck("(i) pick keys act: START returns 1, B returns 0, A toggles bit cur",
       "if (k & KEY_START) return 1;" in pk and "if (k & KEY_B) return 0;" in pk and "s->list.tick ^= 1u << cur;" in pk)
    # (j) table mask unchanged
    ck("(j) the table mask at mf_run is UP DOWN SELECT A B", sorted(tokens(run, "mf_wait")) == sorted(["KEY_UP", "KEY_DOWN", "KEY_SELECT", "KEY_A", "KEY_B"]))
    # (k) mf_tree.c is pure
    tr = strip(tree)
    ck("(k) mf_tree.c: no tonc/ui/sys include", not re.search(r'#include\s*[<"](tonc|ui|sys|pdna_\w+)', tr))
    ck("(k) mf_tree.c: no printf family", not re.search(r"\b(si|sn|v|f)?s?n?printf\(", tr))
    ck("(k) mf_tree.c: no non-const static data, no EWRAM_BSS",
       not [l for l in tr.split("\n") if re.match(r"\s*static\b", l) and "(" not in l.split("=")[0] and "const" not in l] and "EWRAM_BSS" not in tr)
    # (l)(m)
    ck("(l) mf_tree.c has no write call or flag (host_b512 WRITE regex)", not re.search(WRITE, tr))
    ck("(m) mf_tree.c draws nothing (host_b512 DRAW regex, plus ui_)", not re.search(DRAW, tr) and "ui_" not in tr)
    # (n) layout
    ms = hdr[hdr.find("typedef struct {\n  uint8_t   bm["):hdr.find("} MfState;")]
    members = [l for l in strip(ms).split("\n") if l.strip().endswith(";")]
    ck("(n) MftList is the LAST member of MfState", members and re.search(r"\bMftList\s+list;", members[-1]) is not None)
    ck("layout: work is a union with MftWalk", re.search(r"union \{\s*uint8_t work\[MF_WORK_BYTES\];\s*MftWalk walk;\s*\};", strip(hdr)) is not None)
    sc = hdr[hdr.rfind("typedef struct {", 0, hdr.find("} MfSavCtx;")):hdr.find("} MfSavCtx;")]
    ck("layout: MfSavCtx dropped dir/fi/dirp and has cur + pad[3]", not re.search(r"\b(dir|fi|dirp)\b\s*[;\[]|\bFILINFO\b|\bDIR\b", strip(sc)) and "uint8_t    cur;" in sc and "uint8_t    pad[3];" in sc)
    ck("pdna_mirfind.c: mf_wait is not static (the pick screen reuses it)", re.search(r"^uint16_t mf_wait\(uint16_t mask\) \{", mf, re.M) is not None)
    ck("the old SELECT early return (sav_n > 0 || sav_skip > 0) is gone", "s->sav_n > 0 || s->sav_skip > 0" not in wk)
    # (o) footer: one string per cell; the skip count lives on line 141, never at y=152 beside the key line
    dr = body("mf_draw", mf)
    ck("(o) mf_draw: the only ui_text at y=152 is the key line", re.findall(r"ui_text\(\d+, 152,", dr) == ["ui_text(4, 152,"])
    ck("(o) mf_draw: sav_skip text is drawn at y=141", "ui_text(6, 141, UI_DIM, b)" in dr and "skipped\", (int)s->sav_skip" in dr)
    # (p) reading line: the full label, no %.11s cut, cap 23 label
    pg = body("sv_progress", sav)
    ck("(p) sv_progress draws the label whole (no %.Ns cut)", "ui_text(6, 64, UI_DIM, label)" in pg and not re.search(r"%\.\d+s", pg))
    ck("(p) the progress label is built with cap 23 into a 24-byte buffer", "mft_label(&s->list, i, 23, lb);" in wk and "char lb[24];" in wk)
    # (q) F1: a cap hit is shown. The empty-list screen for full says so, every line fits the 184 px (23 char) width
    i0 = pk.find("if (s->list.n == 0 && s->list.full) {")
    i1 = pk.find("if (s->list.n == 0) {")
    full_blk = pk[i0:i1] if 0 <= i0 < i1 else ""
    lines = re.findall(r'ui_text\(6, \d+, UI_WARN, "([^"]*)"\)', full_blk)
    ck("(q) F1: n==0 && full draws a 'Search stopped early' screen before the 'No other' one", "Search stopped early" in full_blk and "mf_wait(KEY_B)" in full_blk)
    ck("(q) F1: every stopped-early line is at most 23 chars (184 px at 8 px a glyph)", lines and all(len(x) <= 23 for x in lines))
    # (r) F4: a Hold-B stop counts every ticked save not yet handled as skipped (seen = handled, incl. too-long ones)
    ck("(r) F4: the stop adds total - seen to skipped, then breaks", "if (sv_stop()) { skipped += total - seen; break; }" in wk)
    ck("(r) F4: seen counts after the stop test and before the length skip", 0 <= wk.find("skipped += total - seen") < wk.find("seen++;") < wk.find("strlen(p)"))
    # (s) F5: the "N too long" note (N up to 255 = 12 glyphs at 8 px) must end inside 240 px and clear the left key hint
    m = re.search(r'siprintf\(b, "([^"]*)", \(int\)s->list\.too_long\); ui_text\((\d+), 143,', pd)
    wid = len(m.group(1).replace("%d", "255")) * 8 if m else 999
    x = int(m.group(2)) if m else 999
    ck("(s) F5: 'N too long' at N=255 ends at or before x=240", m and x + wid <= 240)
    ck("(s) F5: 'N too long' starts right of the 'L/R page  B back' hint (ends x=134)", m and x >= 134 + 8)
    # (t) F7: the guards the host RAM disk cannot reach alone (a short read, a failing f_close, an lseek past the end are
    # redundant with the 0x1C000 size gate and FatFs's own checks there), pinned at the source. The behaviour under a
    # read fault is the host_mftree sweep (t_read_faults); a dead guard here would only show on a card FatFs lies about.
    sg, hs = body("t_sig_at", tree), body("t_has_sig", tree)
    ck("(t) sig bodies found", sg and hs)
    ck("(t) t_sig_at: lseek result and f_tell both checked", "if (f_lseek(f, at) != FR_OK || f_tell(f) != at) return false;" in sg)
    ck("(t) t_sig_at: the f_read result and the 4-byte count both checked", "if (f_read(f, b, 4, &br) != FR_OK || br != 4u) return false;" in sg)
    ck("(t) t_has_sig: a failing f_close voids the signature", "if (f_close(&w->f) != FR_OK) ok = false;" in hs)
    ck("(t) t_has_sig: opens FA_READ only and closes in the same call", "f_open(&w->f, w->dir, FA_READ)" in hs and hs.count("f_close(") == 1)
    return out


def mutants(T):
    def sub(k, a, b, n=1):
        assert T[k].count(a) >= 1, (k, a)
        U = dict(T); U[k] = T[k].replace(a, b, n); return U
    M = {}
    M["(a) mf_collect removed"] = sub("mf", "        mf_collect(s, sb1, pc);\n", "")
    M["(a) mf_collect after the walk"] = sub("mf", "        mf_collect(s, sb1, pc);\n        s->sav_n = 0; s->sav_skip = 0;\n        s->sav_n = mf_sav_walk(s, MF_MODE_COLLECT);",
                                             "        s->sav_n = 0; s->sav_skip = 0;\n        s->sav_n = mf_sav_walk(s, MF_MODE_COLLECT);\n        mf_collect(s, sb1, pc);")
    M["(a) pick does not gate"] = sub("mf", "if (mf_sav_pick(s)) {", "if (mf_sav_pick(s) || 1) {")
    M["(b) tick test removed"] = sub("sav", "!(s->list.tick & (1u << i)) || !p) continue;", "!p) continue;")
    M["(b) 1u << (i + 1)"] = sub("sav", "!(s->list.tick & (1u << i)) || !p) continue;", "!(s->list.tick & (1u << (i + 1))) || !p) continue;")
    M["(b) loop unbounded"] = sub("sav", "i < s->list.n && i < MFT_MAX; i++) {\n    const char* p", "i < s->list.n; i++) {\n    const char* p")
    M["(c) listed -> n"] = sub("sav", "if (!s->list.listed && !mf_sav_list(s)) return 0;", "if (!s->list.n && !mf_sav_list(s)) return 0;")
    M["(d) mft_step in the walk loop"] = sub("sav", "    k++;\n    mft_label(&s->list, i, 23, lb);", "    k++; (void)mft_step(&s->walk, &s->list);\n    mft_label(&s->list, i, 23, lb);")
    M["(e) overlay assert removed"] = sub("sav", "_Static_assert(sizeof(MftWalk) <= MF_WORK_BYTES,", "_Static_assert(1,")
    M["(f) label cap 14 -> 24"] = sub("sav", "s->sav.cur, 14, s->sav_owner[i]", "s->sav.cur, 24, s->sav_owner[i]")
    M["(g) %.23s -> %.24s"] = sub("sav", '"%c [%c] %.23s"', '"%c [%c] %.24s"')
    M["(h) key_is_down -> key_hit"] = sub("sav", "return key_is_down(KEY_B) != 0;", "return key_hit(KEY_B) != 0;")
    M["(h) walk-loop stop removed"] = sub("sav", "    if (sv_stop()) { skipped += total - seen; break; }   /* Hold B: the unread ticked saves count as skipped */\n", "")
    M["(h) list-loop stop removed"] = sub("sav", "    if (sv_stop()) { mft_abort(&s->walk); return false; }\n", "")
    M["(h) key_poll dropped"] = sub("sav", "static bool sv_stop(void) { key_poll(); return", "static bool sv_stop(void) { return")
    M["(i) KEY_START -> KEY_SELECT"] = sub("sav", "KEY_L | KEY_R | KEY_START | KEY_B)", "KEY_L | KEY_R | KEY_SELECT | KEY_B)")
    M["(i) KEY_L -> KEY_LEFT"] = sub("sav", "KEY_A | KEY_L | KEY_R | KEY_START", "KEY_A | KEY_LEFT | KEY_R | KEY_START")
    M["(i) KEY_A dropped"] = sub("sav", "KEY_DOWN | KEY_A | KEY_L", "KEY_DOWN | KEY_L")
    M["(j) KEY_START added to the table mask"] = sub("mf", "u16 k = mf_wait(KEY_UP | KEY_DOWN | KEY_SELECT | KEY_A | KEY_B);", "u16 k = mf_wait(KEY_UP | KEY_DOWN | KEY_SELECT | KEY_A | KEY_B | KEY_START);")
    M["(k) tonc included in mf_tree.c"] = sub("tree", "#include <stdint.h>", "#include <tonc.h>\n#include <stdint.h>")
    M["(k) siprintf in mf_tree.c"] = sub("tree", "void mft_abort(", "void mft_zz(char* b) { siprintf(b, \"x\"); }\nvoid mft_abort(")
    M["(k) non-const static in mf_tree.c"] = sub("tree", "#define T_MIN_SIZE", "static int t_cnt;\n#define T_MIN_SIZE")
    M["(k) EWRAM_BSS in mf_tree.c"] = sub("tree", "#define T_MIN_SIZE", "EWRAM_BSS int t_cnt;\n#define T_MIN_SIZE")
    M["(l) FA_WRITE in mf_tree.c"] = sub("tree", "FA_READ", "FA_READ | FA_WRITE")
    M["(m) ui_text in mft_step"] = sub("tree", "int mft_step(MftWalk* w, MftList* L) {", "int mft_step(MftWalk* w, MftList* L) {\n  ui_text(0, 0, 0, \"x\");")
    M["(n) MftList moved before work"] = sub("hdr", "  MftList   list;                                     /* B518: the pick list, the LAST member                   */\n", "")
    U = M["(n) MftList moved before work"]; U = dict(U)
    U["hdr"] = U["hdr"].replace("  union {\n    uint8_t work", "  MftList   list;\n  union {\n    uint8_t work", 1)
    M["(n) MftList moved before work"] = U
    M["layout: work no longer a union"] = sub("hdr", "  union {\n    uint8_t work[MF_WORK_BYTES];", "  struct {\n    uint8_t work[MF_WORK_BYTES];")
    M["layout: MfSavCtx dirp back"] = sub("hdr", "  char       path[200];\n  uint8_t    cur;", "  char       dirp[160];\n  char       path[200];\n  uint8_t    cur;")
    M["mf_wait static again"] = sub("mf", "uint16_t mf_wait(uint16_t mask) {", "static uint16_t mf_wait(uint16_t mask) {")
    M["old early return back"] = sub("sav", "  for (int i = 0; i < s->list.n && i < MFT_MAX; i++) if (s->list.tick & (1u << i)) total++;",
                                     "  if (mode == MF_MODE_COLLECT && (s->sav_n > 0 || s->sav_skip > 0)) return s->sav_n;\n  for (int i = 0; i < s->list.n && i < MFT_MAX; i++) if (s->list.tick & (1u << i)) total++;")
    M["(o) skip count back at x=160 y=152"] = sub("mf", "    if (b[0]) ui_text(6, 141, UI_DIM, b);\n  }", "    if (b[0]) ui_text(6, 141, UI_DIM, b);\n  }\n  if (s->sav_skip) { char z[16]; siprintf(z, \"%d skipped\", (int)s->sav_skip); ui_text(160, 152, UI_DIM, z); }")
    M["(o) skip count moved to y=152"] = sub("mf", "if (b[0]) ui_text(6, 141, UI_DIM, b);", "if (b[0]) ui_text(6, 152, UI_DIM, b);")
    M["(p) %.11s cut back"] = sub("sav", "ui_text(6, 64, UI_DIM, label);", "{ char z[16]; siprintf(z, \"%.11s\", label); ui_text(6, 64, UI_DIM, z); }")
    M["(p) label cap back to 11"] = sub("sav", "mft_label(&s->list, i, 23, lb);\n    sv_progress", "mft_label(&s->list, i, 11, lb);\n    sv_progress")
    M["(q) F1 stopped-early screen removed"] = sub("sav", "if (s->list.n == 0 && s->list.full) {", "if (0) {")
    M["(q) F1 stopped-early line too long"] = sub("sav", '"too many folders or"', '"too many folders or levels"')
    M["(r) F4 stop skips nothing"] = sub("sav", "{ skipped += total - seen; break; }", "break;")
    M["(r) F4 stop counts total"] = sub("sav", "skipped += total - seen;", "skipped += total;")
    M["(r) F4 seen counted before the stop"] = sub("sav", "if (sv_stop()) { skipped += total - seen; break; }   /* Hold B: the unread ticked saves count as skipped */\n    seen++;", "seen++;\n    if (sv_stop()) { skipped += total - seen; break; }")
    M["(s) F5 note back at x=158"] = sub("sav", "ui_text(142, 143, UI_DIM, b); }", "ui_text(158, 143, UI_DIM, b); }")
    M["(s) F5 note left over the hint"] = sub("sav", "ui_text(142, 143, UI_DIM, b); }", "ui_text(100, 143, UI_DIM, b); }")
    M["(s) F5 longer wording"] = sub("sav", '"%d too long"', '"%d entries too long"')
    M["(t) lseek/tell check dropped"] = sub("tree", "if (f_lseek(f, at) != FR_OK || f_tell(f) != at) return false;", "(void)f_lseek(f, at);")
    M["(t) br != 4 dropped"] = sub("tree", "if (f_read(f, b, 4, &br) != FR_OK || br != 4u) return false;", "if (f_read(f, b, 4, &br) != FR_OK) return false;")
    M["(t) f_read result ignored"] = sub("tree", "if (f_read(f, b, 4, &br) != FR_OK || br != 4u) return false;", "(void)f_read(f, b, 4, &br); if (br != 4u) return false;")
    M["(t) f_close result ignored"] = sub("tree", "if (f_close(&w->f) != FR_OK) ok = false;", "(void)f_close(&w->f);")
    return M


def main():
    T = load()
    base = checks(T)
    fails = 0
    for n, ok in base:
        print(f"  {n} {'ok' if ok else 'FAIL'}")
        fails += 0 if ok else 1
    if "--mutants" in sys.argv:
        for name, U in mutants(T).items():
            red = [n for n, ok in checks(U) if not ok]
            print(f"  mutant [{name}]: {'RED (' + red[0] + ')' if red else 'SURVIVED'}")
            fails += 0 if red else 1
    print(f"host_b518_sites_test: {'PASS' if not fails else 'FAIL'} ({len(base)} pins)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
