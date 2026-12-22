#ifndef PDNA_GEN12_H
#define PDNA_GEN12_H

#include <stdint.h>
#include <stdbool.h>

#include "gen1_save.h"
#include "gen2_save.h"
#include "gen12_convert.h"
#include "gb_session.h"      /* B524-H2: GbSession (gb12_rom_want) */
#include "gb_romtitle.h"     /* B524-H2: GbRomTitleWant */
#include "dc_learn.h"        /* DcLearn (BACKLOG #373) */
#include "pdna_box.h"        /* BoxSource */
#include "bank_down_convert.h"  /* BankDownResult -- BACKLOG #150 S150-8 */

/*
 * pdna_gen12 — mount a Game Boy (R/B/Y, G/S, Crystal) battery save as a READ-ONLY
 * BoxSource, so the existing Gen-3 box screen can show its Pokemon and the existing
 * clipboard can carry one forward.
 *
 * THERE WAS NEVER AN OFFICIAL GEN 1/2 -> GEN 3 TRANSFER (gen12_convert.h says why).
 * Everything this screen shows is a CONVERSION PokeDNA invents; the mons in the grid
 * are converted copies, not native Gen-3 Pokemon, and the UI says so out loud.
 *
 * READ-ONLY IS STRUCTURAL, NOT A POLICY FLAG:
 *   - can_edit() is a constant false, so pdna_box refuses move mode, item mode,
 *     multi-select, rename, wallpaper and every empty-slot action;
 *   - commit() is a no-op that returns FALSE, which is load-bearing: pdna_box's
 *     cross-scope drop path (drop_held / drop_chunk_pc_to_bank) writes the record
 *     into the destination, calls commit(), and REVERTS the destination when commit
 *     fails. A commit() that lied and returned true would make the box screen
 *     believe a mon had been written into a GB save that we never write to;
 *   - nothing in this file opens a file for writing. Ever.
 *
 * WHY is_bank = true. `is_bank` in pdna_box means "this source is not the loaded
 * save's PC", and setting it removes exactly the paths that would be dangerous here:
 * the PARTY tab (which could otherwise carry a live party Pokemon into a buffer that
 * is never persisted — clear_origin() would then remove it from the party for real),
 * the START/nav hand-off, and the "up past the PC top" transition. The one piece of
 * genuine bank bookkeeping it also switches on — hiding slots queued for a Bank->PC
 * deferred delete — is suppressed for read-only sources in pdna_main.c
 * (app_bank_hide_pending / app_bank_slot_pending consult app_src_readonly()), because
 * a GB box has nothing to do with the bank's queue and a GB Pokemon must never be
 * hidden by it.
 *
 * MEMORY. The hardware build has ~1.5 KB of free EWRAM, and this needs ~4.7 KB
 * (2404 B of box records + a 1152 B list staging buffer + the mount state + one FatFs
 * FIL). So it borrows the arena (app_arena_acquire, pdna_app.h) exactly like the map
 * screen: no new statics, and the arena's own rule — refuse when the PC is dirty —
 * is surfaced to the user ("save your moved Pokemon first"). While the arena is held,
 * g_pc is not the PC any more, which is why the read-only mon menu offers COPY (the
 * 80-byte clipboard) and NOT "TO GAME" (which writes into g_pc).
 *
 * PURE-C CORE + THIN GBA GLUE, IN ONE FILE. Everything above pdna_gen12_show() is
 * pure C (<stdint.h>/<string.h> + a caller-supplied seek/read callback) so
 * tests/host_gen12_test.c can build the REAL BoxSource over a synthetic image and
 * assert the determinism the clipboard depends on. The FatFs/tonc half is compiled
 * out with -DPDNA_GEN12_HOST. The read callback is the only difference between the
 * two builds: on the GBA it is f_lseek+f_read, in the test it is a memcpy.
 *
 * Design: docs/research-gen12.md section 6. Scope decision (one-way, view-first):
 * docs/OVERNIGHT-DECISIONS.md.
 */

/* ---- geometry ------------------------------------------------------------- */

#define GB12_SLOTS        30                       /* the Gen-3 grid is 6x5      */
#define GB12_RECS_BYTES   (0x0004 + GB12_SLOTS * 80)   /* pc-mini layout: 2404   */
/* Big enough for the largest list blob either generation has: Gen-1 box 0x462
 * (1122) and Gen-2 box 1102. Rounded up to a multiple of 4. */
