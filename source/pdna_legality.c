/*
 * Legality report screen (Legality V2) — READ-ONLY analysis.
 *
 * V1 rendered a flat "n illegal, n warning(s)" list from gen3_legality.c. This is the
 * V2 report (gen3_legality2.h): a three-state verdict, findings grouped by category
 * with a per-severity colour, an on-demand PID/IV RNG check, and a sweep of all 30
 * cells of the box the Pokemon came from.
 *
 * Three things here are deliberate and are the whole point of the screen:
 *
 *  1. THE MIDDLE VERDICT IS NOT AN ACCUSATION. PokeDNA must never call a legitimate
 *     Pokemon illegal (docs/OVERNIGHT-DECISIONS.md §2). So the banner word for the
 *     middle grade is QUESTIONABLE, its subtitle says "worth a look", and the help
 *     page names the three populations that legitimately land there (events,
 *     Colosseum/XD, in-game trades). "ILLEGAL" is reserved for values the retail code
 *     cannot produce at all.
 *
 *  2. THE RNG CHECK RUNS WHEN A POKEMON IS OPENED, NEVER IN THE SWEEP. pk2_hook_pidiv
 *     searches 65,536 LCRNG seeds; that is ~50 ms for ONE mon, so running it inside the
 *     30-cell sweep would stall visibly (OVERNIGHT-DECISIONS.md §3). Opening a Pokemon
 *     (from the menu or from the sweep) runs it for that one, behind a busy panel.
 *     A is now "Where is it from?" (origin_pick.h): a pick list that never proves.
 *
 *  2b. A GAME BOY POKEMON IS JUDGED BY ITS OWN RECORD (B562): cell_native() picks the source of
 *     every cell; gb_legality_check() judges a Game Boy one. There is no PID, so no RNG check, and
 *     no cell of a Game Boy kind ever falls back to the Gen-3 rules on the converted copy.
 *
 *  3. NOTHING HERE WRITES. No commit function is reachable from this file, no save
 *     block is mutated, and the footer says so on every frame. The help page makes
 *     that a promise to the user — keep it true.
 *
 * MEMORY. The screen keeps ONE Pk2Report (~1.4 KiB) on the IWRAM stack, which is the
 * shape gen3_legality2.h designs for ("returned by value on the caller's stack ...
 * same class as V1's PkLegality"). It is rebuilt from (mon, want_rng) whenever either
 * changes, so the sweep can borrow it as scratch instead of a second one existing.
 *
 * WHY NOT app_arena_acquire() FOR THE SWEEP. The arena IS g_pc — the reassembled PC
 * storage (pdna_app.h) — and g_pc is exactly the buffer the sweep is READING box
 * records out of. Borrowing it would hand the sweep its own input as scratch. The
 * sweep's actual working set is 30 x 4 bytes of per-cell summary, so it needs no
 * arena: it keeps 120 bytes on the stack and re-derives everything else on demand.
 */
#include "pdna_legality.h"
#include "gen3_legality2.h"
#include "origin_pick.h"
#include "legality_sweep.h"
#include "gen3_pidiv.h"
#include "gen3_box.h"       /* pk_resolve, G3_IN_BOX */
#include "data_tables.h"    /* pk_species_name */
#include "gb_legality.h"
#include "bank_cell.h"      /* bc_is_native / bc_unpack */
#include "pdna_app.h"       /* app_gb_legal_*, pdna_native_cell_decode */
#include "pdna_gen12.h"     /* B562: pdna_gen12_block_reason, the glitch record's one name */

#include <tonc.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "snd.h"
#include "rmbl.h"

/* ui.h has no red: UI_WARN is orange and is already the SUSPECT colour, so INVALID
 * needs its own ink or the two severities would be indistinguishable. */
#define LEG_BAD      RGB15(31,  6,  6)
#define LEG_BG_BAD   RGB15( 9,  1,  1)
#define LEG_BG_SUS   RGB15( 9,  5,  0)
#define LEG_BG_OK    RGB15( 1,  7,  3)

#define BOX_SLOTS    G3_IN_BOX      /* 30 */
#define REC_BYTES    80

/* ---- pure helpers (no GBA state; the scratch host harness drives these) ---- */

/* The banner word. LEGAL needs positive evidence (an origin it found); CANNOT TELL is the
 * honest grey word for "nothing wrong, but not checkable" (B560 A2). pk2_grade_name() has
 * all four and is the one place their spelling lives. */
static const char* grade_word(uint8_t g) { return pk2_grade_name(g); }
static const char* grade_sub(const Pk2Report* R, uint8_t g) {
  return g == PK2_ILLEGAL      ? "Values the games cannot produce."
       : g == PK2_QUESTIONABLE ? "Worth a look, not an accusation."
                               : origin_sub_text(R);
}

/* Display list: category headers interleaved with their rows, then the notes that
 * are true of the report as a whole. Built fresh on every check run, so a category
 * that came out clean simply never appears. */
