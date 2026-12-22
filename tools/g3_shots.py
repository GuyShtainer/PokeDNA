#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""g3_shots.py — headless mGBA screenshots for BACKLOG #15 (rename OSK) and
BACKLOG #2 (collapsible flag sections + the honest Elite-Four section).

Reuses tools/gb_shots.py's Session/load_mgba (imported, not copied or edited —
lane g1 owns that file) and the SAME fuse-a-Gen-3-save path run_e4_settings()
uses: a NORMAL Emerald .sav fused onto pokedna-delta.gba (tools/fuse_sav.py,
no --gb), which boots straight to the box screen — no GB fork involved.

WHAT THIS DRIVES
----------------
#15 (source/osk.c / BACKLOG #15, "truncates it and the rest is lost, instead
of letting me edit from the end"): the file browser itself needs an SD card
mGBA does not have, so this captures the SAME osk_input() call through a
reachable caller instead — the box-name rename, which is source/pdna_box.c's
"A on the banner renames the box directly" path (BACKLOG #33): box screen ->
UP (grid row 0 -> the title row) -> A -> the "BOX NAME" keyboard, seeded with
the box's CURRENT name and the caret already at its end (osk_core's `cpos =
len` — see tests/host_osk_test.c's test_seed_full_and_caret_at_end for the
byte-exact proof this same seed/caret logic holds for a name far longer than
any box name can be). This shot is evidence the mechanism is wired up on a
real screen; the exact "40 glyphs survive, caret lands on glyph 40" claim is
proven on the host, not by eye, because box names cap at 8 characters and a
real long FAT filename is hardware-only (no SD in the emulator).

#2 (source/flags_fold.c + pdna_main.c's data_editor_tab / BACKLOG #2): box
screen -> START (nav menu) -> DOWN x8 (Party -> ... -> NV_DATA, "Flags &
counters" — see source/pdna_layout.h's PDNA_NAV_ITEMS X-macro for the order)
-> A (data_editor_tab, opens on tab 0 COUNTERS) -> R (COUNTERS -> FLAGS, tab
2). Three shots: the tab as first entered this session (every section
collapsed — s_flags_folded's own default, 0xFFFFFFFF); one section expanded
(A on "Badges", the first header); and — the actual BACKLOG #2b payload —
the "Elite Four (reset @HoF)" section expanded, showing the honest section
title plus the achievement flags tools/gen_data.py (commit 1b85e3e) added:
"League beaten (HoF)" (FLAG_SYS_GAME_CLEAR) next to the four per-member E4
flags. The fused save is Guy's own Emerald.sav (roms/, read-only — fuse_sav.py
only ever APPENDS a copy, never mutates the source), so these are his real
values: tests/host_data_test.c's section (5) already proved League beaten is
ON and all four per-member flags read off in this exact file — this shot is
that same evidence, on screen.

Usage:
    /usr/local/bin/python3 tools/g3_shots.py --emerald FUSED_EMERALD.gba \
        --out docs/shots/gb

Frame-advance idiom: identical to gb_shots.py (see its own docstring) — every
screen here also runs with d-pad auto-repeat enabled, so every tap is a short
hold + a settle, longer after anything that opens/closes a whole screen.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))   # so `import gb_shots` finds its sibling

from gb_shots import Session, load_mgba, BIG_SETTLE, SETTLE   # noqa: E402  (Session helpers only — gb_shots.py itself is untouched)
import gb_claims   # noqa: E402 -- BACKLOG #184/#218: discriminating claim= checks below.


