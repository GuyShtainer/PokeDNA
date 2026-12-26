#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""run_host_tests.py — build and run EVERY pure-C host test, and give one verdict.

Each tests/host_*_test.c documents its own `cc` line in its header comment, because the
object list differs per test and getting it wrong is a link error rather than a silent
skip. This script extracts that line, runs it, and tallies the result — so "did I break
anything" is one command instead of twenty-eight copy-pastes.

    python3 tests/run_host_tests.py          # from the project root
    python3 tests/run_host_tests.py -v       # also echo each test's stdout
    HOST_JOBS=1 python3 tests/run_host_tests.py   # serial (default: one worker per CPU)
    HOST_TEST_TIMEOUT=300 python3 tests/run_host_tests.py   # per-test timeout, s (default none)
    HOST_TIMES=1 python3 tests/run_host_tests.py   # after the summary: per-test wall seconds, slowest first

Tests that take a .sav argument are given the local 5-game corpus when it is present,
else tests/fixtures/*.sav. Those saves are Guy's own cartridge dumps: they live OUTSIDE
the repo, are gitignored, and are never published.

Exit status is 0 only if every test that could be built also passed.

NOT covered here: tools/gb_retail_gate.py (`make retail-gate`) boots EDITED Gen-1/2
saves in the real ROM under mGBA and asserts on the screen the game drew. It is
deliberately excluded from this default loop -- ~30 emulator boots vs. the near-instant
pure-C tests below -- but it is the gate anything touching gb_session/gb_edit/gb_editor
should also pass before being called done.
"""
from __future__ import annotations

import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402
import atexit
import glob
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ROMS = Path(str(pdna_paths.roms_dir()))
if "PDNA_ROMS" not in os.environ:   # children (python tests, spawned cc runs) see the same folder
    os.environ["PDNA_ROMS"] = str(ROMS)
    os.environ["PDNA_ROMS_DEFAULTED"] = "1"   # tests/gbcorpus.h: a folder the caller named must hold the corpus
FIXTURES = ROOT / "tests" / "fixtures"

# BACKLOG #130: host_stack_budget_test.py is a pure-Python unit test of a pure-Python
# tool (tools/stack_budget.py) — nothing to compile, so it doesn't fit the `cc -std=c11`
# extraction below. It used to be reachable only via `make stack-check`, which nothing
# else runs by default, so a real regression (the BoxSource offset drift, BACKLOG #130)
# sat failing on main unnoticed. Named explicitly rather than globbed (host_fusegb_test.py joined at
# the B524 merge, 2026-12-15).
PY_TESTS = ["tests/host_jrn_deep_undo_mutants_test.py", "tests/host_b575_sites_test.py", "tests/host_gift_sites_test.py", "tests/host_b568_visit_sites_test.py", "tests/host_b566s3_sites_test.py", "tests/host_b567_f6_sites_test.py", "tests/host_b567_f1b_sites_test.py", "tests/host_b567_f5_sites_test.py", "tests/host_p452a_sites_test.py", "tests/host_b567_f3_sites_test.py", "tests/host_b567_f4_sites_test.py", "tests/host_b567_f2_sites_test.py", "tests/host_b567_f2_pose_test.py", "tests/host_b567_f1_sites_test.py", "tests/host_b562_sites_test.py", "tests/host_b562g_menu_test.py", "tests/host_b561_sites_test.py", "tests/host_b561_l3_sites_test.py", "tests/host_b547_parcel_mutant_test.py", "tests/host_b548f2_sites_test.py", "tests/host_b547_chain_mutants_test.py", "tests/host_b547_sites_test.py", "tests/host_pdna_states_test.py", "tests/host_b548c_sites_test.py", "tests/host_b542a_sites_test.py", "tests/host_b542b_sites_test.py", "tests/host_regsd_patch_test.py", "tests/host_glovedlg_sites_test.py", "tests/host_b544_sites_test.py", "tests/host_b543_sites_test.py", "tests/host_b541_sites_test.py", "tests/host_b537_no_ball_test.py", "tests/host_fusegb_test.py", "tests/host_fuse_compose_test.py", "tests/host_b522b_glove_art_test.py", "tests/host_b522h_sites_test.py", "tests/host_b531_sites_test.py", "tests/host_b522a_sites_test.py", "tests/host_b530_sites_test.py", "tests/host_b514f_sites_test.py", "tests/host_b514g_sites_test.py", "tests/host_b513r_sites_test.py", "tests/host_b513_sites_test.py", "tests/host_b515_frames_test.py", "tests/host_b520a_sites_test.py", "tests/host_b521_sites_test.py", "tests/host_b520fix_test.py", "tests/host_b509l4_sites_test.py", "tests/host_b512_sites_test.py", "tests/host_b518_sites_test.py", "tests/host_b519_sites_test.py", "tests/host_b509l2_sites_test.py", "tests/host_b509l3_sites_test.py", "tests/host_delta_link_test.py", "tests/host_b510_clock_sites_test.py", "tests/host_p471bfixb_sites_test.py", "tests/host_p471h1_sites_test.py", "tests/host_p471h_sites_test.py", "tests/host_p471a_sites_test.py", "tests/host_omega_wording_sites_test.py", "tests/host_maplist_borrow_sites_test.py", "tests/host_pickex_contract_test.py", "tests/host_romhint_sites_test.py", "tests/host_romhint_cfg_test.py", "tests/host_zf_sites_test.py", "tests/host_dcgrow_sites_test.py", "tests/host_hp_repaint_pin_test.py", "tests/host_stack_budget_test.py", "tests/host_gb_write_gate_test.py", "tests/host_xfer_rekey_order_test.py",
            "tests/host_b546_sites_test.py", "tests/host_hud_words_test.py",
            "tests/host_itemmap_gen_test.py", "tests/host_escape_gate_sites_test.py", "tests/host_p460_f3_sites_test.py",
            "tests/host_gb_oracle_selftest_test.py", "tests/host_gb_origin_key_test.py",
            "tests/host_lift_why_gate_test.py", "tests/host_first_lift_repage_test.py",
            "tests/host_gb_carry_session_exit_test.py",
            "tests/host_gb_move_pick_test.py", "tests/host_box_resume_test.py",
            "tests/host_browser_parity_test.py", "tests/host_cfg_stack_pin_test.py",
            "tests/host_gb_grid_ops_test.py",
            "tests/host_gb_item_pick_test.py", "tests/host_zt_item_list_test.py",
            "tests/host_gb_grid_blocked_test.py", "tests/host_gb_visitors_note_sites_test.py", "tests/host_bank_move_step_name_test.py", "tests/host_settings_close_saves_test.py",
            "tests/host_stack_edges_hygiene_test.py", "tests/host_za_half_swap_pin_test.py",
            "tests/host_xfer_view_readonly_test.py", "tests/host_zc_sites_test.py",
            "tests/host_gb_claims_test.py", "tests/host_gb_open_direct_test.py",
            "tests/host_xfer_reconcile_sites_test.py", "tests/host_y9_target_restore_sites_test.py",
            "tests/host_y10_togame_sites_test.py", "tests/host_paste_sweep_test.py", "tests/host_bridge_sweep_test.py", "tests/host_second_sites_test.py", "tests/host_second_open_test.py", "tests/host_y12_togame_gb_sites_test.py",
            "tests/host_bank_meta_backup_sites_test.py", "tests/host_zw_sites_test.py", "tests/host_zy_fix_sites_test.py", "tests/host_p460_f1_sites_test.py", "tests/host_p471k_sites_test.py", "tests/host_p471g_sites_test.py", "tests/host_p471b_sites_test.py", "tests/host_p471b3_sites_test.py",
            "tests/host_vsd_funnel_sites_test.py", "tests/host_p472t2_sites_test.py", "tests/host_p472fxs_sites_test.py", "tests/host_p472l1_sites_test.py", "tests/host_p472m1_sites_test.py", "tests/host_p472b1_sites_test.py", "tests/host_p472b2_sites_test.py", "tests/host_p472z1_sites_test.py", "tests/host_p472fx2_sites_test.py", "tests/host_p472l2_sites_test.py", "tests/host_p472m2_sites_test.py", "tests/host_p472pn1_sites_test.py", "tests/host_p472w5d_sites_test.py", "tests/host_b534_bag_hint_test.py",
            "tests/host_clip_session_clear_test.py",
            "tests/host_b474_notice_sites_test.py",
            "tests/host_partymail_gate_test.py",
            "tests/host_createparty_gate_test.py",
            "tests/host_xfer_items_sites_test.py",
            "tests/host_itemladder_m5_test.py",
            "tests/host_gen3gb_m3m4_test.py",
            "tests/host_xfer_registered_rom_test.py",
            "tests/host_native_menu_test.py",
            "tests/host_gb1base_scratch_test.py", "tests/host_p8_where_sites_test.py",
            "tests/host_g3_stage_sites_test.py", "tests/host_delta_build_test.py", "tests/host_b465_counter_full_test.py",
            "tests/host_y19_s3_sites_test.py", "tests/host_y19_s4_sites_test.py",
            "tests/host_b185_caption_test.py", "tests/host_z7_swap_pair_test.py", "tests/host_z9_torn_pin_test.py",
            "tests/host_zb_tree_pin_test.py", "tests/host_zx_sites_test.py", "tests/host_zy_sites_test.py",
            "tests/host_zz_sites_test.py", "tests/host_za2_sites_test.py",
            "tests/host_zb2_sites_test.py", "tests/host_zd_sites_test.py", "tests/host_ze_sites_test.py",
            "tests/host_fuse_rom_test.py", "tests/host_fuse_corpus_test.py", "tests/host_release_guard_test.py",
            "tests/host_fuse_sites_test.py", "tests/host_p8b1_sites_test.py", "tests/host_p8b2_sites_test.py",
            "tests/host_p8c_owner_sites_test.py", "tests/host_heal_ring_sites_test.py",
            "tests/host_p8g_sites_test.py", "tests/host_b470_sites_test.py", "tests/host_p472g3bag_sites_test.py",
            "tests/host_umode_sites_test.py", "tests/host_b540_mutants_test.py", "tests/host_umode_jump_mutants_test.py",   # B540 (2026-12-15)
            "tests/host_b522e_sites_test.py", "tests/host_b522f_sites_test.py", "tests/host_b522g_sites_test.py",   # B522 E/F/G (2026-12-15)
            "tests/host_umode_box_sites_test.py",
    "tests/host_b524h2_sites_test.py",
    "tests/host_b524h1_sites_test.py",
            "tests/host_b553_sites_test.py",
            "tests/host_undo_half_move_test.py",
            "tests/host_hist_screen_test.py",   # B578: the History screen run on pressed keys
            "tests/host_save_settle_test.py",
            "tests/host_rekey_pending_test.py",   # B524 readers-a: fused-first box art + GB screens; own line before the closing bracket   # B524 readers-b: fused-first GB map readers; own line before the closing bracket   # B540 grid: SEL+L/R hold sites; own line before the closing bracket
            "tests/host_b566s1_sites_test.py",   # B566 S1: Secret Base screen wiring
            "tests/host_b566s1_screen_test.py",   # B566 S1F: the screen run on scripted keys
            "tests/host_b566s2b_sites_test.py",   # B566 S2b: moving decorations on the map
            "tests/host_cachewrite_sites_test.py",   # B574: the raw cache writes
            "tests/host_refused_save_test.py"]   # 5740: the card reads after a refused SAVE

VERBOSE = "-v" in sys.argv


def cc_line_for(src: Path) -> str | None:
    """Pull the `cc -std=c11 ... -o /tmp/x` line out of the file's header comment.

    The line usually wraps over 2-3 lines with trailing backslashes and a leading ` * `
    on the continuations. Everything from `&&` onwards is the author running the binary,
    which we do ourselves.
    """
    head = src.read_text(errors="replace").split("\n")[:24]
    buf, collecting = [], False
    for line in head:
        stripped = re.sub(r"^\s*\*?\s?", "", line)
        if not collecting and "cc -std=c11" in stripped:
            collecting = True
            stripped = stripped[stripped.index("cc -std=c11"):]
        elif not collecting:
            continue
        cont = stripped.rstrip().endswith("\\")
        buf.append(stripped.rstrip().rstrip("\\").strip())
        if not cont:
            break
    if not buf:
        return None
    cmd = " ".join(buf)
    cmd = cmd.split("&&")[0].strip()
    return cmd or None


def classify(r: subprocess.CompletedProcess) -> tuple[str, str]:
    """Shared verdict for a finished test process (compiled binary or `python3 <file>`):
    ("ok"|"skip"|"fail", detail-to-print). A SKIP line anywhere in stdout/stderr wins
    over a zero exit (BACKLOG #115 — a test that found a fixture absent still exits 0)."""
    out = (r.stdout + r.stderr).strip()
    skip_line = next((ln for ln in out.splitlines() if ln.startswith("SKIP (")), None)
    if r.returncode == 0 and skip_line:
        return "skip", skip_line
    if r.returncode == 0:
        return "ok", out
    # Real failures first: a line that STARTS with FAIL, a "<name>  FAIL  <detail>" column, or the "N FAILED:" summary.
    # Good lines also say "fails" / "PROOF FAILED ... ok" and would cut the real one off.
    hits = [ln for ln in out.split("\n") if "fail" in ln.lower()]
    fail_lines = sorted(hits, key=lambda ln: not re.search(r"^\s*FAIL|\s{2,}FAIL\s|\b\d+ FAILED\b", ln))[:8]
    header = f"FAILED (exit {r.returncode})"
    if r.returncode == 124:   # a timeout: show the last lines the test printed before it hung (P450 F5)
        fail_lines = out.split("\n")[-8:]
    return "fail", "\n".join([header] + [f"      {ln}" for ln in fail_lines])


def tally(name, outcome, detail, npass, nfail, nskip, failed):
    if outcome == "skip":
        print(f"  {name:<26} {detail}")
        nskip += 1
    elif outcome == "ok":
        print(f"  {name:<26} ok")
        npass += 1
        if VERBOSE and detail:
            for ln in detail.split("\n"):
                print(f"      {ln}")
    elif outcome == "build":
        print(f"  {name:<26} BUILD FAILED")
        for ln in detail.split("\n"):
            print(f"      {ln}")
        nfail += 1
        failed.append(name + " (build)")
    else:
        lines = detail.split("\n")
        print(f"  {name:<26} {lines[0]}")
        for ln in lines[1:]:
            print(ln)
        nfail += 1
        failed.append(name)
    return npass, nfail, nskip


# Per-test timeout in seconds (0 = none, the historical behaviour). A timeout is a FAIL.
TEST_TIMEOUT = float(os.environ.get("HOST_TEST_TIMEOUT", "0")) or None

# Tests that cannot share the machine with others run AFTER the parallel pool, one at a
# time. Empty today: the 2026-11-30 audit found every shared name (host_vsdimg_test's fixed
# /tmp/host_vsdimg_* files) and fixed it per-process instead. Add a test STEM here if one
# turns out to need exclusivity.
SERIAL_GROUP: set[str] = set()


# Process groups of the tests in flight: each test runs in its OWN session (so a timeout can kill its grandchildren),
# which also takes it out of the runner's group, so a kill of the runner would orphan them. The registry lets the
# runner's signal handlers and atexit kill every live group (P450 F4).
_LIVE: set[int] = set()
_LIVE_LOCK = threading.RLock()  # P450 F4a: re-entrant, a signal may land while the main thread holds it
_TMPDIR: list[str] = []  # NIT-B: the run's build dir, removed by the signal handlers too


def _kill_live(*_unused) -> None:
    """SIGKILL the process group of every test still running."""
    with _LIVE_LOCK:
        for pgid in list(_LIVE):
            try:
                os.killpg(pgid, signal.SIGKILL)
            except OSError:  # F4b: macOS raises PermissionError on a zombie-only group
                pass


def run_proc(args, **kw):
    """Run `args` in its OWN process group with the optional timeout and capture its output. A timeout becomes a failed
    result (the test's partial output is kept) and kills the WHOLE group (a python test's cc grandchildren would
    otherwise orphan and keep burning CPU)."""
    with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                          start_new_session=True, **kw) as proc:
        with _LIVE_LOCK:
            _LIVE.add(proc.pid)
        try:
            out, err = proc.communicate(timeout=TEST_TIMEOUT)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except OSError:  # F4b: macOS raises PermissionError on a zombie-only group
                pass
            out, err = proc.communicate()
            return subprocess.CompletedProcess(
                args, 124, out or "", (err or "") + f"\nfail: TIMEOUT after {TEST_TIMEOUT:g}s")
        finally:
            with _LIVE_LOCK:
                _LIVE.discard(proc.pid)
        return subprocess.CompletedProcess(args, proc.returncode, out, err)


def job_c(s, tmpdir, saves, roms):
    """Build and run one tests/host_*_test.c. Returns (name, outcome, detail)."""
    src = Path(s)
    name = src.stem
    cmd = cc_line_for(src)
    if not cmd:
        # B561: this used to be a quiet SKIP, and nine tests sat unrun for months. A test file the runner cannot build is
        # a FAIL; only a missing fixture (ROM/save) is a legitimate skip, and the test itself reports that.
        return name, "fail", (f"FAILED (no usable build line)\n      {src} has no `cc -std=c11 ... tests/{src.name} ...` "
                              f"line in its first 24 header lines, so the runner cannot build it.\n"
                              f"      Add one (see host_gift_test.c); a test the runner cannot build is never run.")

    binpath = os.path.join(tmpdir, f"pdna_{name}")
    cmd = re.sub(r"-o\s+\S+", f"-o {binpath}", cmd)
    if f"-o {binpath}" not in cmd:
        cmd += f" -o {binpath}"

    b = subprocess.run(cmd, shell=True, capture_output=True, text=True)
    if b.returncode != 0:
        return name, "build", "\n".join(b.stderr.strip().split("\n")[:6])

    # Any indexing of argv means "this test takes saves". It used to look for the
    # literal `argv[1]`, which host_legality_hooks_test.c does not contain (it loops
    # `argv[i]`), so that test ran with an EMPTY corpus and failed four checks whose
    # whole point is that the corpus is non-empty — a red line in every run that had
    # nothing to do with the code under test.
    #
    # BACKLOG #140: the `RUN_HOST_TESTS: WANTS_ROM_ARGV` marker line overrides that
    # default -- the test wants the .gba corpus instead (a ROM, not a save). Checked
    # BEFORE the generic argv[] sniff below since a ROM-wanting test still indexes
    # argv[1] and would otherwise match the .sav branch.
    text = src.read_text(errors="replace")
    if "RUN_HOST_TESTS: WANTS_ROM_ARGV" in text:
        args = roms
    elif re.search(r"argv\[\w+\]", text):
        args = saves
    else:
        args = []
    outcome, detail = classify(run_proc([binpath, *args]))
    return name, outcome, detail


def job_py(pysrc):
    r = run_proc([sys.executable, pysrc])
    outcome, detail = classify(r)
    return Path(pysrc).stem, outcome, detail


def main() -> int:
    os.chdir(ROOT)
    srcs = sorted(glob.glob("tests/host_*_test.c"))

    saves = sorted(glob.glob(str(ROMS / "*.sav"))) or \
        sorted(glob.glob(str(FIXTURES / "*.sav")))
    # BACKLOG #140: a test can opt OUT of the default "argv means .sav corpus"
    # convention by carrying this exact marker line in its header comment -- it
    # gets the .gba corpus instead (host_render_test.c wants a ROM, not a save).
    roms = sorted(glob.glob(str(ROMS / "*.gba")))

    # HOST_JOBS: worker count (default = CPU count); HOST_JOBS=1 is the old serial run.
    jobs = max(1, int(os.environ.get("HOST_JOBS", "0") or 0) or (os.cpu_count() or 1))
    # The python mutant tests each start their own pool of cc builds: with the outer pool at cpu_count workers that
    # oversubscribes cpu_count x 4. Give each a quarter of the machine unless the caller chose (P450 MINOR-10).
    os.environ.setdefault("HOST_INNER_JOBS", str(max(1, (os.cpu_count() or 4) // 4)))

    atexit.register(_kill_live)
    def _die(code):
        _kill_live()
        for d in _TMPDIR:
            shutil.rmtree(d, ignore_errors=True)
        os._exit(code)
    signal.signal(signal.SIGTERM, lambda *_: _die(143))
    signal.signal(signal.SIGINT, lambda *_: _die(130))
    # NIT-C: a hung python test killed on timeout keeps only flushed output; unbuffer them so the tail survives.
    os.environ.setdefault("PYTHONUNBUFFERED", "1")

    npass = nfail = nskip = 0
    failed: list[str] = []

    tmpdir = tempfile.mkdtemp(prefix="pdna_host-")
    _TMPDIR.append(tmpdir)
    try:
        # Ordered work list: C tests (sorted), then the Python tests -- the print order.
        work = [("c", s, Path(s).stem) for s in srcs] + \
               [("py", p, Path(p).stem) for p in PY_TESTS]

        times: dict[str, float] = {}

        def run_one(item):
            kind, arg, stem = item
            t0 = time.monotonic()
            try:
                return job_c(arg, tmpdir, saves, roms) if kind == "c" else job_py(arg)
            except Exception as e:  # never swallow: a runner-side crash is a FAIL
                return stem, "fail", f"FAILED (runner exception)\n      {e!r}"
            finally:
                times[stem] = time.monotonic() - t0

        def emit(res):
            nonlocal npass, nfail, nskip
            npass, nfail, nskip = tally(*res, npass, nfail, nskip, failed)
            sys.stdout.flush()

        if jobs == 1:
            for item in work:
                emit(run_one(item))
        else:
            from concurrent.futures import ThreadPoolExecutor, wait
            pool_items = [w for w in work if w[2] not in SERIAL_GROUP]
            serial_items = [w for w in work if w[2] in SERIAL_GROUP]
            with ThreadPoolExecutor(max_workers=jobs) as ex:
                futs = [ex.submit(run_one, w) for w in pool_items]
                results = {w[2]: f for w, f in zip(pool_items, futs)}
                # Print strictly in original order as soon as each result is ready.
                for w in work:
                    if w[2] in results:
                        emit(results[w[2]].result())
                    # serial-group tests print in their original slot, run after the pool
                    else:
                        wait(futs)   # exclusive: nothing else may be running
                        emit(run_one(w))
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)

    print()
    print(f"host tests: {npass} passed, {nfail} failed, {nskip} skipped "
          f"({len(saves)} save(s) supplied to tests that take one)")
    if failed:
        print("failing:", ", ".join(failed))
    if os.environ.get("HOST_TIMES"):
        print()
        for stem, secs in sorted(times.items(), key=lambda kv: -kv[1]):
            print(f"{stem}: {secs:.1f}s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
