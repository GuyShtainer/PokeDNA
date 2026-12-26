#!/usr/bin/env bash
# check_no_desc_text.sh -- post-link proof that an ARTLESS PokeDNA build ships zero
# Game Freak description text (BACKLOG #19's last item, docs/AUDIT-2026-09-05-
# backlog-3-19.md section B; desc_gate.h / data_desc_shim.c is the compile-time gate
# this script verifies actually held). Same spirit as the EWRAM-usage guard: a build
# that silently regresses on this is worse than one that fails loudly.
#
# GUARD INTEGRITY (review finding, 2026-09-05): a script that inspects NOTHING must
# never report OK. Earlier versions treated a missing .gba/.elf as "skip" (exit 0)
# and let a missing arm-none-eabi-nm make the symbol check silently vacuous
# (`cmd 2>/dev/null | grep -c` -> 0 hits when `cmd` itself doesn't exist). Both are
# now hard failures with their own message -- "the check didn't run" is never the
# same as "the check ran and passed".
#
# Usage: tools/check_no_desc_text.sh <PROJ-basename>
#   e.g. tools/check_no_desc_text.sh PokeDNA-artless
# Checks <basename>.gba (three verbatim Game Freak sentences, found by SHA-256 of sliding windows) and
# <basename>.elf (the three description arrays' own symbols, via `arm-none-eabi-nm`)
# in the current directory. Exits non-zero -- failing the calling `make` recipe -- the
# moment either check finds a hit, is missing its input, or is missing its own tool.
set -euo pipefail

BASE="${1:?usage: check_no_desc_text.sh <PROJ-basename>}"
GBA="$BASE.gba"
ELF="$BASE.elf"

# Three fragments, one from each of the three gated tables (item/ability/move), so a
# partial gate (e.g. only s_itemdesc caught) still fails loudly. They are NOT stored here
# (the repo is public): tools/desc_text_scan.py holds only their lengths + SHA-256.
SCAN="$(dirname "$0")/desc_text_scan.py"

fail=0

if [ -f "$GBA" ]; then
  if [ ! -f "$SCAN" ]; then
    echo "*** FATAL: $SCAN missing -- the strings check did NOT run, so this is not a pass" >&2
    fail=1
  else
    rc=0
    hits=$(python3 -I "$SCAN" "$GBA") || rc=$?
    if [ "$rc" -eq 1 ]; then
      echo "*** FATAL: $GBA still contains verbatim Game Freak description text ($(echo "$hits" | tr '\n' ' '))"
      fail=1
    elif [ "$rc" -ne 0 ]; then
      echo "*** FATAL: desc_text_scan.py failed (exit $rc) -- the strings check did NOT run" >&2
      fail=1
    fi
  fi
else
  echo "*** FATAL: $GBA not found -- the strings check did NOT run, so this is not a pass" >&2
  fail=1
fi

if ! command -v arm-none-eabi-nm >/dev/null 2>&1; then
  echo "*** FATAL: arm-none-eabi-nm not on PATH -- the symbol check did NOT run, so this is not a pass" >&2
  fail=1
elif [ -f "$ELF" ]; then
  n=$(arm-none-eabi-nm "$ELF" | grep -c -E 's_itemdesc|s_mvdesc|s_abilitydesc' || true)
  if [ "$n" -gt 0 ]; then
    echo "*** FATAL: $ELF still links s_itemdesc/s_mvdesc/s_abilitydesc ($n symbol(s))"
    fail=1
  fi
  # Art-symbol denylist: generated art arrays that must never reach an artless link.
  # daycare_bg is the porymap/decomp-tileset render (release audit 2026-10-08).
  n=$(arm-none-eabi-nm "$ELF" | grep -c -w -E 'daycare_bg' || true)
  if [ "$n" -gt 0 ]; then
    echo "*** FATAL: $ELF links a generated art array ($n symbol(s) from the denylist)"
    fail=1
  fi
else
  echo "*** FATAL: $ELF not found -- the symbol check did NOT run, so this is not a pass" >&2
  fail=1
fi