def run_osk_rename(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #15: box-name rename OSK, seeded with the box's real current name."""
    s = Session(core_mod, image_mod, rom, out_dir, "b2osk_")
    print("== BACKLOG #15: box-name rename OSK (osk_input, pdna_box.c) ==")

    s.tap("UP", settle=BIG_SETTLE)         # grid row 0 -> the title row (on_title = true)
    s.tap("A", settle=BIG_SETTLE)          # title row, A -> osk_input("BOX NAME", <current name>, ...)
    s.shot("01_rename_seeded", "#15: box-name RENAME (osk_input) opened on the CURRENT name — "
                                "seeded in full, caret already past the last character (the "
                                "highlighted cell after the text), not truncated and not reset "
                                "to the front. Box names cap at 8 chars (game limit, unaffected "
                                "by this fix); a real FAT long filename needs the file browser, "
                                "which has no SD card in the emulator — the exact 40-glyph "
                                "seed/caret-at-end claim is proven byte-for-byte on the host "
                                "instead (tests/host_osk_test.c, test_seed_full_and_caret_at_end)")

    s.tap("B", settle=BIG_SETTLE)          # cancel — do not actually rename anything
    return s


def run_flags_sections(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #2a/#2b: the FLAGS tab's collapsible sections, and the honest
    Elite-Four section with the achievement flags."""
    s = Session(core_mod, image_mod, rom, out_dir, "b2flags_")
    print("== BACKLOG #2: FLAGS tab — collapsible sections + the Elite-Four truth ==")

    s.tap("START", settle=BIG_SETTLE)      # box screen -> nav menu
    # Party(0) -> Bank -> Daycare -> Trainer -> Clock fix -> Mirage -> Pokedex -> Bag ->
    # Flags & counters(8): all within nav column 0 (rows 0..9), no RIGHT needed —
    # source/pdna_layout.h PDNA_NAV_ITEMS is the one place this order is defined.
    s.press_n("DOWN", 8)
    s.tap("A", settle=BIG_SETTLE)          # NV_DATA -> data_editor_tab(-1), opens on tab 0 COUNTERS
    s.tap("R", settle=BIG_SETTLE)          # COUNTERS -> FLAGS (tab 2; L/R toggles the pair)

    s.shot("01_all_collapsed", "#2: FLAGS tab, first entered this session — every section "
                                "collapsed by default (s_flags_folded == 0xFFFFFFFF), each "
                                "header prefixed \"+\" (BACKLOG #2a)")

    s.tap("A", settle=BIG_SETTLE)          # sel==0 is the first header ("Badges") -> fold-toggle
    s.shot("02_one_section_expanded", "#2: A on a header (\"Badges\") unfolds just that "
                                       "section — marker flips to \"-\", its rows appear, "
                                       "cursor movement now walks into them (BACKLOG #2a)")

    s.tap("A", settle=BIG_SETTLE)          # re-fold Badges, so only Elite Four is open below
    # SELECT jumps to the next header in ABSOLUTE row order regardless of fold state
    # (pdna_main.c's own KEY_SELECT case) — Badges -> Fly destinations -> System -> Gyms
    # -> Elite Four (reset @HoF): 4 jumps, per source/data_tables.c's generated order.
    s.press_n("SEL", 4, settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE)          # expand "Elite Four (reset @HoF)"
    s.shot("03_elite_four_honest", "#2: the \"Elite Four (reset @HoF)\" section, expanded — "
                                    "the honest annotation (RSE clears the four per-member "
                                    "flags after the Hall of Fame so the E4 can be "
                                    "rechallenged: pokeemerald/pokeruby hall_of_fame.inc "
                                    "ResetEliteFour) plus \"League beaten (HoF)\" "
                                    "(FLAG_SYS_GAME_CLEAR), the flag that actually records "
                                    "the win (BACKLOG #2b, tools/gen_data.py 1b85e3e). This "
                                    "is Guy's real Emerald.sav: League beaten reads ON, all "
                                    "four per-member flags read off — the same evidence "
                                    "tests/host_data_test.c section (5) prints on the host")

    s.tap("B", settle=BIG_SETTLE)          # leave the FLAGS tab (no edits made -> no confirm)
    return s


def run_daycare(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #114's own pixel-parity proof: pdna_daycare() (source/pdna_main.c),
    the Gen-3 Day-Care yard scene, BEFORE and AFTER the yard's extraction into
    source/pdna_yard.{c,h}. Not itself a feature shot -- run this exact script
    against a pre-extraction build and a post-extraction build of the SAME fused
    Emerald save and `cmp` the two 01_yard PNGs byte-for-byte: identical, or the
    extraction changed real behaviour (STOP per the brief).

    Nav: box screen -> START (nav menu) -> DOWN x2 (Party(0) -> Bank(1) ->
    Daycare(2), PDNA_NAV_ITEMS order, same idiom every other g3_shots.py run_*
    uses) -> A (pdna_daycare()). One shot only -- the yard's own idle-bob timer
    and per-visit RNG (dc_seed: a session counter + the cart RTC, absent in
    mGBA) are otherwise deterministic across two runs of this same script
    against two builds that only differ in which .c file owns the code, so a
    single frame is enough for the cmp; no keys are pressed inside the screen
    that could let the two runs diverge on timing."""
    s = Session(core_mod, image_mod, rom, out_dir, "b114yard_")
    print("== BACKLOG #114: Day-Care yard scene (pixel-parity proof) ==")

    s.tap("START", settle=BIG_SETTLE)      # box screen -> nav menu
    s.press_n("DOWN", 2)                   # Party(0) -> Bank(1) -> Daycare(2)
    s.tap("A", settle=BIG_SETTLE)          # NV_DAYCARE -> pdna_daycare()
    s.shot("01_yard", "#114: the Gen-3 Day-Care yard scene -- the pixel-parity "
                       "reference this same shot must cmp byte-identical against "
                       "before and after the yard's extraction into pdna_yard.c")

    s.tap("B", settle=BIG_SETTLE)          # leave Day-Care -> box screen
    return s


def run_contests(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #60: the CONTESTS nav row, the museum painting list, the donor picker
    (party -> mon), the write confirm, and the summary's own RIBBONS card after a
    Master-rank ribbon edit on the same donor.

    Nav order: source/pdna_layout.h's PDNA_NAV_ITEMS puts Contests at index 15
    (Party=0 .. Fly=14, Contests=15) -- DOWN x15 from the menu's default Party
    selection lands there directly (nav_menu's DOWN walks the full enum order,
    wrapping columns, so a column-relative count would be wrong)."""
    s = Session(core_mod, image_mod, rom, out_dir, "b60_")
    print("== BACKLOG #60: Contests (museum paintings + donor picker + ribbons) ==")

    s.tap("START", settle=BIG_SETTLE)      # box screen -> nav menu
    s.press_n("DOWN", 15)                  # Party(0) .. Fly(14) -> Contests(15)
    s.shot("01_nav_row", "#60: the START menu's new \"Contests\" row, same panel/format "
                          "as every other row (BACKLOG #58 parity)")

    s.tap("A", settle=BIG_SETTLE)          # -> pdna_contest, museum page, sel=0 (Cool)
    s.shot("02_museum_list", "#60: the 5 Lilycove Art Museum painting slots -- category, "
                              "current species (or \"(empty)\"), and rank")

    s.tap("R", settle=BIG_SETTLE)          # L/R flips page: MUSEUM -> HALL
    s.shot("02b_hall", "#60: the Contest Hall page on Guy's own Emerald save -- 6 "
                        "populated rows; the D2 fix is visible here (slot 3, Tough/"
                        "Plusle, reads Master -- with the old RANK_NAME table indexed "
                        "by the ribbon-word scale instead of CONTEST_RANK_*, this same "
                        "byte (3) would have displayed as \"Hyper\")")
    s.tap("L", settle=BIG_SETTLE)          # HALL -> back to MUSEUM, sel still 0 (Cool)

    s.tap("A", settle=BIG_SETTLE)          # A on Cool -> donor picker, source list
    s.shot("03_picker_source", "#60: donor picker, level 1 -- Party, then the 14 PC boxes")

    s.tap("A", settle=BIG_SETTLE)          # A on Party -> mon list
    s.shot("04_picker_mons", "#60: donor picker, level 2 -- the party's occupied slots "
                              "(species + nickname)")

    s.tap("A", settle=BIG_SETTLE)          # A on the first party mon -> confirm dialog
    s.shot("05_confirm", "#60: the write confirm -- names the donor and the category "
                          "before touching the save (verified-write pipeline, hard rule 3)")

    s.tap("A", settle=400)                 # A -> gc_museum_set + app_commit_sb1: a real flash
                                            # write (flashsave.c byte-by-byte toggle-bit polling
                                            # over up to 4 sectors) + a 12-vsync grow_in flourish
                                            # -- empirically ~150-250 frames wall time in mGBA,
                                            # nowhere near landed by BIG_SETTLE (40) alone
    s.tap("A", settle=BIG_SETTLE)          # dismiss the "SAVED / Flash written" msg_wait
    s.shot("06_museum_written", "#60: back on the museum list -- the Cool painting now "
                                 "shows the donor's species and Master rank")

    # D1 regression: the SAME donor, a DIFFERENT category, on the confirm line that
    # used to overflow l1[32] for a 10-char species + Beauty ("Show TYRANITAR as
    # Beauty winner?" is 33 B including the NUL; l1 is 48 B now).
    s.press_n("DOWN", 1)                   # Cool(0) -> Beauty(1)
    s.tap("A", settle=BIG_SETTLE)          # -> donor picker, source list
    s.tap("A", settle=BIG_SETTLE)          # Party -> mon list
    s.tap("A", settle=BIG_SETTLE)          # first party mon -> confirm dialog
    s.shot("05b_confirm_beauty", "#60/D1: the write confirm for Beauty -- the exact "
                                  "species+category combination the review found "
                                  "overflowing l1[32]; fits comfortably in l1[48] now")
    s.tap("A", settle=400)                 # write it (same flash-write path as Cool above)
    s.tap("A", settle=BIG_SETTLE)          # dismiss the "SAVED" msg_wait

    s.tap("B", settle=BIG_SETTLE)          # leave Contests -> box screen

    # Open a mon's summary and set + show its own RIBBONS card. The museum write above
    # is a SEPARATE SaveBlock1 record (the painting) -- it does NOT touch any mon's own
    # ribbons word (gen3_contest.h's header explains why: (a) per-mon ribbons and (b)
    # the museum record are deliberately independent data), so this is its own edit,
    # showing the OTHER half of BACKLOG #60. Re-entering pdna_box() after Contests
    # resets s_cur_mode to CM_NORMAL and the cursor to the grid's cell 0 (pdna_box.c)
    # -- SEL there CYCLES cursor mode (NORMAL->MOVE->ITEM), it does NOT switch to
    # party (that is the top tabs' PARTY entry, a nested overlay popup) -- so this
    # flow uses the box grid's own cell 0 directly, plain A, no SEL.
    s.tap("A", settle=BIG_SETTLE)          # cell 0 (CM_NORMAL) -> mon menu (View/Edit first)
    s.tap("A", settle=BIG_SETTLE)          # View/Edit -> summary opens in VIEW mode, card 0 (INFO)
    s.press_n("R", 8, settle=SETTLE)       # INFO(0)..CONDITION(7) -> RIBBONS(8) -- L/R flips
                                            # cards in VIEW mode too, so this works before editing
    s.tap("A", settle=BIG_SETTLE)          # VIEW mode: A enters EDIT (pdna_summary.c's
                                            # documented "Summary opens in VIEW, A inside enters
                                            # edit" -- same key, does NOT touch a field yet
    s.shot("07_ribbons_view", "#60: the summary's new RIBBONS card, entering EDIT -- Cool "
                               "starts at None (the museum write above only touched the "
                               "SEPARATE SaveBlock1 painting record, not this mon's own "
                               "ribbons word)")

    s.tap("A", settle=BIG_SETTLE)          # EDIT mode, fsel=0 (Cool) -> em_field_press: 0<->Master
    s.shot("08_ribbons_master", "#60: A on the Cool row toggles None<->Master (em_field_press, "
                                 "pdna_edit.c) -- the per-mon ribbon rank editor, independent "
                                 "of the museum painting")

    s.tap("B", settle=BIG_SETTLE)          # EDIT -> VIEW (keeps the pending edit, dirty=true)
    s.tap("B", settle=BIG_SETTLE)          # leaving with a dirty edit -> "Save changes?" confirm
    s.tap("A", settle=BIG_SETTLE)          # A = write (verified-write pipeline, same as everywhere)
    return s


def run_b218_gender_glyph(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #218: the SUMMARY's POKEMON INFO card's Spec./OT rows used to call
    ui_text() directly, which runs libtonc's tte_write -> real UTF-8 decode ->
    tte_putc's gid = ch - charOffset with NO bound check against the 96-glyph sys8
    font. pk_species_name() encodes NIDORAN's gender sign as the 3-byte UTF-8
    sequence E2 99 80/82 (data_tables.c:14), so that row hit an out-of-bounds glyph
    read on every Nidoran (F) or (M) SUMMARY -- proven on a delta frame BEFORE this
    fix: "Spec. NIDORAN" followed by a garbage glyph (not blank, not '?').

    The fix moved the Spec. and OT rows onto ui_ptext_fit -- the SAME bounded font
    (source/ui.c's pnext()) the Name row two lines below already used, so this
    shot is parity, not new behaviour: the gender sign now renders as one safe '?'
    glyph on every row, no garbage cell anywhere on the card.

    Nav: box screen -> R x7 (lands on the 20/30-occupied box the corpus save
    happens to have at that position) -> DOWN x3, RIGHT x2 (row 3 col 2 -- the
    first EMPTY cell after the box's 20 occupied slots, verified by a probe shot
    before this script existed) -> A (EMPTY/CREATE/PASTE/CANCEL menu) -> A
    (CREATE -> pick_species(1), sel=0 Bulbasaur) -> the picker is the real-art
    7-wide ICON GRID on this build (mon_icon_for(1) != 0), so DOWN moves by
    GCOLS=7 per press, not by list rows -- DOWN x4 (0 -> 7 -> 14 -> 21 -> 28)
    lands exactly on sel=28 = NIDORAN (F), national dex #29, the lowest-dex
    entry with a gender sign in its name -- then A picks it, builds the mon
    (gen3_build_mon_spread), and opens the SIX-CARD SUMMARY on card 0 directly
    (pdna_inspect_create)."""
    s = Session(core_mod, image_mod, rom, out_dir, "b218_")
    print("== BACKLOG #218: SUMMARY Spec./OT rows vs a 3-byte gender sign ==")

    s.press_n("R", 7, settle=BIG_SETTLE)   # box screen -> the box with 10 empty cells
    s.press_n("DOWN", 3)                   # row 0 -> row 3
    s.press_n("RIGHT", 2)                  # col 0 -> col 2 (first empty cell, index 20)
    s.tap("A", settle=BIG_SETTLE)          # empty cell -> EMPTY/CREATE/PASTE HERE/CANCEL
    s.shot("00_empty_cell_menu", "#218 setup: an empty box cell's menu -- CREATE is the "
                                  "second row, already selected")

    s.tap("A", settle=BIG_SETTLE)          # CREATE -> pick_species(1); real-art build -> icon grid
    s.press_n("DOWN", 4)                   # GCOLS=7: 0 -> 7 -> 14 -> 21 -> 28 = NIDORAN (F), #029
    p01 = s.shot("01_picker_nidoran", "#222 FIXED (was #218's own BEFORE-evidence frame on "
                                 "this picker header): the species picker cursor on NIDORAN "
                                 "(F), national #029 -- the header (pdna_pick.c's hdr, drawn "
                                 "by ui_text/tte) now shows \"NIDORAN\" plus the female sign (B561-L4: "
                                 "our own glyph 129 plotted into the cell ui_ascii_bound "
                                 "keeps for the 3-byte sign), not the out-of-bounds garbage cell this "
                                 "same frame used to show before BACKLOG #222's fix landed",
           claim=["NIDORAN"])
    # DISCRIMINATING pin, same idea as b218_02's sys8 check below: the header is drawn by
    # ui_text (sys8/tte), so proportional=False must find "NIDORAN" and, in the next cell, ui_font.c's female
    # sign (glyph 129) in the same colour (gb_claims.find_sign; the old '?' drawing does not match).
    # An unfixed build reads an out-of-bounds glyph cell there instead -- essentially
    # arbitrary VRAM/font-table bytes, not the real '?' glyph -- so this claim only holds
    # once the bound is actually in the code path that drew this frame.
    if not gb_claims.find_sign(p01, "NIDORAN", 129, proportional=False):
        raise RuntimeError("b218_01/#222: the species picker header does not show "
                           "\"NIDORAN\" + the female sign -- the central ui_text fix (BACKLOG #222, B561-L4) "
                           "is not in this build")

    s.tap("A", settle=BIG_SETTLE)          # confirm species -> builds the mon, opens the SUMMARY
    p = s.shot("02_summary_fixed", "#218 FIXED: SUMMARY, POKEMON INFO card -- Spec. and Name "
                                "both render \"NIDORAN\" + the female sign (glyph 129 of the "
                                "proportional font, ui_ptext_fit's pnext() bound), no garbage cell "
                                "anywhere on the card; BEFORE this fix the Spec. row showed "
                                "\"NIDORAN\" plus an out-of-bounds glyph instead",
           claim=["NIDORAN"])
    if not gb_claims.find_sign(p, "NIDORAN", 129, proportional=True):
        raise RuntimeError("b218_02: the summary shows no \"NIDORAN\" + female sign (proportional font)")

    # DISCRIMINATING pin (a claim that also passes on the unfixed build is not a pin):
    # ui_ptext_fit draws with ui_font; the OLD ui_text path drew with tonc's sys8. A
    # sys8 "NIDORAN" anywhere on this card means the fix is NOT in this build.
    if gb_claims.find(p, "NIDORAN", proportional=False):
        raise RuntimeError("b218_02: the Spec. row is still drawn by the FIXED sys8 font "
                           "(ui_text) -- BACKLOG #218's fix is not in this build")

    s.tap("B", settle=BIG_SETTLE)          # leave the summary without keeping the created mon
    s.shot("03_discard_confirm", "#218: leaving the summary without pressing START -- the "
                                  "usual discard confirm, so the box stays untouched")
    return s


def run_b107_contest_picker(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #107: the Contests donor picker on pdna_pick.c's shared pick_rows()
    engine -- source list, a box's mon list with the icon column, a live search
    (osk_search, typed through the real OSK grid) and a sort toggle (START).

    Nav: box screen -> START -> DOWN x15 (Contests, same PDNA_NAV_ITEMS order
    run_contests() uses) -> A (museum, sel=0 Cool) -> A (donor picker, source
    list) -> DOWN (Party(0) -> Box 1(1)) -> A (mon list, box 1).

    The search types a single lowercase 'a' through the real on-screen keyboard
    (source/osk.c's KB grid: row 0 col 0 is '1', so DOWN x2 lands on row 2 ("asdfghjkl"),
    col 0 = 'a') -- ci_contains() is case-insensitive (pdna_pick.c's up1()), so this
    matches any species/nickname containing an "a", virtually guaranteed in a full
    box; the point is proving the search widget is wired to pick_rows, not exercising
    every match (that is tests/host_*'s job). Exits via B all the way out (no A on a
    donor, no museum write -- this script only proves the picker's OWN chrome, unlike
    run_contests() above which also exercises the write path)."""
    s = Session(core_mod, image_mod, rom, out_dir, "b107_")
    print("== BACKLOG #107: donor picker gets pick_rows' chrome ==")

    s.tap("START", settle=BIG_SETTLE)      # box screen -> nav menu
    s.press_n("DOWN", 15)                  # Party(0) .. Fly(14) -> Contests(15)
    s.tap("A", settle=BIG_SETTLE)          # -> pdna_contest, museum page, sel=0 (Cool)
    s.tap("A", settle=BIG_SETTLE)          # A on Cool -> donor picker, source list (pick_rows, PR_ROWH9)
    s.shot("01_source", "#107: donor picker, source list -- Party then the 14 PC boxes, "
                         "now on pick_rows' plain FILT geometry (source_row)")

    s.tap("DOWN", settle=BIG_SETTLE)       # Party(sel=0) -> Box 1(sel=1)
    s.tap("A", settle=BIG_SETTLE)          # A on Box 1 -> mon list (pick_rows, PR_ROWH26 if real art)
    s.shot("02_box_icons", "#107: donor picker, mon list -- Box 1's occupied slots, "
                            "species + level, 24x24 icon column (mon_row, "
                            "mon_icon_for_form_frame) when real art is linked")

    s.tap("SEL", settle=BIG_SETTLE)     # -> osk_search("SEARCH", ...)
    s.press_n("DOWN", 2)                   # row 0 ('1234567890') -> row 2 ('asdfghjkl'), col 0
    s.tap("A", settle=SETTLE)              # insert 'a' (osk_core: KEY_A inserts KB[cr][cc])
    s.tap("START", settle=BIG_SETTLE)      # confirm -> osk_search returns "a"; the list re-filters
    s.shot("03_search", "#107: donor picker, mon list filtered by the live OSK search "
                         "(typed 'a' -- ci_contains is case-insensitive, matches any "
                         "species/nickname containing an A)")

    s.tap("START", settle=BIG_SETTLE)      # pick_rows: START -> sort toggle (No. -> A-Z)
    s.shot("04_sort", "#107: the same filtered list, START-sorted A-Z by species name "
                       "(mon_key doubles as pick_rows' search key and sort key)")

    s.tap("B", settle=BIG_SETTLE)          # mon list -> source list (no pick made)
    s.tap("B", settle=BIG_SETTLE)          # source list -> museum page (no pick made)
    s.tap("B", settle=BIG_SETTLE)          # leave Contests -> box screen (no write at all)
    return s


def run_b107_contest_picker_artless(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #107, the artless half: the SAME box mon list with no icon capability
    linked (mon_icon_for(1) == 0) -- mon_row's plain-FILT fallback (PR_ROWH9, no icon
    slot), not a placeholder graphic. Run against an ARTLESS-flavoured fused build."""
    s = Session(core_mod, image_mod, rom, out_dir, "b107a_")
    print("== BACKLOG #107 (artless): donor picker mon list, no icon column ==")

    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", 15)
    s.tap("A", settle=BIG_SETTLE)
    s.tap("A", settle=BIG_SETTLE)          # museum -> donor picker source list
    s.tap("DOWN", settle=BIG_SETTLE)       # Party -> Box 1
    s.tap("A", settle=BIG_SETTLE)          # -> mon list, artless fallback (PR_ROWH9)
    s.shot("05_artless_fallback", "#107: the artless build's donor picker mon list -- "
                                   "mon_icon_for(1) == 0, so mon_row falls back to the "
                                   "same plain FILT row source_row uses, no icon slot "
                                   "(pick_species' own `lst` idiom, not a placeholder)")

    s.tap("B", settle=BIG_SETTLE)
    s.tap("B", settle=BIG_SETTLE)
    s.tap("B", settle=BIG_SETTLE)
    return s


def run_b225_party_mail(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """BACKLOG #225: a real box(80)->party(100) move, through the app's OWN carry/
    drop UI (not a host tool), on Guy's real Emerald.sav, ending in a REAL verified
    flash write -- then the party overlay + the moved mon's own SUMMARY, to show it
    landed. This exercises the exact fixed choke point (gen3_edit.c's
    em_set_party_flag(e, true), reached here via pdna_main.c's party_place_held's
    SWAP branch, since box 0 slot 0 (species 81, Magnemite) and the party this save
    carries are both real and the party happens to already be full 6/6 -- SWAP is
    the reachable path, and it calls the SAME box_to_party() ADD does).

    Nav (verified against this exact build+save by direct exploration, not guessed):
    box screen, cell 0 (Magnemite) -> SELECT (cursor mode cycles NORMAL -> MOVE) ->
    A (picks it up, carrying) -> UP (off the grid top -> top tabs, lands on PARTY,
    still carrying) -> A (opens party_strip_overlay in PLACE mode) -> A (swaps the
    carried mon onto the panel's seeded slot, index 1) -> UP, UP (grid -> title ->
    top tabs) -> RIGHT (PARTY -> SAVE) -> A (save confirm dialog) -> A (yes -- a
    REAL flashsave.c toggle-bit-polling write, ~3000+ mGBA frames, not landed by
    BIG_SETTLE) -> A (dismiss "SAVED / Flash written + verified") -> UP, UP (top
    tabs again) -> A (party overlay, now BROWSE mode -- the seeded slot (index 1)
    is the mon just moved in) -> A (its action menu) -> A (VIEW/EDIT -> SUMMARY).

    PokeDNA's own SUMMARY card (pdna_main.c) has no mail-icon slot at all (mail is
    a Day-Care-boarder concept in this tool's UI, a different 56-byte struct,
    unrelated to the party record's own 0x55 byte) -- so there is nothing on
    screen to mechanically claim= against for "no phantom MAIL entry". The
    byte-level pin is the readback: tests/host_clip_test.c (mutation-tested) and
    tools/gb_retail_gate.py's run_partymail_case (also mutation-tested against
    this same real corpus record, through tools/extract_gen3_record.c --party) --
    and, one level further, a direct dump of THIS session's own emulated flash
    after the save above (Session doesn't expose that hook -- verified separately,
    by hand, driving mgba.core directly the same way gb_roundtrip.py does for GB:
    slot 1 read back species=81 level=24 mail(0x55)=0xFF post-save on the fixed
    build, mail(0x55)=0x00 on a scratch mutant with the fix line dropped -- the
    real end-to-end mutation test, not just a host-level one)."""
    s = Session(core_mod, image_mod, rom, out_dir, "b225_")
    print("== BACKLOG #225: party mail byte (MAIL_NONE) on a real box->party move ==")

    s.tap("SEL", settle=BIG_SETTLE)        # cursor mode NORMAL -> MOVE
    s.tap("A", settle=BIG_SETTLE)          # pick up cell 0 (Magnemite, species 81) -> carrying
    s.tap("UP", settle=BIG_SETTLE)         # off the grid top -> top tabs, PARTY (still carrying)
    s.tap("A", settle=BIG_SETTLE)          # PARTY tab -> party_strip_overlay, PLACE mode
    s.shot("01_place_overlay", "#225: carrying Magnemite (box 0 slot 0) into the party "
                                "overlay's PLACE mode -- party is already 6/6, so this is "
                                "the SWAP path (party_place_held), which calls the SAME "
                                "box_to_party()/em_set_party_flag(e, true) the ADD path does")

    s.tap("A", settle=BIG_SETTLE)          # swap onto the panel's seeded slot (index 1)
    s.tap("UP", settle=BIG_SETTLE)         # grid -> title row
    s.tap("UP", settle=BIG_SETTLE)         # title -> top tabs (PARTY)
    s.tap("RIGHT", settle=BIG_SETTLE)      # PARTY -> SAVE
    s.tap("A", settle=BIG_SETTLE)          # SAVE -> "Save changes? Save the moved Pokemon?"
    s.tap("A", settle=180)                 # yes -> "Saving - do not power off / Writing flash save..."
    s.run(3000)                            # flashsave.c's real toggle-bit polling write --
                                            # empirically nowhere near done at 180 frames (the
                                            # Contests museum write took ~150-250 for ONE
                                            # sector; this is party+PC, several more)
    s.shot("02_saved", "#225: \"SAVED / Flash written + verified\" -- the swap above is a "
                        "REAL verified flash write, not a RAM-only edit", claim=["SAVED"])

    s.tap("A", settle=BIG_SETTLE)          # dismiss "Press A" -> back to the box grid
    s.tap("UP", settle=BIG_SETTLE)         # grid -> title row
    s.tap("UP", settle=BIG_SETTLE)         # title -> top tabs (PARTY)
    s.tap("A", settle=BIG_SETTLE)          # PARTY -> party_strip_overlay, BROWSE mode this time
    s.tap("A", settle=BIG_SETTLE)          # A on the seeded slot (index 1 -- Magnemite, just moved) -> action menu
    s.tap("A", settle=BIG_SETTLE)          # VIEW/EDIT -> SUMMARY, card 0 (INFO)
    s.shot("03_summary_after_save", "#225: the moved mon's own SUMMARY, POKEMON INFO card, "
                                     "AFTER the real flash write above -- Magnemite, Lv24, "
                                     "confirming it really landed in the party. PokeDNA's "
                                     "own summary draws no mail-icon slot at all (mail here "
                                     "is a separate Day-Care-boarder concept) -- the "
                                     "mechanical pin on the 0x55 byte itself is the host "
                                     "case + the retail-gate case, not a claim on this frame",
           claim=["MAGNEMITE"])

    s.tap("B", settle=BIG_SETTLE)          # leave the summary (no edits made)
    return s


def run_y17_dex_detail_g3(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """#203 (lane y17-203): the Gen-3 Pokedex DETAIL view. Vehicle: delta-artless fused with Emerald.sav (fuse_sav.py) AND
    Emerald.gba (fuse_rom.py) so pdna_origin_art_front_by_species() streams the portrait from the user's ROM. Nav: Pokedex is
    NAV index 6 (column 0). The artless default view is the LIST; L -> grid."""
    s = Session(core_mod, image_mod, rom, out_dir, "y17_g3_")
    print("== #203 (y17-203): Gen-3 Pokedex detail view ==")
    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", 6)
    s.tap("A", settle=BIG_SETTLE)                      # -> pdna_dex_screen (Gen 3)
    s.run(200)
    s.press_n("DOWN", 24, settle=SETTLE)               # artless+ROM opens on the GRID (7 cols): 24 rows down wraps to sel 161 (No. 162)
    s.press_n("UP", 1, settle=SETTLE)                  # one row up -> No. 155 (caught in Guy's Emerald.sav)
    s.run(120)
    list0 = s.shot("00_grid", "y17 g3: the Gen-3 dex GRID, cursor on No. 155", claim=["No.155"], allow_same=True)
    s.tap("A", settle=BIG_SETTLE); s.run(300)
    d = s.shot("01_detail", "y17 g3: A opens the DETAIL view for No. 155 -- portrait streamed from the ROM, name, No., CAUGHT",
               claim=["No. 155", "CAUGHT", "POKEDEX"], allow_same=False)
    from PIL import Image
    im = Image.open(d).convert("RGB")
    px = 0
    for y in range(14, 78):                             # backdrop = the row's own colour at the panel's left edge
        bg = im.getpixel((13, y))
        for x in range(12, 80):
            c = im.getpixel((x, y))
            if max(abs(c[0] - bg[0]), abs(c[1] - bg[1]), abs(c[2] - bg[2])) > 12:
                px += 1
    print(f"  [Y17 G3 PORTRAIT] {px} non-backdrop px in the portrait panel")
    if px < 500:
        print("[Y17 G3 PORTRAIT FAILED] empty portrait panel", file=sys.stderr); sys.exit(1)
    s.tap("R", settle=BIG_SETTLE); s.run(300)
    s.shot("02_detail_R", "y17 g3: R -> the NEXT entry, No. 156", claim=["No. 156"], claim_absent=["No. 155"], allow_same=False)
    s.tap("L", settle=BIG_SETTLE); s.run(300)
    s.shot("03_detail_L", "y17 g3: L -> back to No. 155", claim=["No. 155"], claim_absent=["No. 156"], allow_same=False)
    s.tap("B", settle=BIG_SETTLE); s.run(60)
    back = s.shot("04_back", "y17 g3: B -> the grid, cursor still on No. 155", claim=["No.155"], allow_same=True)
    # The caught cells BOB (ANIM_DEX), so a whole-frame diff would flag the animation; the landing claim is: header band,
    # footer band and the selection-frame pixels (UI_SELTEXT yellow) are identical -- same page, same cursor cell.
    ia, ib = Image.open(list0).convert("RGB"), Image.open(back).convert("RGB")
    def sel_px(im):
        return {(x, y) for y in range(23, 147) for x in range(240) if im.getpixel((x, y)) == (255, 255, 148)}
    band = lambda im: [im.getpixel((x, y)) for y in list(range(0, 23)) + list(range(147, 160)) for x in range(240)]
    sa, sb = sel_px(ia), sel_px(ib)
    print(f"  [Y17 G3 LANDING] selection-frame px {len(sa)} vs {len(sb)}, equal={sa == sb}; header+footer equal={band(ia) == band(ib)}")
    if not sa or sa != sb or band(ia) != band(ib):
        print("[Y17 G3 LANDING FAILED]", file=sys.stderr); sys.exit(1)
    return s


NAV_HEADER = ROOT / "source" / "pdna_layout.h"
ELF_NAME = "pokedna-delta-artless.elf"
SYM_RE = re.compile(r"^(?P<name>[A-Za-z_]\w*)=(?P<value>0x[0-9A-Fa-f]+|\d+)(?:@(?P<off>\d+),(?P<size>[1-4]))?$")


def nav_index(label: str) -> int:
    """Row index of the nav-menu entry `label`, parsed from PDNA_NAV_ITEMS in source/pdna_layout.h (the X-macro the menu
    itself is built from), so a reordered menu cannot silently point a chain at the wrong row. Exits if absent."""
    text = NAV_HEADER.read_text(encoding="utf-8")
    block = text.split("#define PDNA_NAV_ITEMS(X)", 1)[1].split("#define PDNA_NAV_COUNT_ONE", 1)[0]
    labels = re.findall(r'X\(\s*NV_\w+\s*,\s*"([^"]*)"\s*\)', block)
    if label not in labels:
        sys.exit(f"nav item {label!r} not in PDNA_NAV_ITEMS ({labels})")
    return labels.index(label)


def _tool(name: str) -> str:
    """Path of the devkitARM binutils tool `name` (PATH first, then /opt/devkitpro)."""
    return shutil.which(name) or f"/opt/devkitpro/devkitARM/bin/{name}"


def _check_elf_built_image(elf: Path, image: Path) -> None:
    """Exit 1 unless the ELF's .text bytes equal the image's bytes at the same ROM offset, i.e. this ELF built this
    image. A stale or foreign ELF would otherwise give a wrong symbol address and a vacuous pass."""
    hdr = subprocess.run([_tool("arm-none-eabi-objdump"), "-h", str(elf)], capture_output=True, text=True,
                         check=True).stdout
    vma = None
    for line in hdr.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[1] == ".text":
            vma = int(parts[3], 16)
    if vma is None or vma < 0x08000000:
        sys.exit(f"[EXPECT-SYM FAILED] {elf} has no ROM .text section")
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td) / "text.bin"
        subprocess.run([_tool("arm-none-eabi-objcopy"), "-O", "binary", "-j", ".text", str(elf), str(tmp)],
                       check=True)
        text = tmp.read_bytes()
    start = vma - 0x08000000
    with open(image, "rb") as fh:
        fh.seek(start)
        img = fh.read(len(text))
    if not text or img != text:
        sys.exit(f"[EXPECT-SYM FAILED] {elf} did not build {image} (.text differs); rebuild or set G3_ELF")


def sym_addr(image: Path, name: str) -> tuple:
    """(address, size in bytes) of the static `name` in pokedna-delta-artless.elf. Search order: env G3_ELF, the ELF
    beside `image` (its build dir), then the repo root. Exits (code 1) when the ELF is missing, did not build `image`
    (.text byte-compare), or lacks the symbol."""
    candidates = [Path(os.environ["G3_ELF"])] if os.environ.get("G3_ELF") else \
        [Path(image).resolve().parent / ELF_NAME, ROOT / ELF_NAME]
    elf = next((c for c in candidates if c.is_file()), None)
    if elf is None:
        sys.exit(f"[EXPECT-SYM FAILED] no ELF found (tried {[str(c) for c in candidates]}); build `make delta-artless` "
                 f"or set G3_ELF")
    _check_elf_built_image(elf, Path(image))
    out = subprocess.run([_tool("arm-none-eabi-nm"), "-S", str(elf)], capture_output=True, text=True,
                         check=True).stdout
    hits = [(int(p[0], 16), int(p[1], 16)) for p in (line.split() for line in out.splitlines())
            if len(p) == 4 and p[3] == name]
    if len(hits) > 1:
        sys.exit(f"[EXPECT-SYM FAILED] {name} is ambiguous ({len(hits)} symbols in {elf}); expect a unique global")
    if hits:
        return hits[0]
    sys.exit(f"[EXPECT-SYM FAILED] {name} not found (or has no size) in {elf}")


def expect_sym(s: "Session", image: Path, name: str, value: int, off: int = 0, size: int = 4) -> None:
    """Read `size` (1-4) little-endian bytes at &name+off from the LIVE core and exit 1 on a mismatch with `value`, or
    when off+size runs past the symbol's size. Prints `[EXPECT-SYM ok]` on a match so the evidence trail shows it ran."""
    if not 1 <= size <= 4:
        sys.exit(f"[EXPECT-SYM FAILED] {name}: size {size} not in 1..4")
    base, symsize = sym_addr(image, name)
    if off < 0 or off + size > symsize:
        sys.exit(f"[EXPECT-SYM FAILED] {name}@{off},{size} runs past the {symsize}-byte symbol")
    addr = base + off
    got = 0
    for i in range(size):
        got |= (s.core.memory.u8[addr + i] & 0xFF) << (8 * i)
    if got != value:
        print(f"[EXPECT-SYM FAILED] {name}@{off} {size} B: got {got} want {value}", file=sys.stderr)
        sys.exit(1)
    print(f"  [EXPECT-SYM ok] {name}@{off} {size} B == {value}")


def parse_expect(spec: str) -> tuple:
    """`NAME=VALUE[@OFF,SIZE]` -> (name, value, off, size); argparse-style exit on a malformed spec."""
    m = SYM_RE.match(spec)
    if not m:
        sys.exit(f"--expect-sym {spec!r}: want NAME=VALUE[@OFF,SIZE]")
    return (m["name"], int(m["value"], 0), int(m["off"] or 0), int(m["size"] or 4))


def run_map_open(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P450-S1: box screen -> START -> Map -> A (info page) -> A (view map) -> B -> info page again, with a shot at each
    stop and a g_box_swap_held==0 check while the map is up. Needs a fused Gen-3 image carrying the ROM (fuse_rom.py)."""
    s = Session(core_mod, image_mod, rom, out_dir, "maplist_")
    print("== P450-S1: map-open ==")
    # B535: Emerald.sav + the fused ROM boots to the ITEMS WAITING notice (BFIX-A F2); a START tap only dismissed it, so the
    # chain never opened the nav menu and read the BOX screen's own borrow (the old "swap_held@0 got 1 want 0"). Dismiss
    # it first, as the g3-glove recipes do (boot, run 300, A, run 200).
    s.run(300)
    s.tap("A", settle=BIG_SETTLE)
    s.run(200)
    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE)                      # -> the map info page (pdna_map.c "A view map")
    s.run(200)
    s.shot("01_info", "map-open: the Map info page (A view map / B back footer)", allow_same=True)
    s.tap("A", settle=BIG_SETTLE)                      # -> map_view
    s.run(300)
    s.shot("02_map", "map-open: the map view")
    expect_sym(s, rom, "g_box_swap_held", 1, size=1)   # P450-S5a: the map holds the lists' g_entries borrow while up
    s.tap("B", settle=BIG_SETTLE)                      # -> back to the info page
    s.run(200)
    s.shot("03_info_again", "map-open: back on the Map info page after B", allow_same=True)
    expect_sym(s, rom, "g_box_swap_held", 0, size=1)   # ... and gives it back on leaving
    return s


# ---- P451 lane A: fused-image chains (fuse_rom.py image + fuse_sav.py save; pass --image <fused>.gba) ----------------
def _fz_prefix(rom: Path) -> str:
    return "fuse_" + re.sub(r"[^A-Za-z0-9]+", "", rom.stem) + "_"


def run_fuse_boxes(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """Boot -> box grid (art from the fused game), Settings (the Game ROM row reads `fused <Game>`), then the map."""
    pre = _fz_prefix(rom)
    s = Session(core_mod, image_mod, rom, out_dir, pre)
    print(f"== P451 fuse-boxes: {rom.name} ==")
    s.run(600)                                          # let the icon streamer fill the first box
    s.shot("01_boxes", "fused: the box grid (sprites streamed from the fused game)", allow_same=True)
    s.tap("START", settle=BIG_SETTLE)
    s.tap("RIGHT")
    s.press_n("DOWN", 9)
    s.tap("A", settle=BIG_SETTLE)                       # nav -> Settings
    s.shot("02_settings", "fused: Settings list, the Game ROM row says `fused <Game>`", claim="fused")
    return s


def run_fuse_map(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """Box grid -> START -> Map -> A (info) -> A (view map): the tiles come out of the fused game."""
    s = Session(core_mod, image_mod, rom, out_dir, _fz_prefix(rom))
    print(f"== P451 fuse-map: {rom.name} ==")
    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE)
    s.run(200)
    s.tap("A", settle=BIG_SETTLE)
    s.run(400)
    s.shot("03_map", "fused: the map view (tiles read out of the fused game)")
    return s


def run_fuse_notice(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """A fused image with a damaged trailer: the once-per-boot notice, then the box grid without the fused game."""
    s = Session(core_mod, image_mod, rom, out_dir, _fz_prefix(rom))
    print(f"== P451 fuse-notice: {rom.name} ==")
    s.shot("01_notice", "fuse-notice: FUSED GAME DATA / Failed its check (trailer damaged), no SD in the emulator",
           allow_same=True, claim="FUSED GAME DATA")
    s.tap("A", settle=BIG_SETTLE)
    s.run(300)
    s.shot("02_after", "fuse-notice: after A, the notice is gone and the app runs without the fused game")
    return s


def run_fuse_wrong(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """Fused game differs from the save's game and there is no SD path: Map says WRONG GAME."""
    s = Session(core_mod, image_mod, rom, out_dir, _fz_prefix(rom))
    print(f"== P451 fuse-wrong: {rom.name} ==")
    s.run(300)
    s.shot("01_boxes", "fuse-wrong: box grid of the save (a different game than the fused one)", allow_same=True)
    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE)                       # no info page here: the refusal opens straight away
    s.run(100)
    s.shot("02_wrong", "fuse-wrong: the map refuses with WRONG GAME / Re-fuse with this game.", claim="WRONG GAME")
    return s


class _HeldSession(Session):
    """Session whose boot (and its first 180 frames) is run with `hold` keys down: R+SELECT = the image verifier."""
    hold = 0

    def run(self, n: int) -> None:
        if _HeldSession.hold:
            self.core.set_keys(raw=_HeldSession.hold)
        super().run(n)


def run_fuse_check(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """Boot holding R+SELECT -> the image check screen; A runs the full fused-game check; the result row is shot."""
    print(f"== P451 fuse-check: {rom.name} ==")
    _HeldSession.hold = 0x4 | 0x100                     # SELECT | R
    s = _HeldSession(core_mod, image_mod, rom, out_dir, _fz_prefix(rom))
    _HeldSession.hold = 0
    s.core.set_keys(raw=0)
    s.run(1500)                                         # the base scan runs first
    s.shot("01_screen", "fuse-check: the image check done, hint row offers A for the fused game", allow_same=True)
    s.tap("A", settle=0)
    s.run(300)
    s.shot("02_running", "fuse-check: A pressed, progress while the 16 MiB game is hashed", allow_same=True)
    s.run(60 * 150)
    s.shot("03_result", "fuse-check: the verdict row after the full fused-game CRC", allow_same=True)
    return s


# ---- P451 lane B: the on-cart fuse writer (Settings > Game ROM > Make fast copy), on the virtual SD ----------------
def _fw_raw_key(s: "Session", name: str, frames: int = 3) -> None:
    """A key press WITHOUT tap()'s I/O quiesce (the writer streams for tens of thousands of frames)."""
    from gb_shots import KEY
    s.core.set_keys(raw=KEY[name])
    s.run(frames)
    s.core.set_keys(raw=0)
    s.run(2)


def _fw_has(s: "Session", text: str) -> bool:
    return not gb_claims.check(s.screen.to_pil().convert("RGB"), claim=text)


def _fw_to_screen(s: "Session") -> None:
    print("  trace: START, RIGHT, DOWN x9, A (Settings), DOWN x3 (Game ROM), A")
    s.tap("START", settle=BIG_SETTLE)
    s.tap("RIGHT")
    s.press_n("DOWN", 9)
    s.tap("A", settle=BIG_SETTLE)
    s.press_n("DOWN", 3)
    s.tap("A", settle=BIG_SETTLE)


def _fw_pick_both(s: "Session", tag: str) -> None:
    s.run(60)
    s.shot(f"{tag}01_intro", "fuse-write: the entry message (pick the PokeDNA .gba, then your own ROM)",
           claim=["Pick the PokeDNA .gba to fuse onto,", "then your own game ROM."], allow_same=True)
    print("  trace: A (intro -> base picker)")
    s.tap("A", settle=BIG_SETTLE)
    s.run(60)
    s.shot(f"{tag}02_base_picker", "fuse-write: the base picker lists the root of the virtual card",
           claim="Pick PokeDNA .gba:", allow_same=True)
    print("  trace: DOWN x2 (-> PokeDNA-artless.gba), A")
    s.press_n("DOWN", 2)
    s.tap("A", settle=BIG_SETTLE)
    s.run(60)
    s.shot(f"{tag}03_game_picker", "fuse-write: the second picker (your own game ROM)",
           claim="Pick .gba:", allow_same=True)
    print("  trace: DOWN x1 (-> Emerald.gba), A")
    s.press_n("DOWN", 1)
    s.tap("A", settle=BIG_SETTLE)
    s.run(300)


def _fw_notice_shot(s: "Session", tag: str) -> None:
    s.shot(f"{tag}04_notice", "fuse-write: the ONLY-own-ROM notice, the name and the size, BEFORE anything is written",
           claim=["Use only a ROM you dumped from", "your own cartridge. This file", "contains it. Do not share it.",
                  "PokeDNA-BPEE-r0-", "A  make it", "B  cancel"], allow_same=True)


def run_fuse_write(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P451 lane B (docs/FUSE-DESIGN.md S5). `rom` = delta-artless fused with a save; G3_VSD = a FRESH 64 MB mkimg image
    holding /PokeDNA-artless.gba and /Emerald.gba. Drives the whole writer, then the 'Already made' re-run."""
    vimg = os.environ.get("G3_VSD")
    if not vimg:
        sys.exit("fuse-write: set G3_VSD to a mkimg image with /PokeDNA-artless.gba and /Emerald.gba patched in")
    print("== P451 B fuse-write ==")
    s = Session(core_mod, image_mod, rom, out_dir, "fw_", vsd_img=Path(vimg))
    s.run(900)
    _fw_to_screen(s)
    _fw_pick_both(s, "")
    _fw_notice_shot(s, "")
    print("  trace: A (make it), then frames only (no taps) until the Done screen")
    _fw_raw_key(s, "A")
    seen = {}
    frames = 0
    while frames < 400000:
        s.run(600)
        frames += 600
        for n in (1, 2, 3):
            if n not in seen and _fw_has(s, f"pass {n} of 3"):
                seen[n] = frames
                s.run(900)
                foot = "B  cancel" if n < 3 else "final check: please wait"   # pass 3 is past the swap: no cancel (review F3)
                s.shot(f"05_pass{n}", f"fuse-write: progress, pass {n} of 3 (bar, KB, KB/s, elapsed, footer: {foot})",
                       claim=[f"pass {n} of 3", foot], allow_same=True)
        if _fw_has(s, "FAST COPY DONE"):
            break
    print(f"  trace: passes first seen at frames {seen}, done after {frames} frames")
    if sorted(seen) != [1, 2, 3]:
        sys.exit(f"[FUSE-WRITE FAILED] saw passes {sorted(seen)}, want 1,2,3")
    s.shot("06_done", "fuse-write: FAST COPY DONE, the name, written + verified, the notice again, A reboot / B back",
           claim=["FAST COPY DONE", "PokeDNA-BPEE-r0-", "written + verified", "Use only a ROM you dumped from",
                  "contains it. Do not share it.", "A  reboot now", "B  back"], allow_same=True)
    print("  trace: B (back) then the same flow again for 'Already made'")
    s.tap("B", settle=BIG_SETTLE)
    s.shot("07_back", "fuse-write: B on the Done screen returns to the Settings list (Game ROM row selected)", allow_same=True)
    print("  trace: A (Game ROM row again)")
    s.tap("A", settle=BIG_SETTLE)
    _fw_pick_both(s, "r_")
    _fw_notice_shot(s, "r_")
    _fw_raw_key(s, "A")
    frames = 0
    while frames < 400000 and not _fw_has(s, "ALREADY MADE"):
        s.run(600)
        frames += 600
    print(f"  trace: ALREADY MADE after {frames} frames")
    s.shot("08_already", "fuse-write: ALREADY MADE, verified byte for byte (nothing rewritten)",
           claim=["ALREADY MADE", "PokeDNA-BPEE-r0-", "verified byte for byte"], allow_same=True)
    s.vsd_flush()                                       # the card image on disk now holds /PokeDNA/fused/<name>
    return s


def run_fuse_write_differs(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P451 lane B: the output name already exists but one byte differs. G3_VSD = the fuse-write image with a
    corrupted /PokeDNA/fused/<name> patched in. Verify-only finds the difference, offers Replace / Delete / Cancel;
    Replace rewrites it and the Done screen reads FAST COPY DONE."""
    vimg = os.environ.get("G3_VSD")
    if not vimg:
        sys.exit("fuse-write-differs: set G3_VSD to the image with the corrupted output file patched in")
    print("== P451 B fuse-write-differs ==")
    s = Session(core_mod, image_mod, rom, out_dir, "fwd_", vsd_img=Path(vimg))
    s.run(900)
    _fw_to_screen(s)
    _fw_pick_both(s, "")
    _fw_notice_shot(s, "")
    print("  trace: A (make it) -> verify-only finds the difference")
    _fw_raw_key(s, "A")
    frames = 0
    while frames < 400000 and not _fw_has(s, "A file with this name exists"):
        s.run(600)
        frames += 600
    print(f"  trace: differs menu after {frames} frames")
    s.shot("05_differs", "fuse-write-differs: the file exists but differs -> Replace it / Delete it (file browser) / Cancel",
           claim=["A file with this name exists", "but it is not what we would write.", "Replace it",
                  "Delete it (file browser)", "Cancel"], allow_same=True)
    print("  trace: A (Replace it) -> rewrite")
    _fw_raw_key(s, "A")
    frames = 0
    while frames < 400000 and not _fw_has(s, "FAST COPY DONE"):
        s.run(600)
        frames += 600
    print(f"  trace: FAST COPY DONE after {frames} frames")
    s.shot("06_done", "fuse-write-differs: after Replace, FAST COPY DONE (written + verified)",
           claim=["FAST COPY DONE", "written + verified"], allow_same=True)
    s.vsd_flush()
    return s


def panel_to_full(s: "Session") -> None:
    """P450-S5c: START on an empty tile now opens the see-through panel. The full-screen lists are its chooser's first line:
    SELECT (chooser), A on `View: panel` (flips to full screen), B (applies; the counts menu opens)."""
    s.tap("SEL", settle=BIG_SETTLE)
    s.tap("A", settle=SETTLE)
    s.tap("B", settle=BIG_SETTLE)
    s.run(30)


def run_maplists_menu(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P450-S5a: the map lists. Box screen -> START -> Map -> A (info) -> A (map) -> START on the start tile (first scan,
    progress line, menu) -> A (Items list) -> RIGHT (S5b: next list) -> DOWN x3 -> R (page) -> B (menu) -> B (map) -> START (reopen: rows reused, no rescan) -> B -> B (info). Checks g_entries' scan
    counter (offset 16, 2 B) and the borrow flag at every stop. Needs a fused Gen-3 image carrying the ROM."""
    s = Session(core_mod, image_mod, rom, out_dir, "maplists_")
    print("== P450-S5a: maplists-menu ==")
    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE)                      # -> the map info page
    s.run(200)
    s.shot("01_info", "maplists: the Map info page with the START lists footer", allow_same=True)
    s.tap("A", settle=BIG_SETTLE)                      # -> map_view
    s.run(300)
    s.shot("02_map", "maplists: the map view, HUD says START lists")
    expect_sym(s, rom, "g_box_swap_held", 1, size=1)
    expect_sym(s, rom, "g_entries", 0, off=16, size=2)     # nothing scanned yet
    s.tap("START", settle=2)                           # first open: the scan, with its progress line
    s.run(20)
    s.shot("03_progress", "maplists: the first open reads the ROM, progress line on screen", allow_same=True)
    s.run(1500)
    panel_to_full(s)                                   # P450-S5c: the first open lands in the panel; SELECT, A, B reaches the menu
    s.shot("04_menu", "maplists: the menu, four lists with counts and the People note")
    expect_sym(s, rom, "g_entries", 1, off=16, size=2)     # exactly one scan
    s.tap("A", settle=BIG_SETTLE)                      # Items
    s.shot("05_items", "maplists: the Items list, name and place on each row")
    s.tap("RIGHT", settle=BIG_SETTLE)                  # exit key: next list (S5b: LEFT/RIGHT step the lists)
    s.shot("06_hidden", "maplists: RIGHT moved to the Hidden items list (pick_rows_ex key_out)", claim=["HIDDEN ITEMS"])
    s.press_n("DOWN", 3, settle=SETTLE)
    s.shot("07_hidden_down", "maplists: cursor three rows down the Hidden items list")
    s.tap("R", settle=BIG_SETTLE)                      # R pages by 15 (A would jump, S5b)
    s.shot("08_hidden_paged", "maplists: R paged the Hidden items list by 15")
    s.tap("B", settle=BIG_SETTLE)                      # -> the menu
    s.shot("09_menu_back", "maplists: B back on the menu, cursor on Hidden items (the list last shown)")
    s.tap("B", settle=BIG_SETTLE)                      # -> the map
    s.run(200)
    s.shot("10_map_back", "maplists: B back on the map")
    expect_sym(s, rom, "g_box_swap_held", 1, size=1)
    s.tap("START", settle=BIG_SETTLE)                  # reopen: rows reused
    s.run(60)
    panel_to_full(s)
    s.shot("11_menu_reopen", "maplists: reopened at once (panel, then the menu via View: full screen), no scan this time")
    expect_sym(s, rom, "g_entries", 1, off=16, size=2)     # still one scan
    s.tap("B", settle=BIG_SETTLE)                      # menu -> map
    s.run(200)
    held_addr = sym_addr(rom, "g_box_swap_held")[0]
    for _ in range(3):                                 # map -> (a secret base first backs out to its door) -> info page
        s.tap("B", settle=BIG_SETTLE)
        s.run(200)
        if (s.core.memory.u8[held_addr] & 0xFF) == 0:
            break
    s.shot("12_info_again", "maplists: back on the Map info page, borrow returned", allow_same=True)
    expect_sym(s, rom, "g_box_swap_held", 0, size=1)
    ga = sym_addr(rom, "g_entries")[0]
    m = s.core.memory.u8
    m.raw_write(ga + 13, (m[ga + 13] & 0xFF) | 0x80)       # pad sentinel: only a reuse keeps it
    s.tap("A", settle=BIG_SETTLE); s.run(300)               # info page -> map (visit 2, generation +1)
    s.tap("START", settle=2); s.run(20)
    if (m[ga + 13] & 0x80) == 0: sys.exit("maplists: visit 2 rescanned (reuse broken)")
    s.shot("13_reopen_visit2", "maplists: second visit, the panel at once (rows reused)", allow_same=True)
    s.tap("B", settle=BIG_SETTLE); s.run(200)               # panel -> map
    for _ in range(3):                                      # map -> info page (same loop as step 12)
        s.tap("B", settle=BIG_SETTLE); s.run(200)
        if (m[held_addr] & 0xFF) == 0: break
    s.tap("B", settle=BIG_SETTLE); s.run(300)               # leave the Map screen: the box screen borrows g_entries
    m.raw_write(ga + 13, (m[ga + 13] & 0xFF) | 0x80)
    s.tap("START", settle=BIG_SETTLE); s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE); s.run(200); s.tap("A", settle=BIG_SETTLE); s.run(300)
    s.tap("START", settle=2); s.run(20)
    if m[ga + 13] & 0x80: sys.exit("maplists: stale rows reused after the box screen (generation check)")   # NIT-B: BEFORE the shot
    s.shot("14_rescan_after_box", "maplists: after the box screen the ROM is read again", allow_same=True)
    s.run(1500)
    expect_sym(s, rom, "g_entries", 1, off=16, size=2)
    return s


# ---- P450-S5b: the lists, filters, search and jump (maplists-ro) ----------------------------------------------------
# (group, num, cx, cy) = the expected jump target of each game's first search hit, read by a host driver (rom_object_event / rom_bg_event
# directly, NOT ml_row_xy) over the same ROM: Emerald and Ruby "rox" in Trainers -> LEADER ROXANNE (11.3, obj 0);
# FireRed "coins" in Hidden items -> COINS x10 (10.14, bg 0).
_RO_TARGET = {"Emerald": (11, 3, 5, 2), "Ruby": (11, 3, 5, 2), "FireRed": (10, 14, 2, 4)}   # (group, num, cx, cy)
_OSK_KB = ["1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM", " -.,'!?"]


def osk_type(s: "Session", text: str) -> None:
    """Types `text` (lowercase letters) into the open OSK from its (0,0) start by simulating the cursor exactly as
    osk.c moves it (vertical wrap over 8 rows, the column clamped to the row, horizontal wrap), then A on each key."""
    r = c = 0
    for ch in text:
        tr = next(i for i, row in enumerate(_OSK_KB) if ch in row)
        tc = _OSK_KB[tr].index(ch)
        up, down = (r - tr) % 8, (tr - r) % 8
        for _ in range(min(up, down)):
            s.tap("UP" if up <= down else "DOWN", settle=2)
            r = (r - 1) % 8 if up <= down else (r + 1) % 8
            c = min(c, len(_OSK_KB[r]) - 1)
        n = len(_OSK_KB[r])
        left, right = (c - tc) % n, (tc - c) % n
        for _ in range(min(left, right)):
            s.tap("LEFT" if left <= right else "RIGHT", settle=2)
        c = tc
        s.tap("A", settle=2)


def run_maplists_ro(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P450-S5b on a fused Gen-3 image (Emerald, Ruby or FireRed; the game is the image's file stem): LEFT/RIGHT list
    stepping, the SELECT chooser, an Items filter (picked up + Poke Balls), the name search, the People dialog line,
    the jump (START on a row) checked against s_mv group/num/cx/cy and carrying == 0, B back to the same tile, and the
    info page's START path."""
    game = rom.stem
    tg, tn, tx, ty = _RO_TARGET[game]
    s = Session(core_mod, image_mod, rom, out_dir, f"maplro_{game.lower()}_")
    print(f"== P450-S5b: maplists-ro ({game}) ==")
    OFF_CX, OFF_CY = 68, 72                             # pdna_layout.h PDNA_MV_OFF_CX / _CY (static-asserted in pdna_map.c)
    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE)                      # info page
    s.run(200)
    s.shot("01_info", "maplro: the Map info page", allow_same=True, claim=["START"])
    s.tap("START", settle=2); s.run(20)                # the info page's START path opens the menu (first scan)
    s.run(1500)
    panel_to_full(s)                                   # P450-S5c: the info page's START opens the panel first
    s.shot("02_menu_from_info", "maplro: START on the info page opened the panel; View: full screen reached the lists menu (map_view is entered behind it; B lands on the map)",
           claim=["Items", "People"])
    s.tap("B", settle=BIG_SETTLE)                      # B on the menu: the map view (the info page's START entered map_view)
    s.run(300)
    mem = s.core.memory.u8
    ca, cb = sym_addr(rom, "s_mv")[0] + OFF_CX, sym_addr(rom, "s_mv")[0] + OFF_CY
    def pos(): return (sum((mem[ca + i] & 0xFF) << (8 * i) for i in range(4)), sum((mem[cb + i] & 0xFF) << (8 * i) for i in range(4)))
    start = pos()
    s.tap("START", settle=BIG_SETTLE); s.run(60)       # the panel (rows reused)
    s.tap("B", settle=BIG_SETTLE); s.run(200)          # B on the panel -> the map, same tile
    if pos() != start: sys.exit(f"maplro: B back moved the player {start} -> {pos()}")
    expect_sym(s, rom, "s_mv", start[0], off=OFF_CX, size=4)
    s.tap("START", settle=BIG_SETTLE); s.run(60)
    panel_to_full(s)
    s.tap("A", settle=BIG_SETTLE)                      # Items
    s.shot("03_items", "maplro: Items list with the new footer and a state word per row",
           claim=["A on/off", "START go", "SEL filter", "<> list"])
    s.tap("RIGHT", settle=BIG_SETTLE)
    s.shot("04_right_hidden", "maplro: RIGHT stepped to Hidden items", claim=["HIDDEN ITEMS"])
    s.tap("LEFT", settle=BIG_SETTLE)                   # back to Items
    s.tap("SEL", settle=BIG_SETTLE)
    s.shot("05_chooser", "maplro: SELECT opened the chooser, the list line first", claim=["LIST AND FILTER", "List: Items", "Search a name"])
    s.tap("DOWN", settle=SETTLE); s.press_n("A", 2, settle=SETTLE)      # Show: all -> on the ground -> picked up
    s.tap("DOWN", settle=SETTLE); s.press_n("A", 2, settle=SETTLE)      # Type: all -> Items -> Poke Balls
    s.shot("06_chooser_balls", "maplro: Show: picked up, Type: Poke Balls", claim=["Show: picked up", "Type: Poke Balls"])
    s.tap("B", settle=BIG_SETTLE)
    s.shot("07_items_balls", "maplro: Items filtered to picked-up Poke Balls (title says filtered, rows say taken)",
           claim=["(filtered)", "taken"])
    s.tap("SEL", settle=BIG_SETTLE)                    # reset that filter, then go on to Trainers/Hidden
    s.tap("DOWN", settle=SETTLE); s.press_n("A", 1, settle=SETTLE); s.press_n("A", 1, settle=SETTLE)   # Show: picked up -> all -> on the ground (two presses, 2->0->1; Type stays Poke Balls, Items is not revisited)
    s.tap("B", settle=BIG_SETTLE)
    if game == "FireRed":
        s.tap("RIGHT", settle=BIG_SETTLE)              # Hidden items
        s.tap("SEL", settle=BIG_SETTLE)
        s.press_n("DOWN", 4, settle=SETTLE); s.tap("A", settle=BIG_SETTLE)
        osk_type(s, "coins"); s.tap("START", settle=BIG_SETTLE)
        s.shot("08_chooser_search", "maplro: Search a name: coins, Where: whole game", claim=["Search a name: coins", "whole game"])
        s.tap("B", settle=BIG_SETTLE)
        s.shot("09_search_hit", "maplro: Hidden items searched for coins: COINS x10 first", claim=["COINS x10", "(filtered)"])
    else:
        s.press_n("RIGHT", 2, settle=BIG_SETTLE)       # Trainers
        s.tap("SEL", settle=BIG_SETTLE)
        s.press_n("DOWN", 4, settle=SETTLE); s.tap("A", settle=BIG_SETTLE)
        osk_type(s, "rox"); s.tap("START", settle=BIG_SETTLE)
        s.shot("08_chooser_search", "maplro: Search a name: rox, Where: whole game", claim=["Search a name: rox", "whole game"])
        s.tap("B", settle=BIG_SETTLE)
        s.shot("09_search_hit", "maplro: Trainers searched for rox: LEADER ROXANNE", claim=["LEADER ROXANNE", "(filtered)"])
    s.tap("START", settle=BIG_SETTLE); s.run(300)      # the jump: START on the row; lists close, the map is rebuilt at the entry
    expect_sym(s, rom, "s_mv", 0, off=124, size=1)     # PDNA_MV_OFF_CARRYING: nothing grabbed (an A tap would have grabbed the character)
    expect_sym(s, rom, "s_mv", tg, off=9, size=1)      # PDNA_MV_OFF_GROUP
    expect_sym(s, rom, "s_mv", tn, off=10, size=1)     # PDNA_MV_OFF_NUM
    expect_sym(s, rom, "s_mv", tx, off=OFF_CX, size=4)
    expect_sym(s, rom, "s_mv", ty, off=OFF_CY, size=4)
    s.shot("10_after_jump", f"maplro: the map after the jump, centred near the entry ({tx},{ty})")
    s.tap("DOWN", settle=BIG_SETTLE); s.run(30)        # off the NPC tile (START there would talk to it)
    s.tap("START", settle=BIG_SETTLE); s.run(60)       # lists again: filters and searches are kept for the visit (F10), the menu cursor starts on Items
    panel_to_full(s)
    s.tap("A", settle=BIG_SETTLE); s.press_n("RIGHT", 3, settle=BIG_SETTLE)   # People
    s.shot("11_people", "maplro: the People list, a dialog line as the row name", claim=["PEOPLE"])
    s.tap("B", settle=BIG_SETTLE); s.tap("B", settle=BIG_SETTLE); s.run(200)
    return s


# ---- P450-S5c: the see-through panel over the map (maplists-panel) --------------------------------------------------
# (group, num, cx, cy) per panel row, read by tools/ml_panel_targets.c straight from each ROM's event tables (NOT ml_row_xy):
# "items1" = Items row 1 (same map as row 0), "rest" = where the map sits inside the rest after three DOWNs (row 3 on FireRed, which shares row 1's map), "items4" = Items row 4 (a different map), "hid0"/"hid_next" = Hidden items row 0
# and the row reached by the second open's DOWN presses (FireRed needs two: rows 0 and 1 share a map).
_PANEL_TARGET = {
    "Emerald": {"items1": (0, 0, 3, 28), "items4": (0, 5, 61, 36), "rest": (0, 0, 3, 28), "hid0": (0, 0, 11, 29), "hid_next": (0, 5, 36, 31), "downs": 1},
    "Ruby":    {"items1": (0, 0, 3, 28), "items4": (0, 5, 61, 36), "rest": (0, 0, 3, 28), "hid0": (0, 0, 11, 29), "hid_next": (0, 5, 36, 31), "downs": 1},
    "FireRed": {"items1": (1, 0, 40, 21), "items4": (1, 1, 2, 22), "rest": (1, 0, 49, 60), "hid0": (1, 0, 3, 22), "hid_next": (1, 2, 46, 2), "downs": 2},
}


def run_maplists_panel(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P450-S5c on a fused Gen-3 image: START on an empty tile opens the panel; DOWN follows a same-map row at once; three
    DOWNs cross to another map only after the 15-frame rest; RIGHT changes the list; SELECT shows the chooser with the View
    line; START closes and stays at the row (carrying 0); START reopens on the same list/row; B returns to the opening spot."""
    game = rom.stem
    tgt = _PANEL_TARGET[game]
    s = Session(core_mod, image_mod, rom, out_dir, f"maplpanel_{game.lower()}_")
    print(f"== P450-S5c: maplists-panel ({game}) ==")
    OFF_G, OFF_N, OFF_CX, OFF_CY, OFF_CARRY = 9, 10, 68, 72, 124
    def at(where: tuple) -> None:
        expect_sym(s, rom, "s_mv", where[0], off=OFF_G, size=1)
        expect_sym(s, rom, "s_mv", where[1], off=OFF_N, size=1)
        expect_sym(s, rom, "s_mv", where[2], off=OFF_CX, size=4)
        expect_sym(s, rom, "s_mv", where[3], off=OFF_CY, size=4)
        expect_sym(s, rom, "s_mv", 0, off=OFF_CARRY, size=1)          # nothing grabbed
    def here() -> tuple:
        mem, base = s.core.memory.u8, sym_addr(rom, "s_mv")[0]
        le = lambda o, n: sum((mem[base + o + i] & 0xFF) << (8 * i) for i in range(n))
        return (le(OFF_G, 1), le(OFF_N, 1), le(OFF_CX, 4), le(OFF_CY, 4))
    s.tap("START", settle=BIG_SETTLE)
    s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE); s.run(200)          # info page
    s.tap("A", settle=BIG_SETTLE); s.run(300)          # map_view
    s.shot("01_map", "maplpanel: the map view before the panel, HUD says START lists")
    expect_sym(s, rom, "s_mv", 0, off=OFF_CARRY, size=1)
    pre = here()
    print(f"  opening spot {pre}")
    s.tap("START", settle=2); s.run(20)                # an empty tile: the first scan goes through the full-screen progress path
    s.shot("02_progress", "maplpanel: the first open reads the ROM with the progress line (Mode 3), then the panel", allow_same=True)
    s.run(1500)
    s.run(90)                                          # row 0's map has loaded after its rest
    s.shot("03_panel", "maplpanel: the panel over the map: map name, ITEMS title, 14 rows, 3-line bar", claim=["ITEMS"])
    s.tap("DOWN", settle=2); s.run(40)
    at(tgt["items1"])                                  # row 1: same map as row 0, followed at once
    s.shot("04_down", "maplpanel: DOWN moved the cursor to Items row 1; the map followed its cell")
    s.press_n("DOWN", 3, settle=2); s.run(5)
    at(tgt["rest"])                                    # inside the rest: the other map has NOT loaded yet (FireRed rows 2-3 share row 1's map, so its cell already moved)
    s.shot("05_rest", "maplpanel: three DOWNs, inside the 15-frame rest: panel on row 4, map still on row 1's place")
    s.run(120)
    at(tgt["items4"])                                  # rested: the other map loaded at row 4's cell
    s.shot("06_crossed", "maplpanel: after the rest the map switched to row 4's map")
    s.tap("RIGHT", settle=BIG_SETTLE); s.run(120)
    at(tgt["hid0"])
    s.shot("07_hidden", "maplpanel: RIGHT stepped to Hidden items; the map follows its first row", claim=["HIDDEN"])
    s.tap("SEL", settle=BIG_SETTLE)
    s.shot("08_chooser", "maplpanel: SELECT opened the chooser in the panel, View: panel first", claim=["View: panel", "List:"])
    s.tap("B", settle=BIG_SETTLE); s.run(10)
    at(tgt["hid0"])
    s.shot("09_chooser_closed", "maplpanel: B closed the chooser, back on the panel", allow_same=True, claim=["HIDDEN"])
    s.tap("START", settle=BIG_SETTLE); s.run(60)       # closes and stays at the row
    at(tgt["hid0"])
    s.shot("10_closed", "maplpanel: START closed the panel; the map stays at the Hidden row's cell")
    # P450-S8: START on a hidden-item marker switches that item instead of opening the panel, and the Hidden list's first row
    # sits on one (Emerald 11,29; the closed map's cursor stays on it). One step off the marker first (UP: DOWN is solid there);
    # the reopened panel then follows its row back to the marker's cell, which is what at() checks.
    s.tap("UP", settle=BIG_SETTLE); s.run(30)
    spot = here()                                      # the tile the panel is reopened at (B returns here)
    if spot[2:] == tgt["hid0"][2:]: sys.exit("maplpanel: UP did not leave the hidden-item marker (START would switch the item)")
    s.tap("START", settle=BIG_SETTLE); s.run(60)       # reopens on the same list and row
    at(tgt["hid0"])
    s.shot("11_reopened", "maplpanel: START again: the panel is back on Hidden items, same row (title HIDDEN n/n, footer A on/off: the HUD of the plain map says neither)", claim=["HIDDEN", "A on/off"])
    s.press_n("DOWN", tgt["downs"], settle=2); s.run(120)
    at(tgt["hid_next"])
    s.shot("12_next_map", "maplpanel: DOWN to a row on another map; the map followed after the rest")
    s.tap("B", settle=BIG_SETTLE); s.run(200)          # back to where the panel was opened
    at(spot)
    s.shot("13_back", "maplpanel: B closed the panel and returned to the spot it was opened at")
    s.tap("START", settle=BIG_SETTLE); s.run(60)       # reopen, wander to another map, then View: full screen
    s.run(120)                                         # the list cursor kept its row (on another map): the map follows it after the rest
    at(tgt["hid_next"])
    panel_to_full(s)
    at(spot)                                           # choosing full screen went back to the opening spot first
    s.shot("14_full_menu", "maplpanel: View: full screen opened the counts menu; the map is back at the opening spot", claim=["Items", "People"])
    s.tap("B", settle=BIG_SETTLE); s.run(200)          # the menu's B: the map, same spot
    at(spot)
    s.shot("15_full_back", "maplpanel: B on the full-screen menu lands on the opening spot")
    return s


# ---- P450-S6: A switches a flag (maplists-sw) ---------------------------------------------------------------------------
# (list, k, flag byte offset in SaveBlock1, bit): every row index and byte comes from tools/ml_sw_targets.c run over the
# user's own Emerald.gba + Emerald.sav (rows in table order, no filter), NOT from the code under test. Emerald only.
_SW = {
    "ball":     (0, 0,   0x12F1, 7),    # Items 0  MAX REVIVE, taken (flag 0x40F set)
    "gated":    (2, 0,   0x1362, 0),    # Trainers 0  POKeMON TRAIN WALLY, gated by the story (0x790 set)
    "plain":    (2, 10,  0x1337, 6),    # Trainers 10 YOUNGSTER CALVIN, beaten (0x63E set)
    "shared":   (2, 21,  0x134C, 1),    # Trainers 21 TWINS AMY & LIV, beaten, +1 shares the flag (0x6E1)
    "story":    (2, 309, 0x1331, 2),    # Trainers 309 LEADER BRAWLY, beaten (0x60A set), story trainer
    "person":   (3, 0,   0x12CB, 0),    # People 0  (0x2D8 set), plain person: STORY FLAG warning
    "temp":     (3, 50,  0x1272, 2),    # People 50 (0x12 clear), the game clears it on every map load
    "object":   (3, 138, 0x12D6, 1),    # People 138 story ball (0x331 set)
    "reset":    (3, 168, 0x12E8, 1),    # People 168 (0x3C1 clear), a map's load script rewrites it
}
_SW_FIRST_CLEAR = ("gated", "plain", "shared", "story", "person", "object")   # rows whose flag the chain reads as SET at the start


def run_maplist_marks(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P450-S8 on a fused Emerald or FireRed image: hidden-item markers + hidden people on the map. Each target is
    reached by the Hidden list's START jump (rows from tools/ml_marks_targets.c), then s_mk_n / s_npc_n / s_hid_n are
    read live. Emerald Route 104 also does START on a marker: flag 0x219 (SB1+0x12B3 bit 1) goes 0 -> 1 -> 0.
    Depth: map -> START -> panel -> View: full screen -> menu -> RIGHT (Hidden) -> rows -> START (jump)."""
    game = rom.stem
    if game not in ("Emerald", "FireRed"):
        sys.exit("maplist-marks: Emerald or FireRed only (the row indices come from tools/ml_marks_targets.c)")
    vimg = os.environ.get("G3_VSD")
    if not vimg:
        sys.exit("maplist-marks: set G3_VSD to a fresh `vsd_img mkimg IMG 16` image (the held Map flags step needs the journal)")
    s = Session(core_mod, image_mod, rom, out_dir, f"mlmk_{game.lower()}_", vsd_img=Path(vimg))
    s.run(900)
    print(f"== P450-S8: maplist-marks ({game}) ==")
    mem = s.core.memory.u8
    sb1 = sym_addr(rom, "g_sb1")[0]
    def bit() -> int: return (mem[sb1 + 0x12B3] & 0xFF) >> 1 & 1
    def want_bit(v: int) -> None:
        if bit() != v: sys.exit(f"[MARKS FAILED] flag 0x219 (SB1+0x12B3 bit 1) = {bit()}, want {v}")
        print(f"  [FLAG ok] 0x219 (SB1+0x12B3 bit 1) == {v}")
    def open_map() -> None:
        s.tap("START", settle=BIG_SETTLE)
        s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
        s.tap("A", settle=BIG_SETTLE); s.run(200)
        s.tap("A", settle=BIG_SETTLE); s.run(300)
    def jump(k: int, lists_right: int = 1) -> None:
        s.tap("START", settle=2); s.run(20)
        s.run(1500)
        panel_to_full(s)
        s.tap("A", settle=BIG_SETTLE)                   # Items
        s.press_n("RIGHT", lists_right, settle=BIG_SETTLE)   # 1 = Hidden items, 3 = People
        s.press_n("R", k // 15, settle=SETTLE)
        s.press_n("DOWN", k % 15, settle=SETTLE)
        s.tap("START", settle=BIG_SETTLE); s.run(300)   # the jump: the lists close, the map is rebuilt at the row
    def leave_map() -> None:
        held = sym_addr(rom, "g_box_swap_held")[0]
        for _ in range(3):
            s.tap("B", settle=BIG_SETTLE); s.run(200)
            if (mem[held] & 0xFF) == 0: break
        s.tap("B", settle=BIG_SETTLE); s.run(300)
    def counts(tag: str, mk: int, npc: int, hid: int) -> None:
        expect_sym(s, rom, "s_mk_n", mk, size=1)
        expect_sym(s, rom, "s_npc_n", npc, size=4)
        expect_sym(s, rom, "s_hid_n", hid, size=1)
        print(f"  [{tag}] markers {mk}, objects {npc}, hidden people {hid}")
    open_map()
    s.shot("01_map", "maplist-marks: the map view before the lists", allow_same=True)
    if game == "Emerald":
        jump(8)                                         # Route 104, (14,55): the untaken one
        counts("Route 104", 5, 34, 3)
        want_bit(0)
        s.shot("02_r104", "maplist-marks: Emerald Route 104 at its hidden item (14,55): the item marker plus hidden-person rings in view (5 markers counted by s_mk_n), HUD names the item")
        s.tap("START", settle=BIG_SETTLE); s.run(60)    # START on the marker: found
        want_bit(1)
        s.shot("03_r104_taken", "maplist-marks: START on the marker: HUD says taken, the marker is the small dim one")
        s.tap("START", settle=BIG_SETTLE); s.run(60)    # and back
        want_bit(0)
        s.shot("04_r104_back", "maplist-marks: START again: back to still there")
        leave_map(); open_map()
        jump(27)                                        # Route 111
        counts("Route 111", 3, 46, 12)
        s.shot("05_r111", "maplist-marks: Emerald Route 111 at the Hidden list row: 3 item markers and 12 hidden people COUNTED (s_mk_n, s_hid_n), the frame shows the one dim taken marker on the rock")
        # P450 fix S-1: Mt Chimney (19,39) holds a hidden Aqua member (gfx 117, flag set) AND the shown Lava Cookie lady
        # (gfx 30) on one tile. Row 248 of the People list (tools/ml_shadow_targets.c) jumps there. The HUD must name the
        # SHOWN person (g30, no "hidden"), not the hidden one (g117) that comes earlier in the map's event list.
        leave_map(); open_map()
        jump(248, lists_right=3)
        s.shot("06_chimney_shadow", "maplist-marks: Mt Chimney (19,39): hidden Aqua member and shown Lava Cookie lady share the tile; "
               "the HUD names the shown one (g30, state word 'shown')", claim=["NPC g30", "shown"], claim_absent=["NPC g117", "hidden"])
        # P450 fix item 4: the HUD state words of the list. Trainers 10 (YOUNGSTER CALVIN, flag 0x63E set) is beaten; People 0
        # (flag 0x2D8 set) is a hidden person. Both rows come from tools/ml_sw_targets.c on Emerald.sav.
        leave_map(); open_map()
        jump(10, lists_right=2)
        s.shot("07_trainer_word", "maplist-marks: the cursor on Youngster Calvin: the HUD says TRAINER beaten", claim=["TRAINER beaten"])
        leave_map(); open_map()
        jump(0, lists_right=3)
        s.shot("08_person_word", "maplist-marks: the cursor on People row 0 (flag set): the HUD says the person is hidden", claim=["hidden"])
        # P450 fix N-4: a NON-net-zero hidden-item START (0x219 0 -> 1, no switch back), then History shows the "Map flags" step.
        leave_map(); open_map()
        jump(8)                                         # Route 104 again, (14,55)
        want_bit(0)
        s.tap("START", settle=BIG_SETTLE); s.run(60)
        want_bit(1)
        s.shot("09_r104_left_taken", "maplist-marks: START on the marker once and leave it taken: the HUD says taken", allow_same=True)
    else:
        jump(0)                                         # Viridian Forest
        counts("Viridian Forest", 2, 11, 0)
        s.shot("02_viridian", "maplist-marks: FireRed Viridian Forest at its first hidden item: 2 markers counted (s_mk_n)")
    leave_map()
    if game == "Emerald":
        s.tap("START", settle=BIG_SETTLE); s.press_n("DOWN", nav_index("History"), settle=SETTLE)
        s.tap("A", settle=BIG_SETTLE); s.run(60)
        s.shot("10_history_flags", "maplist-marks: History after the non-net-zero hidden-item visit shows the Map flags step",
               claim=["Map flags"])
    return s


def run_maplists_sw(core_mod, image_mod, rom: Path, out_dir: Path) -> Session:
    """P450-S6 on the fused Emerald image: A on a list row switches its flag (held commit, one "Map flags" step at the
    map's exit). Depth: map -> START -> panel -> View: full screen -> menu -> A (list) -> A (row) -> A (dialog)."""
    if rom.stem != "Emerald":
        sys.exit("maplists-sw: Emerald only (the row indices are Emerald's)")
    vimg = os.environ.get("G3_VSD")                     # a FRESH mkimg image: History needs the journal on the virtual SD
    if not vimg:
        sys.exit("maplists-sw: set G3_VSD to a fresh `vsd_img mkimg IMG 16` image (the History frames need the journal)")
    import gb_shots
    s = Session(core_mod, image_mod, rom, out_dir, "mlsw_", vsd_img=Path(vimg))
    s.run(900)                                          # the virtual SD mounts and the journal opens before the first tap
    print("== P450-S6: maplists-sw (Emerald) ==")
    sb1 = sym_addr(rom, "g_sb1")[0]
    mem = s.core.memory.u8
    def flag(name: str) -> int:
        _, _, off, bit = _SW[name]
        return (mem[sb1 + off] & 0xFF) >> bit & 1
    def want(name: str, v: int) -> None:
        got = flag(name)
        if got != v:
            sys.exit(f"[SW FAILED] {name}: flag byte 0x{_SW[name][2]:X} bit {_SW[name][3]} = {got}, want {v}")
        print(f"  [FLAG ok] {name} (SB1+0x{_SW[name][2]:X} bit {_SW[name][3]}) == {v}")
    cur = {0: 0, 1: 0, 2: 0, 3: 0}                      # the lists keep each list's cursor for the visit
    state = {"list": 0}
    def to_row(name: str) -> None:
        li, k, _, _ = _SW[name]
        while state["list"] != li:
            s.tap("RIGHT", settle=BIG_SETTLE); state["list"] += 1
        d = k - cur[li]
        assert d >= 0, name
        s.press_n("R", d // 15, settle=SETTLE)
        s.press_n("DOWN", d % 15, settle=SETTLE)
        cur[li] = k
    def open_map() -> None:
        s.tap("START", settle=BIG_SETTLE)
        s.press_n("DOWN", nav_index("Map"), settle=SETTLE)
        s.tap("A", settle=BIG_SETTLE); s.run(200)       # info page
        s.tap("A", settle=BIG_SETTLE); s.run(300)       # map_view
    def open_lists() -> None:
        s.tap("START", settle=2); s.run(20)
        s.run(1500)
        panel_to_full(s)
        s.tap("A", settle=BIG_SETTLE)                   # Items
        state["list"] = 0
        for i in cur: cur[i] = 0
    def leave_map() -> None:
        held = sym_addr(rom, "g_box_swap_held")[0]
        for _ in range(3):
            s.tap("B", settle=BIG_SETTLE); s.run(200)
            if (mem[held] & 0xFF) == 0: break
        s.tap("B", settle=BIG_SETTLE); s.run(300)       # the info page -> the box screen
    open_map()
    s.shot("01_map", "maplists-sw: the map view, before the lists")
    open_lists()
    for n in _SW_FIRST_CLEAR: want(n, 1)
    for n in ("temp", "reset"): want(n, 0)
    s.shot("02_items", "maplists-sw: Items list, footer offers A on/off START go", claim=["A on/off"])
    s.tap("A", settle=BIG_SETTLE)                       # a taken ball back: no dialog
    want("ball", 0)
    s.shot("03_ball_back", "maplists-sw: A on MAX REVIVE: taken became here, no question asked")
    s.press_n("RIGHT", 2, settle=BIG_SETTLE); state["list"] = 2     # Trainers
    to_row("gated")
    s.tap("A", settle=BIG_SETTLE)                       # a story gate: the explanation, nothing flips
    s.shot("04_gate_why", "maplists-sw: A on a story-gated trainer: the explanation, A ok", claim=["CAN'T SWITCH"])
    s.tap("A", settle=BIG_SETTLE)
    want("gated", 1)
    to_row("plain")
    s.tap("A", settle=BIG_SETTLE)                       # a plain trainer: beaten -> ready, no question
    want("plain", 0)
    s.shot("05_plain_ready", "maplists-sw: A on a plain trainer: beaten became ready, no question asked")
    to_row("shared")
    s.tap("A", settle=BIG_SETTLE)
    s.shot("06_shared_ask", "maplists-sw: A on a row whose flag 1 other trainer shares: the question names the share", claim=["A switch", "share"])
    s.tap("A", settle=BIG_SETTLE)
    want("shared", 0)
    to_row("story")
    s.tap("A", settle=BIG_SETTLE)                       # story trainer, beaten -> ready
    s.shot("07_story_ready_ask", "maplists-sw: A on a beaten story trainer: the warning for making him ready", claim=["STORY TRAINER", "A switch"])
    want("story", 1)
    s.tap("A", settle=BIG_SETTLE)
    want("story", 0)
    s.shot("08_story_ready", "maplists-sw: the story trainer reads ready after A")
    s.tap("A", settle=BIG_SETTLE)                       # ready -> beaten
    s.shot("09_story_beaten_ask", "maplists-sw: A on the ready story trainer: the other direction's warning", claim=["STORY TRAINER", "A switch"])
    s.tap("A", settle=BIG_SETTLE)
    want("story", 1)
    s.tap("RIGHT", settle=BIG_SETTLE); state["list"] = 3            # People
    to_row("person")
    s.tap("A", settle=BIG_SETTLE)
    s.shot("10_person_ask", "maplists-sw: A on a plain person: STORY FLAG warning", claim=["STORY FLAG", "A switch"])
    want("person", 1)
    s.tap("A", settle=BIG_SETTLE)
    want("person", 0)
    s.tap("A", settle=BIG_SETTLE); s.tap("A", settle=BIG_SETTLE)    # twice: the second A asks again and puts it back
    want("person", 1)
    to_row("temp")
    s.tap("A", settle=BIG_SETTLE)
    s.shot("11_temp_why", "maplists-sw: A on a flag the game clears on every map load: explanation, no flip", claim=["CAN'T SWITCH"])
    s.tap("A", settle=BIG_SETTLE)
    want("temp", 0)
    to_row("object")
    s.tap("A", settle=BIG_SETTLE)
    s.shot("12_object_ask", "maplists-sw: A on a story object: STORY OBJECT warning", claim=["STORY OBJECT", "A switch"])
    s.tap("A", settle=BIG_SETTLE)
    want("object", 0)
    to_row("reset")
    s.tap("A", settle=BIG_SETTLE)
    s.shot("13_reset_why", "maplists-sw: A on a flag a map's load script rewrites: explanation, no flip", claim=["CAN'T SWITCH"])
    s.tap("A", settle=BIG_SETTLE)
    want("reset", 0)
    s.tap("B", settle=BIG_SETTLE); s.tap("B", settle=BIG_SETTLE); s.run(200)     # lists menu -> map
    s.shot("14_map_after", "maplists-sw: back on the map after the switches", allow_same=True)
    leave_map()
    s.tap("START", settle=BIG_SETTLE); s.press_n("DOWN", nav_index("History"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE); s.run(60)
    s.shot("15_history", "maplists-sw: History shows one Map flags step for the whole visit", claim=["Map flags"])
    s.tap("DOWN", settle=SETTLE); s.tap("A", settle=BIG_SETTLE); s.run(60)   # A on 'before the first recorded step': undo the visit
    s.shot("16_undone", "maplists-sw: History after jumping before the step: the step reads undone", allow_same=True)
    for n, v in (("ball", 1), ("plain", 1), ("shared", 1), ("object", 1), ("story", 1), ("person", 1), ("gated", 1), ("temp", 0), ("reset", 0)):
        want(n, v)                                      # undo brought every switched flag back
    s.tap("B", settle=BIG_SETTLE)                       # History -> the box screen
    open_map(); open_lists()                            # visit 2: a switch and its switch back
    s.press_n("RIGHT", 2, settle=BIG_SETTLE); state["list"] = 2
    to_row("plain")
    s.tap("A", settle=BIG_SETTLE); want("plain", 0)
    s.shot("17_netzero_off", "maplists-sw: visit 2: the plain trainer switched to ready", allow_same=True)
    s.tap("A", settle=BIG_SETTLE); want("plain", 1)
    s.shot("18_netzero_back", "maplists-sw: visit 2: switched back, the visit differs from its start in nothing", allow_same=True)
    s.tap("B", settle=BIG_SETTLE); s.tap("B", settle=BIG_SETTLE); s.run(200)
    leave_map()
    s.tap("START", settle=BIG_SETTLE); s.press_n("DOWN", nav_index("History"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE); s.run(60)
    s.shot("19_history_netzero", "maplists-sw: History after the net-zero visit: still the one undone step, nothing new", claim=["Map flags"])
    s.tap("B", settle=BIG_SETTLE)
    open_map(); open_lists()                            # visit 3: a switch, then a Map warp
    to_row("ball")
    s.tap("A", settle=BIG_SETTLE); want("ball", 0)
    s.tap("B", settle=BIG_SETTLE); s.tap("B", settle=BIG_SETTLE); s.run(200)
    s.tap("A", settle=BIG_SETTLE); s.run(30)            # grab the character
    s.tap("RIGHT", settle=SETTLE); s.run(10)
    s.shot("20_carrying", "maplists-sw: visit 3: the character picked up and moved one tile", allow_same=True)
    s.tap("A", settle=BIG_SETTLE)                       # drop: PLACE CHARACTER HERE?
    s.shot("21_place_ask", "maplists-sw: visit 3: the drop asks PLACE CHARACTER HERE?", allow_same=True)
    s.tap("A", settle=BIG_SETTLE); s.run(60)
    s.shot("22_placed", "maplists-sw: visit 3: PLACED, the Map flags step staged first, then the Map warp", allow_same=True)
    s.tap("A", settle=BIG_SETTLE); s.run(200)
    leave_map()
    s.tap("START", settle=BIG_SETTLE); s.press_n("DOWN", nav_index("History"), settle=SETTLE)
    s.tap("A", settle=BIG_SETTLE); s.run(60)
    s.shot("23_history_warp", "maplists-sw: History after visit 3: Map warp above Map flags", claim=["Map warp", "Map flags"])
    s.tap("B", settle=BIG_SETTLE)
    # ---- visit 4: carried gate items (no re-scan, panel switch, chooser backdrop, zoom restore, stale cursor) ----------
    OFF_ZOOM = 76                                       # PDNA_MV_OFF_ZOOM (static-asserted in pdna_map.c)
    def zoom() -> int:
        return mem[sym_addr(rom, "s_mv")[0] + OFF_ZOOM] & 0xFF
    def opens() -> int:
        b = sym_addr(rom, "s_ml")[0]
        return sum((mem[b + i] & 0xFF) << (8 * i) for i in range(4))
    open_map()
    s.tap("L", settle=BIG_SETTLE); s.run(60)            # zoom out one step: the zoom the panel must give back
    z0 = zoom()
    if z0 == 0: sys.exit("[SW FAILED] L did not zoom the map out")
    print(f"  zoom before the panel: {z0}")
    open_lists()                                        # full-screen Items (the panel's View: full screen)
    s.tap("SEL", settle=BIG_SETTLE)
    s.press_n("DOWN", 4, settle=SETTLE)
    s.tap("A", settle=SETTLE)                           # the Search line: the keyboard
    osk_type(s, "max")
    s.tap("START", settle=BIG_SETTLE)                   # confirm the search
    s.tap("B", settle=BIG_SETTLE); s.run(200)           # B applies: the list re-opens under the search (one scan)
    s.shot("24_search_on", "maplists-sw: Items under the name search max (row 0 MAX REVIVE)", allow_same=True)
    o0 = opens(); w0 = flag("ball")
    s.tap("A", settle=BIG_SETTLE); want("ball", 1 - w0)
    s.shot("25_search_flip1", "maplists-sw: A under the search: the row switched, no re-scan", allow_same=True)
    s.tap("A", settle=BIG_SETTLE); want("ball", w0)
    if opens() != o0: sys.exit(f"[SW FAILED] two A presses under a search re-opened the list {opens() - o0} time(s)")
    print(f"  [OPENS ok] s_ml.opens stayed {o0} across two A presses with the search on")
    s.tap("B", settle=BIG_SETTLE); s.tap("B", settle=BIG_SETTLE); s.run(200)
    # the panel itself: START opens it (forced Z0), A switches, SELECT shows the chooser, START / B give the zoom back
    s.tap("START", settle=2); s.run(300)
    expect_sym(s, rom, "s_mv", 0, off=OFF_ZOOM, size=1)
    s.shot("26_panel_z0", "maplists-sw: the panel is up and the map is at 1:1 (zoom field 0)", claim=["ITEMS"])
    def marks() -> list:
        im = s.screen.to_pil().convert("L")
        r = []
        for p in range(14):
            y = 16 + p * 8
            r.append(max(im.getpixel((x, yy)) for x in range(96, 104) for yy in range(y, y + 8)))
        return r
    def marker_rows() -> list:
        return [p for p, v in enumerate(marks()) if v > 215]
    m0 = marker_rows()
    if m0 != [0]: sys.exit(f"[SW FAILED] panel cursor marks {m0}, want [0]")
    s.tap("DOWN", settle=2); s.run(3)                   # inside the 15-frame rest: only the two-row repaint has drawn, not the full redraw
    m1 = marker_rows()
    if m1 != [1]: sys.exit(f"[SW FAILED] stale cursor: marks after DOWN {m1}, want [1]")
    print("  [CURSOR ok] one > marker, on the new row, after DOWN")
    s.shot("27_cursor_row1", "maplists-sw: panel DOWN: the marker moved to row 1 and left row 0 clean")
    s.tap("UP", settle=2); s.run(3)
    if marker_rows() != [0]: sys.exit(f"[SW FAILED] stale cursor after UP: {marker_rows()}")
    w1 = flag("ball")
    s.tap("A", settle=BIG_SETTLE); s.run(10)
    want("ball", 1 - w1)
    s.shot("28_panel_switch", "maplists-sw: A in the panel switched the ball row (state word changed)")
    s.tap("SEL", settle=BIG_SETTLE)
    s.shot("29_panel_chooser", "maplists-sw: the panel chooser: its dark backdrop covers every line, Search included", claim=["View:", "Search"])
    im = s.screen.to_pil().convert("L")
    for i in range(6):                                  # each chooser line's band: the backdrop under the text is near black
        y = 20 + i * 9
        px = sorted(im.getpixel((x, yy)) for x in range(0, 112) for yy in range(y, y + 8))
        med = px[len(px) // 2]
        if med > 40: sys.exit(f"[SW FAILED] chooser line {i} (y {y}) backdrop median luminance {med}, want <= 40")
    print("  [BACKDROP ok] every chooser line band has a dark backdrop")
    s.tap("B", settle=BIG_SETTLE); s.run(10)
    s.tap("START", settle=BIG_SETTLE); s.run(200)       # close by START
    expect_sym(s, rom, "s_mv", z0, off=OFF_ZOOM, size=1)
    s.shot("30_zoom_start", "maplists-sw: START closed the panel: the map is back at the zoom it had before", allow_same=True)
    s.tap("RIGHT", settle=SETTLE); s.tap("RIGHT", settle=SETTLE); s.run(30)   # off the ball tile (START there offers PUT IT BACK)
    s.tap("START", settle=2); s.run(300)                # reopen
    s.shot("30b_reopen", "maplists-sw: START again, off the ball: the panel is back (zoom field 0)", allow_same=True, claim=["ITEMS"])
    expect_sym(s, rom, "s_mv", 0, off=OFF_ZOOM, size=1)
    s.tap("B", settle=BIG_SETTLE); s.run(200)           # close by B
    expect_sym(s, rom, "s_mv", z0, off=OFF_ZOOM, size=1)
    s.shot("31_zoom_b", "maplists-sw: B closed the panel: the zoom is restored again", allow_same=True)
    return s


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                  formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--emerald", type=Path, default=None,
                     help="pokedna-delta.gba fused with an ordinary Gen-3 .sav "
                          "(tools/fuse_sav.py, no --gb) — boots straight to the box screen")
    ap.add_argument("--image", type=Path, default=None,
                     help="any fused Gen-3 image (Emerald/Ruby/FireRed...); exactly one of --emerald/--image")
    ap.add_argument("--expect-sym", action="append", default=[], metavar="NAME=VALUE[@OFF,SIZE]",
                     help="after the chain's last tap, read SIZE (default 4) little-endian bytes at &NAME+OFF from the "
                          "live core and exit 1 on a mismatch; repeatable. ELF: env G3_ELF, else "
                          "pokedna-delta-artless.elf beside the image, else the repo root")
    ap.add_argument("--out", type=Path, default=ROOT / "docs" / "shots" / "gb",
                     help="SAME dir tools/gb_shots.py writes to, so the shared "
                          "manifest.json / tools/gb_contact_sheet.py --per-feature "
                          "(default --shots) picks these up with no extra flags")
    ap.add_argument("--only",
                     choices=("osk", "flags", "contests", "daycare",
                              "b107-contest", "b107-contest-artless", "b218-gender-glyph",
                              "b225-party-mail", "y17-dex", "map-open", "maplists-menu", "maplists-ro", "maplists-panel", "maplists-sw", "maplist-marks",
                              "fuse-boxes", "fuse-map", "fuse-notice", "fuse-wrong", "fuse-check", "fuse-write", "fuse-write-differs"),
                     default=None,
                     help="run just ONE of this script's shot functions (BACKLOG #114's "
                          "pixel-parity proof uses --only daycare against a private --out "
                          "so the before/after cmp never touches the shared manifest.json; "
                          "BACKLOG #107's b107-contest/-artless need TWO different fused "
                          "builds -- real art vs artless -- so run each separately)")
    a = ap.parse_args(argv)

    if (a.emerald is None) == (a.image is None):
        print("exactly one of --emerald / --image is required", file=sys.stderr)
        return 2
    if a.image is not None and a.only is None:
        print("--image with no --only: the default chains (osk/flags/contests) tap Emerald-specific screens; "
              "pass --emerald for an Emerald image, or --only <chain> for another game", file=sys.stderr)
        return 2
    image = a.emerald or a.image
    if not image.is_file():
        sys.exit(f"{image}: not a file")
    expects = [parse_expect(e) for e in a.expect_sym]
    a.out.mkdir(parents=True, exist_ok=True)

    core_mod, image_mod = load_mgba()

    fn_by_name = {"osk": run_osk_rename, "flags": run_flags_sections,
                  "contests": run_contests, "daycare": run_daycare,
                  "b107-contest": run_b107_contest_picker,
                  "b107-contest-artless": run_b107_contest_picker_artless,
                  "b218-gender-glyph": run_b218_gender_glyph,
                  "b225-party-mail": run_b225_party_mail,
                  "y17-dex": run_y17_dex_detail_g3, "map-open": run_map_open,
                  "maplists-menu": run_maplists_menu, "maplists-ro": run_maplists_ro,
                  "maplists-panel": run_maplists_panel, "maplists-sw": run_maplists_sw,
                  "maplist-marks": run_maplist_marks,
                  "fuse-boxes": run_fuse_boxes, "fuse-map": run_fuse_map, "fuse-notice": run_fuse_notice,
                  "fuse-wrong": run_fuse_wrong, "fuse-check": run_fuse_check, "fuse-write": run_fuse_write, "fuse-write-differs": run_fuse_write_differs}
    fns = (fn_by_name[a.only],) if a.only else (run_osk_rename, run_flags_sections, run_contests)

    ok, skipped = [], []
    any_claim_failed = False
    for fn in fns:
        sess = fn(core_mod, image_mod, image, a.out)
        any_claim_failed = any_claim_failed or sess.any_claim_failed
        ok += sess.taken
        skipped += sess.skipped
        for name, value, off, size in expects:
            expect_sym(sess, image, name, value, off, size)

    # Same merge-not-overwrite manifest.json convention as gb_shots.py's own main()
    # (keyed by filename, so a re-run of just this script only touches its own
    # b2osk_*/b2flags_* entries and never disturbs gold_*/red_*/e4_* ones already
    # written by tools/gb_shots.py against the same --out).
    manifest_path = a.out / "manifest.json"
    existing = {"shots": [], "skipped": []}
    if manifest_path.is_file():
        existing = json.loads(manifest_path.read_text(encoding="utf-8"))
    by_file = {e["file"]: e for e in existing.get("shots", [])}
    for n, c, claim_info in ok:
        # BACKLOG #218 fix: Session.taken is a 3-tuple (BACKLOG #184's claim_info,
        # tools/gb_shots.py's own main() already merges it this way at line 778 --
        # this file's main() was never updated when Session grew claim_info, so
        # every run with a claim=/claim_absent= shot crashed here with "too many
        # values to unpack" before writing its manifest entry.
        entry = {"file": n, "caption": c}
        entry.update(claim_info)
        by_file[n] = entry
    by_name = {e["name"]: e for e in existing.get("skipped", [])}
    for n, r in skipped:
        by_name[n] = {"name": n, "reason": r}
    manifest_path.write_text(
        json.dumps({"shots": list(by_file.values()), "skipped": list(by_name.values())}, indent=2),
        encoding="utf-8")

    print(f"\n{len(ok)} shot(s) saved to {a.out}")
    for name, reason in skipped:
        print(f"[skip] {name}: {reason}")
    if any_claim_failed:   # P450 fix: a claim= failure fails the run (it was silent here, rc 0, before)
        print("\n[CLAIM FAILED] one or more shots -- see [CLAIM FAILED] lines above", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