#define GB12_STAGE_BYTES  1152
#define GB12_REPORT_MAX   16                       /* remembered problem slots   */
/* A wallpaper no in-save box uses by default, so "this is not your Gen-3 PC" is
 * readable at a glance from across the room. */
#define GB12_WALLPAPER    13

typedef enum {
  GB12_SAVE_NONE = 0,
  GB12_SAVE_RBY,          /* western Red/Blue/Yellow      */
  GB12_SAVE_GS,           /* western Gold/Silver          */
  GB12_SAVE_CRYSTAL       /* western Crystal              */
} Gb12SaveKind;

/* Seek+read callback. Identical signature to Gen1ReadFn / G2ReadFn on purpose — one
 * shim serves both parsers and this module. Must fill exactly `len` bytes from file
 * offset `off` or return false. */
typedef bool (*Gb12ReadFn)(void* ctx, uint32_t off, void* buf, uint32_t len);

/* Context for the resident-image read callback: a GB save the caller has ALREADY read
 * into RAM. The file browser's fork uses this (the bytes are in g_save by the time the
 * Gen-3 parse refuses them), and so will the write path — the engines edit a resident
 * image and one sf_write_verified() persists it. `img` must outlive the mount. */
typedef struct { const uint8_t* img; uint32_t len; } Gb12Image;

/* One slot that will NOT convert, remembered so the user can be shown where their
 * Pokemon went instead of being left to conclude the tool lost it. */
typedef struct {
  uint8_t  box;           /* box index (party == Gb12Mount.party_box)            */
  uint8_t  slot;
  uint8_t  reason;        /* a Gb12Result                                        */
  uint16_t species;       /* national dex, 0 when the record has no real species */
} Gb12Report;

/* The whole mount. Deliberately a plain struct the CALLER places (the GBA build puts
 * it in the borrowed arena, the host test on its stack) — this module allocates
 * nothing, exactly like gen1_save/gen2_save. */
typedef struct {
  Gb12SaveKind kind;
  Gb12ReadFn   rd;
  void*        ctx;
  uint32_t     len;           /* file length, RTC tail included                  */
  Gb12Target   tgt;           /* origin game stamped on every converted record   */

  Gen1Save  g1;               /* kind == RBY                                     */
  G2Save    g2;               /* kind == GS / CRYSTAL                            */
  G2Offsets g2o;
  uint16_t  tid;              /* public trainer id, both generations              */
  int       g2_gender;        /* -1 unknown (G/S stores none)                    */
  char      player[G2_NAME_BYTES];
  uint8_t   g2names[G2_NUM_BOXES * 9];   /* raw box-name block, decoded on demand */

  int nboxes;                 /* real storage boxes: 12 (Gen 1) / 14 (Gen 2)     */
  int party_box;              /* == nboxes; the party is exposed as one more box */
  int current_box;            /* the box whose LIVE copy is in main data         */
  /* BACKLOG #56: which box pdna_box() (the box grid) last reported as ON SCREEN
   * (BoxSource.note_box, fired from SWITCH_BOX), NOT the save's own "live copy"
   * bookmark above -- current_box is set once at mount from the save's own bytes
   * and read elsewhere (gb_sidecar_here_count, the ambiguous-G2 tie-break) with
   * that exact meaning; overloading it with "where the UI last was" would make both
   * readers wrong. -1 = no box switch has happened yet this mount, so
   * pdna_gen12_source() falls back to current_box exactly as it always did. */
  int ui_box;

  uint8_t* recs;              /* caller's GB12_RECS_BYTES pc-mini buffer         */
  uint8_t* stage;             /* caller's GB12_STAGE_BYTES list staging buffer   */

  int      loaded;            /* which box `recs` holds, -1 = none               */
  /* BACKLOG #45: which box `stage` holds, -1 = none/unknown. A DIFFERENT buffer
   * from `recs`/`loaded` above, and NOT kept in lockstep with it by construction --
   * gb_census() (mount time, and again after a mid-session edit write-back) calls
   * gb_list_read() once per box in a loop purely to COUNT, leaving `stage` holding
   * whichever box it last scanned without ever touching `loaded`. gb_list_read()
   * itself is the only writer of `stage` and the only place that may claim this
   * field true, so callers with no open edit session (gb_view_hook/gb_copy_native_hook's
   * g_ed-NULL branches) can compare against it instead of trusting `loaded` (a
   * different buffer's bookmark) to also describe this one. */
  int8_t   staged;
  uint8_t  capacity;          /* slots the loaded box can hold (20 / 6)          */
  uint8_t  reason[GB12_SLOTS];/* per slot of the loaded box: a Gb12Result        */
  uint8_t  status[GB12_SLOTS];/* B525: per slot, the stored ailment byte (Gen 1 any slot, Gen 2 party only; 0 otherwise) */
  uint8_t  item[GB12_SLOTS];  /* P460 4320: per slot, the Gen-2 held-item id (0 = none / Gen 1) -- the
                               * converted 80-byte record cannot carry it, the box side panel names it */

  /* Whole-save census, taken once at mount (cheap: gen12_can_convert only, no PID
   * search) so the info screen can be honest before the user goes looking. */
  int nstored;                /* Pokemon the GB save says it holds               */
  int nready;                 /* ...that will convert                            */
  int nblocked;               /* ...that are shown but cannot be copied          */
  int nunreadable;            /* ...that have no Gen-3 form at all (glitch mons) */
  int nreport;
  Gb12Report report[GB12_REPORT_MAX];
} Gb12Mount;

