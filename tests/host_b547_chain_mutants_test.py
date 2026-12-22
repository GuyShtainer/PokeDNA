#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b547_chain_mutants_test.py -- B547 L1a: one mutant per chain test, built ALONE against a scratch copy of the
real source, each required to turn its NAMED test of tests/host_xfer_chain_test.c RED. A replacement that does not apply
is an error (the mutant would test nothing). The clean build must pass first."""
import pathlib, subprocess, sys, tempfile, re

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
     "(void)unlink_chain_down(new_key, n, true);   /* n too:",
     "if (n > 0) (void)unlink_chain_down(new_key, n - 1, true);   /* n too:"),
    ("N2b xr_ledger_unlink treats FR_NO_FILE as a fault", "H10", "source/xfer_chain.c",
     "return (r == FR_OK || r == FR_NO_FILE) ? SF_OK : SF_ERR_WRITE;",
     "return r == FR_OK ? SF_OK : SF_ERR_WRITE;"),
    ("M2b re-key keeps a partial K2 (rollback dropped)", "H10", "source/xfer_chain.c",
     "(void)unlink_chain_down(new_key, n, true);   /* n too:",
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
     "  if (!rekey_target_free(new_key, last)) {",
     "  if (0) {"),
    ("F1b re-key guard forgets the chunk chain (primary only)", "D1", "source/xfer_chain.c",
     "    if (!chain_end_sure(key, n)) return false;",
     "    if (0) return false;"),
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
    ("M8  rekey_target_free: loop bound n < last (the file one past the chain is not checked)", "D1", "source/xfer_chain.c",
     "  for (unsigned n = 0; n <= last; n++)                 /* bounded: last <= 255 */\n    if (!chain_end_sure",
     "  for (unsigned n = 0; n < last; n++)                 /* bounded: last <= 255 */\n    if (!chain_end_sure"),
    ("M9  rekey_target_free: the primary is not asked at all", "D1", "source/xfer_chain.c",
     "  if (primary_state(p, key) != 0) return false;\n  for",
     "  for"),
    ("M10 re-key rollback unlinks through the resolver (a faulted marker names the frozen twin)", "D1", "source/xfer_chain.c",
     "(void)unlink_chain_down(new_key, n, true);",
     "(void)unlink_chain_down(new_key, n, false);"),
    ("H6  re-key unlinks each old file right after its copy", "H6", "source/xfer_chain.c",
     "sf_write_verified(np, buf, len) == SF_OK;",
     "sf_write_verified(np, buf, len) == SF_OK && xr_ledger_unlink(op) == SF_OK;"),
]


def build_run(tmp, tag, repl=None):
    srcs = []
    for f in FILES:
        text = (ROOT / f).read_text()
        if repl and repl[0] == f:
            if repl[1] not in text:
                return None, "ANCHOR MISSING"
            text = text.replace(repl[1], repl[2], 1)
            p = tmp / f"{tag}_{pathlib.Path(f).name}"
            p.write_text(text)
            srcs.append(str(p))
        else:
            srcs.append(f)
    exe = tmp / f"hxc_{tag}"
    r = subprocess.run(BASE + ["tests/host_xfer_chain_test.c"] + srcs + ["-o", str(exe)], cwd=ROOT, capture_output=True, text=True)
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
    from concurrent.futures import ThreadPoolExecutor      # each mutant builds its own exe; the runs are independent
    with ThreadPoolExecutor(max_workers=4) as ex:
        results = list(ex.map(lambda im: build_run(tmp, f"m{im[0]}", im[1][2:]), enumerate(MUTANTS)))
    for (name, test, f, a, b), (out, err) in zip(MUTANTS, results):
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
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