enum { D_HDR, D_ROW, D_NOTE };
enum { N_CLEAN, N_TRUNC, N_NOMOVES, N_NOENC, N_SAY, N_PICKLINE, N_COUNT };
typedef struct { uint8_t kind, a; } DispEnt;
#define DISP_MAX (PK2_MAX_ROWS + PK2_NCAT + N_COUNT)

static const char* note_text(int id) {
  switch (id) {
    /* The clean case still has to say what "clean" covers, or OK reads as a
     * guarantee the checker cannot give. */
    case N_CLEAN:   return "No impossible or odd values found.";
    case N_TRUNC:   return "More findings than fit; list cut off.";
    /* gen3_legality2.h: "The UI should say so rather than imply those checks
     * passed." A missing family is a gap in coverage, not a pass. */
    case N_NOMOVES: return "Move-source checks: not in this build.";
    case N_NOENC:   return "Encounter checks: not in this build.";
    default:        return "?";
  }
}

/* `unread`: the record could not be read, so nothing may claim it was checked. */
static int build_disp(const Pk2Report* R, bool picked, bool unread, DispEnt* d, int cap) {
  int n = 0;
  /* a pick adds two rows at the very top: what the user says, and what the check found */
  if (picked && n + 1 < cap) {
    d[n].kind = D_NOTE; d[n].a = N_SAY;      n++;
    d[n].kind = D_NOTE; d[n].a = N_PICKLINE; n++;
  }
  for (int c = 0; c < PK2_NCAT && n < cap; c++) {
    if (!R->cat_n[c]) continue;             /* category came out clean: no header */
    bool hdr = false;
    for (int i = 0; i < R->n && n < cap; i++) {
      if (R->row[i].cat != c) continue;
      if (!hdr) { d[n].kind = D_HDR; d[n].a = (uint8_t)c; n++; hdr = true; if (n >= cap) break; }
      d[n].kind = D_ROW; d[n].a = (uint8_t)i; n++;
    }
    /* cat_n counts rows that pk2_add dropped when the table filled up, so a
     * category can be non-zero with no surviving row. The N_TRUNC note covers it. */
  }
  if (R->n == 0 && !unread && n < cap)                        { d[n].kind = D_NOTE; d[n].a = N_CLEAN;   n++; }
  if (R->truncated && n < cap)                       { d[n].kind = D_NOTE; d[n].a = N_TRUNC;   n++; }
  if ((R->hooks_absent & PK2_HOOK_MOVES) && n < cap) { d[n].kind = D_NOTE; d[n].a = N_NOMOVES; n++; }
  if ((R->hooks_absent & PK2_HOOK_ENCOUNTER) && n < cap) { d[n].kind = D_NOTE; d[n].a = N_NOENC; n++; }
  return n;
}

/* Same arithmetic as pk_box_slot (gen3_clip.h) but const-clean: this screen must not
 * be able to hand a writable pointer into the save to anything. */
static const uint8_t* box_rec(const uint8_t* block, int box, int slot) {
  return block + 0x0004 + ((uint32_t)box * BOX_SLOTS + (uint32_t)slot) * REC_BYTES;
}

/* ---- frame helpers --------------------------------------------------------- */

static void s_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static u16 s_wait(u16 mask) {
  u16 k; do { s_vsync(); k = key_hit(mask); } while (!k);
  if      (k & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_R | KEY_L)) snd_move();
  else if (k & KEY_A)     snd_ok();
  else if (k & KEY_B)     snd_back();
  else if (k & KEY_START) snd_tab();
  return k;
}

static u16 grade_ink(uint8_t g) {
  return g == PK2_ILLEGAL ? LEG_BAD : g == PK2_QUESTIONABLE ? UI_WARN
       : g == PK2_CANNOT_TELL ? UI_DIM : UI_OK;
}
static u16 grade_bg(uint8_t g) {
  return g == PK2_ILLEGAL ? LEG_BG_BAD : g == PK2_QUESTIONABLE ? LEG_BG_SUS
       : g == PK2_CANNOT_TELL ? UI_PANEL : LEG_BG_OK;
}
static u16 sev_ink(uint8_t sev) {
  return sev == PK2_INVALID ? LEG_BAD : sev == PK2_SUSPECT ? UI_WARN : UI_DIM;
}

/* An egg's nickname field holds the Japanese egg name, which decodes to Latin
 * garbage — every other screen shows "EGG" for one, so match them. */
static const char* mon_label(const PkMon* m) {
  if (m->isEgg) return "EGG";
  if (m->nickname[0]) return m->nickname;
  if (!m->species) return pdna_gen12_block_reason(GB12_ERR_SPECIES);   /* B562: only a glitch record reaches here nameless */
  return pk_species_name(m->species);
}

/* ---- running the checks ---------------------------------------------------- */