/* ---- pure-C core ---------------------------------------------------------- */

/* Could a file of this size be a GB battery save? 32 KiB, plus the 44/48-byte MBC3
 * RTC footer emulators append (bgb.bircd.org/rtcsave.html). Deliberately a SIZE
 * test only — the file browser calls this before anything is parsed. */
/* BACKLOG #372a: why a MOVE-mode grab of (box, slot) on the GB grid was refused (a short PDNA_GB_LIFT_WHY_*
 * bucket, fits the grid toast), or NULL when nothing refuses it / not a GBA build. */
const char* gb_lift_why_note(int box, int slot);

bool pdna_gen12_size_is_gb(uint32_t size);

/* Identify + open. Tries Gen 2 FIRST (a 16-bit checksum over ~3 KB is a far stronger
 * claim than Gen 1's single 8-bit sum, so a Gen-1 save has ~1/65536 odds of being
 * mistaken for Gen 2 where a Gen-2 save would have ~1/256 odds the other way), then
 * Gen 1. `recs` and `stage` are the caller's buffers; the mount keeps the pointers.
 * On failure returns false and, if `why` is non-NULL, points it at a fixed string
 * explaining the refusal — never a generic "bad file". */
bool pdna_gen12_mount(Gb12Mount* m, Gb12ReadFn rd, void* ctx, uint32_t len,
                      uint8_t* recs, uint8_t* stage, uint8_t met_game,
                      const char** why);

const char* pdna_gen12_kind_name(Gb12SaveKind k);

/* Which GB save is CURRENTLY mounted, for the sprite-era resolver's app_save_kind()
 * (pdna_main.c, E4) -- GB12_SAVE_NONE outside a GB session. Backed by the same
 * module-static pdna_gen12_source() already sets/clears (g_m), which is valid for
 * exactly the span a GB box screen is on screen: set the moment the session's
 * BoxSource is built, cleared by gb_session_core() right after pdna_box() returns
 * and before the arena that held it is released -- so this is always either NULL
 * (no GB session open) or a live, in-scope pointer, never dangling. */
Gb12SaveKind pdna_gen12_active_kind(void);

/* Total boxes the source exposes: storage boxes + the party pseudo-box. */
int  pdna_gen12_nboxes(const Gb12Mount* m);

/* Banner name for `box` ("GB BOX 3", "GB PARTY", or Gen 2's own box name prefixed
 * with "GB "). Always NUL-terminated, never splits a UTF-8 sequence. */
void pdna_gen12_box_name(const Gb12Mount* m, int box, char out[12]);

/* Page box `box` into m->recs and return the RECORDS pointer (m->recs + 4).
 * DETERMINISTIC: the same box always produces the same 2400 bytes, because every
 * derived value (PID included) is a pure function of the GB record plus its slot
 * (gen12_convert.h). The clipboard and the bank match mons by the first 8 bytes of
 * a record, so a non-deterministic page-in would silently break identity matching —
 * which is what the host test pins. Returns NULL only if `box` is out of range. */
uint8_t* pdna_gen12_page(Gb12Mount* m, int box);