# Size ceiling: the artless ROM is ~919 KB; a 50 KB+ jump is an art array leaking in
# (the daycare render added 52 KB without tripping the text checks). Raise deliberately.
# 2026-11-30 P450-S5c: the list panel (+4.2 KB of code, 937,796 -> 942,028) raised it 940000 -> 950000: still far under a 50 KB leak.
# 2026-12-01 P451 lanes A+B: the fuse reader (+~5 KB, 953,068) and the fuse writer + its screens (+~9 KB, 964,456; with the end-review fixes 964,768) raised it 950000 -> 975000: still under a 50 KB leak.
# 2026-12-01 P8 save safety: lanes A, B1, the A nits and B2 (all code: heals, lockout ring, ROM FIL revive, gbdrop.pnd)
# grew 967,272 -> 974,980 and lane C adds ~1.3 KB, so 975000 -> 990000: still far under a 50 KB leak.
# 2026-12-07 Guy: the ceiling is an art-leak tripwire, not a load limit; 990000 -> 1000000 (still far under a 50 KB leak).
# 2026-12-08 P471 G2-2 (Guy 2026-12-07 rule): Decor is reachable from the Bag; the savesd vehicle measured 1,002,996 B (stock artless 999,764 B): 1000000 -> 1010000, still trips on a 50 KB art leak.
# 2026-12-08 P471 H: delivery panel; a 50 KB art leak still trips: 1010000 -> 1020000.
# 2026-12-08 P472 W1 (S0 strings, X2 GB ROM readers +5.1 KB, X1 risky-map +0.9 KB, T2 Gen-2 place mode +2.7 KB, all code):
# main reached ~1,020,500 B; W2-W5 add more GB screens: 1020000 -> 1040000, still trips on a 50 KB art leak.
# 2026-12-09 P472 W3 batch 1 (art-leak check: every lane gated GREEN alone with the art-symbol denylist; growth all code:
# B1-A +5.2 KB, M2-A +2.5 KB, Z1-A +1.9 KB, X4-A +1.8 KB, FX2 +0.1 KB, so ~1,045 KB combined): 1040000 -> 1060000,
# still trips on a 50 KB art leak.
# 2026-12-09 P472 W4: B2-A (Gen-2 seams + cross-map place, +4.1 KB, lane 1,060,892 B) and Z1-C (region view) are all code: 1060000 -> 1080000 (Guy 2026-12-07: art-leak tripwire, not a load limit).
# 2026-12-09 B509 L1: object groups, gift walkers, panel; no art (all code): 1080000 -> 1088000.
# 2026-12-10 B509 L2+L3 merge: GB groups + the A2 panel (lanes 1,084,692 and 1,086,736 apart; ~1,090,200 merged), all code, no art: 1088000 -> 1096000. R sets the final value (merged + 2 KB).
# 2026-12-10 B509-R1 (final for B509): merged artless image 1,094,300 B (L1-L5 + R1 code) + 2 KB = 1,096,348, rounded up to 1,000. All code, no art.
# 2026-12-10 B512 W1 merge (search core + other-save reader, all code, no art): L1 lane image 1,095,580 B (L2 adds no linked code yet). Raised to merged + L3a budget 3,000 + 2 KB, rounded up to 1,000, so the W2 screen lane does not trip it by design (Guy 2026-12-07: art-leak tripwire, not a load limit): 1097000 -> 1101000.
# 2026-12-10 B512 L3b (other-save reader, all code, no art): artless image 1,101,4xx B = 364bf7fe 1,098,648 + 2,8xx B (pdna_mirfind_sav.o ~2.0 KB at -Os + gen3_savscan.o 820 B now linked for the first time). Raised 1101000 -> 1104000 (image + ~2.5 KB; L4 adds its own on top at merge).
# 2026-12-10 B512 W3 merge (L3b + L4 + B517): merged artless 1,103,160 + 2 KB, all code, no art.
# 2026-12-10 B513-N: role tables + code, all const data/code, no art: lane artless image 1,106,748 B (tables 2,237 B) + 2 KB, rounded up to 1,000: 1105200 -> 1109000.
# 2026-12-10 B518-pick: other-saves tree walk + pick list, all code (mf_tree.o 2,940 B linked for the first time + pick screen): artless image 1,110,800 B + 2 KB, rounded up to 1,000: 1109000 -> 1113000.
# 2026-12-14 B514-G1: gift walker code, no art; Guy's size-cap rule. Artless image 1,110,916 B + 2,048 rounded up to 1,000: 1109000 -> 1113000.
# 2026-12-14 wave-1214b merge (B518 fix1+fix2, B514 G1 gift walker, B513 R tree wording): all code, no art; Guy's size-cap rule. Merged artless image 1,116,736 B + 2,048 rounded up to 1,000: 1113000 -> 1119000.
# 2026-12-14 B520 lane A (twin suffixes, name slide, Emerald rival overrides, bounded map-list copies) + B519 lane B (~440 B): all code, no art; Guy's size-cap rule. Lane A artless 1,119,048 B + ~440 (lane B) + 2,048 rounded up to 1,000: 1119000 -> 1122000 (recheck on the merged image).
# 2026-12-15 B540 undo mode (marker core + screen + hooks, ~3.3 KB, all code, no art; rules.md:31, Guy 2026-12-07: art-leak tripwire, not a load limit): 1122000 -> 1126000. The merge recomputes merged image + 2,048 rounded up to 1,000.
# 2026-12-15 B522 E/F/G + B540 core merge (map gloves, ROM-glove pins, undo mode; all code, no art; rules.md:31): merged image 1,126,416 B + 2,048, rounded up to 1,000: 1126000 -> 1129000.
# 2026-12-15 B524-H2 (map readers fused-first in every build; code only, no art): artless 1,129,060 B (main 1,120,572, +8,488), +2 KB, rounded up: 1129000 -> 1133000.
# 2026-12-16 B533 story classes +1,252 B, measured 2026-12-16 (artless 1,133,416 B vs Part A 1,132,164 B; code only, no art): +2 KB, rounded up: 1133000 -> 1136000.
# 2026-12-21 B543 trainer Beaten/Ready on the Gen-2 map HUD (code only, no art): artless 1,136,032 B, +2 KB, rounded up: 1136000 -> 1139000.
# 2026-12-21 B548-A script-trainer rules a-f (code only, no art): artless 1,136,968 B, headroom 2,032 < 2,048, +2 KB, rounded up to 1,000: 1139000 -> 1140000.
# 2026-12-21 B542 Gen-1 map ROM title check (code only, no art): artless 1,137,580 B, merged image + 2,048: 1139044 -> 1139628.
# 2026-12-21 B543 Gen-2 gym leaders, lazy hover (code only, no art): artless 1,138,024 B, merged image + 2,048: 1139628 -> 1140072.
# 2026-12-21 B548 b548b/c1 Gen-1 hard trainers (rules G/S/T + FS_STATE panel, code only, no art): merged artless 1,142,628 B + 2,048: -> 1144676.
# 2026-12-21 B542b Gen-1 map game prompt + setting (code only, no art): artless 1,140,652 B, image + 2,048: 1140072 -> 1142700.
# 2026-12-21 w7 merge B542b + B548c-core (Gen-1 game prompt, related-flags core; code only, no art): merged artless 1,147,140 B + 2,048: 1144676 -> 1149188.
# 2026-12-21 B548c-ui RELATED FLAGS dialog + glue (code only, no art): artless 1,149,468 B, image + 2,048: 1149188 -> 1151516.
# 2026-12-21 w8 merge B548c-ui + B548d-rom (related-flags dialog, Silph map-script toggles; code only, no art): merged artless 1,150,756 B + 2,048: 1151516 -> 1152804.
# 2026-12-21 w9 merge B542fix + B548d-ui + B548c-vsd tools + B551 (code only, no art): merged artless 1,151,372 B + 2,048: 1152804 -> 1153420.
# 2026-12-21 B547 no-limit transfer ledger (chain helpers, readers, promote, re-key; code only, no art): L1a artless 1,139,700 B, +2 KB headroom, rounded up: 1139000 -> 1142000.
# 2026-12-21 w10 merge B547 L1 (no-limit transfer ledger) + B553 (fused Gen-1 map view; code only, no art): merged artless 1,156,360 B + 2,048: 1153420 -> 1158408.
# 2026-12-22 w11 merge B548 F1/F2/F4 fixes + B546 (Gen-1 map HUD trainer words; code only, no art): merged artless 1,158,240 B + 2,048: 1158408 -> 1160288.
# 2026-12-22 B548f3 recheck fixes (Oak window, all-or-cancel ask, person toggle; code only, no art): artless 1,158,804 B + 2,048: 1160288 -> 1160852.
# 2026-12-22 w13 merge (B548f3 + HUD fix round): image 1,158,996 + 2,048
# 2026-12-22 w12 merge B547 L2a + L2p (Transfers and load walks read more/ chunks, B549 footer; code only, no art): merged artless 1,157,312 B + 2,048: 1158408 -> 1159360.
# 2026-12-22 w14 merge (B547 L2 with the ledger patch + B548f4; code only, no art): image 1,160,860 + 2,048: 1161044 -> 1162908.
# 2026-12-22 w15 merge (B555 re-link resume + map text boxes + true messages, B556 un-beat ask; code only, no art): image 1,162,780 + 2,048: 1162908 -> 1164828.
# 2026-12-22 B561-L3 (flag names uncut +2.5 KB of place-name text, Legends rows, Berry Powder / ash counters, Legends confirm; code and short labels only, no art): artless 1,168,600 B (main 1,162,780, +5,820), image + 2,048: 1164828 -> 1170648.
# 2026-12-22 w16 join B561 lanes 4A + 2 + tests + 3 (gender signs, map places, flags and counters; code, place names and two font glyphs, no art): joined artless 1,170,664 B + 2,048: 1170648 -> 1172712.
# 2026-12-22 B561 L1 battle record pages; code only, no art (source diff has no new array; rules.md:31): lane artless 1,166,084 B + 2,048: 1164828 -> 1168132. The joint merge recomputes it.
# 2026-12-22 w16 join + lane 1 (battle record pages; code only, no art): joined artless 1,175,232 B + 2,048: 1172712 -> 1177280.
# 2026-12-22 B560 A1+A2 legality screen, sweep and pick list; code only, no art (source diff has no new array; rules.md:31): lane artless 1,166,028 B + 2,048: 1164828 -> 1168076. The joint merge recomputes it.
# 2026-12-22 B560 D+B2+C2 (hatched/roamer/ribbon rules, placed and outbreak origins, trade table use; code only, no art: source diff has a 6-byte const only): artless 1,169,272 B + 2,048: 1168076 -> 1171320.
# 2026-12-22 w16 join + B560 (legitimacy check; code and fact tables, no art): joined artless 1182084 B + 2,048: 1177280 -> 1184132.
# 2026-12-22 B562 S3 Game Boy legality screen, sweep and loader (links the B562 checker and its id/bitmap tables; code only, no art): lane artless 1,180,876 B + 2,048: 1171320 -> 1182924. The joint merge recomputes it.
# 2026-12-22 w17 join + B562 (Game Boy legitimacy check; code and number tables, no art): joined artless 1,195,428 B + 2,048: 1184132 -> 1197476.
# 2026-12-22 B559 C1 (the second-copy save writer linked in, save_second + save_place; code and short labels only, no art): artless 1,207,984 B + 2,048: 1197476 -> 1210032.
# 2026-12-22 B559 D join (main db983279 merged: faster undo + Game Boy legitimacy under the second-copy writer; code only, no art): joined artless 1,211,360 B + 2,048: 1210032 -> 1213408.
# 2026-12-22 B559 D final (b559-c2 review fixes + lane-b564 merged; code only, no art): artless 1,211,540 B + 2,048: 1213408 -> 1213588.
# 2026-12-23 B566 S1 (Secret Base add/remove/keep, landing warp and their menus; code and short labels only, no art): artless 1,215,396 B + 2,048: 1213588 -> 1217444.
# 2026-12-23 join B567 h1 + B566 S1 + S2a (undo cure, Secret Base team editor, decoration placement rules and their number tables; code only, no art): joined artless 1,218,908 B + 2,048: 1217444 -> 1220956.
# 2026-12-23 B566 S2b (placing Secret Base decorations on the map: pick up, move, put away, add, picker; code and short words only, no art): artless 1,223,448 B (from 1,218,908, +4,540), image + 2,048: 1220956 -> 1225496. The joint merge recomputes it.
# 2026-12-24 join of B567 F1, F2, F4, F3 and B566 S2b (screen fixes, decoration placing; code and short labels only, no art): joined artless 1,235,756 B + 2,048: 1225496 -> 1237804.
# 2026-12-24 B567 f7 (Take/Give item as one undo and refusal while carried, one History step for Hatch/Create/Edit; code and short words only, no art): artless 1,237,820 B + 2,048: 1237804 -> 1239868. The joint merge recomputes.
# 2026-12-24 join of B567 F5, F1b, F7, F6 and B566 S3 (footers, PC box leftovers, item undo, TM rows, moving the own Secret Base; code and short words only, no art): joined artless 1,240,600 B + 2,048: 1239868 -> 1242648.
# 2026-12-25 B568 PART 1 (one shared locator pass for the Game Boy card, info and map screens; code and number rules only, no art): artless 1,243,392 B + 2,048: 1242648 -> 1245440. The joint merge recomputes it.
# 2026-12-25 B569 lane B (built-in places for the four known Game Boy ROMs' map tables, checked by the matchers and the file sum; code and a number table only, no art): artless 1,246,624 B (from 1,244,784, +1,840), image + 2,048: 1245440 -> 1248672. The joint merge recomputes it.
# 2026-12-25 join of B569 (A + B + fix round) and B570 (A, B, C: undo cures, half-drawn frames, two Game Boy page repairs; code, a number table and short words only, no art): joined artless 1,248,312 B + 2,048: 1248672 -> 1250360.
# 2026-12-25 B571 L2 (the saved file of found places: record, fill and prove, verified read/write, device wiring; code only, no art): measured artless 1,253,080 B (+4,232 over L1), image + 2,048: 1250360 -> 1255128. The joint merge recomputes it.
# 2026-12-25 joined tree of B570 lane E and B571 L1/L2 with the review's two cures (code and number tables only, no art): measured artless 1,253,052 B + 2,048: 1255128 -> 1255100.
# 2026-12-25 B571 L3 (the level-up table's place of a modified game in the saved places file; code only, no art): measured artless 1,255,356 B (+1,304), image + 2,048: 1255100 -> 1257404. The joint merge recomputes it.
# 2026-12-26 B578 slice A (History jump-back engine and paged lists; code only, no art): measured artless 1,259,820 B (+2,416 over the ceiling), image + 2,048: 1257404 -> 1261868. The joint merge recomputes it.
# 2026-12-26 B578 slice B (the opened-branch screen, the paged History list and the two-leg jump; code only, no art): measured artless 1,262,588 B (+720 over the ceiling), image + 2,048: 1261868 -> 1264636. The joint merge recomputes it.
# 2026-12-26 B577 S2 (listed event and Colosseum/XD check wired in; code, number tables and short texts only, no art): measured artless 1,266,312 B (+10,080 over 1,256,232), image + 2,048: 1257404 -> 1268360.
# 2026-12-26 join of B577 (with its review fixes) and main B578 (code, number tables and short texts only, no art): measured joined artless 1,274,728 B + 2,048: 1268360 -> 1276776.
MAX_GBA_BYTES=1276776
if [ -f "$GBA" ]; then
  sz=$(stat -f%z "$GBA" 2>/dev/null || stat -c%s "$GBA")
  if [ "$sz" -gt "$MAX_GBA_BYTES" ]; then
    echo "*** FATAL: $GBA is $sz bytes, over the artless ceiling of $MAX_GBA_BYTES -- an art array leaked in"
    fail=1
  fi
  # The release guard on the real image: PDNAFUSE exactly once, PDNAFTR1 never (P451 review F1).
  if ! python3 -I "$(dirname "$0")/release_guard.py" "$GBA"; then
    echo "*** FATAL: fuse magic leaked into the firmware ($GBA fails tools/release_guard.py)"
    fail=1
  fi
fi

if [ "$fail" -ne 0 ]; then
  echo "*** An artless build must not carry the embedded description tables -- see"
  echo "***   source/desc_gate.h, source/data_desc_shim.c, and"
  echo "***   docs/AUDIT-2026-09-05-backlog-3-19.md section B."
  exit 1
fi

echo "check_no_desc_text: OK -- no Game Freak description text in $BASE.gba/.elf"