/* Rebuild the report. want_rng adds the PID/IV search.
 *
 * The PIDIV family ships as a weak no-op hook (gen3_legality2.c) that a separate
 * module may define strongly. When it is ABSENT the report would silently come back
 * with no RNG line at all, and the user would have pressed A for nothing — so run
 * gen3_pidiv.c ourselves and add the row. Either way the screen only ever renders
 * rows, so the two paths look identical on screen. */
static void run_checks(const PkMon* m, bool want_rng, Pk2Report* R) {
  pk_check_legality2_ex(m, R, want_rng ? PK2_RUN_PIDIV : 0);
  /* pidiv_ran (not the hooks_absent bit) is the signal, because there are TWO ways
   * to come back without an answer: the hook is a weak no-op, or the core
   * short-circuited before reaching it (bad egg / species out of range). The user
   * pressed a button either way and is owed a line. */
  if (!want_rng || R->pidiv_ran) return;

  /* Re-run the CORE with PK2_RUN_PIDIV rather than reimplementing the check here.
   * This used to be a private copy of the PIDIV logic, and it silently dropped the
   * in-game-trade exemption that gen3_legality_hooks.c added *because it was
   * measured*: four of the five mons across Guy's five saves that fail the RNG
   * search are NPC trades, whose PID is fixed in the trade template and has no
   * relation to any RNG stream. So the same Pokemon was judged differently depending
   * on whether you reached it through this button or through the box sweep. One
   * implementation, one answer — and the hook stays weak-linked, so a build without
   * gen3_legality_hooks.o simply leaves pidiv_ran clear and we say so. */
  pk_check_legality2_ex(m, R, PK2_RUN_PIDIV);
  if (!R->pidiv_ran) {
    pk2_add(R, PK2_CAT_PID, PK2_INFO, "RNG check unavailable in this build");
    R->pidiv_ran = 1;
    R->grade = pk2_grade_of(R);
  }
}

/* Opening a Pokemon runs the RNG check by itself (~55-180 ms): say so on a panel first. The panel
 * paints over whatever is on screen without ui_clear(), so the caller must invalidate its paint. */
static void rng_open(const PkMon* m, Pk2Report* R) {
  ui_panel(40, 62, 160, 38, UI_PANEL, UI_TITLE);
  ui_text(48, 70, UI_TITLE, "RNG CHECK");
  ui_ptext(48, 84, UI_DIM, "Searching 65,536 seeds...");
  s_vsync();                       /* put the panel on screen before we stall */
  run_checks(m, true, R);
}

/* ---- which record is judged ------------------------------------------------ */

enum { SRC_GEN3, SRC_GB, SRC_GB_UNREADABLE };

/* The slot of `cell` in the Game Boy page buffer, or -1. app_gb_block_capacity() answers only for that
 * buffer, so ask it about the block start each slot would imply (integers: the address may be anywhere). */
static int gb_page_slot(const uint8_t* cell) {
  for (int s = 0; s < BOX_SLOTS; s++) {
    uintptr_t block = (uintptr_t)cell - 4u - (uintptr_t)s * REC_BYTES;
    if (app_gb_block_capacity((const uint8_t*)block) > 0) return s;
  }
  return -1;
}

/* One source per cell. `cell` NULL = no record to ask (Gen 3). `slot` < 0 = unknown. */
static int cell_native(const uint8_t* cell, int slot, GbEditMon* e) {
  if (!cell) return SRC_GEN3;
  if (bc_is_native(cell)) {                                  /* a native Bank cell */
    BcMeta meta;
    if (!bc_unpack(cell, e, &meta)) return SRC_GB_UNREADABLE;
    e->has_caught = (meta.origin_game == BC_ORIGIN_CRYSTAL);
    return SRC_GB;
  }
  if (app_gb_session_gen() != 0) {                           /* a Game Boy session's page */
    int at = gb_page_slot(cell);
    if (at >= 0) return app_gb_legal_cell(slot >= 0 ? slot : at, e) ? SRC_GB : SRC_GB_UNREADABLE;
  }
  return SRC_GEN3;
}

static void report_unreadable(Pk2Report* R) {
  memset(R, 0, sizeof *R);
  R->origin = PK2_ORG_NONE;
  R->grade = PK2_CANNOT_TELL;
  strncpy(R->origin_text, "This Pokemon could not be read", sizeof R->origin_text - 1);
}

/* Judge one Pokemon from the source cell_native() named. `opened` = the user is looking at this one
 * (Gen 3 then runs the RNG search behind its panel); the sweep passes false. */
static void check_one(const PkMon* m, int src, const GbEditMon* e, bool opened, Pk2Report* R) {
  if (src == SRC_GEN3) {
    if (opened) rng_open(m, R);
    else        pk_check_legality2(m, R);      /* fast set only: no PIDIV in the sweep */
  } else if (src == SRC_GB) {
    gb_legality_check(e, R);
  } else {
    report_unreadable(R);
  }
}