/* Why slot `slot` of the currently paged box cannot be copied (GB12_OK = it can). */
uint8_t pdna_gen12_slot_reason(const Gb12Mount* m, int slot);

/* One short sentence for the mon menu / the report list. `r` is a Gb12Result. */
const char* pdna_gen12_block_reason(uint8_t r);
/* B562: `rec80` (inside the mounted page buffer) holds a record that cannot be drawn. False for any other address. */
bool pdna_gen12_cell_glitch(const uint8_t* rec80);

/* The COPY veto app_mon_menu registers through app_src_readonly_set(): NULL when the
 * record at `rec80` may be copied, else the reason it may not. `rec80` must be a
 * pointer INTO the paged box buffer (which is what pdna_box hands the menu), because
 * the slot is identified by ADDRESS — two GB Pokemon can share every visible field,
 * so matching on contents would be a guess. Anything outside the buffer is not ours
 * and is never vetoed. */
const char* pdna_gen12_why_locked(const uint8_t* rec80);

/* P460 4320: the Gen-2 held-item id of the mounted GB session's paged slot at `rec80` (address-identified, like
 * pdna_gen12_why_locked), else 0 -- nothing mounted, not our buffer, an empty/undecodable slot, or a Gen-1 save. */
uint8_t pdna_gen12_item_of(const uint8_t* rec80);
/* B525: the stored ailment byte (Gen-1/2 layout) of the slot `rec80` points at, 0 for a Gen-2 box slot or a foreign pointer. */
uint8_t pdna_gen12_status_of(const uint8_t* rec80);

/* The line the user must see, in as many places as it fits. */
const char* pdna_gen12_honest_line(void);

/* true while a resident, writable Game Boy edit session is open; false for
 * streamed/view-only sessions (review fix F2). */
bool pdna_gen12_resident(void);

/* Fill a BoxSource over `m` and make it this module's active mount. The hooks act on
 * module-singleton state (the BoxSource contract takes no `self`), so exactly one GB
 * save is mounted at a time. Pass NULL to unmount. */
BoxSource pdna_gen12_source(Gb12Mount* m);

/* F3 (xfer-items fix pass): the item/Secret-ID loss row's TEXT builder (not to be
 * confused with g3gb_loss_needs_item_row's show/hide predicate, gen3_to_gb.h) --
 * exposed (not static) so tests/host_gen12_test.c can assert "Secret ID" really
 * appears in the rendered row whenever loss->secret_id && item_outcome != NONE, not
 * just that the row fits (host_textfit_test.c's own, separate, width-only check).
 * `cap` must be >= 48; a smaller cap writes an empty string rather than truncate. */
void loss_item_text(const Gen3ToGbLoss* loss, char* out, int cap);
/* P8 A3 F2: true for the cross-save persist tags whose refusals must roll the image back (see pdna_gen12.c). */
bool gb_unknown_rolls_back(const char* tag);

/* ---- GBA glue (FatFs + tonc) ---------------------------------------------- */
#ifndef PDNA_GEN12_HOST
/* Open the GB save at `path`, show its info page, then browse its boxes through the
 * shared box screen until the user backs out. `met_game` is the Gen-3 origin id to
 * stamp on converted records (1 Sapphire .. 5 LeafGreen; 0 -> Emerald) — pass the
 * LOADED save's game so a copied mon claims the cartridge it is going into.
 * Borrows the EWRAM arena for the duration. Safe on every cart: it only ever reads
 * the Game Boy save (a COPY lift only ever writes the Bank, never this save).
 * BACKLOG #150 S150-12: returns 1 when the user accepted the "WAITING FOR THE PC"
 * exit offer (the caller should open the Bank, cursor on the box the last copy
 * landed in); 0 otherwise (nothing was queued, no live Gen-3 PC, or the offer was
 * declined). */
int pdna_gen12_show(const char* path, uint8_t met_game);

/* What pdna_gen12_show_image() did. The file browser needs to tell these apart: it
 * forks on SIZE ALONE (nothing else in the PokeDNA world is 32 KiB), and a size test
 * cannot prove a file is a GB save — so NOT_GB means "fall through and report it the
 * way you were going to", not "the user has seen an error". */
#define GB12_ENTER_NOT_GB   0    /* did not mount; the caller still owes the user a message */
#define GB12_ENTER_OK       1    /* mounted, browsed, backed out                            */
#define GB12_ENTER_BUSY     2    /* arena held / PC dirty; the user HAS been told            */

