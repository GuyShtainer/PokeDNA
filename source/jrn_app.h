/* SPDX-License-Identifier: GPL-3.0-or-later
 * jrn_app.h -- the app side of the #234 undo journal (slice 2 of docs/briefs/234-UNDO-DESIGN.md).
 *
 * journal.c is the pure engine; img_stage.c is the pure funnel that diffs into it. THIS file owns
 * what touches the machine: the one Jrn instance (EWRAM), the FatFs binding, the image accessor over
 * g_save, the rumble-paused flush, the load anchor and the re-apply chain. pdna_main.c reaches it
 * through the thin app_journal_* wrappers (the guard allows g_save writes only there).
 *
 * WHAT THE UI MAY SAY. Only jrnapp_state() decides. "recorded" is honest only for JA_OK; every other
 * state (off, gap, stopped, foreign, error) must never be worded as recorded (design D1/D3). */
#ifndef JRN_APP_H
#define JRN_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "img_stage.h"

enum {
  JA_OFF = 0,        /* never opened: Everdrive / hack / disabled / no card / no Gen-3 image          */
  JA_OK = 1,         /* recording, every step so far is in the journal (pending or on disk)            */
  JA_GAP = 2,        /* recording, but at least one step could not be recorded                         */
  JA_STOPPED = 3,    /* a flush failed its verify: recording stopped for this session                  */
  JA_FOREIGN = 4,    /* a journal this build does not understand (JRN_E_VERSION): read-only, untouched */
  JA_ERROR = 5       /* the open hit a card error: the journal is not used this session                */
};

/* Bind the recorder to the image and open the journal for this save. Call at load, BEFORE any reconcile
 * stages a step. `sb2` = SaveBlock2 (the identity for the key); `write_ok` = app_can_edit(). Never
 * creates files: the first fill is jrnapp_prepare(). Returns the JA_* state. */
int  jrnapp_open(ImgRec* r, uint8_t* save, int slot, const uint8_t* sb2, bool frlg, bool write_ok, const char* path);
/* 4250 (D1): `path` = the save file's full path; it must outlive the session (the caller's buffer). The history remembers which
 * file it was recorded on (owner.pdo beside the segments): opening a DIFFERENT path never offers it (jrnapp_offer / _cutoff
 * return 0); no owner record (legacy) keeps the old behaviour. The record is written (verified) before the session's first
 * record flush; a PC rename therefore loses the offer until the renamed file is next edited. */
int  jrnapp_state(const ImgRec* r);
/* P470-STRETCH B474: true when the journal was meant to run but a card error turned it off this session (open / first-fill / owner record: JA_ERROR). False for every OFF the user or the card kind chose (JA_OFF), so a notice never fires for a history that was never wanted. */
bool jrnapp_start_failed(const ImgRec* r);

/* ---- slice 4: a Game Boy image on the SAME engine (design D8) ------------------------------------------------ */
/* Bind the recorder to a resident Game Boy image (32,768+ bytes, edited in place) and open its journal. The image is
 * journaled as 8 regions of 4,096 bytes over its first 32,768 bytes (the RTC tail is never edited); undo/redo patch the
 * bytes raw, checksums included (a step's spans carry them). `key` = gb_journal_key(); `cap` = the retention cap in
 * segments (0 = the engine default, 16; clamped to 16). Never creates files (jrnapp_prepare_key does). */
int  jrnapp_open_gb(ImgRec* r, uint8_t* img, uint64_t key, uint8_t cap, bool write_ok, const char* path);
/* #308: jrnapp_open_gb + the old-key duty. `legacy` = gb_journal_key_legacy() (0 = none). See jrn_app.c for the mechanism. */
int  jrnapp_open_gb_compat(ImgRec* r, uint8_t* img, uint64_t key, uint64_t legacy, uint8_t cap, bool write_ok, const char* path);
/* The Game Boy safe-moment work: the ring/tail/spare, plus the redirect when the identity key moved. */
int  jrnapp_prepare_key(ImgRec* r, uint64_t key);
/* Settings > Clear history (see jrn_app.c): delete this save's journal files, reopen empty under `cap`. Files removed or < 0. */
int  jrnapp_clear(ImgRec* r, uint8_t cap);
/* The session the recorder was bound to is over: unbind (writes nothing; the state reads JA_OFF). */
void jrnapp_close(ImgRec* r);