/* The name and level a cell shows. A native Bank cell is not a Gen-3 record. */
static bool cell_decode(const uint8_t* cell, PkMon* mm) {
  if (bc_is_native(cell)) {
    memset(mm, 0, sizeof *mm);
    pdna_native_cell_decode(cell, mm, 0);
    return true;
  }
  if (!pk_decode_mon(cell, false, mm)) return false;
  pk_resolve(mm);
  return true;
}

/* ---- help ------------------------------------------------------------------ */

static int help_para(int y, u16 ink, const char* s) {
  return y + ui_ptext_wrap(6, y, 228, 9, 0, ink, s) * 9 + 5;
}

/* `gb`: the Pokemon on screen is a Game Boy one. `sw` = the sweep sentence, NULL where R does nothing. */
static void help_run(bool gb, const char* sw) {
  int page = 0;
  for (;;) {
    ui_clear();
    ui_text(4, 3, UI_TITLE, page ? "WHAT THIS SCREEN DOES" : "WHAT THE VERDICTS MEAN");
    ui_hline(0, 13, UI_SCR_W, UI_BORDER);
    int y = 18;
    if (page == 0) {
      ui_text(6, y, UI_OK, "LEGAL"); y += 10;
      y = help_para(y, UI_TEXT, gb
          ? "It fits the games and nothing looks wrong. A careful fake can still pass."
          : "PokeDNA found its origin and nothing looks wrong. A careful fake can still pass.");
      ui_text(6, y, UI_DIM, "CANNOT TELL"); y += 10;
      y = help_para(y, UI_TEXT,
          "Nothing wrong found, but its origin cannot be checked. Press A if you know it.");
      ui_text(6, y, UI_WARN, "QUESTIONABLE"); y += 10;
      y = help_para(y, UI_TEXT,
          "Something does not match the games. Worth a look, not an accusation.");
      ui_text(6, y, LEG_BAD, "ILLEGAL"); y += 10;
      y = help_para(y, UI_TEXT, "A value the games cannot make.");
    } else {
      y = help_para(y, UI_TEXT,
          "This screen only READS. PokeDNA never edits, fixes or releases anything "
          "because of these checks.");
      y = help_para(y, UI_TEXT, gb
          ? "Only Crystal saves store where a Pokemon was met. PokeDNA checks its level, "
            "moves and EXP against all six games."
          : "Opening a Pokemon also searches 65,536 seeds for one that makes both its PID "
            "and its IVs. Eggs, trades, event and Colosseum/XD Pokemon are exempt.");
      if (sw) y = help_para(y, UI_TEXT, sw);
    }
    ui_hline(0, 148, UI_SCR_W, UI_BORDER);
    ui_ptext(4, 151, UI_DIM, page ? "B back" : "A more   B back");
    u16 k = s_wait(KEY_A | KEY_B | KEY_LEFT | KEY_RIGHT);
    if (k & KEY_B) return;
    if (k & (KEY_A | KEY_RIGHT)) { if (page == 0) page = 1; else return; }
    if (k & KEY_LEFT) page = 0;
  }
}

/* `ncells` 0 = no box behind this screen (party, one Bank cell): R is dead, so say nothing about it. */
static void help_screen(int ncells) {
  char sw[112];
  siprintf(sw, "R sweeps all %d cells of this box with the fast checks only. The RNG check "
               "runs when you open one.", ncells);
  help_run(false, ncells > 0 ? sw : NULL);
}

static void help_screen_gb(int ncells) {
  char sw[80];
  siprintf(sw, "R sweeps all %d cells of this box with the same checks.", ncells);
  help_run(true, ncells > 0 ? sw : NULL);
}

/* ---- box sweep ------------------------------------------------------------- */

#define SW_VIS 10

/* Any Game Boy cell in the box: the screen then makes no promise about an RNG check. */
static bool box_has_gb(const uint8_t* block, int box, int ncells) {
  if (app_gb_block_capacity(block) > 0) return true;
  for (int s = 0; s < ncells; s++)
    if (bc_is_native(box_rec(block, box, s))) return true;
  return false;
}

static void sweep_frame(bool gbbox) {
  ui_panel(24, 58, 192, 46, UI_PANEL, UI_TITLE);
  ui_text(32, 64, UI_TITLE, "BOX SWEEP");
  if (!gbbox) ui_ptext(32, 76, UI_DIM, "Fast checks, no RNG search.");
}

/* What is on screen. A standard cursor list: hit[]/nhit are built once above and never
 * change for the rest of this screen's life, so `top` (the window) and `sel` (the
 * cursor) are the whole state — same shape as pdna_edit.c's render(), minus the value
 * cascade that screen has and this one doesn't. Local to sweep_screen's stack, not a
 * static, so a fresh call always starts invalid (first pass paints in full). */
typedef struct { uint32_t gen; int top, sel; bool valid; } SweepPaint;