/* The same session over bytes already in RAM — no FatFs handle is opened and no file is
 * read a second time. `img` must remain valid for the whole call and is EDITED IN PLACE
 * when `pristine` is non-NULL: that buffer (>= len bytes, caller-owned, GB12_PRISTINE_OFF
 * into the same 128 KiB save buffer is the intended home) receives a byte-exact copy at
 * entry and is the rollback after a failed card write -- EXCEPT under PDNA_DELTA, where
 * there is no card to roll back to: gb_persist()'s emulator branch re-baselines
 * `pristine` to the post-edit `img` instead, so a refused persist KEEPS the edit for the
 * rest of this session rather than discarding it (see gb_persist(), pdna_gen12.c).
 * NULL = read-only session, no EDIT row. `len` is the FILE length (RTC tail included),
 * and `path` is where an edit is persisted (sf_backup_rolling + sf_write_verified,
 * Omega-only). Design: docs/GEN12-EDIT-DESIGN.md sections 3.2-3.3. */
#define GB12_PRISTINE_OFF 0x10000u   /* a GB image (<= 32816 B) never reaches this */
int pdna_gen12_show_image(const char* path, uint8_t* img, uint32_t len,
                          uint8_t* pristine, uint8_t met_game);

/* ---- shared S2 persist/rollback (BACKLOG #49 P1b) --------------------------
 * The exact primitives gb_edit_commit()'s own steps 4/5 already use (this file):
 * gb_rollback() restores g_ed->img from g_ed->pristine and re-latches the session
 * (loaded/staged left invalid so the box grid re-pages); gb_persist() runs the
 * verified-write pipeline (sf_backup_rolling, then sf_write_verified's four steps)
 * and calls gb_rollback() itself on any failure with the honest message the user
 * needs -- EXCEPT the emulator build (PDNA_DELTA), whose branch has no card to write
 * to and instead KEEPS the edit in-session (re-baselines pristine; BACKLOG #62 D2). Both act on the module's own g_ed -- exported so pdna_gbtrainer.c's START
 * handler can call them directly on the SAME session it was handed
 * (gb_nav_from_start passes exactly &g_ed->s, whose enclosing Gb12Edit is g_ed). */
void gb_rollback(void);

/* BACKLOG #367: Gen-1 base-stat row for a mon (ROM beside the .sav); false = none available. */
typedef enum { GB12_BASE_OK = 0, GB12_BASE_NO_ROM, GB12_BASE_BAD } Gb12BaseSt;
Gb12BaseSt gb12_gen1_base_for(const GbEditMon* mon, GbGen1Base* out);
/* BACKLOG #373: Day-Care take-out preview for a Gen-1/2 mon -- the level-up moves of
 * lv_prev < lvl <= lv_new from the user's own ROM, FIFO-seeded with cur4 (the mon's four
 * moves). -1 = no ROM / table unreadable (outputs undefined). */
int gb_daycare_learn(uint8_t gen, uint16_t dex, uint8_t lv_prev, uint8_t lv_new,
                     const uint8_t cur4[4], uint8_t out4[4], DcLearn ev[DC_LEARN_MAX],
                     int* n_ev, bool* overflow);
/* "Put <rom> here" dialog (GB_GEN1 = .gb, GB_GEN2 = .gbc); shared with the Day-Care refusal. */
void gb_gen12_norom_msg(uint8_t gen);
bool gb_persist(const char* what_for_log);

/* ---- #234 slice 4: hold-until-exit for a resident Game Boy session (design D8) --------------------------------------
 * gb_persist() above is the IMMEDIATE, crossed path (transfers, bank hand-offs: SAVE NOW walls) and is byte-for-byte the
 * verified-write pipeline it always was; on success it now also records the step (crossed) and re-baselines.
 * gb_hold_commit() is the QUIET path every plain edit takes: with the journal recording (gb_hold_live) it records ONE step,
 * re-baselines `pristine` to the staged image and writes NOTHING -- the exit confirm (gb_flush_on_exit) writes once.
 * With the journal off it is exactly gb_persist(): the caller keeps today's confirm + immediate write. */