/* Safe moment (load, after a verified exit save): make the ring, the tail segment and the spare exist,
 * write a redirect if the identity changed this session. Returns 0 or a JRN_E_*; a first-fill failure
 * leaves the journal off (state JA_ERROR) so the UI never claims what is not recorded. */
int  jrnapp_prepare(ImgRec* r, const uint8_t* sb2, bool frlg);
/* B490a: the app's prepare. Returns 0 at once while the first fill is still owed (the ring is made by the first recorded step);
 * otherwise exactly jrnapp_prepare / jrnapp_prepare_key. The plain ones fill at once (host tests, and the fill itself). */
int  jrnapp_prepare_live(ImgRec* r, const uint8_t* sb2, bool frlg);
int  jrnapp_prepare_live_key(ImgRec* r, uint64_t key);
/* The engine's cursor and tip (for the load log line only). */
bool jrnapp_stopped(void);   /* #339: the engine latched a failed write/verify; every later step returns JRN_E_STOPPED */
/* P470-NOTICE: true while this open re-rooted (JRN_ANCHOR_NEWROOT) because the image matched NO record of a NON-EMPTY journal
 * of THIS file -- the save was changed outside PokeDNA -- and no step has been recorded since. False for a fresh card (anchor
 * EMPTY), a matching image, a journal recorded on another file (owner), a stopped/off journal. No state: it reads the engine's
 * anchor and tip, so it clears by itself when the first step is recorded. */
bool jrnapp_changed_outside(void);
uint32_t jrnapp_cursor(void);
uint32_t jrnapp_tip(void);
/* True while the FIRST fill of the ring is still owed (the caller shows one status line before it). */
bool jrnapp_first_fill_owed(void);

/* Rest-point flush (screen exit, box-screen leave, before any SAVE): rumble-paused, content-verified by
 * the engine. Returns 0 (or nothing to do) / a JRN_E_*; a stop is folded into the state. */
int  jrnapp_flush(void);
/* B579: a flush; when it (or `need`: a chained step) found no room because the drop is waiting, the drop runs now, then the flush again. */
int  jrnapp_flush_room(bool need);
/* Flush only when the engine asked for it (pending buffer nearly full): the idle-frame poll. */
void jrnapp_idle(void);
/* Emit the events the hooks recorded, from a shallow call site (the funnel and the flush hook never log). */
void jrnapp_log_events(ImgRec* r);

/* ---- the load-time re-apply offer (design D1/D6) ------------------------------------------------ */
/* Steps the journal holds that the loaded image does not: 0 = no offer. *avail = how many of them come
 * BEFORE the first crossed record (re-apply stops there); *stop = that crossed step's name ("" = none). */
uint32_t jrnapp_offer(uint32_t* avail, char stop[25]);
/* 4250: true when this save's history was recorded on ANOTHER file (the offer is withheld); name = that file's base name. */
bool jrnapp_owner_other(char name[25]);
/* Re-apply up to `avail` steps through the cursor rule, patching the image via the accessor. Returns
 * the number applied, or a negative JRN_E_* (nothing half-applied: the engine verifies each step
 * against the image before it touches a byte) -- EXCEPT JRN_E_TORN (z9): a chained step failed part way AND
 * its rollback failed, so the image holds PART of a step; the epoch is crossed and the caller must re-derive
 * its copies and say so (never report it as a count). */
/* Not a journal.h code: a run of steps (re-apply, History jump) stopped inside a move and could not be stepped back. The image holds half a swap or half an item
 * move: the caller re-derives its copies and tells the user not to save. */
#define JRNAPP_E_HALF (-64)
int  jrnapp_reapply(void);
/* #406: the offer never ends on a swap's OLDER half (the step named "Swap") whose newer half is not on the card -- applying drop 1 alone deletes the displaced mon from the
 * image. jrnapp_offer / jrnapp_reapply hold such a trailing run back; this returns how many (0 = none) so the load can say so when NOTHING is left to offer.
 * B570-D: while the card lacks recorded steps the run starts at the lowest Take / "Swap item" with no Give above it, so the edits on top of it are held back too. */