/* One row of the flagged-cell list. Self-contained: wipes its own 236x12 strip (to
 * UI_SEL when selected, UI_BG otherwise) before drawing anything, so a shorter name or
 * a changed verdict word can never leave the tail of a longer one behind — the same
 * ghost-ink guard pdna_edit.c's row_paint uses. Fixed columns, each one width-CLAMPED,
 * so a 10-glyph nickname can never push the verdict word off the right edge:
 *   4 marker | 12 slot no. | 32..132 name | 138..216 verdict | 234 count */
static void sweep_row_paint(const uint8_t* block, int box, const SwHit* h, int y,
                            bool sel, int here) {
  ui_fill_rect(2, y - 2, 236, 12, sel ? UI_SEL : UI_BG);
  if (h->slot == here) ui_ptext(4, y, UI_DIM, ">");
  PkMon mm;
  char num[8];
  siprintf(num, "%2d", h->slot + 1);
  ui_text(12, y, sel ? UI_SELTEXT : UI_DIM, num);
  if (cell_decode(box_rec(block, box, h->slot), &mm)) {
    ui_ptext_fit(32, y, 100, sel ? UI_SELTEXT : UI_TEXT, mon_label(&mm));
  } else {       /* B562: a listed cell that does not decode is a glitch record: the same name its screen shows */
    ui_ptext_fit(32, y, 100, sel ? UI_SELTEXT : UI_TEXT, pdna_gen12_block_reason(GB12_ERR_SPECIES));
  }
  char cnt[8];
  siprintf(cnt, "x%d", h->ninv + h->nsus);
  ui_ptext_right(234, y, grade_ink(h->grade), cnt);
  ui_ptext_fit(138, y, 78, grade_ink(h->grade), grade_word(h->grade));
}

/* Returns the slot the user picked to open, or -1. `R` is borrowed as scratch — the
 * caller rebuilds it on return (see the memory note at the top of the file). */
/* The scrollbar must be repainted after ANY sweep_row_paint pass: the 236 px row wipe
 * (x=2..237, exclusive right) overlaps 2 of the bar's 3 columns (x=236..238). The full
 * branch always redrew it afterwards; the cursor-move branch has to do the same or the
 * bar is erased row by row. top is unchanged on a cursor-only move, so this redraw is
 * pixel-identical to the full path's -- idempotent restoration, not a behaviour change. */
static void sweep_bar(int nhit, int top) {
  if (nhit <= SW_VIS) return;
  int trk = SW_VIS * 12, bh = trk * SW_VIS / nhit;
  if (bh < 8) bh = 8;
  int by = 18 + (trk - bh) * top / (nhit - SW_VIS);
  ui_fill_rect(236, 18, 3, trk, UI_PANEL);
  ui_fill_rect(236, by, 3, bh,  UI_BORDER);
}