bool gb_hold_live(void);
bool gb_hold_commit(const char* what_for_log);
/* The image was patched behind the session's back (undo/redo/re-apply): re-baseline `pristine` to it, re-latch the session
 * over the bytes and re-page the grid (pdna_main.c's app_journal_rederive calls this). */
void gb_relatch(void);
/* B at the exit confirm, and the load-time TORN offer (D10 ruling 9.1): re-read the card image over the staged one,
 * re-latch, mark the steps discarded. A failed re-read leaves the image in RAM, never written. */
void gb_discard_staged(void);
/* The journal key of the resident session (gb_jkey.h), 0 without one -- pdna_main.c's rest point needs it for the redirect. */
uint64_t pdna_gen12_journal_key(void);
/* The History screen over a resident GB session (borrows its rows from the arena tail); a plain notice without one. */
void pdna_gen12_history(void);
/* B540: the UNDO MODE over a resident GB session (noinline; the grid returns 7 to open it). */
void pdna_gen12_undo_mode(void);

/* ---- U2b item 0: the arena TAIL, for a GB screen shell riding the resident-image
 * mount ----------------------------------------------------------------------
 * pdna_gen12_show_image()'s own arena layout (pdna_gen12.c) puts Gb12Edit LAST:
 * Mount, Gb12Image, recs, stage, then Gb12Edit (`ed`, latched into the module's
 * `g_ed` when an edit session opened -- see pdna_gen12_show_image()'s own carve-out,
 * ~pdna_gen12.c:2671-2711). Nothing else lives past Gb12Edit in that arena block --
 * that is the invariant this function trusts: the bytes from
 * `(uint8_t*)g_ed + sizeof(Gb12Edit)` (4-aligned) to the end of the borrowed
 * APP_ARENA_BYTES block are unclaimed by anything pdna_gen12.c itself uses for the
 * rest of the session.
 *
 * Returns that tail pointer when (a) g_ed is set (a resident-image mount WITH a
 * live edit session; a read-only resident mount, where gbs_open refused, leaves
 * g_ed NULL and correctly gets NULL here -- the caller shows its plain page) (--
 * pdna_gbtrainer() is only reachable that way, never the read-only nav-menu FIL
 * mount, whose arena layout has no Gb12Edit at all) and (b) `need` fits inside the
 * measured slack (GB12_ARENA_NEED_IMG is ~11,952 of APP_ARENA_BYTES' 35,712 --
 * ~23.7 KB tail, pdna_gen12.c's own comment above GB12_ARENA_NEED_IMG has the exact
 * figure). Returns NULL otherwise -- g_ed NULL (no resident session), or a `need`
 * that would run the tail past the arena's own end. Never allocates, never asserts:
 * a NULL here is an ordinary "not available right now", same posture as
 * app_arena_acquire() itself.
 *
 * U2b review item 0b: the tail is lent ONE SLICE AT A TIME (a file-local
 * `g_tail_lent` flag, cleared beside every `g_ed = 0` in pdna_gen12.c) -- a
 * second call before the first slice is released also returns NULL, so two
 * callers in the same visit can never unknowingly overlap the same bytes. A
 * screen that needs more than one region (U2c: the shell's own tile cache AND
 * the Gen-1 player-pic decode) takes ONE slice sized for everything it needs
 * and carves its own sub-regions out of it -- it does not call this twice. */
/* BACKLOG #208 fixes review D3: the 23,684 B figure (23,712 before B525's status cache grew Gb12Mount by 28; 23,744 before the P460 4320 item cache grew it by 32) every caller's own comment
 * cites (this header's own comment above, pdna_gbdex.c's DEXCACHE_SLOTS comment)
 * is APP_ARENA_BYTES - GB12_ARENA_NEED_IMG, pinned here as a build-checked
 * constant instead of a number every caller must independently keep in sync by
 * hand -- pdna_gen12.c has the _Static_assert that proves this macro is still
 * the true slack (beside GB12_ARENA_NEED_IMG's own assert), and pdna_gbdex.c
 * has the one that proves its own DEXCACHE_NEED still fits under it. */
#define GB12_ARENA_TAIL_SLACK 23684u
uint8_t* gb12_arena_tail(uint32_t need);

/* B524-H2: which Game Boy ROM title a FUSED ROM must carry to serve this open session (gb_romtitle.h): Gen 1 reads the
 * save's 128-byte Yellow window (Yellow when the detector says so, Red/Blue otherwise), Gen 2 asks gb_session_is_crystal.
 * false = cannot tell (not a Gen-1/2 session, or the window will not read): the caller treats that as a fused MISS and
 * falls through to the SD file. */
