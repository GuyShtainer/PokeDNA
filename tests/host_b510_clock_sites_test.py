#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B510 sites pin: the Clock fix's staging in source/pdna_main.c (review D3 mutants that survived the C test).
clock_stage must take the game day from gen3_clock_game_day, stage SaveBlock1+2 together when VAR_DAYS moved,
and both clock write paths must go through it (no bare app_hold_sb2 left on them)."""
import re, sys
from pathlib import Path
src = (Path(__file__).resolve().parent.parent / "source" / "pdna_main.c").read_text()
fails = 0
def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1
m = re.search(r"static void clock_stage\(.*?\n}\n", src, re.S)
body = m.group(0) if m else ""
check(bool(m), "clock_stage exists")
check("gen3_clock_game_day(g_sb2" in body, "game day comes from gen3_clock_game_day (the +1 lives there)")
check(re.search(r"gen3_daily_day_repair\(g_sb1, g_game, today\)", body) is not None, "repair gets that day")
check(re.search(r"dfix \? app_hold_sb12\(name\) : app_hold_sb2\(name\)", body) is not None,
      "VAR_DAYS moved -> SaveBlock1+2 staged as one step")
check(src.count('clock_stage("Clock fix", &live)') == 1 and src.count('clock_stage("Clock sync", &live)') == 1,
      "manual fix and sync both stage through clock_stage")
check('app_hold_sb2("Clock' not in src, "no clock path stages SaveBlock2 alone")
# B511: the clock screen shows the third record (VAR_DAYS) as a date, epoch-0 = dday - 1, and its
# shadow string always carries dday so a change in it repaints the screen.
check('"Daily day   %04d-%02d-%02d (events)"' in src and "gen3_days_to_date(dday - 1 > 36524 ? 36524 : dday - 1" in src,
      "clock screen prints the daily-event day from dday - 1, clamped")
check('siprintf(t5, "|%d", dday);' in src, "clock shadow string always includes dday")
print(f"host_b510_clock_sites_test: {'all checks passed' if not fails else str(fails) + ' FAILED'}")
sys.exit(1 if fails else 0)