static int sweep_screen(const uint8_t* block, int box, int here, Pk2Report* R, int ncells) {
  SwHit hit[BOX_SLOTS];
  int nhit = 0, ncant = 0, nchecked = 0;

  const bool gbbox = box_has_gb(block, box, ncells);
  sweep_frame(gbbox);
  for (int s = 0; s < ncells; s++) {
    PkMon mm;
    GbEditMon e;
    const uint8_t* cell = box_rec(block, box, s);
    /* The source first: a native Game Boy cell is never decoded as a Gen-3 record. A Game Boy
     * page cell is occupied when its own list holds a record there: a glitch species has no
     * converted copy, so the grid draws the cell empty, and only this list can name it. */
    const int src = cell_native(cell, s, &e);
    bool occupied = bc_is_native(cell) || src == SRC_GB;
    if (!occupied) {
      occupied = pk_decode_mon(cell, false, &mm);
      if (occupied) pk_resolve(&mm);
    }
    if (occupied) {
      nchecked++;
      check_one(&mm, src, &e, false, R);
      /* Only QUESTIONABLE and ILLEGAL cells are listed: the list exists to point at
       * suspicion, and a box of event or untraceable mons would bury it. CANNOT TELL
       * cells are only counted. */
      if (pk2_grade_rank(R->grade) == pk2_grade_rank(PK2_CANNOT_TELL)) ncant++;
      if (sweep_lists(R->grade)) {
        hit[nhit].slot  = (uint8_t)s;
        hit[nhit].grade = R->grade;
        hit[nhit].ninv  = R->n_invalid;
        hit[nhit].nsus  = R->n_suspect;
        nhit++;
      }
    }
    /* The whole sweep is a few milliseconds, so the bar would otherwise appear
     * already full. One vsync every 6 cells paces it to ~5 frames: visible progress,
     * no invented delay. */
    char l[32];
    siprintf(l, "Checking %d of %d...", s + 1, ncells);
    ui_fill_rect(32, 86, 176, 8, UI_PANEL);
    ui_ptext(32, 86, UI_TEXT, l);
    ui_progress(32, 96, 176, 5, (s + 1) * 176 / ncells, UI_TITLE, UI_PANEL, UI_BORDER);
    if (s % 6 == 5) s_vsync();
  }
  sweep_sort(hit, nhit);

  int sel = 0, top = 0;
  SweepPaint pv;
  memset(&pv, 0, sizeof pv);          /* .valid = false: first pass paints in full */
  for (;;) {
    if (sel < top) top = sel;
    else if (sel >= top + SW_VIS) top = sel - SW_VIS + 1;

    /* `top` unchanged also proves `sel` (both the old and the new one) is still inside
     * the visible window — it was inside it when last drawn, and the clamp just above
     * only ever moves `top` when `sel` would otherwise fall outside it — so the
     * row-pair diff below never needs to bounds-check the indices it computes. */
    bool full = !pv.valid || pv.gen != ui_clear_gen() || top != pv.top;

    if (full) {
      ui_clear();
      ui_text(4, 3, UI_TITLE, "BOX SWEEP");
      char hdr[32];
      siprintf(hdr, "%d of %d flagged", nhit, ncells);
      ui_ptext_right(236, 4, nhit ? UI_WARN : UI_OK, hdr);
      ui_hline(0, 13, UI_SCR_W, UI_BORDER);

      if (!nhit) {
        ui_ptext(8, 30, UI_OK, "Nothing questionable in this box.");
        char all[48];
        if (ncant) siprintf(all, "%d cannot tell. Open one to see why.", ncant);
        else if (nchecked) siprintf(all, "%d checked, all passed the fast checks.", nchecked);
        else       siprintf(all, "No Gen 3 Pokemon in this box.");
        ui_ptext(8, 44, UI_DIM, all);
        if (!gbbox) ui_ptext(8, 58, UI_DIM, "The RNG check runs when you open one.");
      } else {
        for (int i = 0; i < SW_VIS && top + i < nhit; i++)
          sweep_row_paint(block, box, &hit[top + i], 20 + i * 12, top + i == sel, here);
        sweep_bar(nhit, top);
      }

      /* Second footer row at y=152: the 5x7 cell is 8 rows, so anything below this
       * loses its descenders off the bottom of the 160 px screen. */
      ui_hline(0, 140, UI_SCR_W, UI_BORDER);
      if (ncant && nhit) {
        char wf[48];
        siprintf(wf, gbbox ? "Worst first. %d more cannot tell."
                           : "Worst first. %d more cannot tell. RNG not run.", ncant);
        ui_ptext(4, 143, UI_DIM, wf);
      } else if (nhit) {
        ui_ptext(4, 143, UI_DIM, "Worst first. Only flagged cells listed.");
      }
      ui_ptext(4, 152, UI_DIM, nhit ? "U/D   A open that Pokemon   B back" : "B back");
    } else if (sel != pv.sel) {
      /* Cursor move within the same window: repaint just the two affected rows. A
       * held U/D that wraps without moving `sel` at all (a single-entry list) falls
       * through both branches above and costs nothing. */
      sweep_row_paint(block, box, &hit[pv.sel], 20 + (pv.sel - top) * 12, false, here);
      sweep_row_paint(block, box, &hit[sel],    20 + (sel    - top) * 12, true,  here);
      sweep_bar(nhit, top);   /* the row wipes span x=2..237 and the bar lives at 236..238 --
                               * without this the cursor chews the bar away two columns at a
                               * time until the next full repaint puts it back */
    }

    pv.top = top; pv.sel = sel; pv.gen = ui_clear_gen(); pv.valid = true;

    u16 k = s_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B);
    if (k & KEY_B) return -1;
    if (!nhit) continue;
    if (k & KEY_UP)   sel = sel ? sel - 1 : nhit - 1;
    if (k & KEY_DOWN) sel = (sel + 1) % nhit;
    if (k & KEY_A)    return hit[sel].slot;
  }
}

/* ---- "Where is it from?" ---------------------------------------------------- */

/* The options for this cell's source. An unreadable record has none. */
static int pick_list(const PkMon* m, int src, const GbEditMon* e, const Pk2Report* R,
                     uint8_t out[OP_MAX_LIST]) {
  if (src == SRC_GEN3) return origin_pick_list(m, R, out);
  return src == SRC_GB ? origin_pick_list_gb(e, R, out) : 0;
}

static bool pick_check(const PkMon* m, int src, const GbEditMon* e, const Pk2Report* R, uint8_t id,
                       OriginPick* out) {
  return src == SRC_GB ? origin_pick_check_gb(e, R, id, out) : origin_pick_check(m, R, id, out);
}

#define PK_ROW_H 14