uint32_t jrnapp_cutoff(void);
/* How many steps the last jrnapp_offer held back, offered or not (0 = none, or a read fault). The load dialog names this number. */
uint32_t jrnapp_held(void);
/* #406(b): call after a step closes -- when it completed a swap pair (Swap + Box move / Party add) the pair is flushed to the card at once. */
void jrnapp_pair_flush(void);
/* B490b: the rest-point tasks (Omega only: pass app_can_edit()). Writes the open save's path record (<root>/r/<hex>.pdp, once per session,
 * when its ring exists and the owner is SAME), then runs the bounded orphan-ring sweep (once per boot: at most 4 rings whose save file no
 * longer exists, each verified against its .pdp and .pdo first). Nothing happens when !can_edit. */
void jrnapp_rest_tasks(bool can_edit);

/* The user declined: write the discarded marker (and flush it). */
void jrnapp_decline(void);
/* The exit-B discard put the card's image back: re-anchor and mark the thrown-away steps discarded. */
void jrnapp_after_discard(ImgRec* r);

/* The name of the step at seq (for the offer's "stops at <step>" line): "" when unknown. */
void jrnapp_step_name(uint32_t seq, char out[25]);

/* ---- slice 3: undo / redo / the history screen (design D5/D7) ----------------------------------------- */
/* The card's image now sits at the journal's current cursor (a verified save happened): "recorded" steps past it
 * stay "recorded", everything at or below it reads SAVED. Cheap; call after every verified .sav write. */
void jrnapp_mark_saved(void);
/* ONE undo (dir < 0) or redo (dir > 0) through the engine's cursor rule (verify every span, then patch the image
 * through the accessor, then a cursor marker). name = the step it undid/redid. Returns JRN_OK or the engine's
 * refusal (JRN_E_CROSSED = a floor, JRN_E_DIVERGED = the image no longer matches, JRN_E_NOTHING / JRN_NOOP = nothing
 * to do, JRN_E_ARG = the journal is not usable, JRN_E_STATE = a scope is open). Nothing is patched unless 0. On
 * JRN_E_CROSSED `name` is the FLOOR's step (undo: the step at the cursor; redo: the crossed step redo stops before). The
 * CALLER re-derives its decoded copies and sets image-dirty. */
int  jrnapp_step(int dir, char name[25]);

/* #303/#314b: the chord's press. A swap is two journal steps (two drops: the Swap and the Box move into an empty slot); a CHAINED swap (the displaced mon dropped
 * on another OCCUPIED slot, which displaces the next) is three (Swap, Swap, Box move). When the step at the cursor (undo) or the next step toward the tip (redo) is
 * the last half of such a group, ALL its steps undo/redo together (name "Swap"), all-or-nothing, so one press does not strand the image on a half state. Every link
 * is byte-matched, and the older half of each link must be named "Swap" (drop_held's SWAP tail sets it, #314a), so unrelated steps never group. NOT covered
 * (per-step as before; the load-time offer still restores): a chain of more than three steps (taken in groups of three), a displaced mon put into the PARTY (#314b
 * remainder: the party is in SB1 at a game-specific offset and the step carries only the generic "Save block 1" name), a redo more than 64 steps below the tip,
 * a sparse mon (< 48 comparable bytes), journals recorded before #314a (their older halves read "Box move"). Gen-3 only (a Game Boy swap is refused outright).
 * Same returns/name contract as jrnapp_step, except the refused-rollback case: JRN_OK named "half a swap" (a CONSISTENT half state, not a torn one -- #315 warns).
 * History and jump stay per-step (History labels the halves 1/2 2/2 or 1/3 2/3 3/3). The predicate is in jrn_app.c.
 * B570, items (Gen-3): "Take item" .. "Give item" is one press, with every edit between ("Give item +N"). A span that cannot be undone whole (a chain or floor
 * inside, a lost step, over 64 steps) refuses with JRN_E_CROSSED "Give item" and moves nothing; jrnapp_jump refuses the same way any jump that would END inside
 * a span, and a redo past the 64-hop look-ahead never applies a "Take item" alone.
 * B573, Gen-3: jrnapp_jump also refuses a target named "Swap" (JRN_E_CROSSED "half a swap"), nothing moved. */
