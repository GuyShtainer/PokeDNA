#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b474_notice_sites_test.py -- P470-STRETCH B474 site pin: the Box screen toasts PDNA_HIST_FAILED when the history could not start.
Text-level (pdna_box.c does not build on the host): the toast call exists in the box loop's setup, is guarded by app_history_failed(),
and app_history_failed() is app_can_edit() && jrnapp_start_failed() (never a user choice: JA_OFF stays silent)."""
import re, sys
from pathlib import Path
R = Path(__file__).resolve().parent.parent / "source"
def code(p):
    s = (R / p).read_text()
    s = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)
fails = []
box, main, app, jrn = code("pdna_box.c"), code("pdna_main.c"), code("pdna_app.h"), code("jrn_app.c")
if not re.search(r'if \(box_undo_scope\(src\) && app_history_failed\(\)\) siprintf\(toast, "%s", PDNA_HIST_FAILED\);', box):
    fails.append("pdna_box.c: the history-failed toast call is missing or unguarded")
if not re.search(r"bool app_history_failed\(void\) \{ return app_can_edit\(\) && jrnapp_start_failed\(&g_rec\); \}", main):
    fails.append("pdna_main.c: app_history_failed is not app_can_edit() && jrnapp_start_failed()")
if "bool app_history_failed(void);" not in app:
    fails.append("pdna_app.h: app_history_failed not declared")
if not re.search(r"bool jrnapp_start_failed\(const ImgRec\* r\) \{ return jrnapp_state\(r\) == JA_ERROR; \}", jrn):
    fails.append("jrn_app.c: jrnapp_start_failed is not state == JA_ERROR")
# the toast is set before the loop's first toast draw
i, j = box.find("PDNA_HIST_FAILED"), box.find("if (toast[0]) {")
if not (0 <= i < j): fails.append("pdna_box.c: the toast is not queued before the footer draw")
print("host_b474_notice_sites: %d failed" % len(fails))
for f in fails: print("FAIL:", f)
sys.exit(1 if fails else 0)