bool gb12_rom_want(GbSession* s, GbRomTitleWant* out);

/* B542b: the Gen-1 map's per-save game answer (kept in the transfer's /PokeDNA/xfer/<16hex>.og). get: 1/2/3 = the game, 0 =
 * "I don't know", -1 = never asked. set: cache always, the file only when app_can_edit(). pick: the four-row picker
 * (RED/BLUE/YELLOW/I DON'T KNOW), starting on `cur` or the file name's game; 0..3, or -1 on B. */
int  gb12_game_get(void);
bool gb12_game_set(uint8_t v);
int  gb12_pick_gen1_game(int cur);

/* Give the slice back (U2b review item 0b). Safe to call even when nothing was
 * ever lent this visit -- a plain no-op, same posture as app_arena_release()
 * on an arena that was never acquired. Call this on EVERY exit path out of a
 * screen that took a tail slice, success or refusal alike. */
void gb12_arena_tail_release(void);

/* BACKLOG #150 S150-14 (was S150-2 step 5, read-only-only): open the REAL Gen-1/2
 * summary over a native Bank cell's own 80 bytes (source/bank_cell.h's "GBC1" tag),
 * with a gated EDIT mode -- NOT a refactor of gb_view_hook (this file's .c), still a
 * deliberate parallel entry point (see the .c's own comment for the SCOPE DEVIATION
 * reasoning). `allow_edit` requests edit mode; the function itself ANDs it with
 * `out80 != NULL` and `app_can_edit()` before actually entering edit mode (decision
 * 10 -- the gate lives here, not on `gb_locate()`, because no GB save is mounted for
 * a Bank cell). Returns true iff `out80` now holds a NEW native cell (re-packed via
 * `bc_pack`, same `bank_serial`/`origin_game`/`rtc_epoch`, recomputed `ident32`) the
 * caller must commit; false means nothing to write -- not a native cell, the user
 * left without confirming, editing was not allowed, or `bc_pack` refused. Pass
 * `allow_edit=false, out80=NULL` for a read-only view (there is then no prev/next
 * mon to scroll to from a single cell, and the return value is not meaningful). */
bool gb_native_summary_open(const uint8_t rec80[80], bool allow_edit, uint8_t out80[80]);

/* BACKLOG #150 S150-15 decision 7: gb_native_summary_open's READ-ONLY twin, over a
 * ledger entry's `original80` (a converted mon's Game Boy home, not a live Bank
 * cell) instead of `rec80` -- shares gb_native_summary_open's own re-open loop
 * (native_summary_run, pdna_gen12.c, static) so the write gate and every card
 * behaviour are IDENTICAL to the native VIEW; the only difference visible to the
 * user is `note` (decision 8's composed origin-game + transfer-date string) in
 * place of the hard-coded "Gen 1/2 record" pair. can_edit is a literal `false` and
 * out80 is NULL -- structurally read-only, not policy-gated. */
bool gb_original_summary_open(const uint8_t original80[80], const char* note);

/* BACKLOG #150 S150-8 / D-Q1: the two DOWN-conversion arms' GBA-facing bodies --
 * real card I/O (the ledger write, decision 8's xfer_down_write), the loss/legal
 * screens, and either the Gen-3 PC write (through `src`) or the Game Boy session
 * write (through g_ed/gbs_insert/gb_persist). Called ONLY from
 * source/bank_down_convert.c's thin wrappers (bank_down_convert_gen3/
 * bank_down_convert_gb), which pdna_box.c's minimal bank_down_dispatch calls; both
 * live in this file (not bank_down_convert.c) because both need g_ed / the sidecar
 * buffer / the loss+legal screens, which are this file's own statics -- see the
 * S150-8 delivery report's dispatcher-reconciliation note. */
BankDownResult gb_bank_down_gen3(BoxSource* src, int dst_box, int dst_cell,
                                 const uint8_t cell80[80], const uint8_t dstrec[80],
                                 uint8_t out80[80]);
/* BACKLOG #280: the Gen-3-TARGET restore (see pdna_gen12.c). 1 = out80 holds the original
 * Gen-3 record (a pending consume is recorded), 0 = convert normally, -2 = refused/declined
 * (already said). Brackets its own boxoam_suspend()/resume(). Called only from
 * bank_down_convert.c's Gen-3 wrappers, before gb_bank_down_gen3. */
