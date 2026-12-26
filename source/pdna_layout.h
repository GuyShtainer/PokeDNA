#ifndef PDNA_LAYOUT_H
#define PDNA_LAYOUT_H

/* Screen layout constants and fixed on-screen strings that a HOST TEST has to see.
 *
 * WHY THIS FILE EXISTS: PokeDNA's fonts clip silently. A string one pixel too wide just
 * loses its tail on hardware ("JIGGLYPU~"), a popup four pixels too tall lands on the
 * screen's own footer row and the two strings blend into garbage ("A pick ABmback UP SEL
 * B"), and a highlight bar two pixels short strikes through the row it is meant to
 * contain. tests/host_textfit_test.c catches all three at build time — but only if it
 * measures the SAME numbers the screens draw with. When the test re-typed them as its
 * own literals it measured its own copy, stayed green when pdna_main.c changed, and gave
 * false confidence. So every number a test asserts on lives HERE, the screen code reads
 * it from here, and the test includes this file.
 *
 * Pure C on purpose (no tonc, no libc): the host test compiles it as-is. Anything that
 * needs a GBA type or a colour belongs in the .c file, not here.
 *
 * Rule of thumb for adding to this file: if changing the value could push ink off a
 * screen, off a panel, or onto another string, it belongs here. Pure cosmetics
 * (colours, gaps with slack on both sides) do not. */

/* ---------------------------------------------------------------------------
 * START menu over the box screen (nav_menu, source/pdna_main.c)
 *
 * FIXED height and drawn exactly ONCE, so it cannot window or scroll: if the entry
 * list outgrows the screen the menu simply hangs off the bottom. That shipped — adding
 * the GB-import entry made 19 entries = 10 rows at a 13 px pitch = a 164 px panel on a
 * 160 px screen, with the hint row landing on the box screen's own footer. pdna_main.c
 * turns that into a BUILD failure (_Static_assert on PDNA_NAV_MH) and the host test
 * checks the same sum plus the label widths.
 *
 * The list is an X-macro so the enum, the drawn labels and the test all come from ONE
 * place: X(enum_id, label). Add an entry here and nowhere else. */
#define PDNA_NAV_ITEMS(X)                       \
  X(NV_PARTY,      "Party")                     \
  X(NV_BANK,       "Bank")                      \
  X(NV_DAYCARE,    "Daycare")                   \
  X(NV_TRAINER,    "Trainer")                   \
  X(NV_CLOCK,      "Clock fix")                 \
  X(NV_MIRAGE,     "Mirage")                    \
  X(NV_DEX,        "Pokedex")                   \
  X(NV_BAG,        "Bag")                       \
  X(NV_DATA,       "Flags & counters")          \
  X(NV_SECRET,     "Bases")                     \
  X(NV_POKEBLOCK,  "Blocks")                    \
  X(NV_EVENTS,     "Tickets")                   \
  X(NV_BATTLEREC,  "Records")                   \
  X(NV_FRONTIER,   "Frontier")                  \
  X(NV_FLY,        "Fly")                       \
  X(NV_CONTEST,    "Contests")                  \
  /* Present in the emulator build too: when a Pokemon ROM has been fused into this   */ \
  /* image (tools/fuse_rom.py) the map reads it from cartridge space, no SD needed.   */ \
  X(NV_MAP,        "Map")                       \
  X(NV_GB,         "GB import")   /* import from a Game Boy (Gen 1/2) save on the card */ \
  X(NV_XFER,       "Transfers")   /* BACKLOG #150 S150-11: the transfer-ledger reconcile */ \
  X(NV_HISTORY,    "History")     /* #234 s3: the undo journal's tree (SEL+L / SEL+R undo, A jumps) */ \
  X(NV_SETTINGS,   "Settings")                  \
  X(NV_BACK,       "Back")

#define PDNA_NAV_COUNT_ONE(id, label) +1
#define PDNA_NAV_COUNT (0 PDNA_NAV_ITEMS(PDNA_NAV_COUNT_ONE))   /* == NV_COUNT */

/* The nav enum itself, shared: BACKLOG #48 lets a Game Boy session (pdna_gen12.c,
 * gb_session_core) open the SAME menu pdna_main.c's box screen does (through
 * app_nav_menu's availability mask), so both translation units need the identical
 * numeric IDs for NV_SETTINGS/NV_BACK/NV_TRAINER etc. Used to live as a private
 * enum inside pdna_main.c right above nav_menu() -- moved here, off the same
 * X-macro that already drives the labels/count above, so there is still exactly
 * ONE place that lists the items. A plain (non-typedef'd) enum in a header is
 * fine to include from several .c files: it declares constants, not a symbol, so
 * every translation unit just gets its own identical copy. */
#define PDNA_NAV_ENUM_ONE(id, label) id,
enum { PDNA_NAV_ITEMS(PDNA_NAV_ENUM_ONE) NV_COUNT };
#undef PDNA_NAV_ENUM_ONE

/* The column is wide enough for "Flags & counters" (85 px in the proportional face) and
 * two of them plus the gutter still clear the 240 px screen. */
#define PDNA_NAV_COL_W   98
#define PDNA_NAV_BAND_W  (PDNA_NAV_COL_W - 4)   /* selection bar width               */
#define PDNA_NAV_BAND_H  12                     /* bar height: contains the glyph box */
#define PDNA_NAV_LABEL_DX 4                     /* label inset inside the bar         */
/* A label is drawn PDNA_NAV_LABEL_DX into the bar, so this — not the screen — is its
 * budget. A wider label runs out past the highlight and into the second column. */
#define PDNA_NAV_LABEL_W (PDNA_NAV_BAND_W - PDNA_NAV_LABEL_DX)

/* BACKLOG #150 S150-11 decision 13: shrunk 11 -> 10 to seat the 21st row (NV_XFER).
 * PDNA_NAV_ROWS = (21+1)/2 = 11; PDNA_NAV_MH = 20 + 11*10 + 14 = 144 <= UI_FOOTER_Y
 * (150, source/ui_layout.h) -- both pass at 10 and fail at 9:
 *   host_textfit_test.c "nav panel height": PDNA_NAV_MH (144) <= UI_FOOTER_Y (150) -- OK.
 *   the bar-vs-row check: PDNA_NAV_BAND_DY + PDNA_NAV_BAND_H - 1 (-2+12-1=9) <=
 *     PDNA_NAV_ROW_H - 1 (10-1=9) -- OK, exactly, fails at 9-1=8 if ROW_H were 9.
 *   UI_FONT_CELL_H - 1 - PDNA_NAV_ROW_H (8-1-10=-3) <= -3 -- OK, exactly.
 *   last-row check: PDNA_NAV_HEAD + (PDNA_NAV_ROWS-1)*PDNA_NAV_ROW_H + UI_FONT_CELL_H - 1
 *     (20+10*10+7=127) <= PDNA_NAV_MH - PDNA_NAV_FOOT - 1 (144-14-1=129) -- OK. */
#define PDNA_NAV_ROW_H   10
#define PDNA_NAV_ROWS    ((PDNA_NAV_COUNT + 1) / 2)   /* two columns  */
#define PDNA_NAV_HEAD    20                     /* title + divider above row 0        */
#define PDNA_NAV_FOOT    14                     /* hint line + bottom border          */
/* nav_menu draws row i of a column at my + PDNA_NAV_HEAD + i * PDNA_NAV_ROW_H, and the
 * selection bar PDNA_NAV_BAND_DY above that. Those three sites used to spell the head as
 * a bare 20 while PDNA_NAV_HEAD fed only PDNA_NAV_MH — so shrinking the constant shrank
 * the PANEL and left the rows where they were, silently, with every test still green.
 * They read the constant now, which is also what makes the two checks below real. */
#define PDNA_NAV_BAND_DY (-2)                   /* bar top, relative to the text row   */
#define PDNA_NAV_PAD      6                     /* title / label / hint inset from mx  */
#define PDNA_NAV_TITLE_DY 4                     /* "MENU" baseline below the panel top */
#define PDNA_NAV_DIV_DY  15                     /* the rule under the title            */
#define PDNA_NAV_MH      (PDNA_NAV_HEAD + PDNA_NAV_ROWS * PDNA_NAV_ROW_H + PDNA_NAV_FOOT)
#define PDNA_NAV_MW      (PDNA_NAV_COL_W * 2 + 12)
#define PDNA_NAV_HINT_DY (-10)                  /* hint baseline rel. to panel bottom */
#define PDNA_NAV_HINT    "A pick  B back"
/* #335: backing tint painted ONCE under each label column (full bar width x the column's
 * rows, label extent only) before the labels draw: the panel's own 5/8 blend lets the box
 * art through, so labels over the portrait/icons read overprinted. Blends toward UI_BG by
 * PDNA_NAV_TINT_NUM/8 on top of the panel blend; the rest of the panel is untouched. */
#define PDNA_NAV_TINT_NUM 6

/* ---------------------------------------------------------------------------
 * Per-mon action popup (app_mon_menu / app_mon_menu_readonly, source/pdna_main.c)
 *
 * Drawn over the box or party screen while THAT screen's hints are still on the bottom
 * row, so it is laid out with ui_popup_fit above UI_FOOTER_Y and windowed if the action
 * list ever stops fitting. */
#define PDNA_MONMENU_MAX    18                  /* longest possible action list       */
#define PDNA_MONMENU_ROW_H  13
#define PDNA_MONMENU_HEAD   18                  /* title + divider                    */
#define PDNA_MONMENU_FOOT   11                  /* "A ok B back" + bottom border      */
#define PDNA_MONMENU_X     138
#define PDNA_MONMENU_W     100
#define PDNA_MONMENU_ROW_DX  6                  /* row text inset (sys8) = PAD, so the left gap matches the title */
#define PDNA_MONMENU_PAD     6                  /* title / prose / hint inset         */
/* Right edge of the panel's ink: x + w - 2 is the border column, so a row drawn at
 * X + ROW_DX has this much room, MINUS an honest 4 px gap before that border (BACKLOG #337a:
 * an 11-glyph row at ROW_DX 10 ended flush against it; the other panels keep 4 px,
 * PDNA_NOTICE_* panel 4..235 / text x=12 is the same shape). */
#define PDNA_MONMENU_RGAP    4
#define PDNA_MONMENU_ROW_W  (PDNA_MONMENU_W - PDNA_MONMENU_ROW_DX - 2 - PDNA_MONMENU_RGAP)
/* The read-only popup's two prose lines are ui_ptext_fit'd to this. */
#define PDNA_MONMENU_PROSE_W (PDNA_MONMENU_W - 2 * PDNA_MONMENU_PAD)
#define PDNA_MONMENU_ARROW_X  (PDNA_MONMENU_ROW_DX + PDNA_MONMENU_ROW_W)   /* B567-F3 f3-2: right of the widest row label */
#define PDNA_MONMENU_ARROW_W  5
#define PDNA_MONMENU_FOOT_TXT "A ok B back"     /* 100 px panel: 12 sys8 columns max  */
/* Baseline of a popup's own hint line, relative to the panel's BOTTOM (my + mh). The
 * hint inks UI_ROW_H rows and ui_panel's bottom rule sits at my + mh - 2, so -9 is the
 * last offset that keeps the text's final row off that rule. Shared by every popup that
 * carries a hint (app_mon_menu, the read-only menu, dex_bulk). */
#define PDNA_POPUP_HINT_DY   (-9)

#define PDNA_LBL_VIEW_EDIT   "VIEW / EDIT"
#define PDNA_LBL_ITEM        "ITEM"
#define PDNA_LBL_LEGALITY    "LEGALITY"
/* BACKLOG #150 S150-15, decision 2: 11 glyphs = 88 px = exactly PDNA_MONMENU_ROW_W --
 * Guy's wording "ORIGINAL DATA" (13 glyphs) does not fit (mismatch 4). Grouped with
 * LEGALITY, the other "look at it" row (decision 1). */
#define PDNA_LBL_ORIGINAL    "GB ORIGINAL"
#define PDNA_LBL_HATCH       "HATCH"
#define PDNA_LBL_MOVE        "MOVE"
#define PDNA_LBL_MOVE_TO_BOX "MOVE TO BOX"
#define PDNA_LBL_COPY        "COPY"
#define PDNA_LBL_PASTE       "PASTE"
#define PDNA_LBL_DUPLICATE   "DUPLICATE"
#define PDNA_LBL_TO_DAYCARE  "TO DAY-CARE"
#define PDNA_LBL_TO_GAME     "TO GAME"
#define PDNA_LBL_EXPORT_PK   "EXPORT .pk"
#define PDNA_LBL_TAKE_ITEM   "TAKE ITEM"
#define PDNA_LBL_GIVE_ITEM   "GIVE ITEM"
#define PDNA_LBL_RELEASE     "RELEASE"
#define PDNA_LBL_CREATE      "CREATE"
#define PDNA_LBL_PASTE_HERE  "PASTE HERE"
#define PDNA_LBL_CANCEL      "CANCEL"
#define PDNA_LBL_VIEW        "VIEW"           /* read-only popup only, source not editable */
/* PDNA_LBL_MOVE_TO ("MOVE TO") used to live here -- the GB read-only popup's
 * own bespoke wording for its move-to-another-box row. Removed (UX-parity
 * audit, Guy 2026-09-07): that row now reuses PDNA_LBL_MOVE_TO_BOX, Gen 3's
 * OWN label for the same shape of action (a destination-box picker), rather
 * than a third, GB-only phrasing -- see pdna_main.c's app_mon_menu_readonly
 * for the reasoning. PDNA_LBL_PASTE_GB ("PASTE (GB)") used to live here too --
 * the empty-cell PASTE row's own bespoke wording. Removed (G1 review
 * BLOCKING-1, 2026-09-08): that row now reuses PDNA_LBL_PASTE_HERE, Gen 3's
 * OWN label for the identical empty-cell-paste action, rather than a
 * cosmetic "(GB)" qualifier -- the cross-generation conversion this paste
 * performs is explained in the confirm dialog the user sees before any
 * write, not in the row's own two words. */

/* BACKLOG #200 F3: A on a blocked grid cell (index >= the source's own capacity --
 * F1's dim/X-marked cells, F2's cursor already skips/clamps around them; this is
 * the defensive backstop for the one path F2 does not cover, an A press that
 * lands here anyway) -- never the EMPTY/CREATE/CANCEL menu, which has nothing
 * real to create there. */
#define PDNA_BOX_NO_SLOT     "No such slot in this game."

/* Every label either action popup can show, so the host test measures the strings the
 * menus actually draw. The X() entries are the macros above, not fresh literals. */
#define PDNA_MONMENU_LABELS(X)                                                        \
  X(PDNA_LBL_VIEW_EDIT) X(PDNA_LBL_ITEM) X(PDNA_LBL_LEGALITY) X(PDNA_LBL_ORIGINAL)    \
  X(PDNA_LBL_HATCH)                                                                  \
  X(PDNA_LBL_MOVE) X(PDNA_LBL_MOVE_TO_BOX) X(PDNA_LBL_COPY) X(PDNA_LBL_PASTE)         \
  X(PDNA_LBL_DUPLICATE) X(PDNA_LBL_TO_DAYCARE) X(PDNA_LBL_TO_GAME)                    \
  X(PDNA_LBL_EXPORT_PK) X(PDNA_LBL_TAKE_ITEM) X(PDNA_LBL_GIVE_ITEM)                   \
  X(PDNA_LBL_RELEASE) X(PDNA_LBL_CREATE) X(PDNA_LBL_PASTE_HERE) X(PDNA_LBL_CANCEL)    \
  X(PDNA_LBL_VIEW)

/* Read-only source popup: the header grows by one line per explanatory line above the
 * rows (the source's note, and the per-record "why this one is locked"). */