/* Returns the index in ids[] the user chose, or -1 for B. ids[n-1] is "I don't know". */
static int pick_screen(const uint8_t* ids, int n) {
  int sel = 0;
  for (;;) {
    ui_clear();
    ui_text(4, 3, UI_TITLE, "WHERE IS IT FROM?");
    ui_hline(0, 13, UI_SCR_W, UI_BORDER);
    ui_ptext(8, 20, UI_DIM, "Pick what you know. Nothing is saved.");
    for (int i = 0; i < n; i++) {
      int y = 40 + i * PK_ROW_H;
      ui_fill_rect(6, y - 2, 228, 12, i == sel ? UI_SEL : UI_BG);
      ui_ptext_fit(12, y, 216, i == sel ? UI_SELTEXT : UI_TEXT, origin_pick_word(ids[i]));
    }
    ui_hline(0, 148, UI_SCR_W, UI_BORDER);
    ui_ptext(4, 151, UI_DIM, "U/D   A pick   B back");
    u16 k = s_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B);
    if (k & KEY_B) return -1;
    if (k & KEY_UP)   sel = sel ? sel - 1 : n - 1;
    if (k & KEY_DOWN) sel = (sel + 1) % n;
    if (k & KEY_A)    return sel;
  }
}

/* ---- the report screen ----------------------------------------------------- */

#define VIS     11
#define BODY_Y  25
#define ROW_H   10

/* What is on screen. This report has no cursor, only a scroll window: `top` is the
 * whole state that this screen's own key handling ever moves, so "did top change"
 * is a complete predicate for "does anything need repainting" — a held LEFT/RIGHT at
 * a list edge clamps `top` right back to where it started, so the early return below
 * makes that cost nothing at all rather than a redundant full repaint.
 *
 * The one exception is keyed to ui_clear_gen() like every other screen in this file:
 * help_screen() and sweep_screen() both open with their own ui_clear() loop, so
 * returning from either naturally invalidates us. The RNG-check path (KEY_A below)
 * does NOT — it paints a "Searching..." panel directly over this screen without
 * calling ui_clear() — so rng_open() invalidates by hand (pv->valid = false), the same
 * move e429f68 used for pdna_summary.c's reroll chip. */
typedef struct { uint32_t gen; int top; bool valid; } LegPaint;

static void render(const PkMon* m, const Pk2Report* R, const OriginPick* pk, bool can_pick,
                   const DispEnt* d, int nd, int top, bool has_box, LegPaint* pv) {
  if (pv->valid && pv->gen == ui_clear_gen() && top == pv->top) return;

  ui_clear();

  /* Banner. The grade word is fixed-width (an aligned label), the name and the
   * subtitle are prose, so they use the proportional face. */
  /* After a pick the banner shows the grade the pick handed back, which is the report's own:
   * a pick never changes the verdict (origin_pick.h). */
  const uint8_t g = pk ? pk->grade : R->grade;
  u16 ink = grade_ink(g);
  ui_panel(0, 0, UI_SCR_W, 22, grade_bg(g), ink);
  ui_text(4, 3, ink, grade_word(g));
  const char* nm = mon_label(m);
  if (ui_ptext_w(nm) > 132) ui_ptext_fit(104, 4, 132, UI_TEXT, nm);
  else                      ui_ptext_right(236, 4, UI_TEXT, nm);
  ui_ptext_fit(4, 12, 232, UI_DIM, grade_sub(R, g));

  for (int i = 0; i < VIS && top + i < nd; i++) {
    const DispEnt* e = &d[top + i];
    int y = BODY_Y + i * ROW_H;
    if (e->kind == D_HDR) {
      ui_text(4, y, UI_DIRCLR, pk2_cat_name(e->a));
      /* A rule from the end of the header to the right edge keeps the eye on the
       * group without spending a whole row on a divider. */
      int x = 4 + (int)strlen(pk2_cat_name(e->a)) * 8 + 4;
      ui_hline(x, y + 4, 232 - x, UI_BORDER);
    } else if (e->kind == D_ROW) {
      const Pk2Row* r = &R->row[e->a];
      ui_fill_rect(6, y + 1, 3, 6, sev_ink(r->sev));   /* severity chip */
      ui_ptext_fit(14, y, 218, r->sev == PK2_INFO ? UI_DIM : UI_TEXT, r->text);
    } else {
      const char* nt = (pk && e->a == N_SAY)      ? pk->say
                     : (pk && e->a == N_PICKLINE) ? pk->line : note_text(e->a);
      ui_ptext_fit(14, y, 218, (pk && e->a == N_SAY) ? UI_TEXT : UI_DIM, nt);
    }
  }
  if (nd > VIS) {
    int trk = VIS * ROW_H, bh = trk * VIS / nd;
    if (bh < 8) bh = 8;
    int by = BODY_Y + (trk - bh) * top / (nd - VIS);
    ui_fill_rect(236, BODY_Y, 3, trk, UI_PANEL);
    ui_fill_rect(236, by, 3, bh, UI_BORDER);
  }

  ui_hline(0, 138, UI_SCR_W, UI_BORDER);
  ui_ptext(4, 141, UI_DIM, "PokeDNA only reads here. Nothing is changed.");
  ui_ptext(4, 151, UI_DIM,
           can_pick ? (has_box ? "U/D  A origin  R sweep  START help  B back"
                               : "U/D  A origin  START help  B back")
                    : (has_box ? "U/D  R sweep  START help  B back"
                               : "U/D  START help  B back"));

  pv->top   = top;
  pv->gen   = ui_clear_gen();        /* read AFTER the ui_clear() above, not before */
  pv->valid = true;
}