int  jrnapp_step_pair(int dir, char name[25]);

/* A History row's kind (#304): a step of the CURRENT branch, the collapsed summary of the other branches that FORK off the step
 * below it, or one of those other branches' first step (shown only when its fork is opened). */
enum { JH_STEP = 0, JH_FORK = 1, JH_SIB = 2 };
typedef struct JaHist {
  uint32_t seq;        /* the step's seq; 0 on a JH_FORK row                                                   */
  uint32_t parent;     /* JH_STEP: its parent seq. JH_FORK / JH_SIB: the FORK POINT (the step the branches leave; 0 = the root) */
  uint8_t  crossed;    /* a floor: undo/redo cannot pass it                                   */
  uint8_t  at_cursor;  /* the image sits exactly here                                         */
  uint8_t  ahead;      /* newer than the cursor: undone, redoable                             */
  uint8_t  saved;      /* at or below the step the CARD holds (else only "recorded"); a JH_SIB: it IS that step */
  uint8_t  kind;       /* JH_STEP / JH_FORK / JH_SIB                                          */
  uint8_t  open;       /* JH_FORK: its sibling rows are materialised below it. JH_STEP of an opened branch (and the "not shown" row, seq 0):
                        * the cursor CANNOT rest here */
  uint16_t nsib;       /* JH_FORK: how many OTHER steps leave the same fork point (all of them, shown or not). JH_STEP of an opened branch:
                        * the other children of this step (> 0: the line splits here) */
  char     name[25];            /* a swap's halves read "Box move 1/2" / "Box move 2/2" (#303) */
  uint8_t  disc;       /* #397: JH_FORK / JH_SIB of the EMPTY branch: the steps were thrown away at "Save changes?" -> NO (labelled "discarded") */
} JaHist;
_Static_assert(sizeof(JaHist) == 44, "the History screen's row buffer is sized for 44-byte rows");
/* The current branch newest-first (tip down the parent chain), up to `max` rows. *more = 1 when older steps exist
 * past the window; *floor_hit = 1 when the chain ended at a compacted (retired) parent. Returns the row count
 * (0 = nothing recorded / the journal is not usable). Every row is a JH_STEP. Other branches are NOT enumerated here
 * (jrnapp_history_tree below adds them). */
int  jrnapp_history(JaHist* rows, int max, int* more, int* floor_hit);
/* THE TREE (#304, display only): the same current branch, plus -- right BELOW the on-branch step whose PARENT is a fork point -- ONE JH_FORK
 * summary row saying how many OTHER steps leave that fork point (the steps an undo-then-new-step orphaned), and, for every fork point listed in
 * open_forks[0..nopen) (parent seqs; 0 = the root), up to JA_SIB_SHOW JH_SIB rows under its summary (name, FLOOR mark, SAVED when it is the step the card holds).
 * Only the branch's own steps are ever jump targets; the sibling rows are display (no apply semantics). `max` is the TOTAL row budget: summary and sibling rows
 * take slots, so the oldest branch rows give way to them (*more = 1 then) -- a fork's rows are never split from the branch row they hang under, and the
 * newest branch row always fits. COST: ONE linear pass over the journal from the oldest visible row's parent to the tail (jrn_kid_counts: every fork on screen
 * answered together; no per-row scan), plus ONE short pass per opened fork (jrn_kid_list pages of 16). max is clamped to 48 for the walk. The row count returned. */
#define JA_SIB_SHOW 8
#define JA_OPEN_MAX 4
int  jrnapp_history_tree(JaHist* rows, int max, int* more, int* floor_hit, const uint32_t* open_forks, int nopen);
/* B578: the PAGED lists. The borrow holds `max` rows, then two arrays of page starts (the main list's, then the opened branch's):
 * starts = (uint32_t*)(rows + max). */