#define PDNA_ROMENU_MAX       10              /* VIEW/EDIT, ITEM?, LEGALITY, MOVE TO?, COPY?, DUPLICATE?,
                                                * TO DAY-CARE?, EXPORT?, RELEASE?, CANCEL -- one row dropped
                                                * 2026-09-05 (BACKLOG #41 follow-up): VIEW and EDIT merged
                                                * into one row, matching the Gen-3 menu's own
                                                * PDNA_LBL_VIEW_EDIT row. ITEM added 2026-09-10 (BACKLOG
                                                * #92, Gen 2 only). DUPLICATE/TO DAY-CARE/EXPORT added
                                                * 2026-09-15 (BACKLOG #93). */
#define PDNA_ROMENU_HDR       15              /* title only                           */
#define PDNA_ROMENU_LINE      10              /* each optional prose line             */
#define PDNA_ROMENU_HEAD_PAD   3              /* divider -> first row                 */

/* ---------------------------------------------------------------------------
 * Summary screen (source/pdna_summary.c). The card column starts at x=98 and the screen
 * is 240 wide. The IVs card's six stat rows end at y=98 and TOTAL is drawn at y=100, so
 * y=108 is the first free scanline and the note row must finish above the footer rule at
 * y=151. */
#define PDNA_SUM_CARD_X       98
#define PDNA_SUM_CARD_W      138
#define PDNA_SUM_ROLL_Y      116
#define PDNA_SUM_ROLL_BOX_DY  (-2)
#define PDNA_SUM_ROLL_BOX_H   12
#define PDNA_SUM_NOTE_Y      130
#define PDNA_SUM_FOOTER_Y    152
/* IVH_CAP LIVES HERE, not in gen3_ivroll.h: tests/host_textfit_test.c includes only
 * ui_font.h / ui_layout.h / pdna_layout.h / rmbl.h, and referencing IVH_CAP from the other
 * header made the whole 36-test suite fail to build. pdna_layout.h is pure C with no tonc
 * and no libc, so the pure-C rule survives. */
#define IVH_CAP               16
/* BATTLE MOVES rows. The PP cell is 60 px wide at card_x + 78 and now has to carry the
 * PP-Up count as well, so it is drawn PROPORTIONALLY (ui_ptext_fit): "PP35/35 +3" is 10
 * fixed-width columns = 80 px and would have run off the card. Worst realistic case is
 * base 40 with 3 Ups -> "PP64/64 +3"; a corrupt PP byte can print wider and ui_ptext_fit
 * clips it with a visible '~'. */
#define PDNA_SUM_PP_X_DX      78
#define PDNA_SUM_PP_W         60
#define PDNA_SUM_PP_FMT      "PP%u/%u"
#define PDNA_SUM_PP_UPS_FMT  "PP%u/%u +%u"
/* ORIGIN / MET card. It grew a Region row above Loc — region scopes the place list, so
 * it reads above the place it scopes — which pushed the whole tail (OT / TID / SID /
 * Pokerus) down 11 px. That card had no named geometry at all and its rows were bare
 * numbers, so nothing would have noticed the tail walking into the note row; these are
 * the numbers card_origin now draws with and the host test measures. */
#define PDNA_SUM_ORG_Y0        14
#define PDNA_SUM_ORG_HDR_DY    13             /* first row, below the card header      */
#define PDNA_SUM_ORG_ROW_H     11             /* Ball / Met Lv / Region / Loc / Origin */
#define PDNA_SUM_ORG_ROWS       5
#define PDNA_SUM_ORG_GAP       14             /* under Origin, before the OT block     */
#define PDNA_SUM_ORG_TAIL_H     9             /* OT / TID / SID / Pokerus              */
#define PDNA_SUM_ORG_TAIL_ROWS  4
#define PDNA_SUM_ORG_VAL_DX    60             /* value column, from the card's x       */
#define PDNA_SUM_ORG_RIGHT    238             /* right ink margin for a value          */
#define PDNA_SUM_ORG_REGION_LBL "Region"
/* B567 f2-11: a met place that does not fit drops words, then the origin card starts it further left. */
/* B567 f2-13: the keyboard footer (SELECT is the way out; B on an empty field does nothing). */
#define PDNA_OSK_FOOT "A add  B delete  START ok  SELECT cancel"
#define PDNA_SUM_INFO_W         138             /* the info card's column                 */
#define PDNA_SUM_MET_FMT        "Met Lv%u %s"
#define PDNA_SUM_MET_SHORT_FMT  "Lv%u %s"
#define PDNA_SUM_HATCH_FMT      "Hatched %s"
#define PDNA_SUM_HATCH_SHORT_FMT "Egg: %s"
#define PDNA_SUM_ORG_NX_MIN      28             /* a long place name never starts left of card x + this */
/* B567 f3-7 half: a record with no OT and no ID has no origin data. */
#define PDNA_SUM_NONE           "-"
#define PDNA_SUM_TID_NONE       "TID -"
#define PDNA_SUM_SID_NONE       "SID -"
#define PDNA_SUM_OT_NONE        "OT -"
/* y of the last row's ink, which must stay above the note row. */
#define PDNA_SUM_ORG_LAST_Y  (PDNA_SUM_ORG_Y0 + PDNA_SUM_ORG_HDR_DY + \
                              (PDNA_SUM_ORG_ROWS - 1) * PDNA_SUM_ORG_ROW_H + \
                              PDNA_SUM_ORG_GAP + \
                              (PDNA_SUM_ORG_TAIL_ROWS - 1) * PDNA_SUM_ORG_TAIL_H)
#define PDNA_SUM_ROLL_LBL    "Reroll IVs"
#define PDNA_SUM_ARROW_L     "<"
#define PDNA_SUM_ARROW_R     ">"
#define PDNA_SUM_ROLLING     "Rolling..."
#define PDNA_SUM_NOTE_FMT    "Roll %d/%d  %s"
#define PDNA_SUM_TAIL_ORIG   "the original"
#define PDNA_SUM_TAIL_IVONLY "IVs only"
#define PDNA_SUM_TAIL_PIDIV  "PID + IVs"
#define PDNA_SUM_NOTE_IDLE   "A = roll a new IV spread"
#define PDNA_SUM_NOTE_VIEW   "Edit mode: A rolls IVs"
#define PDNA_SUM_NOTE_BADEGG "Bad egg - cannot roll"
/* Hint rows. sys8 is a FIXED 8 px cell drawn from x=4, so 29 columns is the budget
 * (4 + 29*8 = 236). The reroll line is exactly at it — measure before editing. */
#define PDNA_SUM_FOOT_EDIT        "A list  LEFT/RIGHT edit  L/R card  B back"
#define PDNA_SUM_FOOT_CREATE_EDIT "A list  LEFT/RIGHT edit  START keep"
#define PDNA_SUM_FOOT_CREATE      "A edit  L/R card  START keep"
#define PDNA_SUM_FOOT_VIEW        "A edit  L/R card  SELECT turn  B back"
#define PDNA_SUM_FOOT_RO          "U/D next  L/R card  SELECT turn  B back"
#define PDNA_SUM_FOOT_REROLL      "A reroll  LEFT/RIGHT undo/redo  B back"
#define PDNA_SUM_FOOTS(X) \
  X(PDNA_SUM_FOOT_EDIT) X(PDNA_SUM_FOOT_CREATE_EDIT) X(PDNA_SUM_FOOT_CREATE) \
  X(PDNA_SUM_FOOT_VIEW) X(PDNA_SUM_FOOT_RO) X(PDNA_SUM_FOOT_REROLL)
/* Confirm panel. x=96 (NOT 16): at x=16 it covered the 64x64 portrait at x=12..79, while
 * its own comment claimed the user could still see which Pokemon it was about. */
#define PDNA_SUM_RC_X         96
#define PDNA_SUM_RC_Y         34
#define PDNA_SUM_RC_W        136
#define PDNA_SUM_RC_PAD        8
#define PDNA_SUM_RC_LINES      5
#define PDNA_SUM_RC_ROW_H     10
#define PDNA_SUM_RC_HEAD      24
#define PDNA_SUM_RC_FOOT      22
#define PDNA_SUM_RC_H (PDNA_SUM_RC_HEAD + PDNA_SUM_RC_LINES * PDNA_SUM_RC_ROW_H + PDNA_SUM_RC_FOOT)
#define PDNA_SUM_RC_TEXT_W (PDNA_SUM_RC_W - 2 * PDNA_SUM_RC_PAD)
#define PDNA_SUM_RC_TITLE     "PID moves"
#define PDNA_SUM_RC_HINT      "A ok   B cancel"
#define PDNA_SUM_RC_SHINY_ON  "Becomes SHINY"
#define PDNA_SUM_RC_SHINY_OFF "Not SHINY now"
#define PDNA_SUM_RC_NAT_FMT   "Nat %s>%s"
#define PDNA_SUM_RC_SEX_FMT   "Sex %s>%s"
#define PDNA_SUM_RC_ABI_FMT   "Abil %u>%u"
#define PDNA_SUM_RC_UNO_FMT   "Unown %c>%c"
#define PDNA_SUM_RC_NAT_LONGEST "ADAMANT"
/* An NPC-trade Pokemon's PID and IVs are FIXED in the trade template (src/trade.c:4570),
 * so NO reroll outcome keeps its provenance — there is no seed that reproduces a value
 * the game never drew from an RNG. PokeDNA's own checker exempts met 0xFE from the PID/IV
 * search and so will stay quiet, which is precisely why this has to be SAID: the mon
 * leaves the reroll no longer being the Pokemon that trade hands out, and a checker that
 * carries the fixed-PID table will see it. It is the first line on the panel, and it is
 * why a trade mon always gets the panel even when everything else was preserved.
 * 14 glyphs x 8 px = 112, inside PDNA_SUM_RC_TEXT_W = 120. */
#define PDNA_SUM_RC_TRADE     "Trade PID lost"

/* ---------------------------------------------------------------------------
 * Pokedex SELECT-all popup (dex_bulk, source/pdna_pick.c) */
#define PDNA_DEXBULK_MAX     6                /* Catch/See/Wipe/Natl/Undo/Cancel      */
#define PDNA_DEXBULK_ROW_H  14
#define PDNA_DEXBULK_HEAD   18
#define PDNA_DEXBULK_FOOT   11

/* ---------------------------------------------------------------------------
 * Day-care popups (dc_menu / dc_withdraw, source/pdna_main.c) */
#define PDNA_DCPOP_MAX       4                /* View/Take out/Put in/Cancel          */
#define PDNA_DCPOP_ROW_H    14
#define PDNA_DCPOP_HEAD     18
#define PDNA_DCPOP_FOOT      8

/* ---------------------------------------------------------------------------
 * Day-care yard: the three-row status panel (source/pdna_main.c)
 *
 * The panel used to be 124..151, whose bottom border row (150) fell exactly on row 2's
 * DESCENDER row — "Others are just visiting." lost the tails of its 'j' and 'g'. It is
 * 122..151 now with the rows lifted 1 px. ui_ptext inks UI_FONT_CELL_H rows, so the
 * last row must still end above the border. */
#define PDNA_DCY_PANEL_X     2
#define PDNA_DCY_PANEL_Y   122
#define PDNA_DCY_PANEL_W   236
#define PDNA_DCY_PANEL_H    30
#define PDNA_DCY_TEXT_X      6
#define PDNA_DCY_ROW0_Y    124
#define PDNA_DCY_ROW_PITCH   9
/* Ink budget for a status line: up to the panel's right border column. */
#define PDNA_DCY_TEXT_W  (PDNA_DCY_PANEL_X + PDNA_DCY_PANEL_W - 2 - PDNA_DCY_TEXT_X)
#define PDNA_DCY_NAME_W    228                /* the single-boarder ui_ptext_fit clamp */
#define PDNA_DCY_FOOTER_Y  152                /* the yard's own hint row               */
#define PDNA_DCY_HINT_PAIR "A menu  L/R boarder  B back"
#define PDNA_DCY_PAIR_LV   "%s Lv.%u & %s Lv.%u"   /* row 3, two boarders */
#define PDNA_DCY_PAIR      "%s & %s"
#define PDNA_DCY_HINT_PUT  "A put in  B back"

/* ---------------------------------------------------------------------------
 * FILTER / SORT lists (source/pdna_pick.c)
 *
 * The species/dex lists run at a 9 px pitch with a BORDERLESS selection bar. They used
 * to run at 8 px with ui_panel(2, y-1, .., 9): ui_panel's frame puts its bottom line at
 * y+7, INSIDE the 8-row glyph box, so the rule ran through the feet of "Sort: No. (dex)"
 * and its fill ended one pixel above the next row's ascenders. Two invariants:
 *   the bar must CONTAIN the glyph box  (BAR_H - 2 >= UI_FONT_CELL_H - 1), and
 *   it must not touch the next row's ink (BAR_H - 2 <= ROW_H - 2). */
#define PDNA_FILT_Y0        14
#define PDNA_FILT_ROW_H      9
#define PDNA_FILT_VIS       15                /* rows in the window                   */
/* #409: pick_rows' footer (pdna_pick.c). 38 glyphs at 8 px (sys8) overran the 240-px screen with search + sort
 * ("...SEL find  ST" was the last thing visible); it is drawn proportional, ui_ptext_fit into PDNA_PICKROWS_FOOT_W. */
#define PDNA_PICKROWS_FOOT_FMT   "A pick L/R page %s%sB back"
#define PDNA_PICKROWS_FOOT_FIND  "SELECT find "
#define PDNA_PICKROWS_FOOT_SORT  "START sort "
/* B567 f2-14: the dex and move pickers' footers. One space between the hints here and in the item and
 * list footers: with two they are 10-15 px wider than the 232 px row. */
#define PDNA_DEX_ENTRY_FOOT      "L/R entry  A seen/caught  B back"
#define PDNA_DEX_ENTRY_FOOT_RO   "L/R entry  B back"
#define PDNA_DEX_FOOT            "A open L/R view START filter SELECT find B back"
#define PDNA_MOVE_FOOT           "A pick L/R type START sort SELECT find B back"
#define PDNA_PICKROWS_FOOT_X     4
#define PDNA_PICKROWS_FOOT_W     232
#define PDNA_REC_SUM_FOOT        "A export  SEL import  L/R page  B back"
#define PDNA_EXPORT_WHERE        "Open it from START > Bank."
/* ---- P450-S5a: the map lists (source/pdna_maplist.c, pdna_map.c) --------------------------------
 * MAP-LISTS-DESIGN section 4. Every string has a tests/host_textfit_test.c entry. The two map-screen words are
 * drawn by the HUD's tte font (8 px/glyph, <= 29 glyphs); the menu rows and the notes are proportional
 * (ui_ptext_fit into PDNA_ML_TEXT_W). The menu's footer is pick_rows' own (PDNA_PICKROWS_FOOT_FMT). */
#define PDNA_ML_TITLE           "MAP LISTS"
#define PDNA_ML_ROW_ITEMS       "Items %d  taken %d"            /* list 0: count, then how many are taken            */
#define PDNA_ML_ROW_HIDDEN      "Hidden items %d  taken %d"
#define PDNA_ML_ROW_TRAINERS    "Trainers %d  beaten %d"
#define PDNA_ML_ROW_PEOPLE      "People %d  hidden %d"
#define PDNA_ML_PEOPLE_NOTE     "Only people the game can hide are listed."
#define PDNA_ML_PROGRESS_FMT    "Reading the ROM %d/%d"
#define PDNA_ML_FULL            "List full: this ROM has too many entries."
#define PDNA_ML_HUD_START       "START lists"                   /* map HUD, empty tile (8 px glyphs, x=4)            */
#define PDNA_ML_HUD_NPC_FMT     "NPC g%-3u mv%-2u %s"           /* map HUD, a person: gfx, movement, the list's state word      */
#define PDNA_ML_HUD_TRN_FMT     "TRAINER %s g%-3u mv%-2u"       /* map HUD, a trainer: beaten/ready/story gate (8 px glyphs)  */
#define PDNA_ML_HUD_HIDDEN_FMT  "HIDDEN ITEM  %s"                  /* map HUD, cursor on a hidden-item marker (here / taken)      */
#define PDNA_ML_HUD_H_TAKE      "START mark it taken"
#define PDNA_ML_HUD_H_BACK      "START put it back"
#define PDNA_ML_INFO_FOOT       "START lists  B back"           /* map info page, 2nd footer line (8 px glyphs, x=4)  */
#define PDNA_ML_TEXT_X          6
#define PDNA_ML_TEXT_W          228
/* List rows (9 px pitch, PR_ROWH9): name at x=6 (w=98), place at x=106 (w=72), state word at x=180 (w=58). */
#define PDNA_ML_NAME_X          6
#define PDNA_ML_NAME_W          94
#define PDNA_ML_SLIDE_PX_FRAMES 2                                /* B530: the full list's cursor-row name moves 1 px per 2 frames (~ the panel's glyph per 12) */
#define PDNA_ML_SLIDE_ROWS      8                                /* B530: the glyph box's rows (the field refill's height) */
#define PDNA_ML_PLACE_X         102
#define PDNA_ML_PLACE_W         70
#define PDNA_ML_STATE_X         174
#define PDNA_ML_STATE_W         64
/* ---- P450-S5b: the lists, the chooser (SELECT) and the jump -------------------------------------
 * Guy 2026-11-30 (ask-4503, design 4b): LEFT/RIGHT step the lists, SELECT opens one small chooser (the list, then that
 * list's filter lines), L/R page by 15, START goes to that spot (ask-4504), B goes back. A only moves the cursor
 * until S6 gives it the switch.
 * The list footer replaces pick_rows' generic one through PickRowsEx.foot; every other picker keeps its footer. */
#define PDNA_ML_LIST_FOOT       "<> list  SEL filter  START go  B back"
#define PDNA_ML_MENU_FOOT       "A open  B back"
#define PDNA_ML_CHOOSE_FOOT     "A change  B done"
#define PDNA_ML_CHOOSE_TITLE    "LIST AND FILTER"
#define PDNA_ML_F_LIST          "List: %s"
#define PDNA_ML_F_SHOW          "Show: %s"
#define PDNA_ML_F_TYPE          "Type: %s"
#define PDNA_ML_F_CLASS         "Class: %s"
#define PDNA_ML_F_SWITCH        "Switch: %s"
#define PDNA_ML_F_WHERE         "Where: %s"
#define PDNA_ML_F_SEARCH        "Search a name: %s"
#define PDNA_ML_F_SEARCH_NONE   "-"
#define PDNA_ML_SEARCH_MAX      15                              /* osk_search buffer is 16 */
#define PDNA_ML_V_ALL           "all"
#define PDNA_ML_V_GROUND        "on the ground"                 /* Items/Hidden: Show */
#define PDNA_ML_V_TAKEN         "picked up"
#define PDNA_ML_V_READY         "ready"                         /* Trainers: Show */
#define PDNA_ML_V_BEATEN        "beaten"
#define PDNA_ML_V_SHOWN         "shown"                         /* People: Show */
#define PDNA_ML_V_HIDDEN        "hidden"
#define PDNA_ML_V_T_ITEMS       "Items"                         /* Type: pk_pocket_name's words */
#define PDNA_ML_V_T_BALLS       "Poke Balls"
#define PDNA_ML_V_T_BERRIES     "Berries"
#define PDNA_ML_V_T_TMHM        "TMs & HMs"
#define PDNA_ML_V_T_KEY         "Key Items"
#define PDNA_ML_V_T_OTHER       "Other"
#define PDNA_ML_V_C_PLAIN       "plain"                         /* Trainers: Class */
#define PDNA_ML_V_C_STORY       "story"
#define PDNA_ML_V_C_GATED       "gated"
#define PDNA_ML_V_S_SWITCH      "switchable"                    /* People: Switch */
#define PDNA_ML_V_S_FIXED       "fixed"
#define PDNA_ML_V_W_GAME        "whole game"
#define PDNA_ML_V_W_MAP         "this map"
#define PDNA_ML_S_HERE          "here"                          /* row state words */
#define PDNA_ML_S_TAKEN         "taken"
#define PDNA_ML_S_READY         "ready"
#define PDNA_ML_S_BEATEN        "beaten"
#define PDNA_ML_S_SHOWN         "shown"
#define PDNA_ML_S_HIDDEN        "hidden"
#define PDNA_ML_S_GATE          "story gate"
#define PDNA_ML_S_RESETS        "game resets"
#define PDNA_ML_S_TEMP          "temp"
#define PDNA_ML_SEARCHING_FMT   "Searching %d/%d"               /* People search progress (32-row brackets) */
#define PDNA_ML_NO_ROWS         "No entries match this filter."
#define PDNA_ML_ROWS_X          6
#define PDNA_ML_ROWS_W          226                             /* a chooser line */
#define PDNA_ML_SEARCH_PROMPT   "Search a name"
#define PDNA_ML_FILTERED_SUFFIX " (filtered)"
/* Byte offsets of MapViewState.cx / .cy (int each) in pdna_map.c's s_mv, for the shot chains' expect_sym.
 * pdna_map.c _Static_asserts them against offsetof. */
#define PDNA_MV_OFF_CX          68
#define PDNA_MV_OFF_CY          72
#define PDNA_MV_OFF_GROUP       9     /* the shot chain reads these (P450-S5b F2); asserted in pdna_map.c */
#define PDNA_MV_OFF_NUM         10
#define PDNA_MV_OFF_CARRYING    124
/* P450-S5c: the see-through panel (MAP-LISTS-DESIGN 4b). Text is the HUD's fixed 8x8 font on BG0 (tte), so the
 * widths are glyph counts: the panel is PDNA_ML_PANEL_COLS cells (112 px) wide and the bottom bar 30 cells. */
#define PDNA_ML_PANEL_PX        112                              /* WIN0 right edge while the panel is open          */
#define PDNA_ML_PANEL_Y0        16                               /* first list row (lines 0 and 1 are the heads)       */
#define PDNA_ML_PANEL_ROWS      14
#define PDNA_ML_PANEL_REST      15                               /* frames the cursor rests before another map loads  */
#define PDNA_ML_PANEL_FOOT      "<> list SEL filter ST go B"     /* bottom bar line 3, 8-px glyphs, x=4              */
#define PDNA_ML_BAR_COLS        29                               /* the bar's text budget in glyphs (HUD lines are 29-30) */
_Static_assert(sizeof(PDNA_ML_PANEL_FOOT) - 1 <= PDNA_ML_BAR_COLS, "the panel footer must fit the bottom bar");
#define PDNA_ML_F_VIEW          "View: %s"
#define PDNA_ML_V_VIEW_PANEL    "panel"
#define PDNA_ML_V_VIEW_FULL     "full screen"
/* P450-S6: the A switch (MAP-LISTS-DESIGN 4, 5). Footers with A on an Omega cart; the old START-only strings stay for a
 * read-only cart. The dialogs draw in BOTH views, so every body line is at most 28 glyphs (the panel's 8 px font at x=8). */
#define PDNA_ML_LIST_FOOT_SW    "A on/off  START go  SEL filter  <> list  B back"
#define PDNA_ML_PANEL_FOOT_SW   "A on/off ST go <> list SEL"
#define PDNA_ML_DLG_COLS        28
#define PDNA_ML_DLG_YES         "A switch   B cancel"
#define PDNA_ML_DLG_GIVE        "A give again   B cancel"   /* B509-F1: the re-give confirms (CAUTION, REALLY?) */
#define PDNA_ML_DLG_OK          "A ok"
#define PDNA_ML_DLG_RO_T        "READ-ONLY"
#define PDNA_ML_DLG_RO_L        "Cannot switch flags."
#define PDNA_ML_DLG_NO_T        "CAN'T SWITCH"
#define PDNA_ML_DLG_PEOPLE_T    "STORY FLAG"
#define PDNA_ML_DLG_PEOPLE_1    "The story also uses this"
#define PDNA_ML_DLG_PEOPLE_2    "flag. Switching it may"
#define PDNA_ML_DLG_PEOPLE_3    "break an event."
#define PDNA_ML_DLG_PEOPLE_2H   "flag. Hiding them now can"      /* B548f4: the switch would HIDE a person (25 columns) */
#define PDNA_ML_DLG_PEOPLE_3H   "freeze a later scene."          /* (21 columns) */
#define PDNA_ML_DLG_OBJECT_T    "STORY OBJECT"
#define PDNA_ML_DLG_OBJECT_1    "This ball is part of an"
#define PDNA_ML_DLG_OBJECT_2    "event. Putting it back may"
#define PDNA_ML_DLG_OBJECT_3    "repeat the event."
#define PDNA_ML_DLG_TRAINER_T   "STORY TRAINER"
#define PDNA_ML_DLG_READY_1     "Beating this trainer again"      /* beaten -> ready */
#define PDNA_ML_DLG_READY_2     "re-runs story events"
#define PDNA_ML_DLG_READY_3     "(badge, gym state)."
#define PDNA_ML_DLG_READY_3B    "(badge state)."                 /* B548f2-F4: the parenthesis names only what the win changes */
#define PDNA_ML_DLG_READY_3G    "(gym state)."
#define PDNA_ML_DLG_READY_2N    "re-runs story events."          /* neither a badge nor a gym: no parenthesis */
#define PDNA_ML_DLG_BEATEN_1    "Marking this trainer beaten"     /* ready -> beaten */
#define PDNA_ML_DLG_BEATEN_2    "skips the badge and story"
#define PDNA_ML_DLG_BEATEN_3    "events of the win."
#define PDNA_ML_DLG_BEATEN_2N   "skips the story"                 /* B548f2-F4: the win has no badge */
#define PDNA_ML_DLG_SHARED_T    "SHARED FLAG"                     /* a free row whose flag other rows share: asks, names the count */
#define PDNA_ML_DLG_SHARED_1    "One flag covers many rows."
#define PDNA_ML_DLG_SHARE       "%d more share this flag."
#define PDNA_ML_DLG_TEMP_1      "The game clears this flag"
#define PDNA_ML_DLG_TEMP_2      "on every map load, so it"
#define PDNA_ML_DLG_TEMP_3      "can't be switched."
#define PDNA_ML_DLG_RESET_1     "A map's load script"
#define PDNA_ML_DLG_RESET_2     "rewrites this flag, so a"
#define PDNA_ML_DLG_RESET_3     "switch would not last."
#define PDNA_ML_DLG_GATE_1      "The story decides this"
#define PDNA_ML_DLG_GATE_2      "fight, not this flag, so"
#define PDNA_ML_DLG_GATE_3      "it can't be switched."
/* B509-L3: the A2 panel (Guy 2026-12-09: "looks very good. i approve"; docs/B509-lanes/mockups/A2-real-res-sheet.png). No card
 * fill: the map shows through dimmed, the text is ink only, 8x8 cells. Line 0 tab line, 1 "THIS MAP n here", 2 the place, 4..8 the
 * rows (a dot, or the amber ">", in cell 0; the name in cells 1..9; the state word in cells 11..15), 10..13 the detail lines, 18 and 19
 * the legend. Every width is a glyph count and is pinned by tests/host_mlpanelfmt_test.c. */
#define PDNA_A2_COLS            16                               /* the panel's cells (128 px)                        */
#define PDNA_A2_NAME            9                                /* name cells (cells 1..9)                           */
#define PDNA_A2_SLIDE_PAUSE     60                               /* B520: the cursor row's long name waits 60 frames at each end */
#define PDNA_A2_SLIDE_STEP      12                               /* ...and moves one glyph per 12 frames (Guy 2026-12-14)  */
#define PDNA_A2_STATE_COL       11                               /* the state word's first cell                       */
#define PDNA_A2_STATE           5                                /* "ready" "today" "fixed" "shown" "hid"             */
#define PDNA_A2_ROW0            4                                /* first list row (text line)                        */
#define PDNA_A2_ROWS            5
#define PDNA_A2_DETAIL0         10                               /* first detail line; the A word is on line 13       */
#define PDNA_A2_ACT_LINE        13
#define PDNA_A2_LEGEND0         18                               /* the two legend lines (text lines 18 and 19)       */
#define PDNA_A2_DIM_W           128                              /* the dimmed rectangle: 128 x 144, then the legend strip */
#define PDNA_A2_DIM_H           144
#define PDNA_A2_LEG_COLS        30
#define PDNA_A2_LEG1_A          "A"                               /* legend line 1: key, word, key, word, key, word (cyan keys)    */
#define PDNA_A2_LEG1_A_W        "switch"
#define PDNA_A2_LEG1_A_RO       "info"                            /* a read-only cart: A only explains                */
#define PDNA_A2_LEG1_B          "B"
#define PDNA_A2_LEG1_B_W        "back"
#define PDNA_A2_LEG1_S          "START"
#define PDNA_A2_LEG1_S_W        "go there"
#define PDNA_A2_LEG2_G          "<>"
#define PDNA_A2_LEG2_G_W        "group"
#define PDNA_A2_LEG2_F          "SEL"
#define PDNA_A2_LEG2_F_W        "filter"
#define PDNA_A2_LEG2_P          "L/R"
#define PDNA_A2_LEG2_P_W        "page"
#define PDNA_A2_HEAD_MAP        "THIS MAP %d here"
#define PDNA_A2_HEAD_GAME       "WHOLE GAME %d"
#define PDNA_A2_TAB_FMT         "< %s %d/%d >"
/* the state words, <= PDNA_A2_STATE glyphs: the full-screen lists keep their long words */
#define PDNA_A2_W_HID           "hid"
#define PDNA_A2_W_TODAY         "today"
#define PDNA_A2_W_FIXED         "fixed"
#define PDNA_ML_S_GIVEN_HUD     "given today"                     /* the map HUD's word for a daily gift row already given */
#define PDNA_A2_NONE            "nothing here"
#define PDNA_A2_NOSW            "A=read-only"
/* the detail lines (<= PDNA_A2_COLS glyphs each) */
#define PDNA_A2_D_ITEM          "Item:"
#define PDNA_A2_D_HIDDEN        "Hidden item:"
#define PDNA_A2_D_TRAINER       "Trainer:"
#define PDNA_A2_D_PERSON        "Person:"
#define PDNA_A2_D_GROUND        "on the ground."
#define PDNA_A2_D_PICKED        "picked up."
#define PDNA_A2_D_READY         "ready to battle."
#define PDNA_A2_D_BEATEN        "beaten."
#define PDNA_A2_D_SHOWN         "shown."
#define PDNA_A2_D_HIDDEN_NOW    "hidden."
#define PDNA_A2_D_STORY         "Story-linked:"
#define PDNA_A2_D_ASKS          "asks first."
#define PDNA_A2_D_DAILY         "Daily gift:"
#define PDNA_A2_D_GIVEN_TODAY   "given today."
#define PDNA_A2_D_CAN_GIVE      "ready to give."
#define PDNA_A2_D_ONCE          "One-time gift:"
#define PDNA_A2_D_GIVEN         "given."
#define PDNA_A2_D_NOT_GIVEN     "not given yet."
#define PDNA_A2_D_TEMP          "Temp flag:"
#define PDNA_A2_D_RESET         "Map-script flag:"
#define PDNA_A2_D_GATE          "Story gate:"
#define PDNA_A2_D_FIXED         "Always here:"
#define PDNA_A2_D_STORYGIFT     "Story gift:"
#define PDNA_A2_D_NOSWITCH      "no switch."
#define PDNA_A2_A_SWITCH        "A=switch"
#define PDNA_A2_A_RESET         "A=reset lock"
#define PDNA_A2_A_MARK          "A=mark given"
#define PDNA_A2_A_AGAIN         "A=give again"
#define PDNA_A2_A_EXPLAIN       "A=explain"
/* B513-R: a Gen-2 fruit tree is a daily-gift row with its own words (a tree grows fruit; it is not a person) */
#define PDNA_A2_D_TREE          "Fruit tree:"
#define PDNA_A2_D_PICKED_TODAY  "picked today."
#define PDNA_A2_D_HAS_FRUIT     "has fruit."
#define PDNA_A2_A_MARK_PICKED   "A=mark picked"
#define PDNA_A2_A_REGROW        "A=fruit again"
#define PDNA_A2_D_TREE_HELP     "Grow back daily."   /* B526: the tree row's help line (16 cells, the panel width) */
/* B509-L3 dialogs: <= PDNA_ML_DLG_COLS glyphs a line */
#define PDNA_ML_DLG_DAILY_T     "DAILY GIFT"
#define PDNA_ML_DLG_DAILY_1     "This person gives one"
#define PDNA_ML_DLG_DAILY_2     "gift a day."
#define PDNA_ML_DLG_DAILY_3     "They give again today."   /* the row shows given: A resets the lock */
#define PDNA_ML_DLG_DAILY_3M    "Its gift shows as given."  /* the row shows ready: A marks it given */
#define PDNA_ML_DLG_TREE_T      "FRUIT TREE"
#define PDNA_ML_DLG_TREE_1      "Berries grow back daily."   /* B526: Guy 2026-12-15 tree wording */
#define PDNA_ML_DLG_TREE_2      "One pick per tree a day."
#define PDNA_ML_DLG_TREE_3      "It has fruit again today."   /* the row shows picked: A regrows it */
#define PDNA_ML_DLG_TREE_3M     "Its fruit shows as picked."  /* the row shows ready: A marks it picked */
#define PDNA_ML_DLG_CAUTION_T   "CAUTION"
#define PDNA_ML_DLG_ONCE_1      "They will give it again."
#define PDNA_ML_DLG_ONCE_2      "The bag gains one more."
#define PDNA_ML_DLG_ONCE_3      "A again undoes it."
#define PDNA_ML_DLG_MON_1       "This gives another Pokemon."
#define PDNA_ML_DLG_MON_2       "A full party sends it to"
#define PDNA_ML_DLG_MON_3       "the PC."
#define PDNA_ML_DLG_SURE_T      "REALLY?"
#define PDNA_ML_DLG_SURE_1      "One more Pokemon in your"
#define PDNA_ML_DLG_SURE_2      "save. A again undoes it"
#define PDNA_ML_DLG_SURE_3      "before you leave the map."
#define PDNA_ML_DLG_FIXED_T     "ALWAYS HERE"
#define PDNA_ML_DLG_FIXED_1     "This person has no hide"
#define PDNA_ML_DLG_FIXED_2     "flag, so there is nothing"
#define PDNA_ML_DLG_FIXED_3     "to switch."
#define PDNA_ML_DLG_NOGIFT_1    "Giving this again would"
#define PDNA_ML_DLG_NOGIFT_2    "replay or rewind part of"
#define PDNA_ML_DLG_NOGIFT_3    "the story."
/* Byte offsets into pdna_maplist.c's s_ml for the shot chains (asserted there against offsetof). */
#define PDNA_ML_OFF_OPENS       0     /* u32: how many times a list was (re)built; A must not move it */
#define PDNA_MV_OFF_SB1         116   /* MapViewState.sb1 (pointer); the sw chain reads the flag byte through it */
#define PDNA_MV_OFF_ZOOM        76    /* MapViewState.zoom (int); asserted in pdna_map.c */
#define PDNA_ML_PROG_Y          76                               /* the progress line's y while scanning            */
#define PDNA_FILT_BAR_X      2
#define PDNA_FILT_BAR_W    236
#define PDNA_FILT_BAR_DY   (-1)               /* bar top, relative to the text row     */
#define PDNA_FILT_BAR_H      9
/* Where a row's text starts. filter_menu / dex_menu / item_filter_menu spelled this as a
 * bare 8 at eight call sites while the constant sat here read by nobody — a decoy that
 * looked like coverage. They read it now, so the two width checks below are real. */
#define PDNA_FILT_TEXT_X     8
/* A type row shows a colour chip first and the filter name after it. type_chip() paints
 * PDNA_FILT_CHIP_W px from PDNA_FILT_TEXT_X; the name starts PDNA_FILT_CHIP_DX along, so
 * the gap between them is CHIP_DX - CHIP_W and must not go negative. */
#define PDNA_FILT_CHIP_W    26
#define PDNA_FILT_CHIP_DX   32
/* VERTICAL placement of that chip, and it is deliberately not a second pair of numbers:
 * the chip IS the row's highlight bar, drawn narrow. Every list that paints a type chip
 * (filter_menu, dex_menu, pick_move's mv_row) backs its rows with a rect at
 * y + BAR_DY of height BAR_H, and a row may not paint outside the rect its own
 * background wipe covers — see pdna_pick.c's ROW REPAINT RULE. The chip used to be a
 * literal `9` at `y`, i.e. y..y+8 against a bar of y-1..y+7: its LAST scanline sat in
 * the NEXT row's rect, so the next row's wipe ate it and chips rendered 8 px tall
 * everywhere except the bottom of the window. Tying the two together here means a future
 * edit to the bar moves the chip with it and cannot re-open that gap. */
#define PDNA_FILT_CHIP_DY   PDNA_FILT_BAR_DY
#define PDNA_FILT_CHIP_H    PDNA_FILT_BAR_H
/* The bar's right border column is the ink budget for a row. */
#define PDNA_FILT_ROW_W  (PDNA_FILT_BAR_X + PDNA_FILT_BAR_W - PDNA_FILT_TEXT_X)

/* MOVE PICKER (source/pdna_pick.c pick_move / mv_row): the same PDNA_FILT_Y0/ROW_H/
 * BAR_* geometry as the two filter lists above -- mv_row wipes+highlights the identical
 * rect (BACKLOG #36 item 7 moved it off a coincidentally-equal `14 + i*9` / `(2,y-1,236,9)`
 * literal pair onto these names) -- but a SHORTER window: pick_move draws a stat detail
 * panel below the list (PDNA_MV_DETAIL_Y..+58), so it only fits PDNA_MV_VIS rows where
 * the filter lists fit the taller PDNA_FILT_VIS. Named here (not left as bare 9/92 in
 * pdna_pick.c) so a future PDNA_FILT_ROW_H change is checked against THIS boundary too,
 * not just the filter lists' own footer -- the exact class of gap host_textfit_test's
 * "filter list last row ink" check exists to catch for the other two lists. */
#define PDNA_MV_VIS          8                /* rows in pick_move's window (BACKLOG #329: 9 put row 8's ink at y=86..93, 2 px under the panel's top border at 92 -- the selected row came out half-cut) */
#define PDNA_MV_DETAIL_Y    92                /* top of the stat detail panel below it */
/* These lists put their hint TWO rows below UI_FOOTER_Y, not on it (nothing pops up over
 * them, so they can use the whole band). Named so the host test can assert it is still
 * inside the footer band and still on screen. */
#define PDNA_FILT_FOOTER_Y 152
#define PDNA_FILT_FOOT     "A pick  U/D/L/R move  B back"
#define PDNA_IFILT_FOOT    "A pick  U/D move  B back"
/* The one row of these lists that is a FIXED string rather than a species/type/item name
 * out of a table the host cannot see. It is also the widest, which is why it is the one
 * pinned here. */
#define PDNA_FILT_SORT_FMT   "Sort: %s"
#define PDNA_FILT_SORT_DEX   "No. (dex)"
#define PDNA_FILT_SORT_ID    "No. (id)"       /* the item list sorts by item id       */
#define PDNA_FILT_SORT_NAME  "A-Z (name)"
#define PDNA_FILT_SORT_REGION "Region"        /* the met-location list's third order   */
#define PDNA_FILT_SORT_VALUES(X) \
  X(PDNA_FILT_SORT_DEX) X(PDNA_FILT_SORT_ID) X(PDNA_FILT_SORT_NAME) X(PDNA_FILT_SORT_REGION)
#define PDNA_FILT_MARKALL    "Mark all..."    /* dex_menu's bulk-edit row             */

/* PICK_ROWS 24x24-icon row preset (BACKLOG #107, pick_rows' PR_ROWH26 option, source/
 * pdna_pick.c): 26 px pitch, panel height 25 -- no shared-scanline overlap with the
 * next row (25 < 26, unlike the 9-on-8 FILT geometry above), so invariant (2) of the
 * ROW REPAINT RULE does not apply here. Named for pdna_contest.c's donor picker (the
 * mon list's icon column, mon_row) -- the first REAL caller of pick_rows' icon-row
 * preset (list_pick's own icon path had zero live callers and was removed rather than
 * kept as an unresolvable stack-guard blind spot; see pdna_pick.c's lp_row comment). */
#define PDNA_PR_ICON_ROWH     26
#define PDNA_PR_ICON_PANEL    (PDNA_PR_ICON_ROWH - 1)   /* 25 */
#define PDNA_PR_ICON_X         4
#define PDNA_PR_ICON_W        24                         /* == ITEM_ICON_W/H, item_icons.h --
                                                            * ui_icon_scaled() downscales the
                                                            * native 32x32 mon icon to fit    */
#define PDNA_PR_ICON_TEXT_X   32
#define PDNA_PR_ICON_TEXT_DY   8
#define PDNA_PR_ICON_MAXCOLS  24                         /* ui_truncate() column budget --
                                                            * 32 + 24*8 = 224 <= UI_SCR_W(240) */

/* The ITEM filter list keeps a BORDERED box, which is why its numbers differ: ui_panel's
 * bottom rule sits at y+h-2, so height 12 from y-2 puts it at y+8, one pixel clear of
 * the 8-row text, and an 11 px pitch keeps the next row's ascenders out of the fill. */
#define PDNA_IFILT_Y0       14
#define PDNA_IFILT_ROW_H    11
#define PDNA_IFILT_BOX_DY  (-2)
#define PDNA_IFILT_BOX_H    12
#define PDNA_IFILT_NCAT      6                /* All, Items, Key items, Balls, TMs, Berries */
#define PDNA_IFILT_ROWS     (2 + PDNA_IFILT_NCAT)   /* Sort + Game + the categories   */

/* ---------------------------------------------------------------------------
 * BALL picker (source/pdna_pick.c)
 *
 * The ball field used to TOGGLE through the twelve balls one press at a time. It is a
 * list now, borrowing the item picker's split-view geometry (24 px icon + name + blurb)
 * so there is one list idiom rather than a new one — and it degrades to name-only in the
 * artless build, where item_icon_for returns NULL for everything. The met-location list
 * below borrows the same idiom for the same reason.
 *
 * Every fixed string below is measured by tests/host_textfit_test.c: this screen family
 * clips silently. */
/* A ball row is a 24 px item icon plus the name and its blurb, so the pitch has to
 * clear the icon (ROW_H - 2 >= ITEM icon height) and the last row has to stop above the
 * note. Four rows of twelve balls is the item picker's split-view density. */
#define PDNA_BALL_Y0        14
#define PDNA_BALL_ROW_H     26
#define PDNA_BALL_VIS        4
#define PDNA_BALL_ICON_X     6
#define PDNA_BALL_TEXT_X    36
#define PDNA_BALL_NAME_DY    4                /* name baseline inside the row          */
#define PDNA_BALL_DESC_DY   14                /* blurb, one proportional line under it  */
#define PDNA_BALL_NOTE_Y   126
#define PDNA_BALL_RULE_Y   147
#define PDNA_BALL_TITLE     "POKE BALL"
#define PDNA_BALL_TITLE_FMT "%s  %d/%d"
#define PDNA_BALL_FOOT      "A pick  U/D move  B cancel"
#define PDNA_BALL_NOTE      "Gen 3 has a 4-bit ball id: these 12"



/* ---------------------------------------------------------------------------
 * MET-LOCATION list + its filter menu, and the REGION chooser (source/pdna_pick.c)
 *
 * The met location used to step ±1 through 256 ids. It is a list over gen3_places.c now:
 * 16 sys8 rows of "%3d %s" at an 8 px pitch, like list_pick's text mode, with the item
 * filter menu's bordered-box geometry behind START. */
#define PDNA_LOC_Y0         14
#define PDNA_LOC_ROW_H       8
#define PDNA_LOC_VIS        16                /* 14 + 15*8 + 7 = 141, clear of the rule */
#define PDNA_LOC_TEXT_X      6
/* The selection panel's rect, relative to the row's text baseline. Named (they were two
 * literals inside ml_row) so the host test can see that this rect is ONE PIXEL TALLER
 * THAN ITS OWN PITCH: rows -1..7 against a next-row top of ROW_H + SEL_DY = 7, i.e. one
 * shared scanline. That is legal only under pdna_pick.c's ROW REPAINT RULE, which makes
 * the selected row paint last on every path so it always wins that scanline. Unlike the
 * IFILT box's shared scanline this one is INSIDE the glyph box (7 < UI_ROW_H) -- see
 * lp_row's comment for the descender consequence and what widening it would cost. */
#define PDNA_LOC_SEL_DY    (-1)
#define PDNA_LOC_SEL_H       9
#define PDNA_LOC_PAGE       10                /* L/R jump, same as list_pick's         */
#define PDNA_LOC_ROW_COLS   28                /* ui_truncate budget for "%3d %s"       */
#define PDNA_LOC_HDR_COLS   29                /* ui_truncate budget for the header     */
#define PDNA_LOC_RULE_Y    148
/* Header: HDR_FMT(region, game, sort, count). The FULL names ("All regions", "FireRed/LG",
 * "A-Z (name)") add up to 41 columns, which ui_truncate cut back to "MET All regions/
 * Emerald No. ~" — legal, visibly clipped, and useless: the count and the sort both went.
 * So the header uses SHORT tags and the filter menu keeps the long names. The tags live
 * here as X-macros so pdna_pick.c and the host test index the same table, and the test
 * formats every combination. Worst case is "MET Sevii/FRLG A-Z 217" = 22 columns. */
#define PDNA_LOC_HDR_FMT    "MET %s/%s %s %d"
#define PDNA_LOC_RGN_TAGS(X)  X("All") X("Hoenn") X("Kanto") X("Sevii") X("Spec")
#define PDNA_LOC_GAME_TAGS(X) X("All") X("RS") X("E") X("FRLG")
#define PDNA_LOC_SORT_TAGS(X) X("No.") X("A-Z") X("Rgn")
#define PDNA_LOC_FOOT       "A pick  SELECT find  START sort  B back"
#define PDNA_LOC_EMPTY      "No place matches. START to widen."
#define PDNA_SPEC_FOOT      "A pick  L/R filter  START sort  SEL find  B back"   /* the species list */
/* The location filter menu reuses the item filter's bordered-box geometry; it has Sort +
 * Game rows plus one row per region and an "All regions" row. */
#define PDNA_LFILT_NRGN      5                /* All, Hoenn, Kanto, Sevii, Special     */
#define PDNA_LFILT_ROWS     (2 + PDNA_LFILT_NRGN)
#define PDNA_LFILT_ALL      "All regions"
#define PDNA_LFILT_GAME_FMT "Game: %s"
#define PDNA_LFILT_TITLE    "MET FILTER / SORT"

/* The REGION row of the edit list opens this one-screen chooser, and picking a region
 * then drops straight into the location list scoped to it. */
#define PDNA_RGN_TITLE      "REGION"
#define PDNA_RGN_FOOT       "A pick  U/D move  B cancel"
#define PDNA_RGN_NOTE       "Region scopes the place list"
#define PDNA_RGN_Y0         20
#define PDNA_RGN_ROW_H      16
#define PDNA_RGN_TEXT_X      8
#define PDNA_RGN_NOTE_Y    140
#define PDNA_RGN_RULE_Y    148
/* "%-12s %3d": the region name padded to the longest ("Sevii Isles"), then how many
 * places it offers THIS origin game — 0 says out loud that a FireRed record has no
 * Hoenn to have been met in. */
#define PDNA_RGN_ROW_FMT    "%-12s %3d"

/* ---------------------------------------------------------------------------
 * EDIT field list (source/pdna_edit.c): label column starts at PDNA_EDIT_LBL_X and the
 * value column at PDNA_EDIT_VAL_X, so a label has (VAL_X - LBL_X) px and a value has
 * (UI_SCR_W - VAL_X). The value is ui_truncate'd to PDNA_EDIT_VAL_COLS, the label is
 * NOT — a label that overruns silently paints into the value column. Both new labels
 * ("Max PP n", "Region") and the max-PP value format are therefore pinned here. */
#define PDNA_EDIT_LBL_X       6
#define PDNA_EDIT_VAL_X     118
#define PDNA_EDIT_VAL_COLS   15               /* (240-118)/8 = 15 */
#define PDNA_EDIT_LBL_W     (PDNA_EDIT_VAL_X - PDNA_EDIT_LBL_X)
#define PDNA_EDIT_MAXPP_LBL(n)  "Max PP " #n
#define PDNA_EDIT_REGION_LBL    "Region"
/* Contest ribbon rank rows (BACKLOG #60) — the longest labels the field list has: */
/* B525 status condition (source/status_cond.h): one short-tag form in every view. */
#define PDNA_EDIT_LBL_STATUS     "Status"
#define PDNA_ST_NONE_TAG         "-"      /* editor value on a box record / egg (no status field) */
#define PDNA_SUM_ST_DX           104      /* Gen-3 SKILLS card: tag x offset on the Level row */
#define PDNA_SUM_ST_W            34       /* its registered hit width (4 chars of the 8 px font fit) */
/* B541 (Guy 2026-12-16): the box panel's status tag sits ON the Lv line (4,106), right after the level text. The
 * line is drawn in the proportional face (form c: sys8 "Lv100 M" ends at x=60, no 4-glyph tag fits after it; the
 * proportional "Lv100 M" is 39 px, ends x=43). The tag starts PDNA_BOX_ST_GAP px after the pen and must end at or
 * before PDNA_BOX_ST_EDGE (the panel edge, PANEL_W 76 less 2). */
#define PDNA_BOX_LV_X            4
#define PDNA_BOX_LV_Y            106
#define PDNA_BOX_ST_GAP          4
#define PDNA_BOX_ST_EDGE         74
#define PDNA_EDIT_RIB_COOL_LBL   "Cool Ribbon"
#define PDNA_EDIT_RIB_BEAUTY_LBL "Beauty Ribbon"
#define PDNA_EDIT_RIB_CUTE_LBL   "Cute Ribbon"
#define PDNA_EDIT_RIB_SMART_LBL  "Smart Ribbon"
#define PDNA_EDIT_RIB_TOUGH_LBL  "Tough Ribbon"
/* "35  Ups 3": the derived maximum, then the PP-Up count that bought it. */
#define PDNA_EDIT_MAXPP_FMT     "%u  Ups %u"
#define PDNA_EDIT_FOOT          "<> change  L/R jump  A pick  B back  START save"

/* ---------------------------------------------------------------------------
 * The Game Boy mon editor screen (source/pdna_gbedit.c) and the persist-path popups
 * it and source/pdna_gen12.c's gb_edit_hook/gb_edit_persist show -- pinned here so
 * tests/host_textfit_test.c can measure every one against the real font.
 *
 * confirm()'s dynamic prose block draws, in order: an optional issue sentence
 * (ui_ptext_wrap, <=2 lines), an optional "write anyway?" line (1 line, only when the
 * issue line drew), an optional stale-stats sentence (ui_ptext_wrap, <=2 lines) --
 * worst case 2+1+2 = 5 lines at PDNA_GBEDIT_CONFIRM_LINE_H px each. That pushes the
 * "A = write" / "B = cancel" lines low enough to reach y=131, which collided with the
 * old footer at y=128/138 -- so the footer moved to PDNA_GBEDIT_BAK_Y1/Y2 (134/144;
 * nothing else is drawn below it and UI_SCR_H is 160, so there is room). */
#define PDNA_GBEDIT_TITLE          "EDIT GB POKEMON"
#define PDNA_GBEDIT_CONFIRM_TITLE  "Write to the save?"
#define PDNA_GBEDIT_CONFIRM_W      216            /* x=20 -> ends at 236, screen is 240 */
#define PDNA_GBEDIT_CONFIRM_LINE_H 10              /* = UI_ROW_H (8) + 2                */
#define PDNA_GBEDIT_CONFIRM_MAXLN  2
#define PDNA_GBEDIT_CONFIRM_Y0     56              /* first dynamic line's y            */
#define PDNA_GBEDIT_CONFIRM_GAP    12              /* after "write anyway?" / after stale */
#define PDNA_GBEDIT_AB_DY1          4              /* "A = write" y, relative to the block end */
#define PDNA_GBEDIT_AB_DY2         16              /* "B = cancel" y, relative to the block end */
#define PDNA_GBEDIT_WRITE_ANYWAY   "The game may not accept it. Write anyway?"
#define PDNA_GBEDIT_A_WRITE        "A = write (two copies)"
#define PDNA_GBEDIT_B_CANCEL       "B = cancel"
#define PDNA_GBEDIT_BAK_L1         "A checked copy comes first,"
#define PDNA_GBEDIT_BAK_L2         "new save verified on write."
#define PDNA_GBEDIT_BAK_Y1         134
#define PDNA_GBEDIT_BAK_Y2         144
/* G1 review LOW-6 (2026-09-08): gbedit_confirm_keep()'s own title/verbs --
 * Gen 3's OWN create-flow wording, pdna_summary.c's confirm_keep(), verbatim
 * (that function's own three literals are not shared macros either; these
 * are an independent byte-for-byte copy, not a cross-file #include). Same
 * panel positions as PDNA_GBEDIT_CONFIRM_TITLE/A_WRITE/B_CANCEL. */
#define PDNA_GBEDIT_KEEP_TITLE     "Keep this Pokemon?"
#define PDNA_GBHOF_DISCARD_TITLE   "Discard changes?"       /* HoF EDIT MON: A = discard, B = stay (b194 review) */
#define PDNA_GBEDIT_KEEP_A         "A = write (backup first)"
#define PDNA_GBEDIT_KEEP_B         "B = discard it"

#define PDNA_GBEDIT_BADCHARSET_TITLE "CAN'T STORE THAT"
#define PDNA_GBEDIT_BADCHARSET_L1    "Not in this game's charset:"
#define PDNA_GBEDIT_BADNAME_L1       "The name was refused."
#define PDNA_GBEDIT_MOVE_LATE_TITLE  "NOT IN THIS GAME"
#define PDNA_GBEDIT_MOVE_LATE_L1     "That move is from a later"
#define PDNA_GBEDIT_MOVE_LATE_L2     "generation."
#define PDNA_GBEDIT_MOVE_DUP_TITLE   "ALREADY KNOWN"
#define PDNA_GBEDIT_MOVE_DUP_L1      "This Pokemon has that move"
#define PDNA_GBEDIT_MOVE_DUP_L2      "in another slot."
/* G1 review LOW-1 (2026-09-08): gbedit_adjust_refused()'s GBE_GENDER message --
 * a shiny of a heavily-skewed gender ratio can have no Atk DV that both flips
 * gender AND keeps the sparkle (gbe_flip_gender's own "best < 0" refusal,
 * gb_editor.c). Worded for either direction (not "always male"/"always
 * female" specifically), since either can be the one that is unreachable. */
#define PDNA_GBEDIT_GENDER_LOCKED_TITLE "CAN'T FLIP GENDER"
#define PDNA_GBEDIT_GENDER_LOCKED_L1    "A shiny here can't flip gender."

/* BACKLOG #95 review C2: gbe_flip_shiny's ON path (gb_editor.c) can be forced to move
 * gender when NO Atk DV both turns shiny on and keeps today's gender (some gender
 * ratios have no shiny combination for one of the two sexes). Reported through
 * msg_wait the moment it happens (gbedit_press/gbedit_adjust_checked, pdna_gbedit.c) --
 * NOT stacked into the write confirm screen's own issue/stale prose block, which the
 * textfit worst-case arithmetic above already leaves only 2 px of slack in (any third
 * wrapped block overflows into PDNA_GBEDIT_BAK_Y1). msg_wait's l1/l2 are each a single
 * ui_ptext_fit CLAMP, not a wrap, so the sentence is pre-split across two lines rather
 * than handed to msg_wait whole (which would silently truncate it, the exact failure
 * textfit exists to catch). Two pairs, not one template, because there is no on-device
 * sprintf for "was %s, now %s" and either direction can be the one that is unreachable
 * (same reasoning as GENDER_LOCKED_L1 above). */
/* gbmon C12: with the gender-ratio table this tree actually ships (Gen-3's five ratio
 * bytes read through pk_species_gender_ratio -> g2_gender_from_dv), the shiny Atk-DV
 * search in gb_editor.c's gbe_flip_shiny only ever picks from the 8 candidates with
 * bit 1 set {2,3,6,7,10,11,14,15} -- the minimum is 2, so a species whose FEMALE
 * threshold is dv<=1 (ratio 31, "7:1 male") has NO female candidate and is always
 * forced to male; every other real ratio (63/127/191/225) keeps a male candidate at
 * dv 14/15 even at its most female-skewed, so "forced to female" (the FEMALE_L1/L2
 * pair below) cannot fire against today's data -- confirmed by exhaustive check over
 * all five ratio bytes. Kept anyway, defensively, per the ORIGINAL author's own
 * comment above ("either direction can be the one that is unreachable"): a species
 * table for a different generation/ratio scheme could reintroduce the reverse case,
 * and there is no second call site to keep in sync if that ever happens -- the two
 * pairs are cheap (four short strings) next to the cost of a silently wrong message
 * if the unreachable direction ever becomes reachable again. */
#define PDNA_GBEDIT_SHINY_FORCED_TITLE   "GENDER FORCED"
#define PDNA_GBEDIT_SHINY_FORCED_MALE_L1   "No shiny female exists for"
#define PDNA_GBEDIT_SHINY_FORCED_MALE_L2   "this species; it is now male."
#define PDNA_GBEDIT_SHINY_FORCED_FEMALE_L1 "No shiny male exists for"   /* unreachable today, kept defensively -- see comment above */
#define PDNA_GBEDIT_SHINY_FORCED_FEMALE_L2 "this species; it is now female."

/* B567-F6 row 12: the bag banner for the balls pocket (pdna_bag.c, proportional face; the 8 px face has no e-acute). */
#define PDNA_BAG_BALLS_BANNER "Pok\xc3\xa9 Balls"

/* B567-F6 row 9: the second line of "Save changes?" (Gen 3 leave and Game Boy leave): what B does. */
#define PDNA_LEAVE_L2 "B leaves without saving."

/* BACKLOG #95 review C4: this tree tracks no mailbox, so a Mail item set through the
 * ITEM row/picker (gb_editor.c's GBE_ITEM, pdna_gen12.c's gb_item_hook) leaves nothing
 * gbs_is_mail_item()'s own callers (gbs_delete/gbs_move, gb_session.h) can find --
 * they refuse the WHOLE PARTY rather than risk shifting SRAM bank 0's mail array
 * blind. Shown via app_confirm() before the item write commits; app_confirm draws its
 * own "A = yes / B = no" footer, same as every other use (pdna_layout.h's own header
 * note on app_confirm callers). */
#define PDNA_GBEDIT_MAIL_TITLE "SET THIS MAIL ITEM?"
#define PDNA_GBEDIT_MAIL_L1    "In the party it locks Move/Release."   /* B567-F6: the refusal is party-only (g2_party_has_mail) */

/* BACKLOG #95 review C5: an Egg cannot hold an item (pack.asm
 * AnEggCantHoldAnItemText) -- refused both directions: a non-zero item on an Egg
 * (gb_set_held_item, gb_item_hook, pdna_gbedit.c's GBE_K_ITEM branch) and turning EGG
 * on while an item is already held (gb_set_egg, gb_editor.c's GBE_EGG row). */
#define PDNA_GBEDIT_EGG_ITEM_TITLE "EGG CAN'T HOLD ITEMS"
#define PDNA_GBEDIT_EGG_ITEM_L1    "Remove the held item first."

/* gb_edit_persist's SF_ERR_RENAME switch (source/pdna_gen12.c): same shape as the
 * Gen-3 path (pdna_main.c app_commit), but the SF_WHERE_TARGET line is SHORTER —
 * pdna_main.c's own "Could not re-check the card. Verify it." measures 191px against
 * msg_wait's 184px proportional clamp (already over budget there, unfixed; this file
 * must not copy that clip). The other three lines measure under 184px unchanged. */
#define PDNA_GBEDIT_UNCONFIRMED_TITLE "UNCONFIRMED"
#define PDNA_GBEDIT_UNCONFIRMED_L2    "Could not re-check the card."
#define PDNA_GBEDIT_TMPONLY_TITLE     "SAVE NOT IN PLACE"
#define PDNA_GBEDIT_TMPONLY_L2        "Card dropped it. Rename .tmp on a PC."
#define PDNA_GBEDIT_TMPANDOLD_TITLE   "NOT SAVED"
#define PDNA_GBEDIT_TMPANDOLD_L2      "Old save intact. Try saving again."
#define PDNA_GBEDIT_XS_TMPANDOLD_L1   "Transfer not applied."   /* B479: a transfer's other side is already undone, so never point at the .tmp */
#define PDNA_GBEDIT_SAVELOST_TITLE    "SAVE LOST"
#define PDNA_GBEDIT_SAVELOST_L1       "Card kept neither copy."
#define PDNA_GBEDIT_SAVELOST_BAK      "Restore the .bak on a PC."
#define PDNA_GBEDIT_SAVELOST_NOBAK    "No backup was made!"

/* P8 4460: SF_WHERE_UNKNOWN -- the card did not answer the post-save check (twice: a re-mount came between). It is
 * NOT "neither copy": RAM keeps the edit and it stays dirty, no rollback, no LOST text. Shared by the Gen-3 save
 * (pdna_main.c app_save_finalize), the Game Boy save (pdna_gen12.c gb_persist) and the box save (pdna_bank.c). */
#define PDNA_SAVE_UNKNOWN_TITLE       "COULD NOT CHECK"
#define PDNA_SAVE_UNKNOWN_L1          "The card did not answer."
#define PDNA_SAVE_UNKNOWN_L2          "Edit kept in memory."

/* B559: the second-copy save. TORN = the in-place write was cut (a whole copy is on the card); XS = a cross-save transfer was
 * rolled back; FIXED = a discard repaired the save first; COPYFAIL = the copy could not be made, nothing was written. */
#define PDNA_TORN_TITLE               "SAVE NOT FINISHED"
#define PDNA_TORN_L1                  "Edit kept in memory."
#define PDNA_TORN_L2                  "Save again. A whole copy is safe."
#define PDNA_TORN_XS_L1               "The transfer may have landed."
#define PDNA_TORN_XS_L2               "Open the save again to check."
#define PDNA_FIXED_TITLE              "SAVE REPAIRED"
#define PDNA_FIXED_L1                 "The last save was cut off."
#define PDNA_FIXED_L2                 "Your last edit is safe."
#define PDNA_COPYFAIL_TITLE           "NOT SAVED"
#define PDNA_COPYFAIL_L2              "Save NOT modified."
/* B559: opening a save. NOFIX = a proven repair failed or cannot be written; OLDSLOT = the newer slot is damaged and the copy
 * may hold an edit the user was told was NOT SAVED (never say it was saved); USECOPY = nothing loads, ask (app_confirm wraps L1);
 * SECOND = a save opened from the copy folder itself is read-only (why line, then footer). */
#define PDNA_NOFIX_TITLE              "SAVE DAMAGED"
#define PDNA_NOFIX_L1                 "Could not repair it."
#define PDNA_NOFIX_L2                 "A whole copy is safe."
#define PDNA_OLDSLOT_L1               "Opened the older save."
#define PDNA_OLDSLOT_L2               "PokeDNA's copy is kept."
#define PDNA_USECOPY_TITLE            "DAMAGED SAVE"
#define PDNA_USECOPY_L1               "Nothing in this save loads. Use PokeDNA's last copy?"
#define PDNA_CLEARED_COPY             "PokeDNA's copy too."      /* under "N backup(s) removed."; a copy that stays: PDNA_OLDSLOT_L2 */
#define PDNA_SECOND_WHY               "Copy it over your .sav"
#define PDNA_SECOND_FOOT              "Copy over your .sav  B back"

/* box_save's SF_ERR_RENAME switch (source/pdna_bank.c, BACKLOG #150 S150-0 review
 * F4/XFER-C1): same shape as app_commit/gb_persist's own triage above, but box_save
 * names the file only in the TMP_ONLY case (boxNN.box.tmp, siprintf'd from the box's
 * own path at the call site) -- the other three cases don't send anyone hunting a
 * filename, so they stay static. msg_wait's (28, .., 184) proportional clamp, same as
 * every macro above. */
#define PDNA_BANKSAVE_TMPONLY_TITLE     "BOX NOT IN PLACE"
#define PDNA_BANKSAVE_TMPONLY_L2        "Card dropped it. Rename .tmp on a PC."
#define PDNA_BANKSAVE_TMPANDOLD_TITLE   "BOX NOT SAVED"
#define PDNA_BANKSAVE_TMPANDOLD_L1      "Old box intact."
#define PDNA_BANKSAVE_TMPANDOLD_L2      "Try saving again."
#define PDNA_BANKSAVE_LOST_TITLE        "BOX LOST"
#define PDNA_BANKSAVE_LOST_L1           "Card kept neither copy."
#define PDNA_BANKSAVE_LOST_L2           "Restore the .bak on a PC."
#define PDNA_BANKSAVE_UNCONFIRMED_TITLE "UNCONFIRMED"
#define PDNA_BANKSAVE_UNCONFIRMED_L1    "Box looks correct."
#define PDNA_BANKSAVE_UNCONFIRMED_L2    "Could not re-check the card."

/* BACKLOG #163: the Bank screen's persistent per-box banner (pdna_bank_box_unsaved) --
 * drawn every frame the loaded box is the one box_save() most recently refused to write,
 * so leaving it on screen is never mistaken for a save that landed. Deliberately the same
 * text as PDNA_BANKSAVE_TMPANDOLD_TITLE (it is describing the same fact), kept as its own
 * define since the banner and that one dialog can change independently. */
#define PDNA_BANK_UNSAVED_BANNER        "BOX NOT SAVED"

/* BACKLOG #382: raised once when a Bank box is paged in and cannot be trusted for writing -- the card read failed
 * (the box shows empty but is NOT; nothing is written to it), or the #378 heal failed (the recovered copy is shown
 * browse-only; the .tmp stays the good copy). msg_wait (28, .., 184). */
#define PDNA_BANK_UNREAD_TITLE          "BOX NOT READ"
#define PDNA_BANK_UNREAD_L1             "Box could not be read."
#define PDNA_BANK_UNREAD_L2             "Re-open the Bank."
#define PDNA_BANK_HEALFAIL_TITLE        "BOX NOT WRITTEN"
#define PDNA_BANK_HEALFAIL_L1           "Showing the saved copy only."
#define PDNA_BANK_HEALFAIL_L2           "Re-open the Bank to retry."

/* review F5 (hygiene): the flush-retry loop and the exit prompt's own follow-up
 * messages (pdna_bank.c: box_save_or_keep_dirty, pdna_bank_show's exit block) were
 * inline literals -- named here alongside the banner they share a title with, so
 * tests/host_textfit_test.c can pin them the same way as every other on-screen string
 * in this file. */
#define PDNA_BANK_RETRY_L1              "Retry the save?"
#define PDNA_BANK_LOST_L1               "Could not save this box."
#define PDNA_BANK_LOST_L2               "Its edits are lost."
#define PDNA_BANK_DISCARD_L1            "Edits discarded."
#define PDNA_BANK_DISCARD_L2            "This box's edits are lost."
/* Zy D4: bank.meta (box names, wallpapers) was not written -- e.g. the first read of the session hit a
 * card error, so meta_save() refuses rather than write display-only defaults over the real names. */
#define PDNA_BANK_META_TITLE            "NAMES NOT SAVED"
#define PDNA_BANK_META_L1               "Box names were not written."
#define PDNA_BANK_META_L2               "Leave the Bank and re-open it."

/* gbs_box_writable's SF_ERR_UNWRITABLE hint (source/pdna_gen12.c gb_edit_hook step 2):
 * "Switch boxes in-game once, then retry." measures 195px, over the 184px clamp;
 * "Change box in-game once, then retry." measures 188px, STILL over; this one (161px)
 * fits. */
#define PDNA_GBEDIT_UNWRITABLE_HINT   "Change box in-game, then retry."

/* gb_edit_hook / gb_edit_persist's own gate + verdict popups (source/pdna_gen12.c) —
 * everything else the S2 edit path draws besides the confirm screen (above) and the
 * SF_ERR_RENAME switch (above). msg_wait lines measure against its 184px proportional
 * clamp; s_busy draws with ui_text at x=28 (8px/glyph fixed), budget 240-28=212px. */
/* The shared "busy" panel (pdna_main.c busy_panel, pdna_gen12.c s_busy / s_busy_reading).
 * BACKLOG #331: it was ui_panel(16, 60, 208, 48) with text at x=28, so the 25-glyph
 * "Saving - do not power off" (25 * 8 = 200 px) ran to x=228 -- past the right border at
 * x=223. Widened to x=8..231 with the text at x=20: the widest line ends at x=219 and
 * clears the border by 11 px (host_textfit_test asserts >= 2). */
#define PDNA_BUSY_PANEL_X   8
#define PDNA_BUSY_PANEL_Y   60
#define PDNA_BUSY_PANEL_W   224
#define PDNA_BUSY_PANEL_H   48
#define PDNA_BUSY_TEXT_X    20
#define PDNA_BUSY_SAFETY    "Making a safety copy..."   /* B567 f3-13: the first busy line of a save */
/* B567-F3 words. */
#define PDNA_BROWSE_EMPTY_FMT  "No folders or %s files."
#define PDNA_BROWSE_EMPTY_W    228   /* x 6 .. 234 */
#define PDNA_REAPPLY_L1_FMT    "%d step%s back in the save."
#define PDNA_SET_CLEAR_Q       "For the loaded save only."
#define PDNA_SET_CLEAR_Q2      "This save only; its safety copy too."
/* BACKLOG #345: the "Press A" notice dialogs (BANK WRITE FAILED, CELLS NOT FREE YET, TOO MANY MOVES,
 * BOX IS EMPTY / NOTHING TO EXPORT / NOTHING TO RELEASE; pdna_box.c, pdna_gen12.c) drew 8 px/glyph text at
 * x=30 inside ui_panel(20, .., 200, ..): the 27-glyph "Nothing to release. Press A" (216 px) ended at
 * x=246, past the 240 px screen. Panel x=4..235, text x=12: the widest line ends at x=228 and clears
 * the right border by 7 px (host_textfit_test asserts >= 2). Each dialog keeps its own y/height. */
/* BACKLOG #437: the ONE term every "no ROM" pointer uses for where a ROM is added. It names the
 * Settings row (Settings > Game ROM), never "Options" or "ROM menu" -- one term for one place. */
#define PDNA_ROM_WHERE_A "Settings >"    /* the two halves, for the 68-px dex portrait frame that cannot hold the whole term on a line */
#define PDNA_ROM_WHERE_B "Game ROM"
#define PDNA_ROM_WHERE PDNA_ROM_WHERE_A " " PDNA_ROM_WHERE_B
#define PDNA_NOTICE_PANEL_X 4
#define PDNA_NOTICE_PANEL_W 232
#define PDNA_NOTICE_TEXT_X  12
/* BACKLOG #438: the first-launch ROM welcome (pdna_main.c rom_welcome). Notice-dialog standard: panel 4..235, text x=12
 * (inner width 216). Title + five proportional lines at an 11-px pitch + the fixed sys8 key line (27 glyphs = 216 px). */
#define PDNA_ROMWEL_TITLE   "ADD YOUR GAME ROMS?"
#define PDNA_ROMWEL_L1      "PokeDNA works without them."
#define PDNA_ROMWEL_L2      "Your own ROMs add the real sprites,"
#define PDNA_ROMWEL_L3      "icons, wallpapers and item text."
#define PDNA_ROMWEL_L4      "Highly recommended, never required."
#define PDNA_ROMWEL_L5      "Later: " PDNA_ROM_WHERE "."
#define PDNA_ROMWEL_KEYS    "A = add now   B = no thanks"

/* P451 lane B: Settings > Game ROM > Make fast copy (fuse). The notice is shown BEFORE the write and again on the
 * Done screen, verbatim, in every build (the delta/VSD shot build included). One 3-line block, 5x7 text at x=12. */
#define PDNA_FUSE_ROW        "Make fast copy (fuse)"
#define PDNA_FUSE_TITLE      "FAST COPY"
#define PDNA_FUSE_NOTICE_L1  "Use only a ROM you dumped from"
#define PDNA_FUSE_NOTICE_L2  "your own cartridge. This file"
#define PDNA_FUSE_NOTICE_L3  "contains it. Do not share it."
#define PDNA_FUSE_DIRTY_L1   "Save or discard box changes first."
#define PDNA_FUSE_TORN_L1    "Card needs a check on a PC"
#define PDNA_FUSE_TORN_L2    "(chkdsk / First Aid). Nothing was deleted."
#define PDNA_ROMWEL_PANEL_Y 22
#define PDNA_ROMWEL_PANEL_H 108
#define PDNA_ROMWEL_TITLE_Y 30
#define PDNA_ROMWEL_LINE_Y0 46
#define PDNA_ROMWEL_LINE_DY 11
#define PDNA_ROMWEL_KEYS_Y  112
#define PDNA_ROMWEL_W (PDNA_NOTICE_PANEL_W - 2 * (PDNA_NOTICE_TEXT_X - PDNA_NOTICE_PANEL_X))   /* 216 */
#define PDNA_ROMWEL_LINES(X) X(PDNA_ROMWEL_L1) X(PDNA_ROMWEL_L2) X(PDNA_ROMWEL_L3) X(PDNA_ROMWEL_L4) X(PDNA_ROMWEL_L5)
#define PDNA_GBEDIT_BUSY_SAVING    "Saving - do not power off"     /* s_busy's own line */
#define PDNA_GBEDIT_BUSY_BACKUP    "Backing up original..."
#define PDNA_GBEDIT_BUSY_WRITING   "Writing + verifying..."
#define PDNA_GBEDIT_BUSY_SAFETY    "Making a safety copy..."       /* f4-21: the step before the backup; it may first repair a torn save */
/* f4-21: after a good save on leaving a Game Boy save; the words of the Gen 3 message (pdna_main.c app_save_finalize). */
#define PDNA_GBHOF_G2_TEXT_X       4    /* f4-3: Gold/Crystal Hall of Fame detail text; the icon holds columns 1..2 */
#define PDNA_GB_LOADING            "Loading..."                  /* f4-1: before a map view's / trainer card's ROM scan */
#define PDNA_GB_SAVED_TITLE        "SAVED"
#define PDNA_GB_SAVED_L1           "Edit written + verified."
#define PDNA_GB_SAVED_BAK          "Original backed up first."
/* f4 review F4: the torn / unknown panels on LEAVING a Game Boy save, where the session closes right after. */
#define PDNA_GB_TORN_EXIT_L1       "A whole copy is safe."
#define PDNA_GB_REOPEN_L2          "Open the save again."
/* f4-6: the NOT TRANSFERABLE report's pages (pdna_gen12.c gb_report_page). */
#define PDNA_GBREP_ROWS            10
#define PDNA_GBREP_TITLE           "NOT TRANSFERABLE"
#define PDNA_GBREP_MORE            "More are not listed here."
#define PDNA_GBREP_FOOT_PAGES      "L/R page  B back"
#define PDNA_GBREP_FOOT_ONE        "B back"
/* G1 review MEDIUM-2 (2026-09-08): CREATE's own ROM scan (gb_create_locate_rom +
 * gb_create_learn, together up to ~185,000 read() calls on Crystal.gbc, measured)
 * freezes the screen long enough to look hung -- but s_busy()'s own title
 * ("Saving - do not power off") would be a LIE here: nothing is written, and
 * powering off mid-read risks nothing but re-doing the read. A separate title/
 * line pair, same panel shape as s_busy(), honest text instead. */
#define PDNA_GBCREATE_BUSY_TITLE   "Reading your ROM..."
#define PDNA_GBCREATE_BUSY_LINE   "This can take a moment."

#define PDNA_GBEDIT_READONLY_TITLE "READ-ONLY"

#define PDNA_GBEDIT_BOXWR_TITLE    "CAN'T EDIT THIS BOX"
#define PDNA_GBEDIT_BOXRD_TITLE    "CAN'T READ THIS BOX"
#define PDNA_GBEDIT_EMPTYSLOT_TITLE "EMPTY SLOT"
#define PDNA_GBEDIT_EMPTYSLOT_L1   "The GB list has no Pokemon here."
#define PDNA_GBEDIT_REFUSED_TITLE  "EDIT REFUSED"
#define PDNA_GBEDIT_NOVERIFY_L1    "The record did not verify."
#define PDNA_GBEDIT_NOTHING_L2     "Nothing was written."
#define PDNA_GBEDIT_UNCHANGED_L2   "Save unchanged."
#define PDNA_GBEDIT_XS_UNKNOWN_L2  "May have landed. Reopen to check."   /* P8-AN N5: the UNKNOWN panel of a cross-save transfer (the card could not confirm "unchanged") */
#define PDNA_GBEDIT_BACKUPFAIL_TITLE "BACKUP FAILED"
#define PDNA_GBEDIT_WRITEFAIL_TITLE  "WRITE FAILED"
#define PDNA_GBEDIT_DISCARDED_L2   "Save NOT modified; edit discarded."

/* S3: MOVE TO / RELEASE (source/pdna_gen12.c gb_move_hook/gb_release_hook/gb_pick_box).
 * RELEASE's title goes through the shared app_confirm() (pdna_main.c), which draws its
 * title with the SAME x=28/184px proportional clamp msg_wait uses -- measured in the
 * same PF(...,28,184) block as the other GBEDIT titles below. */
#define PDNA_GBEDIT_RELEASE_TITLE     "Release this Pokemon?"
/* gb_release_confirm's fallback when the slot's own GB nickname fails to load (should
 * not happen once gb_locate has already validated box/slot, but a confirm dialog must
 * never show garbage). Exactly 12 characters -- the same ui_truncate() cap the real
 * nickname goes through -- so it never itself needs the cut. */
#define PDNA_GBEDIT_RELEASE_FALLBACK  "this Pokemon"

/* BACKLOG #93: DUPLICATE on the read-only mon menu (gb_dup_hook, pdna_gen12.c).
 * The once-per-visit sidecar warning (decision 2, the s_id_warned/gbtr_id_edit_ok
 * idiom) and the success message naming the landing slot (decision 1). */
#define PDNA_GBEDIT_DUP_SIDECAR_TITLE "Came from Gen 3."
#define PDNA_GBEDIT_DUP_SIDECAR_L1    "Only one copy can go back."
#define PDNA_GBEDIT_DUP_TITLE         "DUPLICATED"
/* D5 (review-opus, BACKLOG #93): DUPLICATE on a party mon used to hit gbs_insert's
 * own GBS_ERR_ARG (a party-shaped record handed to a box-only destination,
 * gb_session.h's own gbs_insert() header) and show its raw status text, "bad
 * argument" -- accurate but not a sentence a player asked for. Reuses
 * PDNA_GBEDIT_DAYCARE_PARTY_TITLE ("CAN'T"), the same twin refusal TO DAY-CARE
 * already gives the party pseudo-box, for one title both share. */
#define PDNA_GBEDIT_DUP_PARTY_L1      "Can't duplicate a party mon."

/* BACKLOG #93: TO DAY-CARE on the read-only mon menu (gb_daycare_hook, pdna_gen12.c).
 * The full/confirm/success strings are Gen 3's own app_to_daycare/gbdc_deposit literals,
 * reused verbatim (decision-mandated); these two are new, GB-specific structural
 * refusals (step 3: "with a message, never a bare buzz"). */
#define PDNA_GBEDIT_DAYCARE_PARTY_TITLE "CAN'T"
#define PDNA_GBEDIT_DAYCARE_PARTY_L1    "The party can't go to Day-Care."
#define PDNA_GBEDIT_DAYCARE_PARTY_L2    "Move it to a box first."
#define PDNA_GBEDIT_DAYCARE_EGG_TITLE   "EGG"
#define PDNA_GBEDIT_DAYCARE_EGG_L1      "An Egg can't be left at the Day-Care."

/* BACKLOG review (post-#40(c)): gb_move_hook's own refusals reused
 * PDNA_GBEDIT_REFUSED_TITLE ("EDIT REFUSED"), same mismatch #40(c) fixed for PASTE — a
 * MOVE TO was never an edit either. Same (28, 184) proportional clamp. */
#define PDNA_GBEDIT_MOVE_REFUSED_TITLE "MOVE REFUSED"

/* gb_move_hook's per-status hints, shown as msg_wait's second line alongside
 * gbs_status_text(st) as the first -- 184px proportional, same clamp. */
#define PDNA_GBEDIT_MOVE_NEEDSBASE_L2 "Gen 1: withdraw it in-game instead."
#define PDNA_GBEDIT_MOVE_FLOOR_L2     "The party must keep one Pokemon."
/* BACKLOG #241: the refusal is party-level (any member holding Mail; Gen 2 Mail is positional,
 * six slots by party index), so the hint must not say "off it". */
#define PDNA_GBEDIT_MOVE_MAIL_L2      "Clear all party Mail in-game first."
/* NOT "That box is full." -- gbs_status_text(GBS_ERR_FULL) already says exactly that as
 * msg_wait's L1, so an L2 repeating it would tell the player nothing new. */
#define PDNA_GBEDIT_MOVE_FULL_L2      "Free a slot there first."
/* BACKLOG #40(d): gbs_status_text(GBS_ERR_FULL) says "that box is full" -- correct for
 * a storage box, but read backwards for the party pseudo-box (a "box" a player has
 * never once called one). gb_move_hook substitutes this as msg_wait's L1 specifically
 * when the destination gb_box_is_party(). */
#define PDNA_GBEDIT_MOVE_PARTYFULL_L1 "The party is full."

/* gb_pick_box's full-screen destination list -- same fixed sys8 layout as
 * gb_report_page/gb_info_page (title at x=4,y=3; footer at x=4,y=150; both 8px/glyph). */
#define PDNA_GBEDIT_PICKBOX_TITLE  "MOVE TO"
/* BACKLOG #187/#193, F3: DUPLICATE reuses gb_pick_box() (same layout/gating) for its
 * own full-source-box destination picker -- a distinct title so the screen never
 * reads "MOVE TO" while the mon is actually being copied, not relocated. */
#define PDNA_GBEDIT_PICKBOX_DUP_TITLE "DUPLICATE TO"
#define PDNA_GBEDIT_PICKBOX_FOOT   "A pick  B cancel"
#define PDNA_GBEDIT_PICKBOX_Y0     20    /* first row's y, below the y=13 title rule */
#define PDNA_GBEDIT_PICKBOX_ROW_H  10
#define PDNA_GBEDIT_PICKBOX_CNT_X  216   /* right edge of the n/cap column (sys8) */
#define PDNA_GBEDIT_PICKBOX_ARROW_X 224  /* "^" / "v" on the first / last row when there are more */
#define PDNA_GBEDIT_PICKBOX_ROWS   12    /* visible rows; last row's ink ends at y=137,
                                           * clear of the y=147 footer rule           */
/* Shown (via the shared msg_wait, 184px proportional clamp) instead of the picker when
 * every box but the source is a virgin/uninitialised Gen-1 bank -- there is nowhere to
 * pick, so no destination list is drawn at all. */
#define PDNA_GBEDIT_PICKBOX_NONE_TITLE "NO DESTINATION"
#define PDNA_GBEDIT_PICKBOX_NONE_L1    "No other box can be written to."

/* ---------------------------------------------------------------------------
 * BACKLOG #41 slice E1 (Guy, 2026-09-05 -- docs/SPRITE-ERA-DESIGN.md sec 3): the
 * Game Boy summary restyled to the SAME Gen-3 CARD chrome as pdna_summary.c —
 * "I prefer the summary edit design to be like we did for gen 3 ... [with] less
 * editable stats". Replaces the earlier retail-page macro set below (three cards,
 * fixed sys8 across the FULL 240 px screen): this version shares
 * PDNA_SUM_CARD_X/W (98/138, above) with the Gen-3 summary, so every card body
 * lives in the SAME 138 px column pdna_summary.c's own card_info/card_skills do,
 * NOT the full screen width the old retail-page layout used. Selection is drawn
 * by the shared MOVING OUTLINE (pdna_summary_sel_frame_*) rather than an inline
 * per-row highlight box, so — like pdna_summary.c's own card_info/card_skills —
 * these rows carry no "selected" colour swap of their own.
 *
 * Fixed sys8 (ui_text, 8 px/glyph) for short label/value columns, exactly
 * pdna_summary.c's own card_info/card_skills convention; PROPORTIONAL
 * (ui_ptext_fit) only for sentence-shaped strings that would not fit a fixed
 * column at this width (an item name, the EXP line, the box-record note, the
 * ORIGIN card's two prose lines). Every literal here is checked at its real x
 * inside the 138 px card by tests/host_textfit_test.c. */
#define PDNA_GBSUM_VIEW_CHIP   "VIEW"
#define PDNA_GBSUM_EDIT_CHIP   "EDIT"
/* CREATE mode's chip (BACKLOG #50 UX-parity, Guy 2026-09-07): the SAME text
 * and colour as pdna_summary.c's own render_card() draws for a Gen-3 create
 * ("NEW", UI_OK fill + UI_PANEL text, x=12 -- "NEW" centers narrower than
 * "EDIT"/"VIEW" in that same 50 px chip, which is why its x differs from
 * theirs too, matching the Gen-3 chip's own x=12 exactly). */
#define PDNA_GBSUM_NEW_CHIP    "NEW"
#define PDNA_GBSUM_CARD_INFO   "INFO"
#define PDNA_GBSUM_CARD_SKILLS "SKILLS"
#define PDNA_GBSUM_CARD_MOVES  "MOVES"
#define PDNA_GBSUM_CARD_ORIGIN "ORIGIN"
/* U/D = move the field cursor, <>edit = LEFT/RIGHT adjusts it, A = press (osk/
 * picker/jump-to-extreme), L/R = flip card, B = back to VIEW (NOT leave the
 * screen — the screen's own B-in-VIEW does that, same two-B contract as before).
 * SELECT (drop to the flat field-list editor, pdna_gbedit.c) stays documented in
 * pdna_gbsummary.h rather than the footer, same reason as the old macro set. */
#define PDNA_GBSUM_FOOT_EDIT    "A ok  <> change  U/D field  L/R card  B done"
/* CREATE mode's two footers (BACKLOG #50 UX-parity): no U/D-scroll-to-another-
 * mon exists (this is the only mon in the visit, same as Gen 3's own create),
 * and START keeps it from EITHER sub-mode -- mirrors pdna_summary.c's own
 * PDNA_SUM_FOOT_CREATE_EDIT/PDNA_SUM_FOOT_CREATE text closely (adapted to this
 * screen's own "L/R card" wording, not Gen 3's card-dot-only convention). */
#define PDNA_GBSUM_FOOT_CREATE_EDIT "A ok  <> change  L/R card  START keep"
#define PDNA_GBSUM_FOOT_CREATE      "A edit  L/R card  START keep"
#define PDNA_GBSUM_FOOT_VIEW    "A edit  U/D mon  L/R card  SEL all  B back"
#define PDNA_GBSUM_FOOT_VIEW_RO "U/D mon  L/R card  B back"

/* Card 0 INFO: label at PDNA_SUM_CARD_X, value at +VAL_DX — the SAME split
 * IDEA pdna_summary.c's own card_info uses for its 138 px INFO_W, but +52, not
 * pdna_summary.c's own +48: this card's own labels ("Friend", "Status", and
 * the Egg relabel "Hatch") are 6 columns (48 px) wide, i.e. EXACTLY 48 px at
 * PDNA_SUM_CARD_X — flush against a +48 value column with no gap at all.
 * tests/host_textfit_test.c's own card-0-label check (budgeted to this macro,
 * not the screen edge) is what caught it; +52 buys a 4 px gap instead. Everything
 * that already lives on the shared left panel (species, level, gender, type,
 * shiny/egg/Pokerus tag — pdna_summary_draw_left) is NOT repeated here; nickname
 * and level keep their rows because THIS is where the edit control lives, the
 * left panel only displays what they resolve to. Gender is the one exception
 * (BACKLOG #51): the left panel shows the sign but has no control for it (its
 * mon is a throwaway conversion, gbsum_convert_left), so a Gender row lives
 * here too, right where the edit control belongs — the SAME "displayed
 * elsewhere, edited here" split the rest of this comment describes. */
#define PDNA_GBSUM_VAL_DX       52
#define PDNA_GBSUM_LBL_NAME    "Name"
#define PDNA_GBSUM_LBL_OT      "OT"
#define PDNA_GBSUM_LBL_ID      "ID"
#define PDNA_GBSUM_LBL_LV      "Lv"
#define PDNA_GBSUM_LBL_GENDER  "Gender"      /* BACKLOG #51, Gen 2 gender-having species
                                              * only (gbe_has_gender_row) — 6 cols, exactly
                                              * the 48 px label budget above */
#define PDNA_GBSUM_LBL_ITEM    "Item"
#define PDNA_GBSUM_LBL_FRIEND  "Friend"
#define PDNA_GBSUM_LBL_EGGC    "Hatch"       /* the SAME GBE_FRIEND byte, on an Egg
                                              * (gb_editor.c's gbe_label_of: "Egg
                                              * cycles" there) — 5 cols, inside the
                                              * 52 px label column */
#define PDNA_GBSUM_LBL_STATUS  "Status"      /* Gen 1 box + party, Gen 2 party only
                                              * (B525: status_cond.h tags, one form) */
#define PDNA_GBSUM_LBL_PKRS    "PKRS"        /* Gen 2 only */
/* OT/Item/Level/Nickname values go through the shared field_row() -> gbe_value()
 * path (gb_editor.c's own formatting: plain decimal, "None" for no held item),
 * the same as every other editable GBE_* row in this tree. ID is drawn
 * zero-padded instead (matching pdna_summary.c's own "TID %05u" on its ORIGIN
 * card) — a 16-bit trainer id is always exactly 5 digits at this width, so
 * there is no separate worst case to check. */
#define PDNA_GBSUM_ID_FMT      "%05u"
/* "S15  15d left" (pokecrystal stats_screen.asm:590-604's strain/days split —
 * both nibbles, so both can be two digits) is 13 cols / 104 px, wider than the
 * value column has (PDNA_SUM_CARD_W - VAL_DX = 86 px) — drawn PROPORTIONALLY
 * (ui_ptext_fit), like the EXP line below, so it can only clip itself. */
#define PDNA_GBSUM_PKRS_DAYS_FMT   "S%u  %ud left"
#define PDNA_GBSUM_PKRS_IMMUNE_FMT "S%u  immune"
/* Gen-1 status byte (pokered/constants/battle_constants.asm:62-67): bits 0-2 sleep-
 * turns-left, bit 3 poison, bit 4 burn, bit 5 freeze, bit 6 paralysis. Only ONE ever
 * applies to a legally-obtained Gen-1 mon at a time (a hacked record could set more
 * than one bit; the first match wins, same "report the first problem" convention as
 * gb_issue_text()). */
#define PDNA_GBSUM_ST_OK   "OK"
#define PDNA_GBSUM_ST_SLP  "Asleep"
#define PDNA_GBSUM_ST_PSN  "Poisoned"
#define PDNA_GBSUM_ST_BRN  "Burned"
#define PDNA_GBSUM_ST_FRZ  "Frozen"
#define PDNA_GBSUM_ST_PAR  "Paralyzed"
/* "EXP 1640000  +999999" (worst case) proportionally fit to the 138 px card. */
#define PDNA_GBSUM_EXP_FMT      "EXP %lu  +%lu"
#define PDNA_GBSUM_EXP_MAX_FMT  "EXP %lu  MAX"

/* Card 1 SKILLS: two rows per stat, not the old flat list's one-row 4-column grid
 * (label/value/DV/stat-exp spanning the whole 240 px screen) — that grid does not
 * fit 138 px. Row 1 (main): "Atk 999/999" (party) or "Atk -" (box). Row 2
 * (indented, its own two registered fields): "DV 15" then "SE 65535". */
#define PDNA_GBSUM_STAT_HP     "HP"
#define PDNA_GBSUM_STAT_ATK    "Atk"
#define PDNA_GBSUM_STAT_DEF    "Def"
#define PDNA_GBSUM_STAT_SPE    "Spe"
#define PDNA_GBSUM_STAT_SPA    "SpA"
#define PDNA_GBSUM_STAT_SPD    "SpD"
#define PDNA_GBSUM_STAT_SPC    "Spc"          /* Gen 1: Special, not split */
#define PDNA_GBSUM_STAT_CURMAX_FMT "%u/%u"
#define PDNA_GBSUM_STAT_DASH       "-"
#define PDNA_GBSUM_STAT_DV_FMT     "DV %u"
#define PDNA_GBSUM_STAT_SE_FMT     "SE %u"
/* Row-1 label/value split, from PDNA_SUM_CARD_X: the label ("HP".."SpD", <=3
 * cols/24 px) then the computed value ("999/999" worst case, 7 cols/56 px, so
 * VAL_DX needs at least 24 -- 26 leaves a 2 px gap). */
#define PDNA_GBSUM_STAT_VAL_DX    26
/* Row-2 offsets from PDNA_SUM_CARD_X. DV at +8 ("DV 15", 5 cols/40 px, ends at
 * 48); SE at +56 ("SE 65535", 8 cols/64 px, ends at 120) — both inside the
 * 138 px card with margin either side. */
#define PDNA_GBSUM_STAT_DV_DX      8
#define PDNA_GBSUM_STAT_SE_DX     56
/* Shown once, under the last stat row, for a BOX record only (no live HP/stats
 * exist to show — gb_get_stat/gb_get_current_hp are party-only by contract). */
#define PDNA_GBSUM_BOX_STAT_NOTE  "Computed on withdrawal"

/* Card 2 MOVES reuses pdna_summary.c's own card_moves geometry and format macros
 * VERBATIM (PDNA_SUM_PP_X_DX/PP_W/PP_FMT/PP_UPS_FMT, above) — same 74 px name
 * column, same "PP%u/%u[+%u]" cell registered under GBE_PPU0+i only (pressing it
 * cycles PP Ups, exactly like Gen 3's F_PPU0+i; current PP is not independently
 * editable from this card there either). The one difference: a Game Boy record
 * carries no move TYPE this tree can read (Gen 1's ids differ from Gen 3's own
 * numbering and gb_editor.c has no accessor for it), so there is no type-badge
 * line under it. */

/* Card 3 ORIGIN — new in E1 (the old 3-card design had no such card). The honest
 * "this is a throwaway Gen 3 PREVIEW, not a real transfer" story
 * (gen12_convert.h: "THERE WAS NEVER AN OFFICIAL GEN 1/2 -> GEN 3 TRANSFER"),
 * the record's OWN generation (the `note` string every caller already passes —
 * "Gen 1 record" / "Gen 2 record"), the Gen-1 type-byte chip (Gen 2's own record
 * carries no type field; its type is read straight off the species table, which
 * the shared left panel already shows), and the Gen-3-to-Game-Boy sidecar link
 * status (docs/GEN3-TO-GB-SIDECAR-DESIGN.md). */
#define PDNA_GBSUM_ORIGIN_ART_L1      "Art: Gen 3 preview only"
#define PDNA_GBSUM_ORIGIN_ART_L2      "Edits change the GB save"
#define PDNA_GBSUM_ORIGIN_TYPE_LBL    "Type"
#define PDNA_GBSUM_ORIGIN_SIDECAR_YES "Link file: yes"
#define PDNA_GBSUM_ORIGIN_SIDECAR_NO  "Link file: none"

/* ---------------------------------------------------------------------------
 * S5-B: the Gen-3 <-> Game Boy sidecar UI (docs/GEN3-TO-GB-SIDECAR-DESIGN.md sec. 10)
 * source/pdna_main.c's PASTE-with-merge and source/pdna_gen12.c's PASTE(GB) + the
 * DV-orphan warning. Body text goes through the shared msg_wait 184px proportional
 * clamp exactly like PDNA_GBEDIT_* above, EXCEPT the merge confirm screen's own
 * per-flag lines, which reuse that same (28, 184) convention directly. */
/* S5-B review fix (BLOCKING #2): PDNA_SIDECAR_BUSY_* is GONE -- app_paste_gb_merge()
 * no longer borrows app_box_swap (box_oam.c holds that cache for the WHOLE box-screen
 * visit, not a tick, so the borrow could never succeed from the box/bank grid at all);
 * it now uses its own local stack buffer. See app_paste_gb_merge's own comment. */
#define PDNA_SIDECAR_READFAIL_TITLE  "LINK FILE READ FAILED"
#define PDNA_SIDECAR_NONE_TITLE      "NO LINK FILE"
#define PDNA_SIDECAR_NONE_L1         "No link file: converted copy."
#define PDNA_SIDECAR_MERGEFAIL_TITLE "MERGE FAILED"
#define PDNA_SIDECAR_MERGEFAIL_L1    "The link file could not be merged."
#define PDNA_SIDECAR_NOTUPDATED_TITLE "LINK FILE NOT UPDATED"
#define PDNA_SIDECAR_NOTUPDATED_L1   "The Pokemon was pasted;"
#define PDNA_SIDECAR_NOTUPDATED_L2   "the link file entry remains."
/* S5-B review fix #3 (BLOCKING): a sidecar file that exists but fails its own CRC is
 * NOT the same as "no sidecar" -- silently falling back to the lossy converted copy
 * would hide real, avoidable data loss. Two distinct bodies share the one title:
 * pdna_gen12.c's gb_paste_write() (the file is renamed aside, not destroyed) and
 * pdna_main.c's app_paste_gb_merge() (an app_confirm: paste the converted copy anyway,
 * or cancel). */
#define PDNA_SIDECAR_CORRUPT_TITLE     "LINK FILE CORRUPT"
#define PDNA_SIDECAR_CORRUPT_KEPT_L1   "Kept as .bad; a new file is started."
/* S5-B re-verification NEW-3 (should): reworded as a QUESTION -- this is
 * app_confirm()'s own l1, and app_confirm() always draws "A = yes" / "B = no" below
 * whatever text it is given, so a flat statement here read like the choice had already
 * been made instead of being asked. */
#define PDNA_SIDECAR_CORRUPT_MERGE_L1  "Paste the converted copy anyway?"

/* The merge confirm screen -- BACKLOG #150 S150-9 decision 6: app_sidecar_confirm
 * (which owned this comment) is DELETED this slice, replaced by the shared
 * app_xfer_merge_screen (pdna_main.c); the panel geometry below is that screen's
 * chrome now. PDNA_SIDECAR_L_EVOLVED and PDNA_SIDECAR_A_PASTE were
 * app_sidecar_confirm's own (never shared with app_xferrestore_confirm) and are
 * DELETED with it, decision 13's "delete the dead ones... no orphan strings" --
 * PDNA_XFERMERGE_ROW_SPECIES/KEEP/TAKE below replace the first, the new screen's
 * hint strings replace the second. Every OTHER string here (L_LEVEL/L_MOVES/
 * L_RENAMED/L_RENAME_REFUSED/L_ITEM_IGNORED/L_EVS/B_CANCEL/CONFIRM_TITLE) stays --
 * app_xferrestore_confirm still uses them until this screen replaces ITS call site
 * too (a later commit), and PDNA_SIDECAR_L_EVS/CONFIRM_TITLE are reused directly by
 * the new screen (decision 7/13). */
#define PDNA_SIDECAR_CONFIRM_TITLE   "RESTORED FROM LINK FILE"
#define PDNA_SIDECAR_L_LEVEL         "Its level changed."
#define PDNA_SIDECAR_L_MOVES         "Its moves changed."
#define PDNA_SIDECAR_L_RENAMED       "It was renamed."
#define PDNA_SIDECAR_L_RENAME_REFUSED "Rename refused, kept the old name."
#define PDNA_SIDECAR_L_ITEM_IGNORED  "GB item ignored; kept the original."
#define PDNA_SIDECAR_L_EVS           "EVs restored from the link file."
#define PDNA_SIDECAR_B_CANCEL        "B = cancel"
#define PDNA_SIDECAR_PANEL_X         16
#define PDNA_SIDECAR_PANEL_Y         14
#define PDNA_SIDECAR_PANEL_W         208
#define PDNA_SIDECAR_PANEL_H         144
#define PDNA_SIDECAR_TEXT_X          28
#define PDNA_SIDECAR_TEXT_MAXW       184
#define PDNA_SIDECAR_LINE_H          10
#define PDNA_SIDECAR_LINE_Y0         44   /* first conditional-flag line's y            */
#define PDNA_SIDECAR_EVS_GAP         4    /* extra gap before the always-shown EVs line */
#define PDNA_SIDECAR_AB_GAP          10   /* extra gap before the A/B footer            */

/* BACKLOG #120 S2: a cross-generation drop denied in drop_held (pdna_box.c) -- either
 * side of the transfer is BOXSCOPE_GB and there is no lift path yet (S3/S4 add one). */
#define PDNA_XFER_NOGEN_TITLE "NOT ACROSS GENERATIONS"
#define PDNA_XFER_NOGEN_L1    "This Pokemon cannot move"
#define PDNA_XFER_NOGEN_L2    "between these two saves yet."
/* BACKLOG #246 review F6(a) fix: the D1 refusal (a Bank DUPLICATE carry dropped
 * on a GB grid, pdna_box.c) used to reuse PDNA_XFER_NOGEN_*, which the user has
 * just seen disproved by a successful non-duplicate move a moment earlier --
 * this is a COPY-specific rule, not a generation rule. */
#define PDNA_XFER_COPYNOXFER_TITLE "COPIES CAN'T TRANSFER"
#define PDNA_XFER_COPYNOXFER_L1    "Move the original instead."
#define PDNA_XFER_COPYNOXFER_L2    "A copy has no Bank slot to free."

/* BACKLOG #150 S150-3 decision 3/10: a native "GBC1" Bank cell dropped anywhere other
 * than back into the Bank (drop_held's dominating xg_native_escape_denied() call). The
 * hand is NOT emptied -- msg_wait, then the caller keeps holding, like PDNA_XFER_NOGEN. */
#define PDNA_XFER_NATIVE_TITLE "STAYS IN THE BANK"
#define PDNA_XFER_NATIVE_L1    "This Game Boy Pokemon can"
#define PDNA_XFER_NATIVE_L2    "only move inside the Bank."

/* BACKLOG #199 (lane b199): the GB -> Bank UP drop now calls lift_up() at DROP time
 * (drop_held_up, pdna_box.c), not at grab time -- a refusal there (the one-time
 * origin prompt cancelled, a sidecar ledger entry already exists for this mon, or
 * pdna_bank_next_serial()'s own SD write failed) happens over the BANK grid, mid-
 * carry, so it must say so rather than silently doing nothing: the hand keeps
 * holding, same "still holding" shape as every other refusal in drop_held_up. */
#define PDNA_XFER_LIFT_REFUSED_TITLE "NOT MOVED TO THE BANK"
#define PDNA_XFER_LIFT_REFUSED_L1    "This Pokemon could not be"
#define PDNA_XFER_LIFT_REFUSED_L2    "packed for the Bank."
/* BACKLOG #372b: the lift failed because the CARD refused the first bank.meta write (not packing). */
#define PDNA_XFER_LIFT_CARD_L1       "Could not write to the card."
#define PDNA_XFER_LIFT_CARD_L2       "Nothing moved. Check the card."
/* P8 B459: the Bank's serial counter sits at its top (0xFFFFFFFF): no fresh serial exists, which is not a card fault. */
#define PDNA_XFER_LIFT_CTR_L1        "The Bank counter is full."
#define PDNA_XFER_LIFT_CTR_L2        "Nothing moved. Not the card."

/* BACKLOG #150 S150-9 decision 6/13: app_xferrestore_confirm (S150-8b review F3/D6)
 * is DELETED this commit -- its only call site (gbpc_restore_up) now shows the
 * shared app_xfer_merge_screen. PDNA_XFERRESTORE_L_LOSS/L_EVOLVED/A_OK were that
 * screen's own (never reused) and are deleted with it. PDNA_XFERRESTORE_TITLE
 * STAYS: it is reused verbatim as PDNA_XFERMERGE_TITLE_DOWN (decision 13). */
#define PDNA_XFERRESTORE_TITLE  "BACK TO ITS ORIGINAL"

/* BACKLOG #150 S150-9 decision 6/13: the shared per-field MERGE screen
 * (app_xfer_merge_screen, pdna_main.c) -- replaces app_sidecar_confirm (this commit)
 * and app_xferrestore_confirm's call site in gbpc_restore_up (a later commit).
 * Same panel chrome as the two screens it replaces (PDNA_SIDECAR_PANEL_x, TEXT_x,
 * LINE_x, EVS_GAP above). PDNA_SIDECAR_L_EVS is reused verbatim as the UP direction's
 * always-shown read-only row (decision 7); PDNA_SIDECAR_B_CANCEL is reused for the
 * one-row-only degenerate footer case is not needed here -- the new hint strings
 * below always carry both keys on one line. */
#define PDNA_XFERMERGE_TITLE_UP      PDNA_SIDECAR_CONFIRM_TITLE   /* reuse, decision 13 */
#define PDNA_XFERMERGE_TITLE_DOWN    PDNA_XFERRESTORE_TITLE       /* reuse, decision 13 */
#define PDNA_XFERMERGE_ROW_SPECIES   "Evolved abroad"
#define PDNA_XFERMERGE_ROW_LEVEL_FMT "Level %u > %u"
#define PDNA_XFERMERGE_ROW_MOVES     "Moves changed"
#define PDNA_XFERMERGE_ROW_NICK      "Nickname changed"
#define PDNA_XFERMERGE_KEEP          "KEEP"
#define PDNA_XFERMERGE_TAKE          "TAKE"
#define PDNA_XFERMERGE_RO_EVOLVED    "Evolved abroad; kept as it left."
#define PDNA_XFERMERGE_RO_ITEM_DROP  "Held item stays behind."
#define PDNA_XFERMERGE_RO_ITEM_BACK  "Its GB item comes back with it."
#define PDNA_XFERMERGE_RO_RENAME     "New name can't be spelled; kept."
#define PDNA_XFERMERGE_RO_MOVE       "A move can't exist here; kept."
#define PDNA_XFERMERGE_HINT_TOGGLE   "A flip  START apply  B cancel"
#define PDNA_XFERMERGE_HINT_RO       "A ok  B cancel"   /* review D2: A commits with zero toggle rows */

/* BACKLOG #150 S150-9 decision 8: the ledger's RESTORED/PENDING state refusals at a
 * restore lookup (site 1, gbpc_restore_up; site 2, the GB lift, a later commit). */
#define PDNA_XFERDUP_TITLE   "ALREADY RESTORED"
#define PDNA_XFERDUP_L1      "The Bank has its original."
#define PDNA_XFERDUP_L2      "Release this copy instead."

/* review F5: the rc == -1 "unreadable record" refusal gets its own message instead of
 * a bare snd_error() -- decision 9's own strings. */
#define PDNA_XFERREC_TITLE "TRANSFER RECORD UNREADABLE"
#define PDNA_XFERREC_L1    "Nothing was moved."
#define PDNA_XFERREC_L2    "Try again, or check the card."
/* BACKLOG #187/#191a, F2: dropping a held GB mon onto an OCCUPIED cell -- a Game Boy
 * box is a packed, count-prefixed list (gb_session.c), not an addressable grid, so
 * there is no swap primitive to land two mons at once the way the Gen-3 PC/Bank grid
 * does. Not a silent beep (decision F2): the drop is refused with a dialog that says
 * why, same posture PDNA_XFER_NOGEN/PDNA_XFER_NATIVE already use for their own
 * cross-scope refusals. */
#define PDNA_XFER_GBSWAP_TITLE "CAN'T SWAP HERE"
#define PDNA_XFER_GBSWAP_L1    "A Game Boy box can't swap"
#define PDNA_XFER_GBSWAP_L2    "two Pokemon at once."

/* BACKLOG #150 S150-8 decision 13 / D-Q2/D-Q3: the DOWN-converting edge's own
 * strings -- one unpromoted transfer at a time (decision 9), the ledger-full
 * evict-then-refuse case (decision 8), the Gen-1<->Gen-2 time-capsule refusal
 * (decision 14), and the flush-failure report (decision 10). Same <=28-column
 * discipline as every other fixed title in this file (tests/host_textfit_test.c's
 * own PF(text, 28, 184) rows). The old "PC BOX FIRST" refusal macros were here --
 * DEAD, deleted by BACKLOG #174 (S150-8c): the party is now a real native landing,
 * not a refusal. */

#define PDNA_XFER_SAVEFIRST_TITLE "SAVE FIRST"
#define PDNA_XFER_SAVEFIRST_L1    "One transfer is waiting for"
#define PDNA_XFER_SAVEFIRST_L2    "the game save. START > SAVE."

/* BACKLOG #175 (S150-8d) D16: the mid-session SAVE NOW? confirm that replaces the
 * plain SAVE FIRST wall at the ONE site that used to show it (gb_bank_down_gen3's
 * pre-flight 16(g)) -- PDNA_XFER_SAVEFIRST_* above stays live for the two
 * restore-side refusals (D18, decision 18), untouched by this lane. L1 reuses
 * PDNA_XFER_SAVEFIRST_L1 verbatim (siprintf'd together with L2 below) so the two
 * screens can never drift apart in wording. */
#define PDNA_XFER_SAVENOW_TITLE "SAVE NOW?"
#define PDNA_XFER_SAVENOW_L1    PDNA_XFER_SAVEFIRST_L1
#define PDNA_XFER_SAVENOW_L2    "the game save. Save it now?"

/* BACKLOG #174 (S150-8c) D7: the party arm's own always-drawn loss row -- the ONE
 * thing the destination changes (a fully-healed party mon vs. a box cell). */
#define PDNA_XFER_PARTYLAND_L1 "Joins your party, fully healed."

/* BACKLOG #174 (S150-8c) D2/D8: the party site's own pre-flights, ALL before the
 * conversion arm -- a non-ADD target (SWAP is impossible for a bank origin, D2's
 * reason: `can_swap_now` is already false and party_place_held forces can_swap=
 * false for a bank origin, so refusing it BEFORE the (irreversible-ish) ledger
 * write is strictly better than the post-conversion CAN'T SWAP the user would
 * otherwise see), and a full party (hoisted above party_place_held's own PARTY
 * FULL check, which runs AFTER a landing would have been recorded). */
#define PDNA_XFER_PARTYSWAP_TITLE  "CAN'T SWAP HERE"
#define PDNA_XFER_PARTYSWAP_L1     "A Bank Pokemon can only join"
#define PDNA_XFER_PARTYSWAP_L2     "an empty party slot."
#define PDNA_XFER_PARTYFULL3_TITLE "PARTY IS FULL"
#define PDNA_XFER_PARTYFULL3_L1    "Send a party Pokemon to a box,"
#define PDNA_XFER_PARTYFULL3_L2    "then try again."

#define PDNA_XFER_TOOMANY_TITLE "TOO MANY TRANSFERS"
#define PDNA_XFER_TOOMANY_L1    "Too many transfer records"
#define PDNA_XFER_TOOMANY_L2    "for this Pokemon."

/* BACKLOG #150 S150-11 decision 18 -- the Bank-open reconcile prompt's own strings
 * (a %d-bearing suffix, same siprintf("%d %s") shape as PDNA_SIDECAR_RECON_TITLE_
 * SUFFIX above). Worst case measured in tests/host_textfit_test.c: "64 POKEMON IN
 * TWO PLACES". */
#define PDNA_XRC_DUP_TITLE_SUFFIX "POKEMON IN TWO PLACES"
#define PDNA_XRC_DUP_L1           "Remove the duplicates?"
#define PDNA_XRC_DUP_L1_ONE       "Remove the duplicate?"          /* #392c: exactly one candidate */

/* BACKLOG #150 S150-11 decision 11 (#176) -- a failed PC commit leaves the Bank
 * cell untouched; this tells the player their Pokemon is still safe. */
#define PDNA_XFER_NOTSAVED_TITLE "TRANSFER NOT SAVED"
#define PDNA_XFER_NOTSAVED_L1    "The save was not confirmed."
#define PDNA_XFER_NOTSAVED_L2    "Your Pokemon is still in the Bank."

/* BACKLOG #374: the Gen-3 save IS verified but the ledger entry could not be promoted (the card
 * refused a write, so FatFs's dirty window made the re-read fail too). Not "NOT SAVED": the game
 * save is safe; flush_on_exit retries app_xfer_promote() when the save is exited (same power-on session only --
 * TRANSFERS has no action for a PENDING row, BACKLOG #377). Pinned beside NOTSAVED in host_textfit_test.c. */
#define PDNA_XFER_LEDGER_TITLE "SAVED - LEDGER NOT UPDATED"
#define PDNA_XFER_LEDGER_L1    "The game save is confirmed."
#define PDNA_XFER_LEDGER_L2    "Exit the save to retry it."

/* BACKLOG #150 S150-11 decision 18/13/14 -- the TRANSFERS screen (start-menu row,
 * list, per-row action popup, APPLY/discard confirms, the loss confirm). Every
 * title/line below is a plain literal through msg_wait/app_confirm's shared (28,
 * .., 184) clamp -- tests/host_textfit_test.c's PF(text, 28, 184) rows, beside the
 * PDNA_XFER_NOTSAVED_* rows above, pin every one. */
#define PDNA_XRC_TITLE      "TRANSFER RECORDS"
#define PDNA_XRC_EMPTY_L1   "No transfer records."
#define PDNA_XRC_EMPTY_L2   "Records appear after a"
#define PDNA_XRC_EMPTY_L3   "Bank transfer."
#define PDNA_XRC_MORE       "More records not shown."
#define PDNA_XRC_FOOT       "A act  SEL info  START apply"

/* Per-row action labels (decision 8), listed on the action popup. */
#define PDNA_XRC_ACT_REMOVE  "Remove duplicate"
#define PDNA_XRC_ACT_RELEASE "Release Gen-3 copy"
#define PDNA_XRC_ACT_RESTORE "Restore to Bank"
#define PDNA_XRC_ACT_DELETE  "Delete record"
#define PDNA_XRC_ACT_REKEY   "Re-link record"
#define PDNA_XRC_ACT_PROMOTE "Mark finished"
#define PDNA_XRC_ACT_CANCEL  "Cancel"

/* The loss confirm (decision 2/8d) -- DELETE behind a second confirm naming the
 * loss, for any row whose original80 is the last surviving copy. */
#define PDNA_XRC_LOSS_TITLE  "ORIGINAL BYTES LOST"
#define PDNA_XRC_LOSS_L1     "This record is the last copy."

/* RESTORE TO BANK's own failure line (decision 8c/19). */
#define PDNA_XRC_NOBANK_L1   "Nothing was written to the Bank."
#define PDNA_XRC_NOROOM_L1   "No room in the Bank."

/* APPLY / discard confirms (decision 14), both %d-bearing (siprintf worst case
 * "64 changes, 64 deletes" / "64 choices" -- tests/host_textfit_test.c). */
#define PDNA_XRC_APPLY_TITLE   "APPLY CHANGES?"
#define PDNA_XRC_DISCARD_TITLE "DISCARD CHOICES?"

/* Re-key duplicate follow-up (RE-KEY, decision 8e) -- reuses the reroll guard's own
 * wording family (PDNA_XFER_REKEY_*) but scoped to this screen's own action so a
 * caption never has to guess which flow produced it. */
#define PDNA_XRC_REKEY_DUP_TITLE "NOT RE-LINKED"                    /* B555-F4: true for another record AND for a read fault while deciding */
#define PDNA_XRC_REKEY_DUP_L1    "A record already exists there,"
#define PDNA_XRC_REKEY_DUP_L2    "or the card could not be read."

/* The 12 detail phrases of decision 2's table (SELECT's three-line detail view),
 * indexed by XrcRowKind in pdna_main.c's xrc_detail_line(). Several row kinds
 * share one phrase (RESTORED-stale and PENDING/CLAIMED-lost both read "only the
 * record is left", both STALE branches read "restored; record is stale") --
 * exactly the table's own repeats, not a new shortcut. */
#define PDNA_XRC_D_PENDING_BOTH    "Did not finish; both copies"
#define PDNA_XRC_D_PENDING_ORPHAN  "Transfer never landed."
#define PDNA_XRC_D_PENDING_NOBANK  "Copy landed, record unproven."
#define PDNA_XRC_D_LOST            "Only the record is left."
#define PDNA_XRC_D_DUP_BANK        "In two places."
#define PDNA_XRC_D_DEFERRED        "Queued to leave the Bank."
#define PDNA_XRC_D_ABROAD          "In the Gen-3 PC, restorable."
#define PDNA_XRC_D_ABROAD_BANK     "In the Bank, restorable."   /* #387: the copy is parked in the Bank */
#define PDNA_XRC_D_UNREAD          "Bank unread; re-open later."  /* #386: no verdict, no action */
#define PDNA_XRC_D_ABROAD_GB       "In a Game Boy save."
#define PDNA_XRC_D_DUP_G3          "Restored; Gen-3 copy is a dup."
#define PDNA_XRC_D_STALE           "Restored; record is stale."
#define PDNA_XRC_D_RESTORED_MOVED  "Restored copy left the Bank."
#define PDNA_XRC_D_DAYCARE         "In the Day-Care."
#define PDNA_XRC_D_STALE_KEY       "PID changed; not linked."
#define PDNA_XRC_D_AMBIGUOUS       "Ambiguous match; skipped."
#define PDNA_XRC_D_G3HOME          "Gen-3 original; see load screen."
#define PDNA_XRC_D_IN_BANK         "Already in the Bank. Delete it."

#define PDNA_XFER_TC_TITLE        "NO GEN 1 FORM"
/* BACKLOG #150 S150-8: shortened from the brief's original "%s did not exist in
 * Gen 1." / "%s cannot be known in Gen 1." -- host_textfit_test.c found the real
 * worst-case move name in what was then xr_time_capsule_block's own move-bound
 * range (166..251, e.g. "EXTREMESPEED") overflows the 184 px budget with the
 * longer wording (200 px measured); the species side is tight but passes.
 * Shortened uniformly rather than leaving the species/move rows differently
 * worded.
 *
 * BACKLOG #212 review D6: xr_time_capsule_block's own move-bound refusal
 * (`tc == 2`) can no longer fire -- bdc_convert_gb_core (source/bank_down_convert.c)
 * now passes NULL moves into it (species-floor only) and clips the move bound
 * itself, per slot, via g3gb_moves_ok()/bad4/nbad instead (pdna_gen12.c's
 * gb_bank_down_bridge, right after the loss screen). PDNA_XFER_TC_MOVE_FMT has
 * had no production reader since that change -- tests/host_textfit_test.c's own
 * worst-case-width pin (kept, since the format string itself is unchanged and
 * still ships in the binary) is its only remaining caller. */
#define PDNA_XFER_TC_SPECIES_FMT  "%s: no Gen 1 form."
#define PDNA_XFER_TC_MOVE_FMT     "%s: not in Gen 1."   /* no production reader since #212 (D6) */

#define PDNA_XFER_FLUSHFAIL_TITLE "BANK NOT FULLY UPDATED"
#define PDNA_XFER_FLUSHFAIL_L1    "%d Pokemon are still in the"
#define PDNA_XFER_FLUSHFAIL_L2    "Bank. They are not lost."
#define PDNA_XFER_FLUSHFAIL_L1_ONE "%d Pokemon is still in the"      /* #391(a): the singular */
#define PDNA_XFER_FLUSHFAIL_L2_ONE "Bank. It is not lost."
/* B567-F3: "no" at exit, and a deletion an earlier save still owes failed again. The Pokemon is on that save; its copy stays
 * in the Bank and can be released there once a save is open again. */
#define PDNA_BANKCOPY_TITLE   "Bank not updated"
#define PDNA_BANKCOPY_L1_ONE  "%d moved Pokemon still has a"
#define PDNA_BANKCOPY_L2_ONE  "copy in the Bank. Release it there."
#define PDNA_BANKCOPY_L1      "%d moved Pokemon still have a"
#define PDNA_BANKCOPY_L2      "copy in the Bank. Release them there."

/* BACKLOG #150 S150-4 decision 11: the UP drop's own strings. PREP = the backup gate
 * refused (nothing moved); KEPT = the Bank write landed but release_up refused (a
 * duplicate, not a loss); REC = decision 5's ledger refusal (the mon already has a
 * restorable Gen-3 original -- point at COPY/PASTE); ORIGIN = decision 4's one-time
 * per-save prompt (Q7) plus its six game-name rows. */
#define PDNA_XFER_PREP_TITLE "COULD NOT PREPARE"
#define PDNA_XFER_PREP_L1    "The Bank backup failed."
#define PDNA_XFER_PREP_L2    "Nothing was moved."

#define PDNA_XFER_KEPT_TITLE "MOVED TO THE BANK"
#define PDNA_XFER_KEPT_L1    "It is still in the Game Boy"
#define PDNA_XFER_KEPT_L2    "save too - remove it there."

/* BACKLOG #219b: the ident32 collision refusal (drop_held_up, pdna_box.c decision 10)
 * used to be a log line + snd_error() only -- the player saw nothing on screen and a
 * refused UP move just silently stayed held. l2 is deliberately NULL at the call site
 * (msg_wait's own if (l2) guard) -- one body line reads better than a padded second. */
#define PDNA_BANK_COLL_TITLE "BANK RECORD CLASH"
#define PDNA_BANK_COLL_L1    "Nothing was moved. See log.txt."
#define PDNA_BANK_COLL_L2    "Check the card, then try again."   /* #372c: the next step */

#define PDNA_XFER_REC_TITLE  "IT CAME FROM GEN 3"
#define PDNA_XFER_REC_L1     "Use COPY here, then PASTE in"
#define PDNA_XFER_REC_L2     "the Gen 3 save to bring it back."

/* BACKLOG #150 S150-12 decision 16: the read-only mount's COPY lift (the Game Boy
 * save keeps the mon; only the Bank gets a copy) and the once-per-exit "waiting for
 * the PC" offer. PCQ_L1_FMT is measured at its worst-case COMPOSED string (255
 * Pokemon, the counter's saturation ceiling), never at the bare format -- the b178
 * pattern (tests/host_textfit_test.c). COPY_NOBACK is the honest DOWN loss-screen
 * footer for a copy cell: there is no ledger entry, so there is nothing to keep. */
#define PDNA_XFER_COPIED_TITLE "COPIED TO THE BANK"
#define PDNA_XFER_COPIED_L1    "Your Game Boy save keeps it"
#define PDNA_XFER_COPIED_L2    "too. It waits for the PC."

#define PDNA_XFER_PCQ_TITLE    "WAITING FOR THE PC"
#define PDNA_XFER_PCQ_L1_FMT   "%d Pokemon. Put them in now?"
#define PDNA_XFER_PCQ_L1_ONE_FMT "%d Pokemon. Put it in now?"      /* #392c: exactly one queued copy */
/* #407: the load-time offer whose FIRST recorded step is crossed (a transfer / Bank move): app_confirm wraps l1 to 2 lines at 184 px. The old text (80 chars + a 14-char name) ran to
 * three lines and the last ("A = forget them.") was clipped to "A =". %.10s of the step name ("Bank move" is 9); pinned at 10 x 'W' in host_textfit_test. */
/* B456: the load-time re-apply offer's footer; its body says "B = discard them." (pdna_main.c app_journal_offer). */
#define PDNA_JRN_OFFER_B_FOOT   "B = discard"
#define PDNA_JRN_CROSSED_L1_FMT "Starts at a transfer (%.10s). Redo by hand; A forgets."
/* B570-D: the load left steps out because a move was cut off (question with some to re-apply, and with none to re-apply below a transfer) */
#define PDNA_JRN_HELD_Q_FMT "Re-apply %lu step%s? %lu left out: a move was cut off."
#define PDNA_JRN_HELD_X_FMT "A move was cut off before %.10s. A forgets the steps."

#define PDNA_XFER_COPY_NOBACK_L1 "No transfer record: this copy"
#define PDNA_XFER_COPY_NOBACK_L2 "cannot be sent back."

/* BACKLOG #150 S150-12 decision 10 (folds BACKLOG #180): the bridge DOWN loss
 * screen's own "the Bank slot stays" line was a stale claim for the bridge arm
 * (the Bank slot IS emptied once the mon lands) -- LOSS_FOOT_BRIDGE replaces it
 * with this honest wording; LOSS_FOOT_PASTE keeps the original three unchanged. */
#define PDNA_XFER_BRIDGE_STAYS "The Bank slot is emptied when it lands."

/* BACKLOG #150 S150-7: the DOWN edge -- a native Bank cell back into a Game Boy save. */

#define PDNA_XFER_DOWN_CONFIRM_TITLE "MOVE TO THE GAME?"

#define PDNA_XFER_DOWN_DUP_TITLE "SAVED - BANK COPY LEFT"
#define PDNA_XFER_DOWN_DUP_L1    "The game save HAS it now."
#define PDNA_XFER_DOWN_DUP_L2    "Delete the Bank copy yourself."

#define PDNA_XFER_DOWN_NOROOM_L1 "Every box is full."

#define PDNA_XFER_PARTYFULL_TITLE "PARTY IS FULL"
#define PDNA_XFER_PARTYFULL_L1    "Send a party Pokemon to a"
#define PDNA_XFER_PARTYFULL_L2    "box first?"

/* BACKLOG #226 review D4: app_party_full_deposit_offer()'s own mail refusal -- retail's
 * MENU_STORE -> ItemIsMail -> "PLEASE REMOVE MAIL" (pokeemerald
 * src/pokemon_storage_system.c:2646-2651), applied to the offer's picker the same way. */
#define PDNA_XFER_PARTYFULL_MAIL_TITLE "CAN'T DEPOSIT"
#define PDNA_XFER_PARTYFULL_MAIL_L1    "PLEASE REMOVE MAIL"
#define PDNA_XFER_PARTYFULL_MAIL_L2    "from that Pokemon first."

/* D-Q3: per-generation confirm-footer wording -- Gen 2's box->party landing also
 * resets HP/status to full-healthy (gb_session.c's own box->party conversion), Gen 1's
 * does not (D4: HP/status are the record's own bytes, preserved). */
#define PDNA_XFER_DOWN_PARTYFOOT_G1 "Recomputes stats."
#define PDNA_XFER_DOWN_PARTYFOOT_G2 "New stats, full HP, healthy."
#define PDNA_XFER_DOWN_CL1_SZ 128     /* gb_accept_down_hook's confirm string buffer size */
#define PDNA_XFER_DOWN_PAD_PX 180     /* ui_ptext_w padding target to force line wrap */

#define PDNA_GBEDIT_PICKPARTY_TITLE "SEND WHICH PARTY MON?"
#define PDNA_GBEDIT_PICKPARTY_FOOT  "U/D pick  A ok  B cancel"

#define PDNA_XFER_ORIGIN_TITLE "WHICH GAME IS THIS?"
#define PDNA_XFER_ORIGIN_FOOT  "U/D pick  A ok  B cancel"
#define PDNA_XFER_GAME_RED     "RED"
#define PDNA_XFER_GAME_BLUE    "BLUE"
#define PDNA_XFER_GAME_YELLOW  "YELLOW"
#define PDNA_XFER_GAME_GOLD    "GOLD"
#define PDNA_XFER_GAME_SILVER  "SILVER"
#define PDNA_XFER_GAME_CRYSTAL "CRYSTAL"

/* BACKLOG #150 S150-15, decision 8: the ORIGIN card's note line for a converted mon's
 * GB ORIGINAL view. Two-digit year -- the ORIGIN card draws this fixed sys8,
 * untruncated, in PDNA_SUM_CARD_W (138 px); worst cases "CRYSTAL 26-09-16" (16
 * glyphs = 128 px) and "CRYSTAL (no date)" (17 = 136 px) both fit, a four-digit year
 * would not (host_textfit_test.c proves both worst cases). */
#define PDNA_XFER_ORIG_NOTE_FMT   "%s %02u-%02u-%02u"
#define PDNA_XFER_ORIG_NODATE_FMT "%s (no date)"
#define PDNA_XFER_ORIG_GEN_FMT    "GEN %u"          /* origin_game unknown -- xv_origin_name() NULL */

/* decision 11: the "no original" plaque -- a row that was visible (a ledger file
 * exists, decision 4's caveat) but the walk found no NATIVE_HOME entry. PF(text, 28,
 * 184) discipline, same as every other msg_wait string in this file. */
#define PDNA_XFER_ORIG_NONE_TITLE "NO ORIGINAL DATA"
#define PDNA_XFER_ORIG_NONE_L1    "The transfer record holds no"
#define PDNA_XFER_ORIG_NONE_L2    "Game Boy original."

/* ---- S5-B Part D: PASTE (GB) on an empty Game Boy cell (pdna_gen12.c) ------------- */
/* S5-C Part B1: Gen 1 is no longer refused outright -- a base-stat table now exists
 * (read live off the user's own ROM beside the .sav). GEN1_TITLE/L1 are repurposed
 * for the one refusal that remains: no <base>.gb/.gbc sits next to the save. L1 is
 * the STATIC tail of a two-line message; the dynamic "Put NAME.gb here" line is
 * built with siprintf (gb_gen1_norom_msg) and is safe by construction (msg_wait runs
 * it through ui_ptext_fit, same as every other dynamic message in this tree). */
#define PDNA_SIDECAR_GEN1_TITLE      "NO GEN-1 ROM"
#define PDNA_SIDECAR_GEN1_L1         "beside the .sav to transfer."
#define PDNA_SIDECAR_GEN1_BADROM_L1  "Bad or unreadable ROM."
#define PDNA_SIDECAR_XFER_TITLE      "CAN'T TRANSFER"
/* S5-B re-verification NEW-1: gbs_insert() only ever lands a BOX-kind record into a
 * storage box (gb_session.h's own contract) -- the party pseudo-box is refused before
 * gb_paste_write() ever touches the card. */
#define PDNA_SIDECAR_PARTY_L1        "Storage boxes only, not the party."
/* BACKLOG #50 (CREATE): pdna_gen12.c's gb_create_hook and its refusal panels.
 * Short by the same convention as the sidecar titles just above (msg_wait's
 * own ui_ptext_fit clips a long one safely regardless, but these are sized
 * to not need it). The species/level picker's OWN strings that used to live
 * here (PDNA_GBCREATE_SPECIES_TITLE/FOOT, PDNA_GBCREATE_LEVEL_TITLE/FOOT)
 * are gone along with the two bespoke pickers they belonged to
 * (gb_create_pick_species/gb_create_pick_level, BACKLOG #50 UX-parity,
 * Guy 2026-09-07): the create flow now opens pdna_pick.c's own pick_species()
 * (restricted, see pick_species_set_max_dex()) and computes the level via
 * rom_gblearn_min_level() instead of asking for either. */
#define PDNA_GBCREATE_TITLE          "CAN'T CREATE"
#define PDNA_GBCREATE_NOROM_L1       "Needs your Gen 1/2 ROM"
#define PDNA_GBCREATE_NOROM_L2       "(" PDNA_ROM_WHERE ")."
#define PDNA_GBCREATE_FULL_TITLE     "BOX FULL"
#define PDNA_GBCREATE_FULL_L1        "No empty slot here."
/* BACKLOG #187, F4: split out of the old BOX_FULL fold -- an unreadable list
 * (gb_list_count() returning <0, GBS_ERR_STRUCT's own condition) is a corrupt/
 * malformed box, not a full one; conflating the two hid the 2026-09-07 index-bug
 * class this backlog's own root-cause hunt re-derived from scratch (Step 1: every
 * refusal Guy could still hit on his own Yellow.sav turned out to be a genuinely
 * full box, not a misrouted index -- CREATE already resolves g_m->ui_box/
 * current_box correctly; this split is the other, always-latent half of that
 * same fold, caught while re-deriving the message rather than reproduced). */
#define PDNA_GBCREATE_BADLIST_TITLE  "CAN'T READ BOX"
#define PDNA_GBCREATE_BADLIST_L1     "This box's data looks corrupt."
#define PDNA_GBCREATE_BUILDFAIL_L1   "Could not build a legal record."

/* BACKLOG #265: the LEGIT COPY / FROM SCRATCH choice CREATE asks BEFORE it reads the
 * card (Guy 2026-09-29: "the user should be asked first if they want a legit copy, if
 * they wont than they build it from scratch, lvl 1 and with growl"). Same shape as the
 * KEEP AS IS / MAKE LEGAL screen (PDNA_SIDECAR_LEGAL_*): a title, prose, one "A = ..."
 * row, one "SELECT = ..." row, "B = cancel". Shown only when a ROM is registered; with
 * none, CREATE builds from scratch without asking. */
#define PDNA_GBCREATE_ORIGIN_TITLE     "NEW POKEMON"
#define PDNA_GBCREATE_ORIGIN_A         "A = LEGIT COPY"
#define PDNA_GBCREATE_ORIGIN_A_WHY     "Real level and moves, read from your ROM."
#define PDNA_GBCREATE_ORIGIN_SEL       "SELECT = FROM SCRATCH"
#define PDNA_GBCREATE_ORIGIN_SEL_WHY   "Level 1 with Growl, built right away."
#define PDNA_GBCREATE_ORIGIN_B         "B = cancel"
/* pdna_pick.c's pick_item(), restricted mode (UX-parity audit, Guy 2026-09-07:
 * the GB editor's item row now opens the SAME picker the Gen-3 flow uses,
 * pick_item_set_gen1_2_held(), instead of stepping a raw byte). #340a: the held-item pickers now
 * show REAL names (gb_item_label); descriptions come from the ROM (#340b), so the line below
 * is only the honest placeholder for a build/mount that has none. */
/* #437: the portrait frame (68 px wide, x 12..79) of the dex detail AND the Gen-3 summary when no sprite can be drawn. With NO ROM registered
 * it is four centred lines (ui_ptext, proportional face, drawn by pdna_summary_noart_pointer): "no art" / "Add a ROM:" / "Settings >" /
 * "Game ROM" (y 26/36/46/56); a registered Gen-3 ROM gets the plain "no art" alone, and a Game-Boy-only owner the five-line Gen-3 wording below (romhint2 #448b). */
#define PDNA_DEX_NOART_L1 "no art"
#define PDNA_DEX_NOART_L2 "Add a ROM:"
#define PDNA_DEX_NOART_L3 PDNA_ROM_WHERE_A
#define PDNA_DEX_NOART_L4 PDNA_ROM_WHERE_B
/* romhint F1: the portrait frame is a LIGHT blue gradient (pdna_summary.c portrait_bg: RGB15 (16,22,30) at the top to (10,16,26)
 * at the bottom), so the dim UI ink (17,18,21) vanished on it. A near-black navy reads on both ends. Frame x 12..79 (68 px). */
#define PDNA_DEX_NOART_INK   RGB15(1, 2, 6)
#define PDNA_DEX_NOART_FX    12
#define PDNA_DEX_NOART_FW    68
/* romhint2 #448b: no Gen-3 ROM but a Gen 1/2 ROM registered -> five lines: L1 "no art" / G3_L2 / G3_L3 / L3 / L4 ("Add a Gen-3" / "ROM:" /
 * "Settings >" / "Game ROM", y 26/36/46/56/66: line 1 must clear the 11-px GB-origin chip at y15..25). Same dark ink, same frame, so both widths (68 and the box pane's 66) are pinned. */
#define PDNA_DEX_NOART_G3_L2 "Add a Gen-3"
#define PDNA_DEX_NOART_G3_L3 "ROM:"
/* romhint2 #448a: the box screen's PKMN DATA pane (checker x 5..70, y 15..80) draws the same pointer when NOTHING else was drawn:
 * frame x 5, 66 px wide, lines shifted +2 (the checker's centre is 2 px below the summary frame's). */
#define PDNA_BOX_NOART_FX    5
#define PDNA_BOX_NOART_FW    66
#define PDNA_BOX_NOART_DY    2
#define PDNA_ITEM_NO_DESC_YET  "No text. Add a ROM: " PDNA_ROM_WHERE   /* #437: Gen 2, no GB ROM registered */
#define PDNA_ITEM_NO_DESC_NOROM_GEN1 "No Gen 1 item text exists"        /* #437: a ROM cannot help, so no pointer */
#define PDNA_ITEM_NO_DESC_UNREAD   "No description available"          /* #437: a ROM IS registered but gave none */
/* BACKLOG #195: the NAMED restricted picker (g_item_gen set -- real Gen-1/2
 * item names + a gbb_pocket_of() category filter) adds ST for that filter,
 * same length (28 cols) as the unrestricted picker's own footer above it. */
#define PDNA_ITEM_GB2_FOOT     "A pick START filter SELECT find B back"
#define PDNA_ITEM_FOOT         "A pick L/R view START filter SELECT find B back"
#define PDNA_SIDECAR_MKDIR_TITLE     "LINK FILE FOLDER"
#define PDNA_SIDECAR_FULL_TITLE      "LINK FILE FULL"
#define PDNA_SIDECAR_FULL_L1         "Too many clones of this Pokemon."
#define PDNA_SIDECAR_NOTWRITTEN_TITLE "LINK FILE NOT WRITTEN"
#define PDNA_SIDECAR_NOTWRITTEN_L2   "Nothing transferred."
/* #416(b): a bad <key>.pds.tmp could not be set aside because <key>.pds.tmp.bad is stuck -- line 1 NAMES that file
 * (built at runtime from the ledger's own name; worst case 28 glyphs, textfit-pinned), line 2 is this. */
#define PDNA_SIDECAR_STUCK_L2        "Delete it on a PC."
/* BACKLOG #246 review F4 fix: gb_paste_write's own pre-gbsc_add guard. Two live
 * entries in one .pds that share BOTH the fingerprint (already guaranteed -- one
 * file per key) AND species_written are indistinguishable to xr_resolve_home's
 * own tiebreak (first match wins); the SECOND deposit of that pair silently binds
 * to the wrong entry and a later restore swaps the two originals. Refuse the
 * creation instead, naming the real reason. */
#define PDNA_SIDECAR_AMBIG_TITLE     "ALREADY OVER THERE"
#define PDNA_SIDECAR_AMBIG_L1        "Another Pokemon with the same"
#define PDNA_SIDECAR_AMBIG_L2        "trainer and DVs is over there."
/* BACKLOG #40(c): gb_paste_write()/gb_paste_hook's own STRUCTURAL refusals (the
 * conversion already succeeded and the loss screen was already accepted -- gbs_insert()
 * itself then said no: the box filled up between the check and the write, or the list
 * came back malformed) used to reuse PDNA_GBEDIT_REFUSED_TITLE ("EDIT REFUSED"), which
 * reads as though an EDIT was refused when this is a PASTE (a Gen-3 -> GB transfer).
 * Distinct title, same (28, 184) proportional clamp as every other GBEDIT/SIDECAR
 * title in this file. NOT used for the earlier PDNA_SIDECAR_XFER_TITLE refusals above
 * (species/move/Egg/no-ROM) -- those already name the problem specifically; this one
 * is for the generic "it didn't land" cases only. */
#define PDNA_SIDECAR_XFER_REFUSED_TITLE "TRANSFER REFUSED"
/* P470-PASTE 2590: the Pokemon landed in the Game Boy save but its held item could not enter the bag (the pocket
 * filled or the stack saturated between the loss screen and the write). The item is kept in the ledger entry. */
#define PDNA_SIDECAR_ITEMSTAY_TITLE  "ITEM STAYED BEHIND"
#define PDNA_SIDECAR_ITEMSTAY_L1     "The bag had no room, so the"
#define PDNA_SIDECAR_ITEMSTAY_L2     "item stayed behind."
/* P470-PASTE step 4: a PENDING ledger entry (never removable) is left by a paste whose settle or whose own undo write failed; the
 * paste may or may not have landed. The retry of the same Pokemon names it instead of the AMBIG wording (P470-ENDFIX-A: and does
 * not claim the first transfer failed). */
#define PDNA_SIDECAR_PENDING_TITLE   "EARLIER TRANSFER"
#define PDNA_SIDECAR_PENDING_L1      "An earlier transfer of this"
#define PDNA_SIDECAR_PENDING_L2      "Pokemon may not have finished."
/* P470-GBRET (B468/B485): a re-send of an unfinished transfer checks the OPEN Game Boy save. PRESENT = the Pokemon is on it (the
 * earlier transfer finished); ABSENT = it is not on it (the earlier transfer did not finish). Confirm lines are the app_confirm body. */
#define PDNA_SIDECAR_HERE_TITLE      "ALREADY ON THIS SAVE"
#define PDNA_SIDECAR_HERE_CONFIRM    "Clear the Bank copy?"
#define PDNA_SIDECAR_NOTDONE_TITLE   "NOT FINISHED"
#define PDNA_SIDECAR_NOTDONE_L1      "It is not on this save."
#define PDNA_SIDECAR_NOTDONE_L2      "Sent to another save? Open it."
#define PDNA_SIDECAR_NOTDONE_CONFIRM "Forget it and send now?"

/* The transfer-down loss screen (pdna_gen12.c gb_paste_loss_screen): one short line per
 * Gen3ToGbLoss flag set, from a const {flag, text} table -- texts measured here.
 * S5-B review fix #4: two of Gen3ToGbLoss's 17 flags (pokerus_dropped,
 * friendship_dropped) had no row at all. The screen's own fit has exactly 2 px of
 * slack (host_textfit_test.c's own worst-case check), so the fix is ROW-COUNT-NEUTRAL:
 * ITEM and SECRETID merge into one row (both are "this one plain fact about the mon
 * does not survive"), freeing exactly the one row POKERUS needs -- still 10 conditional
 * rows total, not 11. */
#define PDNA_SIDECAR_LOSS_TITLE      "WHAT WON'T TRANSFER"
#define PDNA_SIDECAR_LOSS_NATURE     "Nature and ability"
#define PDNA_SIDECAR_LOSS_RIBBONS    "Ribbons and contest stats"
#define PDNA_SIDECAR_LOSS_METDATA    "Met place / level / ball"
#define PDNA_SIDECAR_LOSS_IVS        "IVs halved to DVs"
#define PDNA_SIDECAR_LOSS_EVS        "EVs rescaled"
/* BACKLOG #247: exp_floored shares the EVS row's slot (pdna_gen12.c's loss_evs_text())
 * -- the screen has zero spare rows, same reasoning as the item row's ITEMSECRET
 * merge below. */
#define PDNA_SIDECAR_LOSS_EXP_FLOORED "EXP: within-level progress reset"
#define PDNA_SIDECAR_LOSS_EVS_EXP    "EVs rescaled; EXP progress reset"
#define PDNA_SIDECAR_LOSS_ITEMSECRET "Held item and Secret ID"
#define PDNA_SIDECAR_LOSS_ITEMBEHIND "Held item stays behind"   /* #376: a Game Boy source with no nameable item */
#define PDNA_SIDECAR_LOSS_POKERUS    "Pokerus and friendship"
#define PDNA_SIDECAR_LOSS_SHINY      "Shiny not preserved"
#define PDNA_SIDECAR_LOSS_GENDER     "Gender not preserved"
#define PDNA_SIDECAR_LOSS_NAME       "Nickname/OT changed"
/* BACKLOG #177: gb_paste_loss_screen's own text picker (pdna_gen12.c loss_name_text())
 * shows ONE of these two in place of the generic line above when only the OT name or
 * only the nickname is the one that lost a glyph -- row-count-neutral (same one
 * conditional row, still 10 total, the screen's 2 px of slack survives). review F2:
 * the bridge is bidirectional (gb_bank_down_bridge's dst_gen can be either Gen-1 or
 * Gen-2 -- the mounted session is whichever generation is NOT the source cell's own),
 * so naming "Gen 1" specifically was wrong on a 1->2 transfer; generation-neutral
 * wording reads correctly either way. Both measured at 4/UI_SCR_W-8 like every other
 * row here (158 px / 162 px, host_textfit_test.c). */
#define PDNA_SIDECAR_LOSS_OTNAME     "OT name: a glyph didn't transfer"
#define PDNA_SIDECAR_LOSS_NICKNAME   "Nickname: a glyph didn't transfer"
#define PDNA_SIDECAR_LOSS_KEPT_L1    "Kept in /PokeDNA/xfer;"   /* BACKLOG #150 S150-6: was /PokeDNA/sidecar */
#define PDNA_SIDECAR_LOSS_KEPT_L2    "restored when it comes back."
#define PDNA_SIDECAR_LOSS_STAYS      "The copy in your Gen-3 save stays."
#define PDNA_SIDECAR_LOSS_A_TRANSFER "A = transfer"
#define PDNA_SIDECAR_LOSS_B_CANCEL   "B = cancel"

/* BACKLOG #104 R1: the KEEP AS IS / MAKE LEGAL choice, gb_paste_legal_screen
 * (pdna_gen12.c) -- a SEPARATE, additive screen shown only when
 * gen3_to_gb_evo_needs_fix() finds a correction to offer (most transfers never see
 * it). Not folded into gb_paste_loss_screen's own rows: that screen's worst-case
 * height (all 10 loss flags + the fixed lines) already lands exactly on the last
 * pixel the display has (host_textfit_test.c's own "loss screen worst-case height"
 * check) -- there is no room left to add a row there. This screen gets its own full
 * ui_clear() budget instead, reusing the SAME primitives (ui_text/ui_ptext_fit/
 * s_wait) and the SAME "A = .../B = cancel" hint convention gb_paste_loss_screen
 * already ships -- not a new screen kind, one more instance of the same shape. The
 * third choice reuses this codebase's own established third-action key (KEY_SELECT,
 * e.g. pdna_gen12.c:798) rather than "X", which does not exist on a GBA pad. */
#define PDNA_SIDECAR_LEGAL_TITLE      "SEND TO GAME BOY"
/* D3 (UX parity with gb_paste_loss_screen, its Gen-3 twin -- that screen names every
 * loss and reassures the copy comes back unchanged; this screen owed the same two
 * things: WHY it is asking, and the same promise). Two WHY wordings, not one:
 * gen3_to_gb_evo_needs_fix() always corrects to pk_evo_floor()'s answer, and that
 * floor is sometimes the true evolution level (pk_evo_floor == pk_evo_min_level) and
 * sometimes the lower wild-caught floor for one of the 23 species evolutions.h lists
 * that are catchable below their own evolution level (Sootopolis' Super Rod Gyarados
 * at L5). "Evolves at L20" would be a false claim for a species whose real evolution
 * level is higher than the floor being offered -- gb_paste_legal_screen picks between
 * the two at runtime by comparing the two floors, never says "evolves at" unless that
 * is literally true. WHY_FMT's wording mirrors the checker's own phrasing (the
 * SUSPECT text in gen3_legality_hooks.c pk2_hook_evolution, "Evolves at L36, this one
 * is L5" -- dictionary discipline, one phrase for one fact everywhere it appears). */
#define PDNA_SIDECAR_LEGAL_WHY_FMT       "%s evolves at L%u; this one is L%u."
#define PDNA_SIDECAR_LEGAL_WHY_FLOOR_FMT "%s legal from L%u; this one is L%u."
#define PDNA_SIDECAR_LEGAL_BACK       "Either way it comes back unchanged."
#define PDNA_SIDECAR_LEGAL_KEEP_ROW   "A = KEEP AS IS"
#define PDNA_SIDECAR_LEGAL_FIX_FMT    "SELECT = MAKE LEGAL (%u -> %u)"

/* BACKLOG #150 S150-10 decision 7: gb_paste_legal_screen_ex's extra rows -- shown when
 * one or more move slots are out of range for the destination generation (G-H8). One
 * swap row per bad slot ("ROCK TOMB -> WHIRLPOOL", or "-> (no move)" when nothing
 * eligible was found); KEEP AS IS is greyed the moment any slot is bad (decision 8: A
 * is not even in the wait mask then, so no row needs "why" beyond this text itself). */
#define PDNA_XFER_SWAP_FMT           "%s -> %s"
#define PDNA_XFER_SWAP_NONE          "(no move)"
#define PDNA_SIDECAR_LEGAL_KEEP_OFF  "KEEP AS IS: not possible here"
#define PDNA_SIDECAR_LEGAL_FIX_MOVES "SELECT = MAKE LEGAL (swap moves)"
/* BACKLOG #150 S150-10 decision 10: gb_gen12_norom_msg's Gen-2 title -- Gen 1's own
 * PDNA_SIDECAR_GEN1_TITLE/_L1 are reused for both generations otherwise (L1's wording
 * -- "beside the .sav to transfer." -- never named an extension, so it needs no
 * Gen-2 twin). */
#define PDNA_SIDECAR_GEN2_TITLE      "NO GEN-2 ROM"
/* BACKLOG #212 review D9: the bridge's OWN zero-move refusal (gb_bank_down_bridge)
 * runs strictly after the base-stats gate already proved a <base>.gb/.gbc ROM sits
 * beside the save (GB1BASE_NO_ROM is refused earlier, at the base-stats lookup) --
 * "NO GEN-1 ROM" would be a false claim there. This pair says the true reason: the
 * fill found no eligible move in the destination generation's learnset at all. */
#define PDNA_SIDECAR_NOMOVES_TITLE1  "NO MOVES FOR GEN 1"
#define PDNA_SIDECAR_NOMOVES_TITLE2  "NO MOVES FOR GEN 2"
#define PDNA_SIDECAR_NOMOVES_L1      "Learnset not found."
/* Full-screen list (gb_pick_box's own geometry: title y=3, rule y=13), not a scrolling
 * picker -- rows are drawn only for flags actually set, so the common case is much
 * shorter than the worst case the host test pins: 10 conditional Gen3ToGbLoss lines +
 * KEPT_L1/L2 + STAYS + A + B = 14 lines at ROW_H, plus two ROW_H/2 gaps, must still
 * clear the screen (UI_SCR_H = 160) -- see gb_paste_loss_screen's own layout. */
#define PDNA_SIDECAR_LOSS_ROW_Y0     16
#define PDNA_SIDECAR_LOSS_ROW_H      9

/* pdna_gbedit.c's DV-orphan warning (Part E): shown once per editor visit, on the first
 * adjust/press of a DV row, when the mon's current key already has a sidecar file. */
#define PDNA_SIDECAR_DV_TITLE        "LINK FILE WARNING"
#define PDNA_SIDECAR_DV_L1           "Changing DVs orphans the link file."
#define PDNA_SIDECAR_DV_L2           "A = continue"

/* BACKLOG #150 S150-6, decision 8/G-H5: the reroll re-key guard, shown by
 * app_xfer_pid_guard() (source/pdna_main.c) at the editor's commit chokepoint
 * (app_box_browse/party_browse) when a saved edit changed a mon's PID or OT id AND
 * a transfer-ledger record already exists under the OLD key. app_confirm's own
 * title+L1 shape is the model (source/pdna_app.h:380). */
#define PDNA_XFER_REKEY_TITLE        "LINK FILE WARNING"
#define PDNA_XFER_REKEY_L1           "Breaks the link to its GB original."
/* D-Q3: shown (msg_wait, a plain notice, not a confirm) only when the re-key runs
 * AFTER a verified commit and fails -- the save itself already landed; the OLD
 * record file is kept and logged, never lost. */
#define PDNA_XFER_REKEY_FAILED_TITLE "RE-LINK NOT FINISHED"   /* B558-F1: the new link is in place; only an old file may stay */
#define PDNA_XFER_REKEY_FAILED_L1    "Saved. The link move did not finish."
#define PDNA_XFER_REKEY_FAILED_XL1   "The link move did not finish."   /* B555-F4: also true when only the last delete failed; the Transfers screen: nothing was saved */
/* A file ALREADY exists at the new key -- two records sharing one PID+OTID would be
 * a DUPLICATE, not a merge (decision 8); refused before anything is written. */
#define PDNA_XFER_REKEY_DUP_TITLE    "CANNOT RE-LINK"
#define PDNA_XFER_REKEY_DUP_L1       "A link file already has that PID."

/* The GB info page's extra line (Part E): "N here came from Gen 3". Built dynamically
 * (the count is data), but the trailing text is fixed and measured here at its widest
 * plausible count prefix ("30 " -- a box tops out at G3_IN_BOX/gb_list_capacity, well
 * under 100). */
#define PDNA_SIDECAR_INFO_SUFFIX     " here came from Gen 3"

/* app_copy()'s toast, shown only when a GB source is active (copy_native registered)
 * -- an ordinary same-generation Gen-3 copy keeps its original "(kept until
 * overwritten)" line. S5-B re-verification NEW-3: retired PDNA_SIDECAR_COPY_NATIVE/
 * CONVERTED, which claimed "lossless" for every GB mon including Gen-1 mons and
 * never-transferred-down Gen-2 mons -- neither of which a later PASTE can actually
 * merge losslessly, since that needs a sidecar entry that does not exist for them.
 * These two are gated on has_sidecar (the real answer) instead of from_gb (only "was
 * the native record captured", which is not the same question). */
#define PDNA_SIDECAR_COPY_HAS        "Link file found: pastes lossless"
#define PDNA_SIDECAR_COPY_NONE       "No link file: paste will convert it"

/* S5-C Part B2: gb_reconcile_on_load()'s one confirm screen (app_confirm(), so the
 * footer is app_confirm's own standard "A = yes / B = no" -- "yes" means release).
 * The title is built dynamically ("N " + this suffix, siprintf into a 40 B buffer);
 * measured here at a worst-case count prefix the same way PDNA_SIDECAR_INFO_SUFFIX
 * is (a save's party+PC together top out at 6 + G3_TOTAL_BOXES*G3_IN_BOX == 426, so
 * "426 " is the true worst case, wider than "30 "/"999 " would suggest).
 *
 * S5-C review #4: RECON_L1 now says permanent deletion explicitly, matching the
 * single-mon confirm's own wording (pdna_main.c app_release(): "Release this
 * Pokemon?" / "Deleted permanently.") -- silence on that point read as gentler than
 * the action actually is. Two lines via app_confirm's own ui_ptext_wrap(...,2,...). */
#define PDNA_SIDECAR_RECON_TITLE_SUFFIX "POKEMON TRANSFERRED"
#define PDNA_SIDECAR_RECON_L1           "Release the originals? Deleted permanently."
#define PDNA_SIDECAR_RECON_NOTUPD_TITLE "LINK FILE NOT UPDATED"
#define PDNA_SIDECAR_RECON_NOTUPD_L1    "Release saved; a link file wasn't."
/* S5-C review #4: shown after A only when fewer than N were actually released (the
 * party floor, or a duplicate-entry dedupe) -- the user was promised N, so a silent
 * shortfall would read as the feature simply not working. K/N are data (siprintf). */
#define PDNA_SIDECAR_RECON_PARTIAL_TITLE "PARTIAL RELEASE"
#define PDNA_SIDECAR_RECON_PARTIAL_L2    "rest skipped (party floor/dupes)."
/* S5-C 2nd review #2: shown instead of (not alongside) the PARTIAL_RELEASE message
 * above when a release was made in RAM but app_commit_pc()/app_commit_sb1() then
 * FAILED to persist it -- the underlying reason was already shown by that commit's
 * OWN failure screen (app_save_finalize's "BACKUP FAILED"/"WRITE FAILED"/etc., which
 * names the real SfStatus); this one just says, specifically for this feature, that
 * the release itself did not reach the card and nothing was claimed. */
#define PDNA_SIDECAR_RECON_NOSAVE_TITLE  "RELEASE NOT SAVED"
#define PDNA_SIDECAR_RECON_NOSAVE_L1     "Not saved; nothing was claimed."

/* S5-C review #5: view_save()'s load_phase_n() label for gb_reconcile_on_load() --
 * it can read/write several SD files before the box screen ever paints, and
 * without its own label the screen would still show the PREVIOUS phase's text for
 * however long that takes, which reads as a hang on the wrong step. Measured below
 * against the same "step/PDNA_LOAD_STEPS " prefix load_phase_n() itself builds
 * (pdna_main.c); PDNA_LOAD_STEPS is pdna_main.c-internal, so the prefix is a
 * literal here, commented so a step-count change is not missed. */
#define PDNA_LOAD_PHASE_SIDECARS "Checking link files..."

/* ---------------------------------------------------------------------------
 * Settings + Rumble pages (source/pdna_main.c)
 *
 * These rows are sys8 (a FIXED 8 px cell), and libtonc's TTE does not clip at the right
 * margin — it WRAPS. "Yard visitors:  Needs your ROM" was 30 columns at x=10, and the
 * two that did not fit reappeared as "OM" at x=0 on top of the row below. Every string
 * here is therefore length-critical; the host test measures them. */
#define PDNA_SET_ROW_X        10
#define PDNA_SET_ROW0_Y       18
/* 12, from 13 (and ROW0_Y 18, from 24): #234 slice 4 added two rows (History size, Clear history) and dropped the two
 * "Animations + Rumble have per-item submenus" help lines (both rows already carry a ">"), so ten rows fit above the
 * one remaining note. The 10th row's ink still clears PDNA_SET_HELP_Y1 (host-checked). */
#define PDNA_SET_ROW_PITCH    12
#define PDNA_SET_ROWS         10   /* Backups, Animations, Yard, Game ROM, Extract art, Rumble, History size, Clear history, Clear backups, Close */
/* The selection highlight panel: ui_panel(2, y - PDNA_SET_ROW_PANEL_YOFF, 236,
 * <height>, ...). Normal rows use PDNA_SET_ROW_PANEL_H == PDNA_SET_ROW_PITCH, so
 * consecutive rows' panels exactly TOUCH with no gap (row i's panel bottom is
 * y_i - YOFF + H - 1 == y_i + 10; row i+1's panel top is y_(i+1) - YOFF == y_i + 11
 * -- contiguous). The LAST row has no row below it to touch, only the help text at
 * PDNA_SET_HELP_Y1 (the top of the block below the rows) -- a full PDNA_SET_ROW_PANEL_H-tall panel there would reach
 * ROW0+(ROWS-1)*PITCH - YOFF + H - 1 = 18+108-2+12 = 136, INTO that block's first ink row. PDNA_SET_ROW_LASTPANEL_H is
 * 2 px shorter so the last row's panel bottoms out at 133 -- host-checked in tests/host_textfit_test.c ("settings last
 * row panel clear of help"). */
#define PDNA_SET_ROW_PANEL_YOFF   2
#define PDNA_SET_ROW_PANEL_H      PDNA_SET_ROW_PITCH
#define PDNA_SET_ROW_LASTPANEL_H  10
#define PDNA_SET_FOOT_X        4
#define PDNA_SET_HELP_X        8
#define PDNA_SET_HELP_Y1     136   /* the first y below the rows (the note's block); the two help lines that sat here are gone */
#define PDNA_SET_NOTE_Y      142
#define PDNA_SET_FOOTER_Y    152

#define PDNA_SET_BACKUP_FMT  "Backups:  %s"
#define PDNA_SET_BACKUP_MODES(X) \
  X("New each time") X("Single (rolling)") X("Skip (none)")
#define PDNA_SET_YARD_FMT    "Yard visitors:  %s"
/* "Needs your ROM" made this row 30 columns wide — two past the 28 the screen holds.
 * "Set Game ROM" is 28 columns AND points at the row that fixes it. */
#define PDNA_SET_YARD_NEEDROM "Set Game ROM"
#define PDNA_SET_YARD_ON      "On"
#define PDNA_SET_YARD_OFF     "Off"
/* every value the %s can take, for the test to try all of them */
#define PDNA_SET_YARD_VALUES(X) \
  X(PDNA_SET_YARD_NEEDROM) X(PDNA_SET_YARD_ON) X(PDNA_SET_YARD_OFF)

/* Extract-art row (Phase 2, docs/analysis-2026-08-19-rom-art/DESIGN.md Sec 3.1) — one
 * row, three states, same "%s" pattern as Yard visitors above; the fourth (cached,
 * with a byte count) is its own format since the value is numeric, not enumerable. */
#define PDNA_SET_ART_FMT      "Extract art:  %s"
#define PDNA_SET_ART_NEEDROM  "Set Game ROM"
#define PDNA_SET_ART_NOOMEGA  "Omega only"
#define PDNA_SET_ART_ARTOFF   "ROM art is off"   /* #403a: a ROM IS registered, its art is switched off */
#define PDNA_SET_ART_MAPONLY  "ROM has no art"    /* #439: a ROM IS registered (path set, art on) but serves no icon tables -- an unpinned R/S revision */
#define PDNA_SET_ART_VALUES(X) X(PDNA_SET_ART_NEEDROM) X(PDNA_SET_ART_NOOMEGA) X(PDNA_SET_ART_ARTOFF) X(PDNA_SET_ART_MAPONLY)
#define PDNA_SET_ART_GO       "Extract art from ROM  >"
#define PDNA_SET_ART_CACHED_FMT "Extract art:  %lu KB cached"
/* worst-case KB the host test tries against PDNA_SET_ART_CACHED_FMT's width budget;
 * icons.bin alone is ~441 KB and every phase combined is designed to stay under 1 MB,
 * so 3 digits is the real ceiling this format has to survive */
#define PDNA_SET_ART_CACHED_MAXKB 999u
/* Game ROM row (item 7's detach switch shows up here, not as its own row — see
 * pdna_main.c's rom_row_menu). Worst case is the longest rom_kind_name() ("LeafGreen",
 * 9 chars) or the detached suffix, whichever is longer; both are well inside budget. */
#define PDNA_SET_ROM_FMT      "Game ROM:  %s"
#define PDNA_SET_ROM_NOTSET   "not set"
#define PDNA_SET_ROM_FUSED_FMT "fused %s"        /* P451: the game appended to this image (validated) */
#define PDNA_SET_ROM_ARTOFF   "set, art OFF"
#define PDNA_SET_ROM_GBONLY   "GB only"          /* #412: no Gen-3 ROM, but a Gen 1/2 ROM path is registered */
#define PDNA_SET_ROM_MAPONLY  "map only"         /* #439: a Gen-3 path is registered and art is on, but no icon tables open (unpinned R/S revision) */
#define PDNA_SET_ROM_LONGEST_KIND "LeafGreen"
#define PDNA_SET_ROM_VALUES(X) \
  X(PDNA_SET_ROM_NOTSET) X(PDNA_SET_ROM_ARTOFF) X(PDNA_SET_ROM_GBONLY) X(PDNA_SET_ROM_MAPONLY) X(PDNA_SET_ROM_LONGEST_KIND)
/* #397: the History screen's discarded-branch wording (pdna_hist.c h_row). FORK row: "<+|-> <n> discarded branch(es)" fitted into 150 px at x=13;
 * a sibling row's right label is "discarded" (right-aligned at UI_SCR_W-6, never wider than the "other branch" it replaces). */
#define PDNA_HIST_FAILED      "History off: card error"   /* P470-STRETCH B474: 23 chars: the Box footer toast when edit history could not start this session (the journal prepare/open hit a card error) while editing is allowed: the edits still save, only undo is gone */
#define PDNA_UNDO_OUTSIDE     "Save not in history."   /* P470-NOTICE: 20 chars: the toast / History line when the history cannot reach this save's state (an outside edit, or a step the journal could not record: it names the reachability, not who wrote) */
#define PDNA_HIST_DISC        "discarded"
/* B567 f7: undo, redo and a History jump refused while TAKE ITEM's item is carried (msg_wait, 28/184). */
/* B570: a refused undo/redo of an item step in the Box (msg_wait line 2), and a History jump refused with nothing moved. */
#define PDNA_UNDO_ITEM_L2     "Not by this key. Look in History."
#define PDNA_HIST_UNMOVED     "Nothing moved."
/* B578: the jump onto an undone branch (pdna_hist.c, app_history_branch). The confirm's title and line are the 160 / 183 of 184 px;
 * the footers are tonc's sys8 at x=4 (29 characters at most). */
#define PDNA_HIST_ASK_T       "History is full. Go there anyway?"
#define PDNA_HIST_ASK_L       "The steps you leave may be dropped."
#define PDNA_HIST_GONE        "Its start is no longer kept."
#define PDNA_HIST_MOVED_KEPT  "Moved. Old branch is kept."
#define PDNA_HIST_MOVED       "Moved."
#define PDNA_HIST_MOVING_FMT  "Moving %d steps, wait"
#define PDNA_HIST_OTHER       "OTHER BRANCH"
#define PDNA_HIST_PART        "-- the branches part here --"
#define PDNA_HIST_SPLITS      "splits here"
#define PDNA_HIST_CUTOFF      "cut off"
#define PDNA_HIST_FOOT_LOOK   "A look  START newest  B back"
#define PDNA_HIST_FOOT_JUMP   "A jump here  B close"
#define PDNA_HIST_FOOT_DENY   "A -  B close"
#define PDNA_CARRY_TITLE      "NOT NOW"
#define PDNA_CARRY_L1         "You are carrying an item."
#define PDNA_CARRY_L2         "GIVE ITEM to a Pokemon first."
#define PDNA_CARRY_SAVE_L1    "This item is from the save."   /* GIVE ITEM on the other side than TAKE ITEM (msg_wait, 28/184) */
#define PDNA_CARRY_BANK_L1    "This item is from the Bank."
#define PDNA_CARRY_SIDE_L2    "Give it to a Pokemon there."
#define PDNA_CARRY_FAIL_T     "NOT SAVED"   /* B567 f8: a Bank TAKE/GIVE ITEM whose write failed: the record and the hand are put back */
#define PDNA_CARRY_FAIL_L1    "The Bank box was not saved."
#define PDNA_CARRY_FAIL_L2    "The item stays where it was."
#define PDNA_CARRY_CLOSE_T    "Close, lose the item?"   /* app_confirm title + line: B567 f7, closing a save with a taken item in the hand */
#define PDNA_CARRY_CLOSE_L1   "The taken item will be gone."
/* Wallpaper chooser caption (pdna_box.c wallpaper_pick): sys8, centred in a fixed panel wide enough for the
 * longest caption; the worst of the 32 names with its set number and the Walda star is below (B567 f7). */
#define PDNA_WPCAP_X          42
#define PDNA_WPCAP_W          156
#define PDNA_WPCAP_WORST      "7/16 Pokecenter2 *"
#define PDNA_HIST_DISC_FORK_WORST "- 999 discarded branches"
#define PDNA_SET_ROW_CLEAR   "Clear backups (this save)"
/* #234 slice 4: the undo journal's two rows. The size presets are the retention cap in 64 KiB segments (16 / 8 / 4); a
 * SMALLER cap applies when a save next opens, a BIGGER one only to a history created after Clear history (the ring's
 * slot files are fixed once made). */
#define PDNA_SET_HIST_FMT     "History size:  %s"
#define PDNA_SET_HIST_VALUES(X) X("1 MiB") X("512 KiB") X("256 KiB")
#define PDNA_SET_ROW_HCLEAR   "Clear history (this save)"
#define PDNA_SET_HCLEAR_TITLE "Delete ALL history?"
#define PDNA_SET_HCLEAR_L1    "Undo steps for this save."
#define PDNA_SET_HSIZE_TITLE  "HISTORY SIZE"
#define PDNA_SET_HSIZE_L1     "Smaller: next time it opens."
#define PDNA_SET_HSIZE_L2     "Bigger: after Clear history."
#define PDNA_SET_NOTE        "Yard visitors are scenery, not your Pokemon."
#define PDNA_SET_FOOT        "A change/do  U/D move  B back"

/* Rumble page: the help sentence and the control hints used to share the y=150 row as
 * "GAME RTC on. <>adj A toggle B" — one full row, which is why the hint had to drop its
 * "back". Three separate rows now, and the cue rows must end above the first of them. */
#define PDNA_RMB_ROW0_Y       24
#define PDNA_RMB_ROW_PITCH    14
#define PDNA_RMB_HELP_X        8
#define PDNA_RMB_HELP_Y1     132
#define PDNA_RMB_HELP_Y2     141
#define PDNA_RMB_HELP1       "Needs an EZ-Flash Omega"
#define PDNA_RMB_HELP2       "with GAME RTC on."
#define PDNA_RMB_FOOT        "<> adjust  A toggle  B back"

/* Two rows above the cue list: Strength and Duration. */
#define PDNA_RMB_STEPPERS      2

/* ---------------------------------------------------------------------------
 * Settings > Game ROM > Sprites grid (source/pdna_main.c, slice E4)
 *
 * A 5 (kind, sprite_era.h's SeSaveKind) x 5 (place, SePlace) grid of the user's
 * chosen SeEra per cell. Reached from rom_row_menu, not its own PDNA_SET_ROWS row
 * (that list is already full at 8 -- same "no new slot" pattern E3's two GB-ROM
 * rows and item 7's ROM-art toggle used).
 *
 * Kind labels (se_kind_name) are sys8 in a narrow left gutter; era CELL text
 * (se_era_name) is PROPORTIONAL (ui_ptext), not sys8 -- "Native" is 48 px at sys8's
 * fixed 8 px/glyph, wider than one 40 px column, but only 31 px proportional (N6+a6+
 * t5+i2+v6+e6, ui_font_w), comfortably inside it (host-checked against ui_font_w
 * directly, tests/host_textfit_test.c -- not a re-typed guess). Column HEADERS are
 * this file's own short abbreviations (PDNA_SETSPR_PLACE_HDR*), not se_place_name()'s
 * full labels -- "SUMMARY" alone is 7 sys8 columns (56 px), wider than one column. */
#define PDNA_SETSPR_TITLE      "SPRITES"
#define PDNA_SETSPR_LABEL_X     2
#define PDNA_SETSPR_LABEL_W    34   /* se_kind_name()'s longest is 4 chars = 32 px sys8 */
#define PDNA_SETSPR_COL0_X     38
#define PDNA_SETSPR_COL_PITCH  40   /* 5 columns, 38..238 px -- inside the 240 px screen */
#define PDNA_SETSPR_HDR_Y      18
#define PDNA_SETSPR_ROW0_Y     28
#define PDNA_SETSPR_ROW_PITCH  16
#define PDNA_SETSPR_HELP_Y1   124
/* E5b (Guy, 2026-09-06): NATIVE means different things at different places, and this
 * is the one line of screen budget to say so -- at the box GRID (PC/BANK), it is now
 * the icon STORE's own picture for every mon (imports included, opt-in required for a
 * bitmap era cell); everywhere else (PARTY/SUMMARY/a GB save's own GBGRID) it is still
 * "the record's own era", unchanged. 29 sys8 chars is the hard budget (SCR_W - PDNA_
 * SET_HELP_X, host_textfit_test.c's "Settings > Sprites grid" section) -- too tight to
 * spell out both halves, so this line names the GRID (the place this whole screen's
 * per-mon overlay actually draws on) and leaves party/summary to the unsurprising
 * default they always had. */
#define PDNA_SETSPR_HELP1     "NATIVE: PC/BANK = game icons"
/* D8 (E4 review): a second, honest line -- the box GRID's per-mon overlay can only
 * ever swap in a Game Boy look, never a cross-game Gen-3 one, at BANK/GBGRID (PC is
 * different: it gets its whole icon SET from se_store_era() instead, unaffected).
 * se_era_next() already refuses to OFFER a Gen-3 destination at those two places
 * (sprite_era.c); this line is why. Same Y1/Y2 two-help-line layout as the Rumble
 * page's PDNA_RMB_HELP1/2 (pdna_layout.h), not colliding with PDNA_SET_FOOTER_Y
 * (152) -- see tests/host_textfit_test.c's "Settings > Sprites grid" section. */
#define PDNA_SETSPR_HELP_Y2   133
#define PDNA_SETSPR_HELP2     "BANK/GBG skip Gen-3 targets."
#define PDNA_SETSPR_FOOT      "L/R col U/D row A set B back"
/* Column legend, index-matched to sprite_era.h's SePlace order (PC/PARTY/SUMMARY/
 * BANK/GBGRID) -- deliberately NOT se_place_name(), see the note above. */
#define PDNA_SETSPR_PLACE_HDR0 "PC"
#define PDNA_SETSPR_PLACE_HDR1 "PTY"
#define PDNA_SETSPR_PLACE_HDR2 "SUM"
#define PDNA_SETSPR_PLACE_HDR3 "BANK"
#define PDNA_SETSPR_PLACE_HDR4 "GBG"
#define PDNA_SETSPR_PLACE_HDRS(X) X(PDNA_SETSPR_PLACE_HDR0) X(PDNA_SETSPR_PLACE_HDR1) \
  X(PDNA_SETSPR_PLACE_HDR2) X(PDNA_SETSPR_PLACE_HDR3) X(PDNA_SETSPR_PLACE_HDR4)
/* The dead-cell marker (se_cell_applies() == false) -- one glyph, trivially fits. */
#define PDNA_SETSPR_DEAD       "-"

/* ---------------------------------------------------------------------------
 * ROM IMAGE CHECK — the verdict band (source/pdna_romfull.c)
 *
 * This screen's DELIVERABLE IS A PHONE PHOTO: it is what Guy sends when a 12.5 MB image
 * hangs, and it has to be actionable without the console, the log or the person who wrote
 * it. Every line of it is drawn with ui_ptext_fit(x, y, PDNA_RVF_TEXT_W, ...), and
 * ui_ptext_fit does not wrap or shrink — it CUTS, leaving a single '~'. The tail it cuts
 * is where these particular sentences keep their meaning:
 *
 *   "...(6.29 MB) unstable"   the word that says BUS fault, not IMAGE fault — i.e. whether
 *                             the remedy is a re-copy or a timing change.
 *   "...(99.4%) base only"    the qualifier saying the percentage is against PokeDNA's own
 *                             image and NOT the fused game ROM. Without it the line
 *                             overstates the scan by more than half. It rendered as
 *                             "...B checked (99.4%) b~" on hardware.
 *   "...the bus lied"         why a green grid still needed retries.
 *
 * So every string here is measured at the WIDEST values the code can put in it — 3-digit
 * counts (PDNA_RV_MAX_REGIONS is 256), a 7-hex-digit offset and a 2-digit MB figure
 * (PDNA_RV_MAX_IMAGE is 32 MiB), 10-character comma'd byte counts, "100.0%" — by
 * tests/host_textfit_test.c, which formats THESE macros. A line that only fits at the
 * lucky values is a line that clips on the day it matters. */
#define PDNA_RVF_TEXT_X        6
#define PDNA_RVF_TEXT_W      232   /* x=6 + 232 = 238: two px inside the 240 px screen */
#define PDNA_RVF_HDR_Y1       14   /* coverage / geometry                              */
#define PDNA_RVF_HDR_Y2       22   /* timing / legend                                  */
#define PDNA_RVF_GRID_BOT    124   /* the grid may not draw at or below this row        */
/* Four rows at an 8 px pitch, the last ending on scanline 158. The remedy sentence is the
 * one line a photograph has to carry to be actionable; at three rows it ran off the edge. */
#define PDNA_RVF_ROW1_Y      128
#define PDNA_RVF_ROW2_Y      136
#define PDNA_RVF_ROW3_Y      144
#define PDNA_RVF_ROW4_Y      152

/* --- before the scan: geometry + the colour key --------------------------- */
#define PDNA_RVF_GEOM_FMT    "%s B  %d x %lu KiB  wait %04x rung %d"
#define PDNA_RVF_LEGEND      "green=ok  teal=part  red=BAD  yellow=bus  grey=skip"
#define PDNA_RVF_LEGEND_ALT  "grn=ok teal=part red=BAD ylw=bus gry=skip"

/* --- the header, rewritten when the scan ends ------------------------------
 * "checked" used to sit between the byte count and the percentage. It cost 44 px and the
 * fused build needs those px for PDNA_RVF_COVER_BASE, which is the half of the line that
 * can be WRONG rather than merely terse. */
#define PDNA_RVF_COVER_FMT   "%s of %s B (%lu.%01lu%%)%s"
#define PDNA_RVF_COVER_BASE  " base only"   /* fused image: which denominator this is */
#define PDNA_RVF_SCAN_FMT    "scan %lu.%01lus  %luK: now %lums, loader %lums"
#define PDNA_RVF_SCAN2_FMT   "scan %lu.%01lu s at waitcnt %04x"

/* --- row 1: one line per verdict, each saying what was MEASURED ------------ */
/* "IMAGE FAULT", not "IMAGE INCOMPLETE": at 3-digit counts that headline made the line
 * 256 px and cut the skip count off. Keeping the word IMAGE is what separates this verdict
 * (the bytes are wrong) from STOPPED / COVERAGE SHORT (the scan was short), so the
 * adjective went instead of the noun. */
#define PDNA_RVF_V_FAULT     "IMAGE FAULT - %d bad, %d unstable, %d skip"
#define PDNA_RVF_V_DESC      "DESCRIPTOR DAMAGED - %d skip bit(s) differ"
#define PDNA_RVF_V_STOPPED   "STOPPED at region %d of %d"
#define PDNA_RVF_V_NOTHING   "NOTHING VERIFIED - 0 bytes in %d regions"
#define PDNA_RVF_V_SHORT     "COVERAGE SHORT - %lu/%lu KiB compared"
#define PDNA_RVF_V_OK_PART   "IMAGE OK - %d match (%d part), %d skipped"
#define PDNA_RVF_V_OK        "IMAGE OK - %d regions match, %d skipped"

/* --- row 2: the evidence behind the verdict -------------------------------- */
/* The trailing %s is the whole diagnosis: STABLE means the image on the card differs
 * (re-copy it), UNSTABLE means the same bytes read differently twice (the bus lied, so
 * the timing is what to change). It is last because that is where the interesting value
 * goes on a line whose earlier fields are addresses. */
#define PDNA_RVF_BAD1_FMT    "bad #1: reg %d @ 0x%06lx %lu.%02luMB %s"
#define PDNA_RVF_BAD1_STABLE   "stable"
#define PDNA_RVF_BAD1_UNSTABLE "unstable"
#define PDNA_RVF_DESC_NOTE   "Its bytes are suspect - no CRC covers them."
#define PDNA_RVF_NOTHING_NOTE "This scan proved nothing - 0 bytes read."
#define PDNA_RVF_SHORT_NOTE  "Less compared than this image can prove."
#define PDNA_RVF_RETRY_FMT   "%d region(s) needed a retry - the bus lied"
#define PDNA_RVF_CLEAN_NOTE  "Every compared region matched its stamp."

/* --- row 3: the remedy, or the way out ------------------------------------- */
#define PDNA_RVF_FIX_OMEGA   "Del /PATCH/*.pat, re-copy the .gba, or NOR"
#define PDNA_RVF_FIX_OTHER   "Re-copy the .gba to the card, then re-check"
#define PDNA_RVF_BACK        "B  back"
/* P451: "Check fused game data" (A, only on an image with game data appended). */
#define PDNA_RVF_FUSE_HINT     "A  check fused game   B  back"
#define PDNA_RVF_FUSE_HINT_BAD "Fused: %s  A check  B back"
#define PDNA_RVF_FUSE_RUN      "Checking fused game %lu/%lu MB  B stop"
#define PDNA_RVF_FUSE_OK       "Fused game data OK: CRC32 matches"
#define PDNA_RVF_FUSE_DIFF     "FUSED GAME DATA DIFFERS - re-fuse"
#define PDNA_RVF_FUSE_STOP     "Fused check stopped"
#define PDNA_RVF_FUSE_NONE     "No fused game data to check"

/* --- row 4: the blind range, on EVERY verdict including the green ones ------ */
#define PDNA_RVF_BLIND_TAIL  "blind: 0x%06lx..EOF (%luK) = crt0 load images"
#define PDNA_RVF_BLIND_MORE  "blind: 0x%06lx..EOF + %luK of other zones"
#define PDNA_RVF_BLIND_ZONES "blind: %lu KiB of zones never compared"

/* ---------------------------------------------------------------------------
 * Party overlay (app_party_overlay, source/pdna_main.c) — retail-layout pass,
 * 2026-08-19. Coordinates are lifted VERBATIM from the measured retail capture
 * (docs/analysis-2026-08-19-party/MEASUREMENTS.md): a fixed slot-1 box, always
 * party position 0 regardless of cursor, plus five 142x24 list rows for
 * positions 1-5. Both the message box and the CANCEL button sit below the last
 * row, in the same 130..160 band retail uses for its own textbox + button.
 *
 * The box (51 px tall) stacks its four fields in one column, one line each
 * (name / level+gender / HP label+bar / HP numbers); a row (only 24 px tall,
 * but 142 wide) instead pairs them two-per-line (name+HP bar on top,
 * level+gender+HP numbers below) — this is NOT the same layout scaled down,
 * it is a different arrangement, per the measured y-ranges in MEASUREMENTS.md. */
#define PDNA_PTY_BOX_X     17
#define PDNA_PTY_BOX_Y     25
#define PDNA_PTY_BOX_W     71
#define PDNA_PTY_BOX_H     51
#define PDNA_PTY_ROW_X     95
#define PDNA_PTY_ROW_W     142
#define PDNA_PTY_ROW_H     24
#define PDNA_PTY_ROW_Y0    10               /* row for party slot 1 (index 1) */
/* Icon anchor bleeds left of the box/row's own edge — measured, not a bug:
 * retail's icon deliberately overlaps the background margin. */
#define PDNA_PTY_BOX_ICON_DX (-12)
#define PDNA_PTY_BOX_ICON_DY  3
#define PDNA_PTY_ROW_ICON_DX (-10)
#define PDNA_PTY_ROW_ICON_DY (-1)

/* ---- row fields, relative to the row's own (x,y) --------------------------
 * top line: name (left) + "HP" label + bar (right); bottom line: level +
 * gender glyph (left) + HP numbers (right, under the bar). */
/* MEASURED (adversarial re-review of a fresh capture, 2026-08-19): retail's name
 * glyphs begin at absolute x=118, one pixel clear of the row icon's own bounding
 * rect (PDNA_PTY_ROW_ICON_DX bleeds it to abs x=85..116). The row's own x is
 * PDNA_PTY_ROW_X (95), so DX = 118 - 95 = 23 -- NOT the x=98 (DX=3) an earlier,
 * wrong measurement in this same pass used, which put 18px of every row's name
 * on top of its icon.
 *
 * PDNA_PTY_NAME_W (corrected 2026-08-20; re-measured pixel-by-pixel off
 * retail-party-idle-f00.png, not eyeballed): the 2026-08-19 pass set this to 48 purely
 * because it kept the field's RIGHT edge where an earlier, narrower layout had left it
 * -- it never re-measured how much room is actually there. Direct pixel search of the
 * retail capture (scanning for the "HP" glyph's own ink -- fill RGB(255,181,66) AND its
 * RGB(82,82,82) outline halo, which is 2px further left than the fill) finds the HP
 * label's own leftmost ink column at absolute x=169, i.e. PDNA_PTY_HP_LBL_DX (74)
 * exactly, confirming that constant is already right. That puts the true available span
 * at HP_LBL_DX(74) - NAME_DX(23) = 51px, and requiring >=2px of clear gap before the
 * label's own ink (never let the name's last glyph touch the "H") caps the name field at
 * 51-2 = 49px -- ONE more pixel than the previous (wrong) budget of 48, not the ~64px an
 * earlier estimate in this same investigation assumed (that number measured to the HP
 * BAR's start, x=183, not the label's own left edge).
 *
 * 49px is deliberately NOT "wide enough for a 10-glyph name at the font's default
 * advance": that would need 60px (BELLSPROUT / any all-wide-letter 10-char Gen-3
 * nickname; see tests/host_textfit_test.c), and even PokeDNA's shortest REAL 9-letter
 * species names in this save (SALAMENCE/METAGROSS, 54px at the default advance) do not
 * fit either -- retail's own "SALAMENCE" fits this exact 51px span only because
 * retail's font is narrower per glyph than PokeDNA's (see the commit that first moved
 * this column, 467f731). There is no more geometric room between the fixed name origin
 * and the retail-measured HP label to find without moving one of those two anchors, and
 * this file's own rule is that neither moves without a fresh measurement. So the field
 * is widened to its true safe maximum and left there -- the DEFAULT face still cannot be
 * patched into fitting a 9-glyph name here with kerning alone; see the field-history note
 * below.
 *
 * 2026-08-21 correction (party_draw_name_level, source/pdna_main.c): the row NOW draws
 * through the TIGHT face (ui_ptext_fit_shadow_tight, delta=1 -- same helper the box below
 * already used), same as the box. Through 2026-08-20 the row deliberately stayed on the
 * DEFAULT face and let a too-long name clip via ui_ptext_fit's own trailing '~'
 * ("SALAMEN~"), on the theory that a clipped name is safer than a kerned one -- true of
 * delta=2 (see UI_PTEXT_TIGHT_DELTA's comment in ui_font.h: it made adjacent glyphs' ink
 * genuinely OVERLAP, not just sit close -- docs/analysis-2026-08-19-party/
 * verify-2026-08-20-zoom.png) but NOT of delta=1, which the same investigation proved
 * touching-at-worst across all 96 glyphs, never overlapping. At delta=1 every real
 * 9-glyph species name in this save (SALAMENCE/METAGROSS/DRAGONITE, 45px tight) fits this
 * 49px column with several pixels of real slack instead of losing its tail -- a complete
 * name reads better than a clipped one when the tight face is provably safe, so both
 * branches take it now. A genuine 10-glyph name (BELLSPROUT, or this save's own
 * "28/01/2026" nickname) still does not fit even at delta=1 (50px tight against this 49px
 * budget) and clips by ~1px -- an accepted, documented residual (tests/
 * host_textfit_test.c's row-name block), not chased with kerning past delta=1 (capped,
 * see ui_font.h) or a narrower column. Closing that last pixel needs a genuinely narrower
 * party typeface, a separate job. */
#define PDNA_PTY_NAME_DX     23
#define PDNA_PTY_NAME_DY      3
#define PDNA_PTY_NAME_W      49              /* true safe max: HP_LBL_DX(74) - 2px gap */
#define PDNA_PTY_LVL_DY      14
#define PDNA_PTY_GEND_DX     62
#define PDNA_PTY_GEND_DY     14
#define PDNA_PTY_HP_LBL_DX   74
#define PDNA_PTY_HP_LBL_DY    4
#define PDNA_PTY_HP_BAR_DX   88
#define PDNA_PTY_HP_BAR_DY    6
#define PDNA_PTY_HP_BAR_W    50
#define PDNA_PTY_HP_BAR_H     7
#define PDNA_PTY_HP_NUM_DX   97
#define PDNA_PTY_HP_NUM_DY   14
#define PDNA_PTY_HP_NUM_W    43              /* row right edge minus the inset */

/* ---- box fields, relative to the box's own (x,y) — four stacked lines ----- */
/* BOX_NAME_DX was 15 (icon-rect overlap 5px, vs retail's measured 3px — MEASUREMENTS.md's
 * box section: icon x~5..35, name x~32..83) through the 2026-08-19 mechanical-fix pass,
 * which left it there: closing the extra 2px would have shrunk the field below
 * "TYRANITAR"'s own 52px width at the DEFAULT font advance, where it fit with 0px of
 * slack -- too tight to trust (see host_textfit_test.c's own ">=1px slack" rule). Moved
 * to 17 that same pass (matching retail's exact 3px overlap) on the strength of
 * tight-spacing, but that pass's tight delta (2) turned out to make ink genuinely
 * OVERLAP, not just sit close (see UI_PTEXT_TIGHT_DELTA's comment in ui_font.h) --
 * "TYRANITAR" rendered as illegible mush, not a tight 34px string.
 *
 * RE-CHECKED 2026-08-20 with the fix (UI_PTEXT_TIGHT_DELTA capped at 1): "TYRANITAR" at
 * delta=1 renders 43px, leaving 9px of real slack inside this 52px budget -- comfortably
 * clear, and every glyph pair in the font is proven touching-at-worst (never
 * overlapping) at delta=1 (see ui_font.h). DX=17 is kept: re-measuring the box's own
 * right border in the retail capture (retail-party-idle-f00.png) puts it at abs x~84-85
 * on this row, and PokeDNA's own box frame (PDNA_PTY_BOX_X + PDNA_PTY_BOX_W - 1 = 87)
 * sits right where this field's current right edge already lands (17+17+52=86) -- there
 * is no room to extend the column rightward without crowding PokeDNA's own border, so
 * the tight face is the correct tool here. (2026-08-21: the row column above now takes
 * the same tight face too, once delta=1 was proven never to overlap -- see PDNA_PTY_NAME_W's
 * own comment above for that history; the two columns are no longer on different faces.) */
#define PDNA_PTY_BOX_NAME_DX 17
#define PDNA_PTY_BOX_NAME_DY  8
#define PDNA_PTY_BOX_NAME_W  52
#define PDNA_PTY_BOX_LVL_DY  18
#define PDNA_PTY_BOX_GEND_DX 61
#define PDNA_PTY_BOX_GEND_DY 18
#define PDNA_PTY_BOX_HP_LBL_DX 15
#define PDNA_PTY_BOX_HP_LBL_DY 28
#define PDNA_PTY_BOX_HP_BAR_DX 29
#define PDNA_PTY_BOX_HP_BAR_DY 28
#define PDNA_PTY_BOX_HP_BAR_W  36            /* the box is too narrow for the row's 50 px bar */
#define PDNA_PTY_BOX_HP_NUM_DX 15
#define PDNA_PTY_BOX_HP_NUM_DY 38
#define PDNA_PTY_BOX_HP_NUM_W  55

#define PDNA_PTY_LVL_FMT     "Lv%u"          /* worst case "Lv100", 5 sys8 cols */
#define PDNA_PTY_HP_NUM_FMT  "%u/%u"         /* worst case "999/999", 7 sys8 cols */

/* Bottom message box + CANCEL button, y=133..160 — the same band retail's own
 * textbox occupies below its last list row (y=130). */
#define PDNA_PTY_MSG_X      2
#define PDNA_PTY_MSG_Y      133
/* This screen's OWN footer boundary, same pattern ui_layout.h documents for
 * PDNA_SET_FOOTER_Y / PDNA_DCY_FOOTER_Y / PDNA_FILT_FOOTER_Y: app_mon_menu is drawn
 * OVER this screen while ITS message box (PDNA_PTY_MSG_Y, above) is still on screen,
 * not the box/bank screens' UI_FOOTER_Y (150) — the per-mon popup used to be laid out
 * against the global UI_FOOTER_Y regardless of caller, so any party mon with 9+ action
 * rows got a 146px panel spanning y=2..148, landing squarely on the message box that
 * starts at 133. app_mon_menu now takes an explicit footer_y; the party overlay passes
 * this constant, box/bank/party_list keep passing UI_FOOTER_Y (unchanged behaviour). */
#define PDNA_PTY_FOOTER_Y   PDNA_PTY_MSG_Y
#define PDNA_PTY_MSG_W      170
#define PDNA_PTY_MSG_H      27
#define PDNA_PTY_MSG_PAD     6
#define PDNA_PTY_CANCEL_X   176
#define PDNA_PTY_CANCEL_Y   134
#define PDNA_PTY_CANCEL_W    62
#define PDNA_PTY_CANCEL_H    25
#define PDNA_PTY_MSG_CHOOSE "Choose a POKéMON."
#define PDNA_PTY_MSG_PLACE  "Place it in the party."
#define PDNA_PTY_MSG_W_BUDGET (PDNA_PTY_MSG_W - 2 * PDNA_PTY_MSG_PAD)
#define PDNA_PTY_CANCEL_W_BUDGET (PDNA_PTY_CANCEL_W - 2 * PDNA_PTY_MSG_PAD)

/* ---------------------------------------------------------------------------
 * PC-box party PANEL (party_strip_overlay, source/pdna_box.c) — REBUILT
 * 2026-08-20 against native-E12e-storage-partystrip.top.png, the ONLY
 * unobstructed retail frame (docs/analysis-2026-08-20-pcparty/MEASUREMENTS.md,
 * "PANE MEASUREMENTS" pass). The panel's own party-section conclusions in
 * that file's *first* pass ("5 slots at 24 px pitch", "the panel fully
 * replaces the box pane") were derived from frames where retail's own action
 * menu covered the pane and are WRONG — do not resurrect them.
 *
 * Guy's own words: "when choosing to move the pokemon within the PC, a side
 * menu of the party pops up ontop of the pokemon in the PC in the background
 * ... i like how i can grab a pokemon from party to box like so directly" —
 * and, on the first build of this: "It also shows 5 pokemon and not 6."
 *
 * Retail's shape: ONE big framed teal-dithered panel, x=[82,175] (94 px),
 * full screen height y=[0,159] (flush to y=0, no top border). It holds SIX
 * party tiles in retail's classic party layout: slot 1 sits ALONE, offset
 * left and vertically centred on the column (not top/bottom aligned); slots
 * 2-6 stack in a column on the panel's right side at 24 px pitch. A CANCEL
 * pill sits bottom-right, snug in the panel's own corner. The box grid stays
 * visible to the right of the panel (2 of its 6 columns fully, a sliver of a
 * 3rd) — see box_oam.c's boxoam_strip_open/strip_slot1 for how the tile
 * arithmetic keeps that true for THIS build's own (different) grid pitch.
 *
 * PokeDNA keeps the box grid + banner + PKMN DATA panel alive behind the
 * panel (Guy's own request, see above) rather than retail's own full pane
 * wipe — that divergence is deliberate, not a gap. */

/* ---- outer panel: bevel border bands + interior teal dither ---- */
#define PDNA_PCP_PANEL_X0   82           /* outer bbox left   (S: PANEL OUTER BBOX)  */
#define PDNA_PCP_PANEL_X1  175           /* outer bbox right, inclusive              */
#define PDNA_PCP_PANEL_Y0    0           /* flush to the very top -- no top border   */
#define PDNA_PCP_PANEL_Y1  159           /* full native height                       */
#define PDNA_PCP_BANNER_Y1  26           /* BACKLOG #243: last row of the box banner draw_box_banner()
                                          * paints every frame (draw_banner(WP_X+2, 13, ..., w, 14) ->
                                          * rows 13..26 inclusive) -- pcp_draw_panel()'s RIGHT border
                                          * bands stop just past this row so they never clip the box-
                                          * occupancy readout that sits in that same row, past this
                                          * panel's own right edge (PDNA_PCP_PANEL_X1). */

#define PDNA_PCP_LB_OUTER_X   82         /* left border, outer 1px band  #556171     */
#define PDNA_PCP_LB_MID_X0    83         /* left border, mid 2px band    #8CA9B4     */
#define PDNA_PCP_LB_MID_X1    84
#define PDNA_PCP_LB_HI_X0     85         /* left border, inner 3px HIGHLIGHT #3B6863 */
#define PDNA_PCP_LB_HI_X1     87

#define PDNA_PCP_RB_SH_X0    170         /* right border, inner 3px SHADOW #1F4842   */
#define PDNA_PCP_RB_SH_X1    172
#define PDNA_PCP_RB_MID_X0   173         /* right border, mid 2px band  #8CA9B4      */
#define PDNA_PCP_RB_MID_X1   174
#define PDNA_PCP_RB_OUTER_X  175         /* right border, outer 1px band #556171     */

#define PDNA_PCP_BB_SH_Y0    152         /* bottom border, inner 3px SHADOW #1F4842  */
#define PDNA_PCP_BB_SH_Y1    154
#define PDNA_PCP_BB_MID_Y0   155         /* bottom border, mid 3px band  #8CA9B4     */
#define PDNA_PCP_BB_MID_Y1   157
#define PDNA_PCP_BB_OUTER_Y0 158         /* bottom border, outer 2px band #556171    */
#define PDNA_PCP_BB_OUTER_Y1 159

#define PDNA_PCP_FILL_X0      88         /* interior teal-dither fill                */
#define PDNA_PCP_FILL_X1     169
#define PDNA_PCP_FILL_Y0       0
#define PDNA_PCP_FILL_Y1     151

/* ---- the party column (slots 2-6): x=137-166, 24 px pitch, 23 px tall tile,
 * 1 px gap of plain dither between tiles (rows 31/55/79/103) ---- */
#define PDNA_PCP_COL_X0      137
#define PDNA_PCP_COL_X1      166
#define PDNA_PCP_COL_Y0        8          /* top-of-first-tile              */
#define PDNA_PCP_SLOT_H       24          /* top-to-top pitch, confirmed exact */
#define PDNA_PCP_SLOT_VISH    23          /* visual tile height (< pitch: the gap) */
#define PDNA_PCP_VIS            5          /* slots 2-6: exactly 5, fixed (no scroll --
                                            * party caps at 6, and 1 (slot 1) + 5
                                            * (column) covers every legal party size) */

/* ---- slot 1 (offset, alone): x=89-118, SAME width as a column tile (30 px),
 * y=56-78 -- vertically centred on the column (matches column tile #3, the
 * middle one), NOT grid-aligned with the column horizontally. ---- */
#define PDNA_PCP_S1_X0         89
#define PDNA_PCP_S1_X1        118
#define PDNA_PCP_S1_Y0         56
#define PDNA_PCP_S1_Y1         78

/* ---- CANCEL pill: snug in the panel's own bottom-right corner, centred
 * under the column (not the whole panel, not slot 1). ---- */
#define PDNA_PCP_CANCEL_X0    136
#define PDNA_PCP_CANCEL_X1    167
#define PDNA_PCP_CANCEL_Y0    138
#define PDNA_PCP_CANCEL_Y1    149
#define PDNA_PCP_CANCEL_W_BUDGET (PDNA_PCP_CANCEL_X1 - PDNA_PCP_CANCEL_X0 + 1 - 2)  /* 1px
                                   border each side, zero extra pad -- CANCEL at TIGHT
                                   kerning measures exactly 30px, the same as this budget;
                                   see tests/host_textfit_test.c's pcp-cancel check. */

/* CHANGE 1 (2026-08-20, "make sure the pokemon are not trimmed"): retail's REAL icon
 * anchor within a party tile, measured by cross-correlating the actual 32x32 ROM icon
 * against native-E12e-storage-partystrip.top.png (docs/analysis-2026-08-20-pcparty's
 * own report has the full methodology) for SIX different species on this exact panel
 * (Salamence/Metagross/Tyranitar/Gengar matched pixel-exact, mean abs RGB error <22
 * per opaque pixel; Dragonite/Milotic matched shape-exact with a palette mismatch
 * attributable to the measurement script's own simplified colour decode, not the
 * position). Every one of the 6 tiles (the offset slot AND all 5 column rows) gave the
 * IDENTICAL relative offset -- this is retail's fixed placement rule, not a per-tile
 * fit: the icon's top-left sits at (tile_x0 + PDNA_PCP_ICON_DX, tile_y0 + PDNA_PCP_ICON_DY),
 * NOT a centred crop. The previous code centred with (tileH-32)/2 using C integer
 * division on a negative numerator ((23-32)/2 truncates toward zero to -4), which
 * biased the crop upward and ate more of the bottom than retail does -- retail's real
 * vertical offset is -8, not -4, because Gen-3 icon art keeps the creature weighted
 * toward the BOTTOM of its 32x32 canvas (built-in headroom at the top, for exactly
 * this kind of tile packing) rather than centring it. */
#define PDNA_PCP_ICON_DX      (-1)
#define PDNA_PCP_ICON_DY      (-8)

/* Occlusion range handed to boxoam_strip_open()/strip_restore_icons(): the box grid
 * cells the PANEL's own on-screen rectangle physically covers -- the outer bevel's
 * own extent, not just the column, now that the panel is a single big frame. */
#define PDNA_PCP_OCCLUDE_X0  PDNA_PCP_PANEL_X0
#define PDNA_PCP_OCCLUDE_X1  (PDNA_PCP_PANEL_X1 + 1)

/* SHOULD-FIX 6 (2026-08-20 review): the box's own footer ("L/R tab  A pick  DN",
 * draw_footer) is drawn UNDER this popup, at the s_tab_focus>=0 string -- exactly the
 * state this popup opens in -- and gets partially overpainted by the panel's own
 * bevel and the left PKMN DATA panel, leaving stray fragments on screen. Only
 * UP/DOWN/A/B (and now LEFT/RIGHT, MUST-FIX 8) are read here; party_strip_overlay
 * clears the row and draws this instead, sized to the ACTUAL free width to the right
 * of the panel (screen edge minus PDNA_PCP_OCCLUDE_X1, 62 px -- see
 * tests/host_textfit_test.c's own check). */
#define PDNA_LBL_PCP_FOOTER  "B back"
#define PDNA_PANE_CANCEL     "Cancel"   /* the box pane while the party strip's cursor is on CANCEL: at x 16, sys8 */

/* BACKLOG #173: carry-aware tab-focus footer when a GB-source cell is held
 * (s_holding && src->is_bank): A does nothing on the PARTY tab, so the footer
 * mirrors the Gen-3 carry footer's pattern. */
#define PDNA_TAB_FOCUS_FOOTER "L/R tab  A pick  DOWN box"   /* B567 f1b-c */
#define PDNA_BOX_EGG_NAME     "EGG"                          /* B567 f1b-f: the left pane's name line */
#define PDNA_TAB_FOCUS_CARRY_FOOTER  "L/R tab  UP bank  DOWN box"

/* ---------------------------------------------------------------------------
 * Description placeholder (BACKLOG #19 / docs/AUDIT-2026-09-05-backlog-3-19.md §B,
 * desc_gate.h / data_desc_shim.c): what pk_item_desc/pk_move_desc/pk_ability_desc
 * return in an artless build (PDNA_DESC_TEXT_COMPILED=0) when NO ROM is registered
 * this session, so pdna_main.c's desc_or_fallback() degrades to something honest
 * instead of an empty string. Every caller already renders through ui_ptext_wrap,
 * ui_ptext_fit or text_wrap (pdna_bag.c's draw_desc, pdna_pick.c's item/ability
 * panels, pdna_summary.c's ability card) -- three of those four either wrap or
 * paginate, so an over-long placeholder there just adds a line.
 *
 * The FOURTH -- pdna_pick.c:1478-1481, the non-split item-picker's one-line-above-
 * the-footer view -- is the real tightest budget (review finding, 2026-09-05,
 * corrects this file's earlier claim that the ball row was tightest): it draws
 * "label  desc" through ONE ui_ptext_fit(4, 139, UI_SCR_W-8=232, ...) SHARED between
 * pk_item_label()'s output and the description, with 2 literal space glyphs between
 * them. Measured against the real item table, the widest label is a TM ("No35
 * FLAMETHROWER", 99 px), leaving only 232 - 99 - 2*3 = 127 px for the description
 * half of the line -- PDNA_PICK_DESC_LINE_BUDGET_PX below. Real descriptions already
 * exceed that routinely and clip with a visible '~' (accepted, pre-existing
 * behaviour this gate must not make WORSE); the placeholder must actually FIT it,
 * since a fixed string clipping is a new, avoidable regression, not an existing one.
 * tests/host_textfit_test.c measures it against this budget, not the ball row. */
#define PDNA_PICK_DESC_LINE_BUDGET_PX 127
#define PDNA_DESC_PLACEHOLDER_L1 "(Add a Gen-3 ROM:"   /* #437/romhint fix2: Gen-3 text comes from a Gen-3 ROM (a GB-only user has a ROM, just not that one) */
#define PDNA_DESC_PLACEHOLDER_L2 PDNA_ROM_WHERE ")"
#define PDNA_DESC_PLACEHOLDER    PDNA_DESC_PLACEHOLDER_L1 " " PDNA_DESC_PLACEHOLDER_L2   /* joined: the summary draws L1/L2 on two rows; the picker/ball row/28-col wraps use the joined form */
#define PDNA_DESC_ROMOFF      "(" PDNA_SET_ART_ARTOFF ")"        /* a ROM IS registered, its art/text is switched off: never "add a ROM" */
#define PDNA_DESC_NOTEXT      "(no text in this ROM)"            /* a ROM IS registered and on, but has no text of this kind */

/* pdna_gbtrainer.c's gbtr_id_edit_ok() -- the Gen-1/2 mirror of pdna_trainer.c's
 * id_edit_ok/s_id_warned, gating GBTR_NAME/GBTR_ID (P1b review D6). Same app_confirm
 * (28, .., 184) proportional clamp as the gbedit popups above. */
#define PDNA_GBTRAINER_ID_WARN_TITLE "Changes your TRAINER identity"
#define PDNA_GBTRAINER_ID_WARN_L1    "Your own Pokemon become 'traded'."

/* D1 fix (U2c 2nd re-verify): the GB-screen shell's 1:1-mode legend used to
 * join a key name and an action word into ONE string per side-bar row ("A
 * EDIT", "START MORE") -- past the 36-px side bar for anything longer than
 * "B BACK", it silently truncated ("SEL S~", "START~"). The fix splits the
 * two into separate columns (pdna_gbscreen.c's LEFT/RIGHT side bars); these
 * macros are the ONE copy of every key name and action word that appears in
 * either column, shared by pdna_gbscreen.c (kGbscrLegendKeys/
 * kGbscrBaseActions), pdna_gbtrainer.c (kLegendEdit/kLegendView), and
 * tests/host_textfit_test.c's width check -- so the check binds to the exact
 * strings painted on screen, never a re-typed copy that could drift.
 * Budgets: GBSCR_LEGEND_MAXW (left bar) and GBSCR_RIGHT_BAR_MAXW (right bar),
 * both 36 px today (pdna_gbscreen.c). */
#define PDNA_GBSCR_KEY_A     "A"
#define PDNA_GBSCR_KEY_B     "B"
#define PDNA_GBSCR_KEY_SEL   "SEL"
#define PDNA_GBSCR_KEY_START "START"

#define PDNA_GBSCR_ACT_OK    "OK"
#define PDNA_GBSCR_ACT_BACK  "BACK"
#define PDNA_GBSCR_ACT_SIZE  "SIZE"
#define PDNA_GBSCR_ACT_PLACE "PLACE"

/* M1 (BACKLOG #91) Gen-1 Map screen: L/R are the shell's own SIZE toggle
 * (same as SELECT) on this screen -- the D-pad alone pans -- so there is no
 * legend slot for it (gbscr_set_legend's fixed A/B/SEL/START rows, m1 review
 * D6). This one-line hint is drawn INTO the map's own body (gbscr_text,
 * pdna_gbmap.c's gbmap_paint) instead, at GBSCR_ROWS-1 -- must fit
 * GBSCR_COLS (20) columns at 1:1 AND stretched (the same cell-coordinate
 * text, just a different pixel scale -- see tests/host_textfit_test.c). */
#define PDNA_GBMAP_HINT      "D-PAD PAN"

/* M3 (BACKLOG #91) Gen-1 Map teleport -- cursor+A+confirm, mirroring
 * pdna_map.c's own place-confirm flow (source/gen3_warp.h's design intent,
 * carried here through source/gb1_warp.h since Gen 1 has no
 * continueGameWarp-style indirection to write instead). */
#define PDNA_GBMAP_CONFIRM_TITLE   "PLACE CHARACTER HERE?"
#define PDNA_GBMAP_PLACED_L1       "Kept until you save. Load"        /* #391(b): staged until the exit save, as the Gen-3 map says */
#define PDNA_GBMAP_PLACED_L2       "the save to appear there."
#define PDNA_GBMAP_CANNOT_L1       "That spot is outside"
#define PDNA_GBMAP_CANNOT_L2       "the map."
#define PDNA_GBMAP_UNDO_TITLE      "UNDO THE LAST PLACEMENT?"
#define PDNA_GBMAP_RESTORED_L1     "Restored to where you"
#define PDNA_GBMAP_RESTORED_L2     "were before placing."
/* map-gen1 review D2: same "warn, do not refuse" posture pdna_map.c's own Gen-3
 * warp confirm uses ("Tile is NOT walkable!") -- you can still Fly/Dig/Teleport off
 * an unwalkable tile, so this is a warning line appended to the confirm dialog's
 * own l1, not a refusal. */
#define PDNA_GBMAP_NOT_WALKABLE    " - not walkable!"
/* P472-W5A F1: START on a marker in a view-only visit (opened from a list) on a writable cart; one s_msg line (sys8 at x=20, 208 px). */
#define PDNA_GBMAP_VIEWONLY_WHY    "View only: from a list."
#define PDNA_GBMAP1_RO_ROM_WHY     "View only: the ROM is another game."   /* B542a: the deny body */
#define PDNA_GBMAP1_RO_NOTE        "View only: other game's ROM."          /* B542a note; B542b shortened to one sys8 row (28 glyphs) so the Game row below is not overwritten */

/* M1-G2 (BACKLOG #91) Gen-2 Map screen: the one genuinely new silent-
 * corruption risk in this slice (design doc §10 risk 1) -- a Gold save
 * with a registered CRYSTAL ROM (or vice-versa) would otherwise locate
 * that ROM's tables successfully and draw a PLAUSIBLE BUT WRONG map. The
 * screen reads the cartridge header title at 0x134 and refuses when it
 * disagrees with gb_session_is_crystal(). */
#define PDNA_GBMAP2_WRONG_GAME "That ROM is not this save's game."
#define PDNA_GBMAP1_INFO_WRONG "Not this save's game."   /* B542c: the info page row is narrower than the dialog line, so it has its own short text (no mid-word break) */

#define PDNA_GBTR_ACT_EDIT   "EDIT"
#define PDNA_GBTR_ACT_SAVE   "SAVE"
#define PDNA_GBTR_ACT_MORE   "MORE"

/* BACKLOG #202 F1: the HoF card's own START legend word -- the trainer card's
 * own PDNA_GBTR_ACT_MORE means "the rest of THIS card's fields, plain page";
 * the HoF card's START instead opens the CLEAR/SET-COUNT/ADD/DELETE menu, a
 * different action that deserves its own word rather than borrowing MORE. */
#define PDNA_GBHOF_ACT_MENU  "MENU"

/* D2 fix (U2c 2nd re-verify): the GB-screen shell's open-refusal reasons
 * (pdna_gbscreen.c's kReasonNoRom/kReasonNoStack/kReasonOpen/kReasonBadGen/
 * kReasonNoTail) used to be concatenated onto the plain trainer page's title
 * ("GB ART: OFF -- <reason>") and painted as ONE fixed-font (8 px/glyph)
 * line, which ran the forced-fallback test string off the 240-px screen
 * ("forced (PDNA_U2C_FORCE_FALLBACK)" alone is 264 px in that font). The
 * title now stays the short, always-fits PDNA_GBTR_FALLBACK_TITLE; every
 * reason macro below is its OWN second line in the plain proportional face
 * (ui_ptext), and must fit GBTR_HEADER2_MAXW there -- checked by
 * tests/host_textfit_test.c against the real macros, not a re-typed copy. */
#define PDNA_GBTR_FALLBACK_TITLE  "GB ART: OFF"
#define GBTR_HEADER2_MAXW 232   /* screen width 240, x=4, 4px right margin */

#define PDNA_GBSCR_REASON_NO_ROM      "Add a ROM: " PDNA_ROM_WHERE   /* #437/romhint F4 */
#define PDNA_GBSCR_REASON_NO_STACK    "not enough stack"
#define PDNA_GBSCR_REASON_OPEN        "ROM art unavailable"
#define PDNA_GBSCR_REASON_OPEN_DETAIL "(bad ROM or non-English)"
#define PDNA_GBSCR_REASON_BAD_GEN     "not a Gen-1/Gen-2 request"
#define PDNA_GBSCR_REASON_NO_TAIL     "no tile-bank memory"
/* BACKLOG #98 D2 (review-sonnet ab81b56): the delta-gb fused-ROM lookup
 * (source/fused_gb.c's fused_gb_lookup_failed_reason()) can now fail for two
 * reasons more specific than a plain "no ROM registered" -- an active save that
 * genuinely has no fused ROM of its own (ORPHANED) vs. one where the fused
 * directory itself is ambiguous (two ROMs of the same generation, ambiguous, no
 * active-save pairing to break the tie). pdna_gbscreen.c's gbscr_open_inner()
 * (delta build only) maps FusedGbFailReason to one of these instead of the
 * generic kReasonNoRom, so the fallback page says WHY, not just THAT. Measured
 * against GBTR_HEADER2_MAXW in tests/host_textfit_test.c, same as every other
 * reason string here. */
#define PDNA_GBSCR_REASON_AMBIGUOUS_ROM "two ROMs of this game fused; pick a save"
#define PDNA_GBSCR_REASON_ORPHANED_ROM  "add this game's ROM"
#define PDNA_GBSCR_REASON_UNAVAILABLE "unavailable"
/* BACKLOG #148: gbscr_open_inner()'s whole-tail scan now runs through the SAME
 * cancel/timeout/read-error guard (gb_scan_guard.h) gb_art_source.c's registration
 * scan already has, via gb_art_io.h's GbArtIo/gb_art_read. A stopped guard maps to
 * one of these instead of the generic kReasonOpen -- same width budget
 * (GBTR_HEADER2_MAXW), same kReason* convention as every reason above. */
#define PDNA_GBSCR_REASON_CANCELLED   "Cancelled"
#define PDNA_GBSCR_REASON_TIMED_OUT   "Timed out"
#define PDNA_GBSCR_REASON_READ_ERR    "SD read error"
/* Only reachable under -DPDNA_U2C_FORCE_FALLBACK (a build-time test flag,
 * pdna_gbtrainer.c) -- included here anyway so the same width test covers
 * the one shot harness the review actually re-shoots. */
#define PDNA_GBSCR_REASON_FORCED_TEST "forced (test)"

/* pdna_gbclock.c -- BACKLOG #86/#108's Gen-2 "Clock fix" screen, over source/
 * gb_clock.h's honest core (see that header for why this is NOT an absolute-time
 * sync/set the way pdna_clock()'s Gen-3 screen is). Every app_confirm title/l1 here
 * goes through the SAME (28, 184) proportional clamp as every other GB-screen confirm
 * (PDNA_GBTRAINER_ID_WARN_* above) -- checked in tests/host_textfit_test.c. The three
 * row labels are drawn with ui_text (tonc sys8, 8 px/glyph) at x=6 on the 240 px
 * screen, same budget pdna_mirage()'s own party rows use (234 px = 29 cols; all three
 * measure under that, see the .c file's own row list). */
#define PDNA_GBCLOCK_TITLE "GEN 2 CLOCK"

#define PDNA_GBCLOCK_ROW_RESET "Ask the time at next load"
#define PDNA_GBCLOCK_ROW_SHIFT "Shift the clock"
#define PDNA_GBCLOCK_ROW_CLEAR "Clear the clock-error flag"
#define PDNA_GBCLOCK_SHIFT_KEYS "U/D change  L/R field  A set  B back"   /* proportional, 232 px @ x=4 */

#define PDNA_GBCLOCK_CONFIRM_RESET_TITLE "Ask for the time at next load?"
#define PDNA_GBCLOCK_CONFIRM_RESET_L1 \
  "Asks for the time on the next CONTINUE, like a dead battery would."

#define PDNA_GBCLOCK_CONFIRM_CLEAR_TITLE "Clear the clock-error flag?"
#define PDNA_GBCLOCK_CONFIRM_CLEAR_L1 \
  "Dismisses the banner; a dead battery raises it again next boot."

#define PDNA_GBCLOCK_CONFIRM_CLEAR_SAVE_L1 \
  "Also fixes the clock chip. Saves now, with all edits."

#define PDNA_GBCLOCK_CONFIRM_SHIFT_TITLE "Shift the clock by this much?"

/* Gen 1 / a GS-without-the-field fallback (nav_avail already keeps this row out of
 * reach in both cases, but the screen stays honest if it is ever reached anyway --
 * same posture as pdna_clock()'s own FRLG fallback, pdna_main.c). */
#define PDNA_GBCLOCK_NOCLOCK_L1 "This save has no clock."   /* sys8 at x=6: 23 glyphs = 184 px (BACKLOG #348: was 30 glyphs, ended at 246) */

/* ---- boot: flashcart detection rows + the header-only dialog (pdna_main.c) ---------
 * detect_line() paints one sys8 row per detection attempt at PDNA_DETECT_X, from
 * PDNA_DETECT_Y0, UI_ROW_H apart (8 rows end exactly at UI_FOOTER_Y). The parts below
 * are what it prints; host_textfit_test.c assembles the worst reachable row from THEM
 * (attempt 8, the longest verdict, NOR page 0x1ff, 255 look-alikes first at 0x1ff) and
 * measures it, so a longer verdict string fails at build time instead of wrapping onto
 * the next attempt's row on the cart. A page form is only ever printed with an EZ-Flash
 * "found" verdict (EZ_OK / EZ_HDRONLY); every other verdict uses the plain form. The
 * worst reachable row is "8: EZ hdr! NOR#1ff la=255@1ff" = 29 glyphs (the test found
 * "PSRAM(SD)" pushed the header-only fallback's row to 31: hence the bare "PSRAM"). */
#define PDNA_DETECT_X          6
#define PDNA_DETECT_Y0         86
#define PDNA_DET_ED_OK         "ED ok"
#define PDNA_DET_ED_SDFAIL     "ED sd fail"
#define PDNA_DET_EZ_OK         "EZ ok"
#define PDNA_DET_EZ_HDRONLY    "EZ hdr!"
#define PDNA_DET_NOCART        "no cart"
#define PDNA_DET_EZ_NOPAGE     "EZ no page"
#define PDNA_DET_UNKNOWN       "?"
#define PDNA_DET_FMT_PSRAM     "%d: %s PSRAM"        /* SD-loaded; "(SD)" cost 4 glyphs */
#define PDNA_DET_FMT_NOR       "%d: %s NOR#%x"
#define PDNA_DET_FMT_PLAIN     "%d: %s"
#define PDNA_DET_FMT_LA        " la=%u@%x"
/* msg_wait (28/184 clamp) shown after detection when the page was matched by the header
 * word only -- the fingerprint could not be trusted on this bus (hw1 review #2). */
#define PDNA_DET_HDRONLY_TITLE "IMAGE NOT VERIFIED"
#define PDNA_DET_HDRONLY_L1    "Cart page matched by header only."
#define PDNA_DET_HDRONLY_L2    "Re-copy this build if it misbehaves."

/* ---- BACKLOG #54 T1: the ROM-hack banner ------------------------------------
 * Shown by app_register_rom()'s verdict-specific refusal and once per save open
 * in view_save() (right after app_icon_rom_open() runs this session's rom_open()/
 * rom_identify() classification for g_game's slot) whenever that slot is flagged
 * ROM_ID_HACK (source/rom_map.h). msg_wait's usual (28, 184) clamp, PF-checked in
 * tests/host_textfit_test.c beside the rest of that file's msg_wait strings.
 * Fixed strings, no siprintf (BACKLOG #34). */
#define PDNA_ROMHACK_TITLE "ROM HACK"
/* P451: a fused image whose data failed its boot check (once per boot). */
#define PDNA_FUSEBAD_TITLE   "FUSED GAME DATA"
#define PDNA_FUSEBAD_L1      "Failed its check."
#define PDNA_FUSEBAD_L2_SD   "Using the SD ROM instead."
#define PDNA_FUSEBAD_L2_NONE "Running without art."
#define PDNA_ROMHACK_L1    "Read-only until verified."
#define PDNA_ROMHACK_L2    "Edits could corrupt this save."
/* app_src_readonly_set()'s why-note for the mon-menu refusal -- drawn at
 * PDNA_MONMENU_PROSE_W (a narrower budget than msg_wait's 184), hence the
 * shorter wording. PF-checked in tests/host_textfit_test.c beside the other
 * "why locked" prose the read-only mon menu draws. */
#define PDNA_ROMHACK_NOTE  "ROM hack: locked"
/* Review fix F1: the flat "READ-ONLY / Needs EZ-Flash Omega." refusal at ~12
 * app_can_edit()-gated sites in pdna_main.c is a real lie to an Omega owner whose
 * cart is writable but whose ROM is hack-flagged -- app_readonly_why()
 * (pdna_main.c) picks between this and the Omega message based on
 * app_rom_is_hack(g_game). PF-checked at the same (28, 184) msg_wait clamp. */
#define PDNA_ROMHACK_WHY "ROM hack: writes locked."
/* P470 LOCK / 540 #153: wording follows the guard. The cart_writable() sites (the SD-card-only backups/history rows)
 * share ONE macro: that guard is "active_flashcart == EZ_FLASH_OMEGA && !pdna_romcheck_bad()", so only the cart can be
 * the reason. The app_can_edit() sites show app_readonly_why()'s reason, which also names a hack ROM or a save the
 * game loads differently. All PF/T-checked in tests/host_textfit_test.c beside the F1 block. */
#define PDNA_OMEGA_NEEDS_WHY   "Needs EZ-Flash Omega."
#define PDNA_OMEGA_NEEDS_DE    "Needs EZ-Flash Omega DE."
#define PDNA_OMEGA_EVERDRIVE   "(EverDrive stays read-only)"
#define PDNA_SLOT_LOCKED_L2    "(This save stays read-only)"
/* P470 F5 / F6 (3640): the counter-parity and counter-tie locks each get their own reason, footer and open dialog. */
#define PDNA_PARITY_WHY        "Game reads other slot."
#define PDNA_PARITY_FOOT       "slot parity: locked  B back"
#define PDNA_PARITY_TITLE      "SAVE MISMATCH"
#define PDNA_PARITY_L1         "The game reads the other slot."
#define PDNA_PARITY_L2         "This copy shown, read-only."
#define PDNA_TIE_WHY           "Copies tie: game unsure."
#define PDNA_TIE_FOOT          "counter tie: locked  B back"
#define PDNA_TIE_TITLE         "COUNTER TIE"
#define PDNA_TIE_L1            "Both copies share a counter."
#define PDNA_TIE_L2            "Shown read-only to be safe."
/* Review fix F2: the honest reason for the GB-only sites when the session is a
 * streamed/view-only one (pdna_gen12_resident() == false) -- neither the cart nor
 * a hack ROM caused the refusal. */
#define PDNA_GB_VIEWONLY_WHY  "View-only session."
#define PDNA_GB_VIEWONLY_FOOT "view-only  B back"
/* BACKLOG #166 review F1: AppSrcOps.lift_why's grey line draws at
 * PDNA_MONMENU_PROSE_W (88 px, the read-only mon menu's own prose budget --
 * pdna_main.c's app_mon_menu_readonly, RO_PROSE_W in tests/host_textfit_test.c),
 * NOT msg_wait's 184 px clamp gb_move_hook's own late refusal dialog uses (that
 * text stays unchanged: this is a SECOND, narrower home for the same idea, shown
 * before the row is even offered, not a replacement for the dialog after). Every
 * string here is a short, coarse bucket (gb_lift_why_bs maps the GbsStatus that
 * refused the lift onto one of these, source/pdna_gen12.c), not the verbatim
 * gbs_status_text() wording, which does not fit: "the party needs one Pokemon"
 * alone is 176 px, over TWICE this budget. PF-checked (max width in px) in
 * tests/host_textfit_test.c beside the read-only menu's other "why" prose. */
#define PDNA_GB_LIFT_WHY_FLOOR "Keep one in party"     /* 87px: GBS_ERR_PARTY_FLOOR */
#define PDNA_GB_LIFT_WHY_MAIL  "Take off the Mail"      /* GBS_ERR_MAIL, 88 px panel: GBS_ERR_MAIL */
#define PDNA_GB_LIFT_WHY_BOX   "Box not writable"       /* 80px: GBS_ERR_UNWRITABLE/BOX/STRUCT */
#define PDNA_GB_LIFT_WHY_OTHER "Lift refused"           /* 62px: every other refusal status */
#define PDNA_GB_LIFT_WHY_VIEW  "View-only"              /* 46px: no open edit session (!g_ed) */
#define PDNA_GB_LIFT_WHY_OMEGA "Needs Omega"             /* 63px: !app_can_edit(), not a hack ROM, save not locked */
#define PDNA_GB_LIFT_WHY_SAVE  "Save locked"             /* D-3: !app_can_edit() because the save is locked (damaged/parity/tie), any cart */
/* Review fix F3: rule 1d (rom_identify()) also catches genuine non-US retail carts
 * (AXVD/BPEJ/BPES/... -- a real (code, version) pair simply absent from k_versions,
 * which only pins the 11 US builds) as ROM_ID_HACK with kind == ROM_NONE. Calling a
 * real retail cartridge from another region a "ROM HACK" is a false accusation;
 * app_register_rom() (pdna_main.c) now shows this honest "can't say what this is"
 * banner instead whenever kind == ROM_NONE, reserving PDNA_ROMHACK_* for a pinned
 * US (code, version) whose title/size genuinely diverges (kind != ROM_NONE). */
#define PDNA_ROMOTHER_TITLE "UNSUPPORTED ROM"
#define PDNA_ROMOTHER_L1    "Not a retail US R/S/E/FR/LG."
#define PDNA_ROMOTHER_L2    "A hack, or another region."

/* B567-F3 f3-3: proportional footers, x=4; every key is followed by what it does. */
#define PDNA_BAGROW_NAME_COLS  16            /* text bag (B567-F3 f3-5): name at x 4 */
#define PDNA_BAGROW_QTY_END    180           /* the count ends here */
#define PDNA_FOOT_Y_F3         152
#define PDNA_FOOT_COUNT_LOCK   "A edit  U/D row  B done"
#define PDNA_FOOT_COUNT        "A edit  U/D row  L/R tab  B done"
#define PDNA_FOOT_NFLAGS       "A toggle or fold  SELECT jump  L/R tab  B done"
#define PDNA_FOOT_PBCASE       "A edit or add  U/D row  B done"
#define PDNA_FOOT_TICKETS      "A grant  U/D row  B done"
#define PDNA_FOOT_MIRAGE       "A appear  U/D row  R find a day  B back"
#define PDNA_FOOT_MIRAGE_NONE  "R find a day  B back"
#define PDNA_FOOT_MUSEUM       "A pick  U/D row  L/R page  B back"
#define PDNA_FOOT_HALL         "L/R page  B back"
/* ---- BACKLOG #348: sys8 (8 px/glyph) footers + hint lines that were wider than the 240 px screen ----
 * ui_text() clips SILENTLY at x=240, so a footer that ran long simply lost its tail ("B back" cut
 * off the Secret Bases screen -- pixel-confirmed). A drawn-at-x sys8 string must satisfy
 * x + 8*strlen <= 240, i.e. 29 glyphs at x=4 (28 at x=6, 29 at x=2). Every key hint is kept: only
 * the two-space separators and the verbs the bare "U/D" convention already implies were dropped.
 * tests/host_textfit_test.c measures each one from THIS header (T(PDNA_FOOT_*, x)); change a string
 * here and the assert follows it. The drawing x is in the comment; the call site owns it. */
#define PDNA_FOOT_BASES_EDIT   "A view  U/D row  SELECT clear  B back"   /* pdna_main.c Secret Bases (can_edit): proportional, x=4 (B567-F3) */
#define PDNA_FOOT_BASES_VIEW   "A view  U/D move  B back"       /* same screen, view-only, x=4: 24 gl (unchanged, already fit) */
/* B566: the Secret Base detail screen. Footer = sys8 at x=4; every other string is a proportional
 * line at x=28 in a 184 px panel (msg_wait / app_confirm) or a popup row. */
#define PDNA_SB_FOOT_DETAIL    "A edit or add  SELECT more  B back"   /* proportional */
#define PDNA_SB_KEPT           "  Kept"                         /* appended to the "Visits" line */
/* B567-F3 f3-6 / f3-21: a Secret Base team card. Origin (4 + col*PITCH_X, 56 + row*PITCH_Y); rect starts 2 px up-left. */
#define PDNA_SBC_PITCH_X  78
#define PDNA_SBC_PITCH_Y  46
#define PDNA_SBC_W        76
#define PDNA_SBC_H        45
#define PDNA_SBC_LV_DX    36            /* "Lv" beside the 32 px icon */
#define PDNA_SBC_LV_DY    12
#define PDNA_SBC_NAME_DY  32
#define PDNA_SBC_NAME_W   72
#define PDNA_SB_DOOR_FMT       "Door opens %s's base"           /* detail, y=46: same id in a lower slot */
#define PDNA_SB_ADD_TITLE      "ADD POKEMON"
#define PDNA_SB_ADD_PASTE      "Paste copied"
#define PDNA_SB_ADD_PARTY      "From party"
#define PDNA_SB_ADD_NEW        "New species"
#define PDNA_SB_MENU_TITLE     "SECRET BASE"
#define PDNA_SB_LOOK           "Owner look"
#define PDNA_SB_REMOVE         "Remove Pokemon"
#define PDNA_SB_KEEP           "Keep from mixing"
#define PDNA_SB_UNKEEP         "Stop keeping"
#define PDNA_SB_NOCOPY         "Nothing is copied yet."
#define PDNA_SB_NOEGG          "Eggs cannot join a base team."
#define PDNA_SB_NOPARTY        "Your party is empty."
#define PDNA_SB_PARTY_TITLE    "ADD WHICH MON TO THE BASE?"    /* the party list, opened from a base */
#define PDNA_SB_BADMON         "That Pokemon is damaged."
#define PDNA_SB_ONEMON         "A base needs one Pokemon."
#define PDNA_SB_FULL           "10 bases are kept already."
#define PDNA_SB_KEPT_TITLE     "KEPT"
#define PDNA_SB_KEPT_L1        "Others cannot replace it."
#define PDNA_SB_KEPT_L2        "A mix with this friend can."
#define PDNA_SB_LOOK_TITLE     "OWNER LOOK"
#define PDNA_SB_LOOK_ASK       "A new look changes the ID. The next mix may add this base twice."
#define PDNA_SB_OWN_TITLE      "OWN BASE"
#define PDNA_SB_OWN_L1         "The game copies your party"
#define PDNA_SB_OWN_L2         "here at the next record mix."
#define PDNA_SB_STUCK          "Leave it in the game first."
#define PDNA_SB_INSIDE_L1      "You are inside this base."
#define PDNA_SB_INSIDE_L2      "You will wake up at its door."
#define PDNA_FOOT_BROWSE       "A pick B up SEL sort ST menu"   /* pdna_main.c folder browser, x=2: 28 gl = 226 px (was 31) */
#define PDNA_FOOT_FLAGS_EDIT   "A toggle U/D SEL jump# B back"  /* pdna_main.c + pdna_gbflags.c flag lists, x=4: 29 gl = 236 px (was 32) */
#define PDNA_FOOT_PBLOCK       "A edit/pick <> +/- U/D B done"  /* pdna_main.c POKEBLOCK editor, x=4: 29 gl = 236 px (was 32) */
#define PDNA_FOOT_CLOCK_SYNC   "A sync to cart SEL set B back" /* pdna_main.c clock sync, x=4: 29 gl = 236 px (was 31) */
#define PDNA_FOOT_HOF_LEVEL    "U/D +-1 L/R +-10 A set B back"  /* pdna_gbhof.c level stepper, x=4: 29 gl = 236 px (was 34; "B cancel" -> "B back", B still leaves *level untouched) */
#define PDNA_FOOT_HOF_PICK     "U/D select A choose B cancel"   /* pdna_gbhof.c member list + species list, x=4: 28 gl = 228 px (was 30) */
#define PDNA_HINT_ABILITY      "Gen-3: species abilities only"  /* pdna_pick.c pick_ability hint row, x=4: 29 gl = 236 px (was 40) */
#define PDNA_HINT_STARS_ON     "Each ON = 1 star (card color)"  /* pdna_trainer.c card stars, x=4: 29 gl = 236 px (was 32) */
#define PDNA_STAR_FIX          "fix"                            /* pdna_trainer.c card stars row token: museum records filled but PAINTING_MADE flags lost (#422) */
#define PDNA_HINT_STARS_FIX    "fix = A restores museum flags"  /* pdna_trainer.c card stars, x=4, y=82: 232 px of 236 (#422) */
#define PDNA_HINT_STARS_NA     "n/a: not in this version"       /* pdna_trainer.c card stars, x=4, y=72: only when a row of this game reads n/a */
/* B567-F6 row 3: every footer says what U/D does. 8 px face unless it says "proportional". */
#define PDNA_FOOT_TOGGLE       "A toggle  U/D row  B back"      /* pdna_trainer.c flag list + card stars, x=4 */
#define PDNA_FOOT_CARD_FRONT   "U/D row  A edit  L/R flip  B save"  /* pdna_trainer.c card front, x=4, proportional */
#define PDNA_FOOT_CARD_BACK    "U/D row  A edit  B front"       /* pdna_trainer.c card back, x=4, proportional */
#define PDNA_FOOT_SWEEP        "U/D pick  A open that Pokemon  B back"      /* pdna_legality.c box sweep, proportional */
#define PDNA_FOOT_WHERE        "U/D row  A pick  B back"                    /* pdna_legality.c "where from", proportional */
#define PDNA_FOOT_LEG_FULL     "U/D scroll A origin R sweep START help B back"  /* pdna_legality.c report, proportional */
#define PDNA_FOOT_LEG_ORIGIN   "U/D scroll A origin START help B back"
#define PDNA_FOOT_LEG_SWEEP    "U/D scroll R sweep START help B back"
#define PDNA_FOOT_LEG_HELP     "U/D scroll START help B back"

/* ---- P470 B472: the box-title footer offers only the keys the title row will act on ----
 * pdna_box.c draw_footer(), x = WP_X + 2 = 80, 160 px budget (20 glyphs). A = rename (title_a_ok), SELECT = box menu
 * (title_sel_ok): the SAME two predicates the key handlers test. L/R (box flip) always works.
 * B567 f1-13: drawn with ui_ptext_fit (proportional), so each key can say what it does. */
#define PDNA_TITLE_LEGEND_FULL   "L/R box  A name  SELECT menu"
#define PDNA_TITLE_LEGEND_NO_A   "L/R box  SELECT menu"
#define PDNA_TITLE_LEGEND_NO_SEL "L/R box  A name"
#define PDNA_TITLE_LEGEND_NONE   "L/R box"
static inline const char* pdna_title_legend(int a_ok, int sel_ok) {
  if (a_ok && sel_ok) return PDNA_TITLE_LEGEND_FULL;
  if (sel_ok)         return PDNA_TITLE_LEGEND_NO_A;
  if (a_ok)           return PDNA_TITLE_LEGEND_NO_SEL;
  return PDNA_TITLE_LEGEND_NONE;
}

/* ---- B567 f1-13: the box screen's footer lines (pdna_box.c draw_footer: ui_ptext_fit at x = WP_X + 2, 160 px) ---- */
#define PDNA_BOX_FOOT_DROP    "A drop  B cancel"            /* a Pokemon or a block in hand */
#define PDNA_BOX_FOOT_PUTBACK "A give  B put back"          /* an item in hand */
#define PDNA_BOX_FOOT_MOVE    "Move: A grab, hold A for a set"
#define PDNA_BOX_FOOT_ITEM    "Item: A take  B back"
#define PDNA_BOX_FOOT_UNDO    "A menu  SELECT + L/R undo"   /* SELECT+L undo, SELECT+R redo */
#define PDNA_BOX_FOOT_BANK    "A menu  L/R box  B back"
#define PDNA_BOX_FOOT_PC      "A menu  UP title  B back"

/* ---- P470 B476: the load screen after a failed card WRITE names a write problem ----
 * view_save's "Cannot read this save." (ui_text x=6) is also what a read that FAILS BECAUSE the card refused a write
 * a moment earlier (BACKUP FAILED on a locked card: FatFs's dirty window flush fails on the next open) used to show.
 * card_write_failed = the backup-failure arm of app_save_finalize latched it since the last good card access. A genuine
 * read error (flag clear) keeps "Cannot read this save." + the status text. */
#define PDNA_LOADFAIL_READ_L1    "Cannot read this save."
#define PDNA_LOADFAIL_WRITE_L1   "Cannot write to the card."
#define PDNA_LOADFAIL_WRITE_L2   "Is it locked or full?"
static inline int pdna_loadfail_is_write(int read_failed, int card_write_failed) {
  return read_failed && card_write_failed;
}

/* ---- P470 p6-ui: B504 read-error re-apply panel, B500 History gap state (msg_wait x=28 clamp 184; History rows x=8 clamp 232) ---- */
#define PDNA_HALF_T            "HALF A MOVE"   /* a card fault stopped a History jump / the load's re-apply inside a move and it could not be undone */
#define PDNA_HALF_L1           "Do NOT save: half a move."
#define PDNA_HALF_L2           "Close unsaved: card is kept."
#define PDNA_PART_L1           "Not saved: half a step."    /* the refusal of every save while part of a step is in the image (app_partial_refuse) */
#define PDNA_REAPPLY_IO_L1     "Could not read the card."
#define PDNA_REAPPLY_IO_L2     "Nothing changed. Reopen to retry."
#define PDNA_REAPPLY_NOFIT_L1  "The saved steps no longer fit"
#define PDNA_REAPPLY_NOFIT_L2  "this save. Nothing changed."
#define PDNA_HIST_GAP_L1       "One step could not be recorded."
#define PDNA_HIST_GAP_L2       "Edits after it are recorded here."

/* ---- P471 (plan docs/P471-lanes/plan.md) ----
 * Budgets: M = message line ui_ptext_fit(28, y, 184); P = box left panel name, x=4, PDNA_BOX_PANEL_LABEL_W px;
 * C = cell chip 18 px; R = mon-menu popup row 88 px; F = box footer at x=80, 160 px (also strlen*8 in sys8). */
#define PDNA_BOX_PANEL_LABEL_W 68   /* pdna_box.c name draw: ui_ptext_fit(4, 96, TW = PANEL_W - 8) (the x=2 item label gets 72) */
/* Lane A: Bad Egg / damaged slot */
#define PDNA_P471_CHIP_BAD       "BAD"
#define PDNA_P471_CHIP_DMG       "DMG"
#define PDNA_P471_BADEGG         "Bad Egg"
#define PDNA_P471_DMGSLOT        "Damaged slot"
#define PDNA_P471_DMG_NOTE       "Not a Bad Egg; it stays safe."
#define PDNA_P471_BAD_DELQ       "Delete this Bad Egg?"
#define PDNA_P471_DMG_DELQ       "Delete this damaged slot?"
#define PDNA_P471_BAD_INFO_L1    "Bad Egg: a damaged record."
#define PDNA_P471_BAD_INFO_L2    "It can only be deleted."
#define PDNA_P471_BAD_DROP_L1    "That slot holds a Bad Egg."
#define PDNA_P471_DMG_DROP_L1    "That slot is damaged."
#define PDNA_P471_DROP_L2        "Delete it from its menu first."
/* B562: a drop onto a Game Boy glitch Pokemon (the title is pdna_gen12_block_reason's own words). */
#define PDNA_GB_GLITCH_PANEL_L1 "Glitch"      /* the box panel: the reason words of GB12_ERR_SPECIES on two lines */
#define PDNA_GB_GLITCH_PANEL_L2 "Pokemon"
#define PDNA_GB_GLITCH_DROP_L1   "That slot holds a glitch Pokemon."
#define PDNA_GB_GLITCH_DROP_L2   "PokeDNA leaves it as it is."
/* Lane K */
#define PDNA_XFER_SAVEFIRST_GB_L1 "Open the Gen-3 save in PokeDNA"
#define PDNA_XFER_SAVEFIRST_GB_L2 "and save it, then try again."
/* Lane C */
#define PDNA_P471_XRC_PARKED     "Parked: Gen-3 original"
#define PDNA_P471_MENU_G3ORIG    "G3 ORIGINAL"
#define PDNA_P471_G3ORIG_L1      "View only. It returns"
#define PDNA_P471_G3ORIG_L2      "when the Pokemon comes back."
#define PDNA_P471_G3ORIG_NONE    "No Gen-3 original found."
/* Lanes B2-1 / B2-2 */
#define PDNA_P471_ITEM_RETURN    "Returns without its item."
#define PDNA_P471_ITEM_TAKEOFF_T  "ITEM CANNOT RETURN"
#define PDNA_P471_ITEM_TAKEOFF_L1 "Its Game Boy item cannot come."
#define PDNA_P471_ITEM_TAKEOFF_L2 "Take it off in Gold first."
#define PDNA_P471_IDST_TITLE     "WHERE DOES ITS ITEM GO?"
#define PDNA_P471_IDST_KEEP      "Keep holding it"
#define PDNA_P471_IDST_BAG       "Bag"
#define PDNA_P471_IDST_BAG_FULL  "Bag (Full)"
#define PDNA_P471_IDST_PC        "PC"
#define PDNA_P471_IDST_PC_FULL   "PC (Full)"
#define PDNA_P471_IDST_BANKMON   "Bank Pokemon"
#define PDNA_P471_IDST_G3PCMON   "Gen-3 PC Pokemon"
#define PDNA_P471_IDST_G3BAG     "Gen-3 Bag"
#define PDNA_P471_IDST_G3PC      "Gen-3 item PC"
#define PDNA_P471_IDST_NOTE_L1   "Gen-3 rows wait for your next"
#define PDNA_P471_IDST_NOTE_L2   "Gen-3 save. Nothing is lost."
#define PDNA_P471_IDST_BAGFULL   "Bag is full."
#define PDNA_P471_IDST_PCFULL    "PC is full."
#define PDNA_P471_IDST_PICK      "Pick where the item goes."
#define PDNA_P471_IDST_PFULL_L1  "16 items wait already."
#define PDNA_P471_IDST_PFULL_L2  "Deliver them in a Gen-3 save."
#define PDNA_P471_IDST_MAIL      "Mail cannot go to a Pokemon."
#define PDNA_P471_IDST_TWICE_L1  "Item placed twice: one copy"
#define PDNA_P471_IDST_TWICE_L2  "is still in the Bank."
/* Lane B3 */
#define PDNA_P471_GIVE_TITLE     "Give it to which Pokemon?"
#define PDNA_P471_GIVE_FOOT      "ITEM  A give  B back"
#define PDNA_P471_GIVE_HELD      "That Pokemon holds an item."
#define PDNA_P471_GIVE_PICK      "Pick a Gen-3 Pokemon."
/* Lane H */
#define PDNA_P471_PCL_TITLE1     "ITEM WAITING"
#define PDNA_P471_PCL_TITLEN     "ITEMS WAITING"
#define PDNA_P471_PCL_FROM_FMT   "%s from a transfer."
#define PDNA_P471_PCL_WHERE      "Where should it go?"
#define PDNA_P471_PCL_ITEMPC     "Item PC"
#define PDNA_P471_PCL_PCMON      "A Pokemon in the PC"
#define PDNA_P471_PCL_LATER      "Later"
#define PDNA_P471_PCL_GIVE_L1    "Give it to a Pokemon in the PC."
#define PDNA_P471_PCL_GIVE_L2    "B keeps it waiting."
#define PDNA_P471_PCL_READ_L1    "Waiting items unreadable."
#define PDNA_P471_PCL_READ_L2    "Nothing was changed."
#define PDNA_P471_PCL_FAIL_L1    "Item not placed."
#define PDNA_P471_PCL_FAIL_L2    "Nothing was moved."
#define PDNA_P471_PCL_STEP       "Item arrived"
/* Lane F */
#define PDNA_P471_PCITEMS        "PC ITEMS"
#define PDNA_P471_PCITEMS_KEY    "Key items stay in the Bag."
/* Lanes G (NV_DECOR is NOT here: lane G2-2 owns the nav row) */
#define PDNA_P471_DECOR_NAV      "Decor"
#define PDNA_P471_DECOR_PUTAWAY  "Put away"
#define PDNA_P471_DECOR_USED_FMT "Used %d/%d"
#define PDNA_P471_DECOR_ALLPLACED_L1 "All copies are placed."
#define PDNA_P471_DECOR_ALLPLACED_L2 "Put one away first."
#define PDNA_B531_DECOR_BAD_L1   "Unknown ids are hidden"
#define PDNA_B531_DECOR_BAD_L2   "and left untouched."
#define PDNA_P471_DECOR_CATS     { "Desk", "Chair", "Plant", "Ornament", "Mat", "Poster", "Doll", "Cushion" }

/* ---- P472: Game Boy parity (plan-addendum-1.md) ---- */
/* B567-F3: the warning before a name, sex, ID or SID edit (pdna_trainer.c id_edit_ok). With an own
 * Secret Base: its own wider panel, x 10, 220 px per line. Without: app_confirm. */
#define PDNA_IDW_TITLE "Your Secret Base may stop updating"
#define PDNA_IDW_L1    "Friends who have it match it by name,"
#define PDNA_IDW_L2    "sex and ID. To go back you need:"
#define PDNA_IDW_ID_FMT "ID %05u  SID %05u"
#define PDNA_IDW_WHO_FMT "Name %s  Sex %s"
#define PDNA_IDW_ASK "Change it anyway?"
#define PDNA_IDW_NOBASE_TITLE "CHANGE IDENTITY?"
#define PDNA_IDW_NOBASE "Pokemon you caught will count as traded until you change it back."

/* Save-state warnings: app_confirm(title, l1), l1 wraps to 2 lines of 184 px at x 28 (T2, B1, B2). */
#define PDNA_GBRISK_TITLE   "PLACE ANYWAY?"
#define PDNA_GBRISK_SPAWN   "The game will start you at its own spawn, not here."
#define PDNA_GBRISK_SURF    "You are surfing. Your first step onto land ends it."
#define PDNA_GBRISK_CONTEST "The Bug Contest goes on. Its timer still ends it."
#define PDNA_GBRISK_SAFARI  "The Safari Game goes on. Its steps still count down."
/* Confirm-line suffixes, appended after the map line like PDNA_GBMAP_NOT_WALKABLE (B1, B2; shares the 2 x 184 px wrap). */
#define PDNA_GBMAP_WARN_STORY " - story may skip!"
#define PDNA_GBMAP_WARN_BIKE  " - bike road!"
/* Placed on a spawn-flag save (T2): msg_wait lines, x 28, 184 px each. */
#define PDNA_GBMAP_PLACED_SPAWN_L1 "Written, but this save starts"
#define PDNA_GBMAP_PLACED_SPAWN_L2 "at its spawn point first."
/* Cross-map placing (B1, B2): title and format line at x 28, 184 px; Gen 1 prints the map id as 0.%u. */
#define PDNA_GBMAP_XCONFIRM_TITLE "PLACE ON THIS MAP?"
#define PDNA_GBMAP_XLINE_FMT      "Map %u.%u block (%d,%d)"
/* Q7 (Guy 2026-12-08): a map not joined by road is ALLOWED with a warning. Warn+confirm pair: app_confirm(title, l1) body
 * or msg_wait lines, x 28, 184 px each. CANNOT PLACE pairs (B1, B2) follow. */
#define PDNA_GBMAP_NOROAD_L1 "Not joined to your map by"
#define PDNA_GBMAP_NOROAD_L2 "a road: not checked."
#define PDNA_GBMAP_NOROOM_L1 "No room to build that map"
#define PDNA_GBMAP_NOROOM_L2 "right now."
#define PDNA_GBMAP_SEAM_L1   "That spot is off the"
#define PDNA_GBMAP_SEAM_L2   "next map."
/* Map info page (M1; mirrors pdna_map.c's info page): sys8 rows at x 4, 4..236 px. 2nd foot line is PDNA_ML_INFO_FOOT. */
#define PDNA_GBINFO_TITLE      "MAP (from your ROM)"
#define PDNA_GBINFO_ROM_FMT    "ROM: %s"
#define PDNA_GBINFO_COUNT1_FMT "%u maps"
#define PDNA_GBINFO_COUNT2_FMT "%u groups, %u maps"
#define PDNA_GBINFO_HERE       "YOU ARE HERE"
#define PDNA_GBINFO_SIZE_FMT   "Size %ux%u blocks"
#define PDNA_GBINFO_EVENTS_FMT "People %u  warps %u  signs %u"
#define PDNA_GBINFO_FOOT       "A view map"
/* Q8: GB map-list flag flips (items taken, trainers beaten) reuse the Gen-3 dialog wording already in this file:
 * PDNA_ML_DLG_* (:473-503, drawn by pdna_maplist.c:176-205 + pdna_map.c:1402; READ-ONLY/STORY FLAG/STORY OBJECT/STORY
 * TRAINER/READY/BEATEN/SHARED/CAN'T SWITCH lines, 28 cols, already pinned). GB-only strings, moved verbatim from the GB
 * flags screen (pdna_gbflags.c:389 caution, :401 unreadable, :560 refused): msg_wait at x 28, 184 px. */
#define PDNA_GBFLIP_CAUTION_T   "CAUTION"
#define PDNA_GBFLIP_CAUTION_L1  "Toggling story flags can"
#define PDNA_GBFLIP_CAUTION_L2  "soft-lock the save."
#define PDNA_GBFLIP_NOSAVE_L1   "Could not read this save."
#define PDNA_GBFLIP_NOCHANGE_L2 "Nothing was changed."
/* Map legend (M1): right bar action words (right_budget px), hint (chars against GBSCR_COLS). */
#define PDNA_GBSCR_ACT_JUMP    "JUMP"
#define PDNA_GBSCR_ACT_LISTS   "LISTS"
#define PDNA_GBMAP_HINT_ZOOM   "L/R ZOOM"
/* Gen-1 trainer state when the headers do not locate it (M1). */
#define PDNA_GBML_STATE_UNKNOWN "?"
/* Refusal table (L1, AU1-07): today's pdna_main.c literals, moved verbatim; msg_wait title + lines at x 28, 184 px. */
#define PDNA_NAV_T_SOON     "COMING SOON"
#define PDNA_NAV_SOON_L1    "Not available here yet."
/* B567-F3 f3-9: a Game Boy session says what to do, not BANK ONLY / COMING SOON. */
#define PDNA_NAV_T_G3ONLY   "GEN 3 SAVES ONLY"
#define PDNA_NAV_G3ONLY_L1  "Open a Gen 3 save to use this."
#define PDNA_NAV_T_BANK     "BANK ONLY"
#define PDNA_NAV_BANK_L1    "Open the GB save on its own,"
#define PDNA_NAV_BANK_L2    "send it to the Bank, come back."
#define PDNA_NAV_T_NOT_G1   "NOT IN GEN 1"
#define PDNA_NAV_T_NOT_G2   "NOT IN GEN 2"
#define PDNA_NAV_T_NOT_FRLG "NOT IN FRLG"
#define PDNA_NAV_T_NOT_RS   "NOT IN RS"
#define PDNA_NAV_T_NOT_EM   "NOT IN EM"
#define PDNA_NAV_T_UNAVAIL  "UNAVAILABLE"
/* Empty GB Bank cell (L1, AU1-06): msg_wait title + 2 lines at x 28, 184 px. */
#define PDNA_EMPTY_GBBANK_TITLE "NOTHING TO DO"
#define PDNA_EMPTY_GBBANK_L1    "A Game Boy save is open, so"
#define PDNA_EMPTY_GBBANK_L2    "CREATE and PASTE are off here."

/* B542b: the Gen-1 map asks which game the save is from (our own wording). Body lines <= 184 px (msg_wait); the info
 * page rows are 8 px ui_text at x 4 (about 29 glyphs), so they have their own short defines. */
#define PDNA_GB1GAME_DONTKNOW   "I DON'T KNOW"
#define PDNA_GB1GAME_HOW_T      "HOW TO TELL"
#define PDNA_GB1GAME_HOW1_L1    "Turn your game on: its title"
#define PDNA_GB1GAME_HOW1_L2    "screen names Red, Blue or Yellow."
#define PDNA_GB1GAME_HOW2_L1    "In Yellow, your first partner"
#define PDNA_GB1GAME_HOW2_L2    "walks behind you on the map."
#define PDNA_GB1GAME_VIEW_T     "VIEW ONLY"
#define PDNA_GB1GAME_VIEW_L1    "The map opens view only."
#define PDNA_GB1GAME_VIEW_L2    "SEL on the map page sets the game."
#define PDNA_GBINFO_GAME_FMT    "Game: %s"
#define PDNA_GBINFO_GAME_UNSET  "Game: not set (view only)"
#define PDNA_GBINFO_GAME_BUILTIN "Game: same as built-in ROM"
#define PDNA_GBINFO_FOOT_GAME   "A view map  SELECT game"
#define PDNA_GBINFO_FOOT_SEL    "SELECT game"                     /* the page cannot read a map: the game choice still works */
#define PDNA_GBBAG_MENU_FOOT    "A choose  U/D row  B cancel"
/* B567 step 7: Game Boy footers (proportional face, x 4, 232 px): a key is always followed by what it does. */
#define PDNA_GBFLAGS_CTR_FOOT_EDIT "A edit  U/D row  L/R tab  B done"
#define PDNA_GBFLAGS_CTR_FOOT_VIEW "U/D row  L/R tab  B done"
#define PDNA_GBFLAGS_NF_FOOT_EDIT  "A toggle or fold  SELECT jump  L/R tab"
#define PDNA_GBFLAGS_NF_FOOT_VIEW  "A fold  SELECT jump  L/R tab"
#define PDNA_GBFLAGS_RAW_FOOT_EDIT "A toggle  U/D row  SELECT number  B back"
#define PDNA_GBFLAGS_RAW_FOOT_VIEW "U/D row  SELECT number  B back"
#define PDNA_GBHOF_LIST_FOOT_EDIT  "A view  L/R page  START menu  B back"
#define PDNA_GBHOF_LIST_FOOT_VIEW  "A view  L/R page  B back"
#define PDNA_GBHOF_DETAIL_FOOT     "U/D row  A edit  B back"
#define PDNA_GBTR_BADGE_FOOT       "A toggle  U/D row  B back"
#define PDNA_GBINFO_NO_ROM      "Add the game's ROM to see its map."
#define PDNA_GBINFO_ERR_MAXW    232
#define PDNA_GBMAP1_RO_UNSET_WHY "View only: set the game with SEL."
/* B548-C: the RELATED FLAGS dialog (Gen-1 story trainer flip). Each line <= PDNA_ML_DLG_COLS (28) glyphs, drawn at 208 px. */
#define PDNA_ML_DLG_REL_T       "RELATED FLAGS"
#define PDNA_ML_DLG_REL_T2      "RELATED FLAGS (ALL)"
#define PDNA_ML_DLG_REL_ALL     "A all   B not all"
#define PDNA_ML_DLG_REL_T3      "ONLY THIS ONE?"                 /* B556: the second box after B on the all-or-nothing offer */
#define PDNA_ML_DLG_REL_T3_1    "The people stay hidden."
#define PDNA_ML_DLG_REL_T3_2    "The game can freeze there."
#define PDNA_ML_DLG_REL_T3_YES  "A only this one   B cancel"
#define PDNA_ML_DLG_REL_YES     "A all   B only this one"
#define PDNA_ML_REL_HEAD        "Also %s %u related flags:"
#define PDNA_ML_REL_HEAD_CHANGE "Change %u related flags:"        /* B548f2-F4: the list mixes set and clear ("Also change 47 ..." is 29 glyphs, one over the 28) */
#define PDNA_ML_REL_SET         "set"
#define PDNA_ML_REL_CLEAR       "clear"
#define PDNA_ML_REL_BADGE       "badge"
#define PDNA_ML_REL_GYM         "gym"
#define PDNA_ML_REL_TRAINER_1   "%u trainer"
#define PDNA_ML_REL_TRAINER_N   "%u trainers"
#define PDNA_ML_REL_OTHER_1     "%u other"
#define PDNA_ML_REL_OTHER_N     "%u others"
#define PDNA_ML_REL_RES_BEAT    "%u cleared"      /* entries whose on = 0, a win clears them */
#define PDNA_ML_REL_RES_UNDO    "%u set back"     /* ... and the un-beat sets them again */
#define PDNA_ML_REL_TOG_ON_N    "%u objects hidden"       /* B548-D: toggles a win sets (on = 1) */
#define PDNA_ML_REL_TOG_ON_1    "1 object hidden"
#define PDNA_ML_REL_TOG_OFF     "%u shown"                /* ... a win clears (on = 0) */
#define PDNA_ML_REL_TOG_UON_N   "%u objects shown again"  /* the un-beat: on = 1 entries come back */
#define PDNA_ML_REL_TOG_UON_1   "1 object shown again"
#define PDNA_ML_REL_TOG_UOFF    "%u hidden"
#define PDNA_ML_REL_TM_SET      "The TM is not added"
#define PDNA_ML_REL_TM_CLEAR    "The TM is not removed"
#define PDNA_ML_REL_ITEM_SET    "Item is not added."
#define PDNA_ML_REL_ITEM_CLEAR  "Item is not removed."
/* B548-C: the panel caption of a trainer whose flag means "battled" (Oak's Lab rival: the fight goes on win or lose); each <= MLF_COLS 16. */
#define PDNA_A2_D_BATTLED       "battled."
#define PDNA_A2_D_WON_LOST      "won or lost."

/* B566 S2b: moving and placing secret-base decorations on the map (pdna_map.c, pdna_decor.c). The map lines are the
 * 8-px HUD font (29 glyphs at x=4); the picker is Mode 3 proportional text. */
#define PDNA_SBD_HUD_ADD     "A add decoration"
#define PDNA_SBD_HUD_MOVE    "A move"
#define PDNA_SBD_HUD_FITS    "fits"
#define PDNA_SBD_FOOT        "L/R zoom  SEL jump  B back"   /* the line above says what A does here */
#define PDNA_SBD_HOLD_FOOT   "A drop  SEL put away  B back"
#define PDNA_SBD_OFF_ROOM    "off the room"
#define PDNA_SBD_NOT_FLOOR   "not on the floor"
#define PDNA_SBD_NEED_WALL   "needs a wall"
#define PDNA_SBD_NEED_HOLDER "needs a desk, mat or brick"
#define PDNA_SBD_TRAINER     "trainer stands here"
#define PDNA_SBD_PC          "the PC needs this spot"
#define PDNA_SBD_ME          "you are standing here"
#define PDNA_SBD_TAKEN       "spot is taken"
#define PDNA_SBD_DOLLS_FULL  "14 dolls and cushions max."
#define PDNA_SBD_DOLLS_FIT   "its dolls do not fit"
#define PDNA_SBD_FULL16      "This base is full (16)."
#define PDNA_SBD_DLG_TITLE   "SECRET BASE"
#define PDNA_SBD_WHICH_L1    "Which base is this? Enter it"
#define PDNA_SBD_WHICH_L2    "by its door."
#define PDNA_SBD_RO_TITLE    "READ-ONLY"
#define PDNA_SBD_RO_L2       "Cannot place here."
/* B566 S3: moving the own base to a vacant entrance (map view). Dialog lines and the HUD line <= 28 glyphs. */
#define PDNA_SBM_HUD         "START move base here"
#define PDNA_SBM_NOBASE      "NO BASE HERE"
#define PDNA_SBM_NONE_L1     "You have no base yet. Make"
#define PDNA_SBM_NONE_L2     "one in the game first."
#define PDNA_SBM_IN_L1       "You are inside your base."
#define PDNA_SBM_IN_L2       "You will wake up outside."
#define PDNA_SBM_IN_ASK      "A go on   B back"
#define PDNA_SBM_ASK         "Move your base here?"
#define PDNA_SBM_SAME        "Same room: they stay."
#define PDNA_SBM_BAG_L1      "Decorations go back to"
#define PDNA_SBM_BAG_L2      "your PC."
#define PDNA_SBM_GO          "A move   B back"
#define PDNA_SBM_MOVED       "MOVED"
#define PDNA_SBM_KEPT        "Kept until you save."       /* s_msg body: 25 columns */
#define PDNA_MAP_OLD_SPOT    "Map reopens at old spot."

#define PDNA_SBD_PICK_TITLE  "PLACE A DECORATION"
#define PDNA_SBD_PICK_CATFOOT "A open  B back"
#define PDNA_SBD_PICK_FOOT   "A take  B back"
#define PDNA_SBD_NOFREE      "No decoration is free."
#define PDNA_SBD_AWAY_DOLLS  "Dolls were put away too."

#endif /* PDNA_LAYOUT_H */
