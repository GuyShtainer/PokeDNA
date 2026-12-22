#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b547_sites_test.py -- B547 site guards (pure Python, self-mutating).
 1. `gbsc_evict_oldest` appears nowhere in source/ (a full file opens the next chunk; nothing is evicted).
 2. `xh_unlink_ledger(` is called only from xfer_chain.c (xr_ledger_unlink) and defined in xfer_heal.c; every other delete
    of a ledger goes through xr_ledger_store / xr_ledger_unlink so an emptied non-last chunk is never unlinked under a live
    later chunk. After L1b (2026-12-21) it is called nowhere else.
 4. (L2a) both walks open more/, the RE-KEY loop routes a chunk row through xr_chain_primary_of before app_xfer_pid_rekey,
    both `capped` sites ask xrc_footer_needed, and the pass-1 gate of xfer_reconcile_walk continues (never breaks).
 3. A ledger-key `xr_open(` appears only in xfer_chain.c and xfer_io.c (its definition): every other reader goes through
    xr_chunk_open / xr_chain_* so a lookup always sees the whole chain. ALLOW_OPEN lists any non-ledger use with its reason."""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
# file -> (allowed count, reason)
ALLOW = {"xfer_chain.c": (1, "xr_ledger_unlink wraps it"), "xfer_heal.c": (1, "its definition")}
# xr_open( call/definition sites: file -> (allowed count, reason). No non-ledger use exists today.
ALLOW_OPEN = {"xfer_chain.c": (99, "the chain helpers' own primary open"), "xfer_io.c": (99, "its definition")}


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def func_body(t, name):
    i = t.find(name + "(")
    while i >= 0 and not re.match(r"[^;{]*\)\s*\{", t[i:i + 400]):
        i = t.find(name + "(", i + 1)
    if i < 0:
        return ""
    j = t.find("\n}\n", i)
    return t[i:j] if j > 0 else t[i:]


def check_l2a(files):
    bad = []
    m = strip_comments(files.get("pdna_main.c", ""))
    if len(re.findall(r"capped\s*=\s*xrc_footer_needed\(rb->files_beyond,\s*rb->rows_dropped\)", m)) != 2:
        bad.append("pdna_main.c: both `capped` sites must be xrc_footer_needed(rb->files_beyond, rb->rows_dropped)")
    if re.search(r"capped\s*=\s*\(rb->nfiles", m):
        bad.append("pdna_main.c: a `capped` site is back on the >= 64 rule")
    for fn in ("xfer_reconcile_walk", "gb_reconcile_on_load"):
        if "XR_MORE_DIR" not in func_body(m, fn):
            bad.append(f"pdna_main.c: {fn} never opens XR_MORE_DIR (more/ chunk files)")
    i = m.find("xr_chain_primary_of(plan.old_path")
    j = m.find("app_xfer_pid_rekey(&plan)", max(i, 0))
    if i < 0 or j < 0:
        bad.append("pdna_main.c: the RE-KEY loop must call xr_chain_primary_of before app_xfer_pid_rekey")
    else:   # L2d (D3, D4, M2, M4, M6): the repair of a chunk row and the card-fault count, on the loop text only
        loop = m[i:j]
        if not re.search(r"xr_chain_last\(ck\)\s*>=\s*cn\s*&&\s*xr_chain_primary_ensure\(ck\)", loop):
            bad.append("pdna_main.c: the RE-KEY repair must require xr_chain_last(ck) >= cn before xr_chain_primary_ensure(ck) (D3, M6)")
        if not re.search(r"xr_chunk_parse\([^;]*&ck,\s*&cn\)", loop):
            bad.append("pdna_main.c: the RE-KEY repair must keep the chunk number (xr_chunk_parse(..., &ck, &cn)) (D3)")
        if not re.search(r"if\s*\(!ens[^{]*\{\s*failed\+\+", loop):
            bad.append("pdna_main.c: a failed chunk-row repair must count failed++ (M2, M4)")
        if not re.search(r"taken\s*=\s*!\(gbsc_key_from_path\(plan\.old_path,\s*&old_key\)\s*&&\s*xr_chain_rekey_ok\(old_key,\s*new_key,", loop):
            bad.append("pdna_main.c: the RE-KEY loop must ask xr_chain_rekey_ok before it says NOT RE-LINKED (B555)")
        if not re.search(r"plan\.from_transfers\s*=\s*true;\s*$", loop):
            bad.append("pdna_main.c: the RE-KEY loop must mark its plan from_transfers (the refusal box must not say 'Saved.')")
        if not re.search(r"plan->from_transfers\s*\?\s*PDNA_XFER_REKEY_FAILED_XL1\s*:\s*PDNA_XFER_REKEY_FAILED_L1", m):
            bad.append("pdna_main.c: app_xfer_pid_rekey must pick PDNA_XFER_REKEY_FAILED_XL1 for a Transfers-screen failure")
        if not re.search(r"os\s*!=\s*FR_NO_FILE\s*&&\s*os\s*!=\s*FR_NO_PATH\)\s*failed\+\+", loop):
            bad.append("pdna_main.c: an f_stat card fault on the old file must count failed++ (D4)")
        if not re.search(r"^[^}]*app_xfer_pid_rekey\(&plan\);\s*os\s*=\s*f_stat\(plan\.old_path,\s*&fno\);\s*if\s*\(os\s*!=\s*FR_NO_FILE\s*&&\s*os\s*!=\s*FR_NO_PATH\)\s*\{\s*failed\+\+", m[j:j + 400]):
            bad.append("pdna_main.c: a re-link counts as done only when the old file is surely gone (B555-F4)")
        if "msg_wait(PDNA_XRC_REKEY_DUP_TITLE, UI_WARN, PDNA_XRC_REKEY_DUP_L1, PDNA_XRC_REKEY_DUP_L2)" not in loop:
            bad.append("pdna_main.c: the refusal box must name the card-fault case too (B555-F4)")
        if not re.search(r"RE-KEY refused, target already exists\", i\);\s*continue;", loop):
            bad.append("pdna_main.c: a refused RE-KEY row must continue (xr_chain_rekey refuses again itself: an extra box and count) (B558-F2)")
    lay = strip_comments(files.get("pdna_layout.h", ""))
    for nm, val in (("PDNA_XFER_REKEY_FAILED_TITLE", "RE-LINK NOT FINISHED"), ("PDNA_XFER_REKEY_FAILED_L1", "Saved. The link move did not finish."),
                    ("PDNA_XFER_REKEY_FAILED_XL1", "The link move did not finish."), ("PDNA_XRC_REKEY_DUP_TITLE", "NOT RE-LINKED"),
                    ("PDNA_XRC_REKEY_DUP_L1", "A record already exists there,"), ("PDNA_XRC_REKEY_DUP_L2", "or the card could not be read.")):
        mm = re.search(r"#define\s+" + nm + r'\s+"([^"]*)"', lay)
        if not mm or mm.group(1) != val:
            bad.append(f"pdna_layout.h: {nm} must read exactly {val!r} (B558-F2)")
    w = func_body(m, "xfer_reconcile_walk")
    if not re.search(r"if\s*\(\s*pass\s*==\s*1\s*\)\s*\{\s*if\s*\(\s*!legacy_ok\s*\)\s*continue;", w) or re.search(r"!legacy_ok\s*\)\s*break", w):
        bad.append("pdna_main.c: the pass-1 gate of xfer_reconcile_walk must `continue` (a migrated card still needs pass 2)")
    for pat, why in [(r"pass\s*<\s*3;", "walks 3 passes"), (r"if\s*\(bound\)\s*break;", "stops at a bound"),
                     (r"slot_i\s*<\s*rb->nxrc\)\s*rb->rows_dropped\s*=\s*true", "flags a displaced row"),
                     (r"<=\s*1\)\s*rb->rows_dropped\s*=\s*true", "flags a refused row"),
                     (r"rb->files_beyond\s*=\s*false;", "resets files_beyond")]:
        if not re.search(pat, w): bad.append("pdna_main.c: xfer_reconcile_walk no longer " + why)
    if "gb_reconcile_walk(rb, true, true)" not in func_body(m, "gb_reconcile_on_load"):
        bad.append("pdna_main.c: the load reconcile must walk more/ with chunks=true")
    return bad


def check(files):
    """files: {name: text} -> list of problems"""
    bad = check_l2a(files)
    for n, t in files.items():
        c = strip_comments(t)
        if "gbsc_evict_oldest" in c:
            bad.append(f"{n}: gbsc_evict_oldest is back")
        k = len(re.findall(r"\bxh_unlink_ledger\s*\(", c))
        if n == "xfer_heal.h":
            continue
        allowed = ALLOW.get(n, (0, ""))[0]
        if k != allowed:
            bad.append(f"{n}: xh_unlink_ledger( x{k}, allowed {allowed}")
        o = len(re.findall(r"\bxr_open\s*\(", c))
        if o > ALLOW_OPEN.get(n, (0, ""))[0] and not n.endswith(".h"):
            bad.append(f"{n}: xr_open( x{o} -- a ledger lookup must go through xr_chunk_open / xr_chain_* (the whole chain)")
    return bad


def main():
    files = {p.name: p.read_text() for p in sorted(SRC.glob("*.[ch]"))}
    bad = check(files)
    for b in bad:
        print("FAIL", b)
    if bad:
        return 1
    print("ok   gbsc_evict_oldest absent; xh_unlink_ledger( only in", ", ".join(sorted(ALLOW)))
    # self-mutation: each planted regression must be caught
    muts = [
        ("evict back in gen12", "pdna_gen12.c", lambda t: t + "\nint x(void){ return gbsc_evict_oldest(0,0); }\n"),
        ("raw unlink in gen12", "pdna_gen12.c", lambda t: t + "\nvoid y(const char*p){ xh_unlink_ledger(p); }\n"),
        ("raw unlink in xfer_view", "xfer_view.c", lambda t: t + "\nvoid y(const char*p){ xh_unlink_ledger(p); }\n"),
        ("raw xr_open in main", "pdna_main.c", lambda t: t + "\nint z(void){ return xr_open(0,0,0,0,0); }\n"),
        ("raw xr_open in gen12", "pdna_gen12.c", lambda t: t + "\nint z(void){ return xr_open(0,0,0,0,0); }\n"),
        ("capped back on the 64 rule", "pdna_main.c", lambda t: t.replace("bool capped = xrc_footer_needed(rb->files_beyond, rb->rows_dropped);", "bool capped = (rb->nfiles >= GB_RECON_MAX_FILES);", 1)),
        ("walk never opens more/", "pdna_main.c", lambda t: t.replace("pass == 1 ? PDNA_SIDECAR_DIR : XR_MORE_DIR", "pass == 1 ? PDNA_SIDECAR_DIR : PDNA_SIDECAR_DIR", 1)),
        ("load-reconcile never opens more/", "pdna_main.c", lambda t: t.replace("f_opendir(&rb->dir, XR_MORE_DIR)", "f_opendir(&rb->dir, PDNA_XFER_DIR)", 1)),
        ("RE-KEY skips the primary routing", "pdna_main.c", lambda t: t.replace("xr_chain_primary_of(plan.old_path, plan.old_path)", "true", 1)),
        ("pass-1 gate breaks", "pdna_main.c", lambda t: t.replace("if (pass == 1) { if (!legacy_ok) continue; }", "if (pass == 1) { if (!legacy_ok) break; }", 1)),
        ("Transfers never walks more/ (pass < 2)", "pdna_main.c", lambda t: t.replace("pass < 3; pass++) {   /* B547", "pass < 2; pass++) {   /* B547", 1)),
        ("load reconcile filters more/ as primaries", "pdna_main.c", lambda t: t.replace("gb_reconcile_walk(rb, true, true); f_closedir", "gb_reconcile_walk(rb, true, false); f_closedir", 1)),
        ("a bound does not stop the passes", "pdna_main.c", lambda t: t.replace("  if (bound) break;\n  }\n  xrc_partition(rb);", "  }\n  xrc_partition(rb);", 1)),
        ("a displaced row does not flag", "pdna_main.c", lambda t: t.replace("if (slot_i < rb->nxrc) rb->rows_dropped = true;", "if (slot_i < rb->nxrc) (void)0;", 1)),
        ("a refused row does not flag", "pdna_main.c", lambda t: t.replace("if (xrc_row_rank(e2.kind) <= 1) rb->rows_dropped = true;", "if (xrc_row_rank(e2.kind) <= 1) (void)0;", 1)),
        ("files_beyond never reset", "pdna_main.c", lambda t: t.replace("  rb->files_beyond = false;  /* B549 */", "  /* B549 */", 1)),
        ("L2d D3: the chunk number is thrown away again", "pdna_main.c", lambda t: t.replace("xr_chunk_parse(rb->names[h->file_idx], &ck, &cn)", "xr_chunk_parse(rb->names[h->file_idx], &ck, NULL)", 1)),
        ("L2d D3: the gap test (>= cn) dropped", "pdna_main.c", lambda t: t.replace("xr_chain_last(ck) >= cn && ", "", 1)),
        ("L2d M6: the primary repair dropped", "pdna_main.c", lambda t: t.replace(" && xr_chain_primary_ensure(ck);", ";", 1)),
        ("L2d M2: a failed repair is not counted", "pdna_main.c", lambda t: t.replace("failed++; log_line(\"xfer: reconcile: row %d RE-KEY failed, no primary\"", "log_line(\"xfer: reconcile: row %d RE-KEY failed, no primary\"", 1)),
        ("L2d D4: a card fault on f_stat(old) is not counted", "pdna_main.c", lambda t: t.replace("if (os != FR_NO_FILE && os != FR_NO_PATH) failed++;", "", 1)),
        ("B555: a half-done move is refused as another record", "pdna_main.c", lambda t: t.replace("xr_chain_rekey_ok(old_key, new_key, rb->sidecar, sizeof rb->sidecar)", "false", 1)),
        ("B555-F4: any f_stat error on the old file counts as moved", "pdna_main.c", lambda t: t.replace("if (os != FR_NO_FILE && os != FR_NO_PATH) { failed++;", "if (os == FR_OK) { failed++;", 1)),
        ("B555-F4: the refusal box drops the card-fault line", "pdna_main.c", lambda t: t.replace("PDNA_XRC_REKEY_DUP_L1, PDNA_XRC_REKEY_DUP_L2)", "PDNA_XRC_REKEY_DUP_L1, 0)", 1)),
        ("L2d text: the Transfers loop does not mark its plan", "pdna_main.c", lambda t: t.replace("plan.needs_rekey = true; plan.from_transfers = true;", "plan.needs_rekey = true;", 1)),
        ("L2d text: the refusal box always says Saved.", "pdna_main.c", lambda t: t.replace("plan->from_transfers ? PDNA_XFER_REKEY_FAILED_XL1 : PDNA_XFER_REKEY_FAILED_L1", "PDNA_XFER_REKEY_FAILED_L1", 1)),
        ("L2d D4: any f_stat error counted (a gone file would fail)", "pdna_main.c", lambda t: t.replace("os != FR_NO_FILE && os != FR_NO_PATH) failed++", "os != FR_OK) failed++", 1)),
        ("B558-F2: old failed-box title back", "pdna_layout.h", lambda t: t.replace('"RE-LINK NOT FINISHED"', '"LINK NOT UPDATED"', 1)),
        ("B558-F2: ALREADY LINKED title back", "pdna_layout.h", lambda t: t.replace('PDNA_XRC_REKEY_DUP_TITLE "NOT RE-LINKED"', 'PDNA_XRC_REKEY_DUP_TITLE "ALREADY LINKED"', 1)),
        ("B558-F2: refusal line 1 reworded", "pdna_layout.h", lambda t: t.replace('"A record already exists there,"', '"A record already exists."', 1)),
        ("B558-F2: refusal line 2 reworded", "pdna_layout.h", lambda t: t.replace('"or the card could not be read."', '"or the card failed."', 1)),
        ("B558-F2: a refused row falls through to the move", "pdna_main.c", lambda t: t.replace('RE-KEY refused, target already exists", i);\n      continue;', 'RE-KEY refused, target already exists", i);', 1)),
        ("store sheds its unlink", "xfer_chain.c", lambda t: t.replace("xh_unlink_ledger(path)", "FR_OK")),
    ]
    for name, f, fn in muts:
        if f not in files:
            print("FAIL mutant file missing", f); return 1
        m = dict(files); m[f] = fn(files[f])
        if m[f] == files[f]:
            print("FAIL mutant did not apply:", name); return 1
        red = bool(check(m))
        print(("ok   " if red else "FAIL ") + f"mutant {name} -> {'RED' if red else 'SURVIVED'}")
        if not red:
            return 1
    print("host_b547_sites_test: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