int gb_g3home_restore_up(const uint8_t cell80[80], uint8_t out80[80]);

/* BACKLOG #280: the GB-bridge-target restore (see pdna_gen12.c). 1 = restored cell landed and
 * persisted, 0 = convert normally, -2 = refused/declined (already said). Brackets its own
 * boxoam_suspend()/resume(), like gb_bank_down_bridge. Called only from bank_down_convert_gb. */
int gb_bridge_restore_up(int dst_box, const uint8_t cell80[80]);

/* BACKLOG #246 review F7 fix: OAM CONTRACT -- brackets its own boxoam_suspend()/
 * resume() internally around every UI it draws (the loss screen, the norom/nomoves
 * refusals). The caller must NOT wrap this call in its own boxoam_suspend/resume
 * pair (bare REG_DISPCNT toggles, no depth counter -- a caller bracket plus this
 * function's own would resume the sprites early, mid-dialog). Opposite contract
 * from gb_bank_down_g3 below -- see its own doc comment. */
BankDownResult gb_bank_down_bridge(int dst_box, const uint8_t cell80[80]);

/* BACKLOG #246 (#104 Phase 1): the arm none of the three above cover -- a PLAIN
 * Gen-3 cell (bc_kind(cell80) == 0, never native "GBC1") landing in THIS Game Boy
 * save. Called directly from pdna_box.c's drop_held, its own new cross-scope
 * branch for the pair xg_drop_denied now allows (GB<-BANK) -- NOT through
 * xg_bank_down_arm/bank_down_dispatch, whose whole arm table is scoped to a
 * NATIVE cell going down (xg_bank_down_arm's own first line: cell_gen==0 is "not a
 * native DOWN at all"); this is the deliberate mirror, reusing gb_paste_hook's old
 * body (deleted, along with its PASTE row, in the same commit) instead. Never
 * returns BANK_DOWN_CONVERTED. See gb_bank_down_g3's own comment in pdna_gen12.c
 * for the full contract.
 *
 * BACKLOG #246 review F7 fix: OAM CONTRACT -- opens NO boxoam_suspend()/resume()
 * of its own (pdna_gen12.c review D2's own note); the CALLER must bracket this
 * entire call in boxoam_suspend()/resume() before every dialog this function may
 * draw. Opposite contract from gb_bank_down_bridge above, which brackets itself --
 * the two are declared side by side here precisely so that asymmetry cannot be
 * missed by a caller that assumes both work the same way. */
BankDownResult gb_bank_down_g3(int dst_box, const uint8_t cell80[80]);

/* #286/y12: the first WRITABLE storage box (never the party) of the mounted resident GB
 * save with room for one more mon, scanning from the box on screen and wrapping, or -1;
 * *out_slot = the 0-based slot it would land in; *out_unwritable (may be NULL) counts the
 * boxes skipped as unwritable, so the caller can say "change box in-game" instead of a
 * false GAME FULL (review F1). Read-only (see the definition). GBA-only, like the arms. */
int gb_togame_pick_box(int* out_slot, int* out_unwritable);

/* BACKLOG #271: write a native Bank cell out as a .pk1/.pk2 file (no GB session needed). */
bool gb_export_native(const uint8_t cell80[80]);


#ifdef PDNA_DELTA
/* BACKLOG #62: mount fused_gb_save(idx) directly out of cartridge space -- no FIL, no
 * resident copy, reads go straight through fused_gb_slice_read() the same way CREATE's
 * ROM lookup already does. This is the reachable path when a Gen-3 save is ALSO fused
 * (the default delta-gb recipe): the top-level boot fork is monopolized by that Gen-3
 * save, so NV_GB from within the open Gen-3 session is how a fused GB save is actually
 * opened, and g_save already holds the live Gen-3 session -- there is no spare 32 KiB
 * resident buffer to memcpy a GB save into even if there were nothing else fused.
 * `idx` is a fused_gb_save() index; `met_game` as pdna_gen12_show()'s own comment.
 * Read-only (no persistence path exists for a cart-space source either way). */
int pdna_gen12_show_fused(int idx, uint8_t met_game);
#endif
#endif

#endif /* PDNA_GEN12_H */
