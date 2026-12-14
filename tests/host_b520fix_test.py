#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B520-FIX: tree_diff_problems (tools/b514_gb_proofs.py) accepts exactly the pinned Gold flip offsets and nothing else."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import b514_gb_proofs as g  # noqa: E402

fails = []


def check(ok: bool, msg: str) -> None:
    if not ok:
        fails.append(msg)


base = bytes(0x8000)
good = bytearray(base)
for off in g.EXPECT_TREE_DIFF["gold"]:
    good[off] = 1
check(g.tree_diff_problems("gold", base, bytes(good)) == [], "the pinned flip passes")
extra = bytearray(good); extra[0x1234] = 9
check(g.tree_diff_problems("gold", base, bytes(extra)) == ["unexpected 0x1234"], "one extra changed byte is reported")
short = bytearray(good); short[0x106E] = 0
check(g.tree_diff_problems("gold", base, bytes(short)) == ["missing 0x106E"], "one missing changed byte is reported")
check(len(g.tree_diff_problems("crystal", base, bytes(good))) == 1, "crystal has no pinned set: one note, nothing asserted")
for m in fails:
    print("  FAIL", m)
print("host_b520fix_test:", "FAIL" if fails else "all checks passed")
sys.exit(1 if fails else 0)
