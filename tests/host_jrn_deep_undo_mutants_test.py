#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_jrn_deep_undo_mutants_test.py -- B579: one mutant per branch of the waiting clean-up, each built alone from a scratch
copy of source/jrn_app.c (or of the test, for the rest point) and required to turn its NAMED row of
tests/host_jrn_deep_undo_test.c RED. A replacement that does not apply is an error."""
import os
import pathlib
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEST = ROOT / "tests" / "host_jrn_deep_undo_test.c"
APP = ROOT / "source" / "jrn_app.c"
CURSOR = "  if ((s_j.cursor || s_j.tip) && jrn_drops_next(&s_j, s_j.cursor)) return 1;\n"

# name -> (rows that must go RED, "app" or "test", anchor, replacement)
MUTANTS = [
    ("no cursor line", ["r2"], "app", CURSOR, ""),
    ("cursor 0 not counted", ["r2"], "app", CURSOR, CURSOR.replace("s_j.cursor || s_j.tip", "s_j.cursor")),
    ("no s_saved line", ["r3", "r8"], "app", "  if (s_saved) return jrn_drops_next(&s_j, s_saved);\n", ""),
    ("the very start is never waited for", ["r3"], "app",
     "  return s_j.anchor == JRN_ANCHOR_MATCH && s_j.seg_first == 1u && jrn_drops_next(&s_j, 0);", "  return 0;"),
    ("no anchor check", ["r7"], "app", "  return s_j.anchor == JRN_ANCHOR_MATCH && s_j.seg_first", "  return s_j.seg_first"),
    ("always waits without a spare", ["r4"], "app", "  /* a spare exists: nothing would be dropped */\n", "\n  return 1;\n"),
    ("the funnel hook only flushes", ["r5"], "app", "  return jrnapp_flush_room(!jrn_pending(&s_j));", "  return jrnapp_flush();"),
    ("the rest point only flushes", ["r6"], "test", "  (void)jrnapp_flush_room(false);", "  (void)jrnapp_flush();"),
    ("any full history drops, postponed or not", ["r10", "r11", "r12"], "app", "s_j.stopped || !s_rest.waits) return rc;", "s_j.stopped || !ja_waits()) return rc;"),
    ("the drop runs at any rest point", ["r14"], "app", "if ((!need && rc != JRN_E_FULL) ||", "if ((!need && rc == 12345) ||"),
    ("one postponed drop allows more", ["r13"], "app", "  s_rest.waits = 0;\n", ""),
]


def cc_command() -> str:
    head = "\n".join(TEST.read_text().split("\n")[:24])
    m = re.search(r"cc -std=c11.*?(?= && )", head, re.S)
    return re.sub(r"\s*\\?\n \*\s*", " ", m.group(0))


def build_and_run(work: pathlib.Path, app: str, test: str) -> subprocess.CompletedProcess:
    """The scratch test includes "jrn_app.c": the copy beside it wins over source/."""
    work.mkdir()
    (work / "jrn_app.c").write_text(app)
    (work / TEST.name).write_text(test)
    (work / "jrn_harness.h").write_text((ROOT / "tests" / "hostfat" / "jrn_harness.h").read_text())
    binary = work / "t"
    cmd = cc_command().replace(f"tests/{TEST.name}", str(work / TEST.name))
    cmd = re.sub(r"-o\s+\S+", f"-o {binary}", cmd)
    built = subprocess.run(cmd, shell=True, cwd=ROOT, capture_output=True, text=True)
    if built.returncode:
        return built
    return subprocess.run([str(binary)], cwd=ROOT, capture_output=True, text=True, timeout=600)


def main() -> int:
    app, test = APP.read_text(), TEST.read_text()
    bad = 0
    with tempfile.TemporaryDirectory(prefix="pdna_b579-") as tmp:
        jobs = []
        for i, (name, rows, which, old, new) in enumerate(MUTANTS):
            text = app if which == "app" else test
            if text.count(old) != 1:
                print(f"FAIL mutation anchor ({text.count(old)} matches): {name}")
                bad += 1
                continue
            changed = text.replace(old, new)
            jobs.append((name, rows, pathlib.Path(tmp) / f"m{i}", changed if which == "app" else app,
                         changed if which == "test" else test))
        clean = build_and_run(pathlib.Path(tmp) / "clean", app, test)
        if clean.returncode:
            print("FAIL the unmutated copy does not pass:", (clean.stdout + clean.stderr)[-600:])
            return 1
        with ThreadPoolExecutor(int(os.environ.get("HOST_INNER_JOBS", "2"))) as pool:
            results = pool.map(lambda j: build_and_run(j[2], j[3], j[4]), jobs)
        for (name, rows, *_), res in zip(jobs, results):
            red = sorted(set(re.findall(r"^FAIL: (r\d+)\b", res.stdout, re.M)))
            caught = res.returncode != 0 and all(r in red for r in rows)
            print(f"{'ok  ' if caught else 'FAIL'} mutant '{name}' -> RED rows {red} (needs {rows})")
            if not caught:
                bad += 1
                print(res.stderr[-600:])
    print("host_jrn_deep_undo_mutants_test:", "FAILED" if bad else "the clean copy passes and every mutant is caught")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
