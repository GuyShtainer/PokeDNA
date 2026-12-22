#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b547_chain_mutants_test.py -- B547 L1a: one mutant per chain test, built ALONE against a scratch copy of the
real source, each required to turn its NAMED test of tests/host_xfer_chain_test.c RED. A replacement that does not apply
is an error (the mutant would test nothing). The clean build must pass first."""
import pathlib, shutil, subprocess, sys, tempfile, re

ROOT = pathlib.Path(__file__).resolve().parent.parent
FILES = ["source/xfer_chain.c", "source/xfer_reconcile.c", "source/gen3_clip.c", "source/gen12_convert.c", "source/xfer_io.c", "source/xfer_heal.c", "source/xfer_rec.c", "source/gb_sidecar.c",
         "source/bank_cell.c", "source/gb_edit.c", "source/gen1_save.c", "source/gen1_write.c", "source/gen2_save.c",
         "source/gen2_write.c", "source/gen3_edit.c", "source/gen3_mon.c", "source/gen3_box.c", "source/gen3_save.c",
         "source/gen3_daycare.c", "source/data_tables.c", "source/item_map_g2g3.c", "source/savefile.c", "source/log.c",
         "lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c"]
BASE = ["cc", "-std=c11", "-w", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf",
        "-I", "tests/hostfat", "-I", "lib/fatfs", "-I", "source"]

# name -> (named test, file, anchor, replacement)
MUTANTS = [
    ("H1  create-next-chunk branch refuses", "H1", "source/xfer_chain.c",
     "    if (last_n >= XR_CHAIN_MAX) return XRC_FULL;\n    FRESULT mk",
     "    return XRC_FULL;\n    FRESULT mk"),
    ("H1b removal from the earlier file BEFORE the append", "H1b", "source/xfer_chain.c",
     "  if (old_cell8 && (old_n < 0 || old_idx < 0)) {    /* a superseded entry in the LAST file rides the one write */",
     "  if (old_cell8 && old_n >= 0) {\n"
     "    remove_from_earlier(key, (unsigned)old_n, old_cell8, old_idx, buf, cap);\n"
     "    uint32_t l3 = 0;\n"
     "    if (xr_chunk_open(key, last_n, buf, cap, &l3, 0) != SF_OK) return XRC_IO;\n"
     "    *len = l3;\n"
     "  }\n"
     "  if (old_cell8) {                                   /* a superseded entry in the LAST file rides the one write */"),
    ("H2  chain walk starts at n=1 (skips the primary)", "H2", "source/xfer_chain.c",
     "  for (unsigned n = 0; n < upto && n <= XR_CHAIN_MAX; n++) {",
     "  for (unsigned n = 1; n < upto && n <= XR_CHAIN_MAX; n++) {"),
    ("H4a chunk-exists check ignores the orphan .tmp", "H4a", "source/xfer_chain.c",
     "  return xr_tmp_present(path, key);              /* an orphan draft counts: its entries are real */",
     "  return false;"),
    ("H4b store unlinks whenever count==0", "H4b", "source/xfer_chain.c",
     "  if (gbsc_count(buf, len) == 0 && next_absent_sure(path)) return xr_ledger_unlink(path);",
     "  if (gbsc_count(buf, len) == 0) return xr_ledger_unlink(path);"),
    ("H3  find_cell looks at the primary only", "H3", "source/xfer_chain.c",
     "int xr_chain_find_cell(uint64_t key, const uint8_t cell8[8], unsigned upto, uint8_t* buf, uint32_t cap, uint32_t* len,\n"
     "                       char* path_out, unsigned* n_out) {\n  if (!cell8 || !buf || !len) return -1;",
     "int xr_chain_find_cell(uint64_t key, const uint8_t cell8[8], unsigned upto, uint8_t* buf, uint32_t cap, uint32_t* len,\n"
     "                       char* path_out, unsigned* n_out) {\n  if (!cell8 || !buf || !len) return -1;\n  upto = 1;"),
    ("H5  promote reads chunk 0 instead of its own", "H5", "source/xfer_chain.c",
     "if (!buf || !xr_chunk_path(path, key, n)) return XRP_READ_FAIL;",
     "if (!buf || !xr_chunk_path(path, key, 0)) return XRP_READ_FAIL;"),
    # ---- fix round 2 (N1-N4 and the two survivors of the re-check) ----
    ("N1a next_absent_sure: a chunk-n file trusts xr_chunk_present (a read fault = absent)", "H10", "source/xfer_chain.c",
     "if (xr_chunk_parse(base, &k, &n)) return chain_end_sure(k, n);",
     "if (xr_chunk_parse(base, &k, &n)) return !(n < XR_CHAIN_MAX && xr_chunk_present(k, n + 1));"),
    ("N1b next_absent_sure: the primary trusts xr_chunk_present", "H10", "source/xfer_chain.c",
     "if (gbsc_key_from_path(path, &k)) return chain_end_sure(k, 0);",
     "if (gbsc_key_from_path(path, &k)) return !xr_chunk_present(k, 1);"),
    ("N2a re-key copy failure leaves chunk n of K2 in place", "H10", "source/xfer_chain.c",
     "(void)unlink_chain_down(new_key, n, (unsigned)first, true);   /* n too:",
     "if (n > 0) (void)unlink_chain_down(new_key, n - 1, (unsigned)first, true);   /* n too:"),
    ("N2b xr_ledger_unlink treats FR_NO_FILE as a fault", "H10", "source/xfer_chain.c",
     "return (r == FR_OK || r == FR_NO_FILE) ? SF_OK : SF_ERR_WRITE;",
     "return r == FR_OK ? SF_OK : SF_ERR_WRITE;"),
    ("M2b re-key keeps a partial K2 (rollback dropped)", "H10", "source/xfer_chain.c",
     "(void)unlink_chain_down(new_key, n, (unsigned)first, true);   /* n too:",
     "(void)0;   /* n too:"),
    ("N3  the last file also loses its first same-cell entry", "H10", "source/xfer_chain.c",
     "if (old_cell8 && (old_n < 0 || old_idx < 0)) {",
     "if (old_cell8) {"),
    ("N4  a replace into the last file skips the chain-end proof", "H10", "source/xfer_chain.c",
     "if (n_new == last_n && !chain_end_sure(key, last_n)) {",
     "if (0 && n_new == last_n && !chain_end_sure(key, last_n)) {"),
    ("M1c chunk_absent_sure drops the .tmp probe", "H10", "source/xfer_chain.c",
     "  memcpy(t + n, \".tmp\", 5);\n  r = f_stat(t, &fi);\n  return r == FR_NO_FILE || r == FR_NO_PATH;",
     "  return true;"),
    ("M4b remove_from_earlier drops the 8-byte guard on the hint", "H10", "source/xfer_chain.c",
     "if (idx_hint >= 0 && gbsc_get(buf, l, idx_hint, &he) && memcmp(he.original80, cell8, 8) == 0) i = idx_hint;",
     "if (idx_hint >= 0 && gbsc_get(buf, l, idx_hint, &he)) i = idx_hint;"),
    # ---- L2a (B549 + RE-KEY routing) ----
    ("H7  xr_walk_more_files answers true (the pre-fix >= 64 rule)", "B549-H", "source/xfer_chain.c",
     "  if (!dir || !fi || pass < 0 || pass > 2) return false;\n  DIR d2;",
     "  return true;\n  if (!dir || !fi || pass < 0 || pass > 2) return false;\n  DIR d2;"),
    ("H9  xr_chain_primary_of copies a chunk path unchanged", "PRIM-H", "source/xfer_chain.c",
     "    return xr_path_for_key(out, key);   /* false when no primary file is there */",
     "    { size_t L2 = strlen(path); if (out != path) memcpy(out, path, L2 + 1); return true; }"),
    ("F1  re-key skips the target guard", "F1", "source/xfer_chain.c",
     "  if (first < 0) {",
     "  if (0) {"),
    ("F1b re-key guard forgets the chunk chain (primary only)", "D1", "source/xfer_chain.c",
     "    if (!chain_end_sure(new_key, k)) return -1;",
     "    if (0) return -1;"),
    ("F2  replace does not put the primary back", "F2", "source/xfer_chain.c",
     "  if (last_n > 0 && !xr_chain_primary_ensure(key)) return XRC_IO;",
     "  (void)0;"),
    ("F2b ensure answers true without writing", "F2", "source/xfer_chain.c",
     "  return sf_write_verified(p, e, (uint32_t)gbsc_init(e, key)) == SF_OK;\n}",
     "  return true;\n}"),
    ("N1  walk helper: budget exhaustion answers false", "B549-H", "source/xfer_chain.c",
     "    if (!found && budget <= 0) out = true;",
     "    if (!found && budget <= 0) out = false;"),
    ("N4  a FOLDER named like a chunk counts as a file", "B549-H", "source/xfer_chain.c",
     "  if (pass == 2) return !(fi->fattrib & AM_DIR) && xr_chunk_parse(fi->fname, NULL, NULL);",
     "  if (pass == 2) return xr_chunk_parse(fi->fname, NULL, NULL);"),
    ("N5  legacy folder scanned on a migrated card", "B549-H", "source/xfer_chain.c",
     "      if (p == 1 && !legacy_ok) continue;",
     "      (void)legacy_ok;"),
    # ---- L2d (the re-check's patch: one mutant per new line) ----
    ("M3  primary_state: no sure-absent probe on the xfer path (a draft or a faulted stat reads as absent)", "D1", "source/xfer_chain.c",
     "  if (!chunk_absent_sure(p)) return -1;\n",
     ""),
    ("M5  primary_state: a plain f_stat==FR_OK instead of the sure check (a draft is invisible)", "D1", "source/xfer_chain.c",
     "  if (!chunk_absent_sure(p)) return -1;\n",
     "  if (f_stat(p, 0) == FR_OK) return -1;\n"),
    ("M3b primary_state: a marker fault is not 'do not decide'", "D2", "source/xfer_chain.c",
     "  if (m != FR_NO_FILE && m != FR_NO_PATH) return -1;\n",
     ""),
    ("M3c primary_state: a faulted legacy stat reads as absent", "D2", "source/xfer_chain.c",
     "  return chunk_absent_sure(s) ? 0 : -1;",
     "  return 0;"),
    ("M3d primary_state: a live legacy primary is not 'present' on an unmigrated card", "D2", "source/xfer_chain.c",
     "  if (f_stat(s, 0) == FR_OK) return 1;                 /* not migrated: the legacy file is live */\n",
     ""),
    ("M3e primary_state: a migrated card still trusts the /sidecar twin", "D2", "source/xfer_chain.c",
     "  if (m == FR_OK) return 0;                            /* migrated: a /sidecar twin is an inert backup */\n",
     ""),
    ("M7  rekey_dst re-resolves the primary through xr_chunk_path (a faulted marker names the frozen twin)", "D1", "source/xfer_chain.c",
     "  return n ? xr_chunk_path(out, key, n) : gbsc_path(out, GBSC_PATH_MAX, PDNA_XFER_DIR, key) >= 0;",
     "  return xr_chunk_path(out, key, n);"),
    ("M8  rekey_first: loop bound k < last (the file one past the chain is not checked)", "D1", "source/xfer_chain.c",
     "  for (unsigned k = n; k <= last; k++)\n    if (!chain_end_sure",
     "  for (unsigned k = n; k < last; k++)\n    if (!chain_end_sure"),
    ("M9  rekey_first: the primary is not asked at all", "D1", "source/xfer_chain.c",
     "primary_state(p, new_key) != 0) return -1;",
     "0) return -1;"),
    ("M10 re-key rollback unlinks through the resolver (a faulted marker names the frozen twin)", "D1", "source/xfer_chain.c",
     "(void)unlink_chain_down(new_key, n, (unsigned)first, true);",
     "(void)unlink_chain_down(new_key, n, (unsigned)first, false);"),
    ("H6  re-key unlinks each old file right after its copy", "H6", "source/xfer_chain.c",
     "sf_write_verified(np, buf, len) == SF_OK;",
     "sf_write_verified(np, buf, len) == SF_OK && xr_ledger_unlink(op) == SF_OK;"),
]

# ---- B555: the resume of a re-key cut short, each against tests/host_xfer_rekey_resume_test.c ----
CHAIN, RESUME = "tests/host_xfer_chain_test.c", "tests/host_xfer_rekey_resume_test.c"
# B558-F5's rekey_twin_blocks() refuses R6c/R6d's seeded state before rekey_src() is reached, so F2b/F2c are proven with the
# guard switched off (an optional 6th element: a second replacement). The control below shows rekey_src protects by itself.
_GUARD = "static __attribute__((noinline)) bool rekey_twin_blocks(uint64_t old_key) {\n"
GUARD_OFF = ("source/xfer_chain.c", _GUARD, _GUARD + "  return false;\n")
TWIN = "  return sf_read_full(path, buf, cap, &len) == SF_OK && sf_where_are_the_bytes(path, buf, len) == SF_WHERE_TMP_AND_OLD;"
RESUME_MUTANTS = [
    ("A1  any readable file under the new key counts as ours", "R4", "source/xfer_chain.c",
     "return w == SF_WHERE_TARGET;", "return w != SF_WHERE_UNKNOWN && f_stat(path, 0) == FR_OK;"),
    ("A2  a main + .tmp pair always counts as ours", "R5", "source/xfer_chain.c", TWIN, "  return true;"),
    ("A3  a main + .tmp pair never counts as ours", "R1", "source/xfer_chain.c", TWIN, "  return false;"),
    ("A4  no resume at all", "R2", "source/xfer_chain.c", "if (rekey_copied(p, buf, cap, len)) continue;", "if (0) continue;"),
    ("A5  the next file to write is not asked to be absent", "R4", "source/xfer_chain.c", "if (n ? !chunk_absent_sure(p) :", "if (n ? 0 :"),
    ("A7  a failed copy deletes the earlier run's files too", "R3", "source/xfer_chain.c",
     "unlink_chain_down(new_key, n, (unsigned)first, true)", "unlink_chain_down(new_key, n, 0, true)"),
    ("A8  an unproven chain end deletes the earlier run's files too", "R3", "source/xfer_chain.c",
     "unlink_chain_down(new_key, last, (unsigned)first, true)", "unlink_chain_down(new_key, last, 0, true)"),
    ("A9  the old chain's end is not proven", "R3", "source/xfer_chain.c", "if (!chain_end_sure(old_key, last)) {", "if (0) {"),
    ("A11 a resume copies everything again", "R3", "source/xfer_chain.c",
     "for (unsigned n = (unsigned)first; n <= last; n++)", "for (unsigned n = 0; n <= last; n++)"),
    ("X4  our bytes only as a .tmp (main gone) are taken as copied", "R6", "source/xfer_chain.c",
     "if (w != SF_WHERE_TMP_AND_OLD) return w == SF_WHERE_TARGET;", "if (w != SF_WHERE_TMP_AND_OLD) return w == SF_WHERE_TARGET || w == SF_WHERE_TMP_ONLY;"),
    ("F1  rekey_copied: the size check of the main file is removed", "R6", "source/xfer_chain.c",
     "  if (f_stat(path, &fi) != FR_OK || fi.fsize != len) return false;", "  (void)fi;"),
    ("F2a rekey_first resolves the old file without rekey_src", "R9", "source/xfer_chain.c",
     "if (!rekey_src(p, old_key, n) || sf_read_full", "if (!xr_chunk_path(p, old_key, n) || sf_read_full"),
    ("F2b unlink_chain_down resolves the old file without rekey_src (guard off)", "R6d", "source/xfer_chain.c",
     ": rekey_src(p, key, (unsigned)n))) return false;", ": xr_chunk_path(p, key, (unsigned)n))) return false;", GUARD_OFF),
    ("F2c the copy loop resolves the old file without rekey_src (guard off)", "R6", "source/xfer_chain.c",
     "bool ok = rekey_src(op, old_key, n) &&", "bool ok = xr_chunk_path(op, old_key, n) &&", GUARD_OFF),
]


def build_run(tmp, tag, repls=(), test=CHAIN):
    """Build `test` over FILES with each (file, anchor, replacement) of `repls` applied, run it: (stdout, None) or (None, error)."""
    assert all(r[0] in FILES for r in repls), "a replacement names a file that is not built"
    srcs = []
    for f in FILES:
        text = (ROOT / f).read_text()
        mine = [r for r in repls if r[0] == f]
        for _, anchor, new in mine:
            if anchor not in text:
                return None, "ANCHOR MISSING"
            text = text.replace(anchor, new, 1)
        if mine:
            p = tmp / f"{tag}_{pathlib.Path(f).name}"
            p.write_text(text)
            srcs.append(str(p))
        else:
            srcs.append(f)
    exe = tmp / f"hxc_{tag}"
    r = subprocess.run(BASE + ["-I", "tests", test] + srcs + ["-o", str(exe)], cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        return None, "BUILD FAIL " + r.stderr[-300:]
    p = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True)
    return p.stdout, None


# FOOT-T lives in host_xfer_reconcile_test.c (no FatFs): its own file list, H8 ignores rows_dropped.
RECON_FILES = ["source/xfer_reconcile.c", "source/gb_sidecar.c", "source/bank_cell.c", "source/xfer_rec.c", "source/gb_edit.c",
               "source/gen1_save.c", "source/gen2_save.c", "source/gen1_write.c", "source/gen2_write.c", "source/gen12_convert.c",
               "source/gen3_clip.c", "source/gen3_box.c", "source/gen3_mon.c", "source/gen3_save.c", "source/gen3_edit.c",
               "source/gen3_daycare.c", "source/data_tables.c", "source/item_map_g2g3.c"]
H8 = ("source/xfer_reconcile.c", "  return files_beyond || rows_dropped;", "  return files_beyond;")


def recon_run(tmp, tag, mutate):
    srcs = []
    for f in RECON_FILES:
        text = (ROOT / f).read_text()
        if mutate and f == H8[0]:
            if H8[1] not in text:
                return None, "ANCHOR MISSING"
            p = tmp / f"{tag}_{pathlib.Path(f).name}"
            p.write_text(text.replace(H8[1], H8[2], 1)); srcs.append(str(p))
        else:
            srcs.append(f)
    exe = tmp / f"hxrc_{tag}"
    r = subprocess.run(["cc", "-std=c11", "-w", "-I", "source", "tests/host_xfer_reconcile_test.c"] + srcs + ["-o", str(exe)],
                       cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        return None, "BUILD FAIL " + r.stderr[-300:]
    return subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True).stdout, None


def main():
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="b547_mut_"))
    bad = []
    out, err = build_run(tmp, "clean")
    ok = err is None and "all passed" in out
    print(("ok   " if ok else "FAIL ") + "clean build: all tests pass")
    if not ok:
        print(err or out[-1500:]); return 1
    out, err = build_run(tmp, "clean_resume", test=RESUME)
    if err or "all passed" not in out:
        print("FAIL clean build of the resume test", err or out[-1500:]); return 1
    out, err = build_run(tmp, "guard_off", [GUARD_OFF], RESUME)
    ok = err is None and all(re.search(r"^PASS %s$" % t, out, re.M) for t in ("R6", "R6d"))
    print(("ok   " if ok else "FAIL ") + "control: twin guard off alone keeps R6 (R6c) and R6d green")
    if not ok:
        print(err or out[-1500:]); return 1
    from concurrent.futures import ThreadPoolExecutor      # each mutant builds its own exe; the runs are independent
    with ThreadPoolExecutor(max_workers=4) as ex:
        results = list(ex.map(lambda im: build_run(tmp, f"m{im[0]}", [im[1][2:5], *im[1][5:]], CHAIN if im[0] < len(MUTANTS) else RESUME),
                              enumerate(MUTANTS + RESUME_MUTANTS)))
    for (name, test, *_), (out, err) in zip(MUTANTS + RESUME_MUTANTS, results):
        if err:
            print(f"FAIL mutant {name}: {err}"); bad.append(name); continue
        red = re.search(r"^FAIL %s$" % re.escape(test), out, re.M) is not None
        print(("ok   " if red else "FAIL ") + f"mutant {name} -> {'RED (FAIL ' + test + ')' if red else 'SURVIVED'}")
        if not red:
            bad.append(name)
    out, err = recon_run(tmp, "foot_clean", False)
    clean = err is None and re.search(r"^OK:", out, re.M) is not None
    print(("ok   " if clean else "FAIL ") + "clean build: host_xfer_reconcile_test passes (FOOT-T 4/4)")
    if not clean:
        bad.append("FOOT-T clean")
    out, err = recon_run(tmp, "foot_h8", True)
    red = err is None and "FOOT-T: rows_dropped" in out and "FAIL" in out
    print(("ok   " if red else "FAIL ") + "mutant H8 xrc_footer_needed ignores rows_dropped -> " + ("RED (FOOT-T)" if red else "SURVIVED " + str(err)))
    if not red:
        bad.append("H8")
    print("host_b547_chain_mutants_test:", "FAILED" if bad else "every mutant turns its named test RED")
    if not bad:
        shutil.rmtree(tmp, ignore_errors=True)   # a red run keeps its mutants for a look
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