#define JA_HIST_PAGES 512u
#define JA_HIST_BORROW(max) (sizeof(JaHist) * (max) + 2u * JA_HIST_PAGES * sizeof(uint32_t))
#define JA_VIEW_MIN_ROWS 20                          /* one step between two opened forks: jrnapp_view_rows returns 0 below this */
#define JA_HIST_CUT_TEXT "-- older steps are not shown --"
/* One list on the screen; lives on the screen's stack. The caller sets starts and cap (JA_HIST_PAGES), zeroes the rest, and moves `page`
 * (0, or one past a page that said *more; anything below npages). Opened branch: jrnapp_branch_open fills end / stop / w. */
typedef struct JaView {
  uint32_t* starts;              /* cap page starts, written as the pages are built */
  uint16_t  cap, page, npages;
  uint16_t  first[JA_OPEN_MAX];  /* main list: open[i]'s sibling list starts here (0, JA_SIB_SHOW, 2 * JA_SIB_SHOW...) */
  uint32_t  end, stop;           /* opened branch: its newest step and the fork point. end == 0: the current branch */
  uint32_t  open[JA_OPEN_MAX];   /* main list: the opened forks (parent seqs) */
  uint8_t   nopen;
  uint8_t   disc;                /* opened branch: its rows read "discarded" */
  uint32_t  w;                   /* opened branch: the newest step the cursor may rest on; 0 = none */
} JaView;
/* One page of either list into rows[0..max). The row count; *more = an older page exists (start of page+1 is then stored);
 * *floor_hit = the chain ended at a retired parent on this page. A swap pair is never split. At the last page-start slot the
 * page ends with one row JH_STEP, seq 0, open = 1 ("older steps are not shown"). The main list's first page carries a fork row
 * at index 0 (parent = the tip) when steps leave the tip itself. */
int  jrnapp_view_rows(JaView* v, JaHist* rows, int max, int* more, int* floor_hit);
/* Undo/redo along that branch until the cursor sits on `target` (a row's seq; 0 = before the first step),
 * stopping at a floor. *moved = steps applied; `stop` = the crossed step's name when a floor stopped it. Returns 0
 * on arrival or the JRN_E_* that stopped the chain (JRN_E_TORN: the last step counted in *moved is PARTIAL). */
int  jrnapp_jump(uint32_t target, char stop[25], int* moved);
/* B578: the jump onto an undone branch. C = the cursor, x = the chosen row, w = the newest whole step of that branch, q = the newest step
 * both lines share. The caller runs: check, jrnapp_jump(q) (stop when it does not arrive), jrnapp_branch_aim(w), jrnapp_jump(x).
 * open: `k` = the branch's first step (0 = a lone fork: the one child of `parent` that is not `skip`). Fills v->end / stop / w / page /
 * npages for jrnapp_view_rows (the caller keeps starts, cap, disc); *steps = the branch's length. v->w == 0: no whole step. 0 or JRN_E_*. */
int  jrnapp_branch_open(JaView* v, uint32_t parent, uint32_t skip, uint32_t k, uint32_t* steps);
/* Flushes, then only reads. *q, *down (steps to undo), *up (steps to redo). 0 = go; JRNAPP_ASK_DROP = go, after asking: q is in the part
 * of a full history that is dropped next. JRN_E_CROSSED (stop = a floor's name, "half a swap" or "Give item"), JRN_E_DIVERGED,
 * JRN_E_FLOOR (q is no longer kept), JRN_E_IO, JRN_E_LOOP (a leg over 4,096 steps), JRN_E_ARG (w == 0, x not on w's line). */
#define JRNAPP_ASK_DROP 1
int  jrnapp_branch_check(uint32_t x, uint32_t w, uint32_t* q, int* down, int* up, char stop[25]);
/* Re-aim the redo tip at `w` with the cursor on q. RAM only. 0 or JRN_E_*; nothing changes on an error. */
int  jrnapp_branch_aim(uint32_t w);

#endif /* JRN_APP_H */