int pdna_legality_show_box_n(const PkMon* m, const uint8_t* block, int box, int slot, int ncells) {
  if (!m) return -1;
  if (ncells < 1 || ncells > BOX_SLOTS) ncells = BOX_SLOTS;   /* the sweep list holds at most 30 hits */
  const bool has_box = (block != NULL && box >= 0);

  PkMon cur = *m;              /* copy: the sweep can re-target this screen. `raw`
                                * keeps pointing into the caller's block, which
                                * outlives us in every call path. */
  int cur_slot = has_box ? slot : -1;
  Pk2Report R;                 /* ~1.4 KiB, one at a time — see the file header */
  DispEnt d[DISP_MAX];
  OriginPick pk;               /* the user's pick for THIS Pokemon, never saved */
  bool picked = false;
  uint8_t pids[OP_MAX_LIST];
  int top = 0;
  LegPaint pv;
  memset(&pv, 0, sizeof pv);   /* .valid = false: the first render() paints in full */
  memset(&pk, 0, sizeof pk);

  rmbl_fire(RCUE_ROOM);
  /* With a box the record is the cell the Pokemon came from; without, the one it was decoded from. */
  GbEditMon e;
  int src = cell_native(has_box && cur_slot >= 0 ? box_rec(block, box, cur_slot) : cur.raw, cur_slot, &e);
  check_one(&cur, src, &e, true, &R);
  int nd = build_disp(&R, picked, src == SRC_GB_UNREADABLE, d, DISP_MAX);
  int np = pick_list(&cur, src, &e, &R, pids);

  for (;;) {
    if (top > nd - VIS) top = nd - VIS;
    if (top < 0) top = 0;
    render(&cur, &R, picked ? &pk : NULL, np > 0, d, nd, top, has_box, &pv);

    u16 k = s_wait(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT |
                   KEY_A | KEY_B | KEY_R | KEY_START);
    if (k & KEY_B) break;
    else if (k & KEY_UP)    top--;
    else if (k & KEY_DOWN)  top++;
    else if (k & KEY_LEFT)  top -= VIS;
    else if (k & KEY_RIGHT) top += VIS;
    else if (k & KEY_START) {
      if (src == SRC_GEN3) help_screen(has_box ? ncells : 0);
      else                 help_screen_gb(has_box ? ncells : 0);
    }
    else if (k & KEY_A) {
      if (np <= 0) { snd_deny(); continue; }   /* only a CANNOT TELL screen with every table */
      int c = pick_screen(pids, np);
      if (c >= 0) picked = pick_check(&cur, src, &e, &R, pids[c], &pk);   /* "I don't know" clears */
      nd = build_disp(&R, picked, false, d, DISP_MAX);
      top = 0;
      pv.valid = false;
    }
    else if ((k & KEY_R) && has_box) {
      int pick = sweep_screen(block, box, cur_slot, &R, ncells);   /* R is scratch in there */
      rmbl_fire(RCUE_ROOM);
      if (pick >= 0) {
        /* Decode into a TEMPORARY: pk_decode_mon memsets its output before it can
         * return false, so decoding straight into `cur` would blank the Pokemon on
         * screen if the slot ever came back empty. */
        PkMon nm;
        const uint8_t* cell = box_rec(block, box, pick);
        bool ok = cell_decode(cell, &nm);
        if (!ok && cell_native(cell, pick, &e) == SRC_GB) {   /* a glitch species: a report, no name */
          memset(&nm, 0, sizeof nm);
          ok = true;
        }
        if (ok) {
          cur = nm;
          cur_slot = pick;
        }
      }
      picked = false;                  /* a different Pokemon: the pick is not kept */
      src = cell_native(cur_slot >= 0 ? box_rec(block, box, cur_slot) : cur.raw, cur_slot, &e);
      check_one(&cur, src, &e, true, &R);   /* opened from the sweep: Gen 3 runs RNG like any open */
      nd = build_disp(&R, picked, src == SRC_GB_UNREADABLE, d, DISP_MAX);
      np = pick_list(&cur, src, &e, &R, pids);
      top = 0;
      pv.valid = false;
    }
    else if (k & KEY_R) snd_deny();    /* no box context (party / bank single mon) */
  }
  return cur_slot;
}

int pdna_legality_show_box(const PkMon* m, const uint8_t* block, int box, int slot) {
  return pdna_legality_show_box_n(m, block, box, slot, BOX_SLOTS);
}

void pdna_legality_show(const PkMon* m) { (void)pdna_legality_show_box(m, NULL, -1, -1); }

void pdna_legality_show_cell(const PkMon* m, const uint8_t* cell) {
  if (!m) return;
  PkMon c = *m;       /* pdna_native_cell_decode leaves raw 0; the screen asks raw for the record */
  c.raw = cell;
  pdna_legality_show(&c);
}
