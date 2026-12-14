/* SPDX-License-Identifier: GPL-3.0-or-later
 * pdna_mirfind_sav.c -- B512 L3b: the Mirage day finder reads the Pokemon of the OTHER Gen-3 saves in the open
 * save's folder (the .sav files beside it), so a Mirage-key Pokemon that lives in another game still counts.
 *
 * READ-ONLY on every cart (Everdrive too): this file never writes, renames, deletes or creates anything. It lists the
 * folder with FatFs, opens ONE file at a time, reads its 28 footers (12 B each), picks the slot gen3_parse would
 * pick (gen3_savscan.c), then reads ids 1,2,3,5..13 of that slot once each into the ONE 4 KB sector buffer in
 * MfState.work and checks every section checksum. Keys are STAGED in MfState.work past that buffer and committed to
 * the bitmap only when every section held; otherwise the whole file counts as "skipped" and adds nothing.
 * OS-mode rule: nothing is drawn between f_open and f_close; the progress line is drawn between files only.
 * Memory: no static data; the FatFs objects live in MfState.sav (the arena), so every frame here is small.
 * Bounds: <= 24 files, <= 4096 directory entries scanned, 28 + 12 sector reads per file, <= 500 records per cursor. */
#pragma GCC optimize ("Os")   /* a cold, SD-bound path: size over speed (the budget is bytes) */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_app.h"
#include "data_tables.h"
#include "ui.h"
#include "gen3_mon.h"
#include "gen3_mirage.h"
#include "gen3_savscan.h"
#include "pdna_mirfind_sav.h"

#define SV_SECT      4096u
#define SV_MAX_KEYS  512u            /* 6 party + 420 PC records at most; the stage holds 512 keys of 2 bytes */
#define SV_ENT_B     14u             /* owner stage entry: set, box, slot, name[11] */

_Static_assert(sizeof(MftWalk) <= MF_WORK_BYTES, "the tree walk state overlays the work area");
_Static_assert(MF_WORK_BYTES >= SV_SECT + 2u * SV_MAX_KEYS, "the work area holds the sector plus the key stage");

/* The 12 sections read per file: ids 1,2,3 then 5..13 (id 0 = the trainer info and 4 = the team/items are never read). */
static int sv_id(unsigned k) { return k < 3u ? (int)k + 1 : (int)k + 2; }

static uint8_t* sv_stage(MfState* s) { return s->work + SV_SECT; }

static void __attribute__((noinline)) sv_progress(const char* label, int k, int n) {
  char b[24];
  ui_clear();
  siprintf(b, "Reading %d of %d:", k, n);
  ui_text(6, 52, UI_DIM, b);
  ui_text(6, 64, UI_DIM, label);                         /* the whole label (cap 23) on its own line */
  ui_text(6, 84, UI_DIM, "Hold B to stop");
}

static bool sv_stop(void) { key_poll(); return key_is_down(KEY_B) != 0; }

/* One raw record: collect stages its key, owners stages the owner of a hit that has none. box 0 = the party. */
static void __attribute__((noinline)) sv_rec(MfState* s, int mode, uint32_t* nk, const uint8_t* rec, int box, int slot) {
  uint16_t key;
  uint8_t* st = sv_stage(s);
  if (!pk_record_key(rec, &key)) return;
  if (mode == MF_MODE_COLLECT) {
    if (*nk >= SV_MAX_KEYS) return;
    st[*nk * 2u] = (uint8_t)(key & 0xFFu); st[*nk * 2u + 1u] = (uint8_t)(key >> 8);
    (*nk)++;
    return;
  }
  for (int i = 0; i < s->n_hit && i < MIRAGE_TOP; i++) {
    uint8_t* e = st + (unsigned)i * SV_ENT_B;
    if (s->hit[i].key != key || s->own_kind[i] != MF_OWN_NONE || e[0]) continue;
    const char* nm = "?";
    if (pk_decode_mon(rec, false, &s->mon)) nm = s->mon.nickname[0] ? s->mon.nickname : pk_species_name(s->mon.species);
    e[0] = 1; e[1] = (uint8_t)box; e[2] = (uint8_t)slot;
    unsigned j = 0;
    while (j < MF_NAME_BYTES - 1u && nm[j]) { e[3u + j] = (uint8_t)nm[j]; j++; }
    e[3u + j] = 0;
  }
}

static bool __attribute__((noinline)) sv_read_at(FIL* f, uint32_t off, void* dst, uint32_t len) {
  UINT br = 0;
  if (f_lseek(f, (FSIZE_t)off) != FR_OK) return false;
  if (f_read(f, dst, (UINT)len, &br) != FR_OK) return false;
  return br == len;
}

/* Section id of the chosen slot: read, verify the checksum, feed its records. False = the file is torn. */
static bool __attribute__((noinline)) sv_section(MfState* s, int mode, uint32_t* nk, int slot, int id) {
  MfSavCtx* c = &s->sav;
  int phys = ss_phys_of(c->ft[slot], id);
  if (phys < 0) return false;
  if (!sv_read_at(&c->f, ((uint32_t)slot * 14u + (uint32_t)phys) * SV_SECT, s->work, SV_SECT)) return false;
  if (!ss_section_ok(s->work)) return false;
  if (id == 1) {
    const uint8_t* rec[6];
    int n = ss_party(s->work, rec);
    for (int i = 0; i < n && i < 6; i++) sv_rec(s, mode, nk, rec[i], 0, i + 1);
  } else if (id >= 5) {
    int idx = 0;
    if (id == 5) ss_pc_begin(&c->pc);
    if (!ss_pc_section(&c->pc, id, s->work)) return false;
    for (int g = 0; g < 500; g++) {
      const uint8_t* rec = ss_pc_next(&c->pc, &idx);
      if (!rec) break;
      sv_rec(s, mode, nk, rec, idx / 30 + 1, idx % 30 + 1);
    }
  }
  return true;
}

/* The open file in c->f: footers -> slot -> the 12 sections. True only when every one held. */
static bool __attribute__((noinline)) sv_scan(MfState* s, int mode, uint32_t* nk) {
  MfSavCtx* c = &s->sav;
  uint8_t foot[12];
  for (uint32_t i = 0; i < 28u; i++) {
    if (!sv_read_at(&c->f, i * SV_SECT + 0xFF4u, foot, 12u)) return false;
    ss_footer(foot, &c->ft[i / 14u][i % 14u]);
  }
  int slot = ss_pick_slot(c->ft);
  if (slot < 0) return false;
  for (unsigned k = 0; k < 12u; k++)
    if (!sv_section(s, mode, nk, slot, sv_id(k))) return false;
  return true;
}

/* All sections held: the staged keys join the bitmap / the staged owners fill their rows. */
static void __attribute__((noinline)) sv_commit(MfState* s, int mode, uint32_t nk) {
  const uint8_t* st = sv_stage(s);
  if (mode == MF_MODE_COLLECT) {
    for (uint32_t k = 0; k < nk; k++) (void)mirage_bm_add(s->bm, (uint16_t)(st[k * 2u] | (st[k * 2u + 1u] << 8)));
    s->count += (int32_t)nk;
    return;
  }
  for (int i = 0; i < s->n_hit && i < MIRAGE_TOP; i++) {
    const uint8_t* e = st + (unsigned)i * SV_ENT_B;
    if (!e[0] || s->own_kind[i] != MF_OWN_NONE) continue;
    s->own_kind[i] = MF_OWN_SAV; s->own_a[i] = e[1]; s->own_b[i] = e[2];
    memcpy(s->name[i], e + 3, MF_NAME_BYTES);
    mft_label(&s->list, s->sav.cur, 14, s->sav_owner[i]);
  }
}

/* One file, open to close with no drawing in between. */
static bool __attribute__((noinline)) sv_file(MfState* s, int mode) {
  uint32_t nk = 0;
  bool ok;
  memset(sv_stage(s), 0, MF_WORK_BYTES - SV_SECT);
  if (f_open(&s->sav.f, s->sav.path, FA_READ) != FR_OK) return false;
  ok = sv_scan(s, mode, &nk);
  (void)f_close(&s->sav.f);
  if (ok) sv_commit(s, mode, nk);
  return ok;
}

static bool sv_all_owned(const MfState* s) {
  for (int i = 0; i < s->n_hit && i < MIRAGE_TOP; i++) if (s->own_kind[i] == MF_OWN_NONE) return false;
  return true;
}

/* The walk: step the tree until it is done (or B is held). Redraws only between steps, never inside one. */
static bool __attribute__((noinline)) mf_sav_list(MfState* s) {
  int shown_f = -1, shown_n = -1;
  mft_begin(&s->walk, &s->list, app_current_save_path());
  for (int g = 0; g < 20000; g++) {
    if (mft_step(&s->walk, &s->list) == MFT_DONE) return true;
    if (s->walk.folders != shown_f || s->list.n != shown_n) {
      char b[40];
      shown_f = s->walk.folders; shown_n = s->list.n;
      ui_clear();
      siprintf(b, "Looking: %d folders %d saves", shown_f, shown_n);
      ui_text(6, 60, UI_DIM, b);
      ui_text(6, 72, UI_DIM, "Hold B to stop");
    }
    if (sv_stop()) { mft_abort(&s->walk); return false; }
  }
  mft_abort(&s->walk);
  return false;
}

int __attribute__((noinline)) mf_sav_walk(MfState* s, int mode) {
  int total = 0, k = 0, ok = 0, skipped = 0, seen = 0;
  if (!s || (mode != MF_MODE_COLLECT && mode != MF_MODE_OWNERS)) return 0;
  for (int i = 0; i < s->list.n && i < MFT_MAX; i++) if (s->list.tick & (1u << i)) total++;
  for (int i = 0; i < s->list.n && i < MFT_MAX; i++) {
    const char* p = mft_path(&s->list, i);
    char lb[24];
    if (!(s->list.tick & (1u << i)) || !p) continue;
    if (mode == MF_MODE_OWNERS && sv_all_owned(s)) break;
    if (sv_stop()) { skipped += total - seen; break; }   /* Hold B: the unread ticked saves count as skipped */
    seen++;
    if (strlen(p) >= sizeof s->sav.path) { skipped++; continue; }
    strcpy(s->sav.path, p);
    s->sav.cur = (uint8_t)i;
    k++;
    mft_label(&s->list, i, 23, lb);
    sv_progress(lb, k, total);                           /* between files: no file is open here */
    if (sv_file(s, mode)) ok++; else skipped++;
  }
  if (mode == MF_MODE_COLLECT) { s->sav_skip = (uint8_t)skipped; return ok; }
  return 0;
}

/* ---- B518 pick screen ---------------------------------------------------------------------------------------- */
#define PK_ROWS 11

static int pk_ticked(const MfState* s) {
  int c = 0;
  for (int i = 0; i < s->list.n && i < MFT_MAX; i++) if (s->list.tick & (1u << i)) c++;
  return c;
}

static void __attribute__((noinline)) pk_draw(const MfState* s, int cur) {
  char b[40];
  int n = s->list.n, page = cur / PK_ROWS, first = page * PK_ROWS, pages = (n + PK_ROWS - 1) / PK_ROWS;
  ui_clear();
  ui_text(6, 4, UI_TEXT, "OTHER SAVES TO SEARCH");
  ui_hline(0, 14, UI_SCR_W, UI_BORDER);
  siprintf(b, "%d found  %d ticked  %d/%d", n, pk_ticked(s), page + 1, pages);
  ui_text(6, 20, UI_DIM, b);
  for (int r = 0; r < PK_ROWS && first + r < n; r++) {
    int i = first + r;
    char lb[28];
    mft_label(&s->list, i, 23, lb);
    siprintf(b, "%c [%c] %.23s", i == cur ? '>' : ' ', (s->list.tick & (1u << i)) ? 'x' : ' ', lb);
    ui_text(6, 32 + r * 10, i == cur ? UI_TEXT : UI_DIM, b);
  }
  ui_text(6, 143, UI_DIM, "L/R page  B back");
  if (s->list.full) ui_text(158, 143, UI_DIM, "+more");
  else if (s->list.too_long) { siprintf(b, "%d too long", (int)s->list.too_long); ui_text(142, 143, UI_DIM, b); }   /* 255 too long = 12 glyphs = 96 px: ends at 238 */
  ui_text(6, 152, UI_DIM, "A tick  START search");
}

static int pk_move(int cur, int n, uint16_t k) {
  if (k & KEY_UP)   cur = cur > 0 ? cur - 1 : n - 1;
  if (k & KEY_DOWN) cur = (cur + 1) % n;
  if (k & KEY_L)    cur = cur >= PK_ROWS ? ((cur / PK_ROWS) - 1) * PK_ROWS : ((n - 1) / PK_ROWS) * PK_ROWS;
  if (k & KEY_R)    cur = (cur / PK_ROWS + 1) * PK_ROWS < n ? (cur / PK_ROWS + 1) * PK_ROWS : 0;
  return cur;
}

int __attribute__((noinline)) mf_sav_pick(MfState* s) {
  int cur = 0;
  if (!s) return 0;
  if (!s->list.listed && !mf_sav_list(s)) return 0;
  if (s->list.n == 0 && s->list.full) {
    ui_clear();
    ui_text(6, 40, UI_WARN, "Search stopped early:");
    ui_text(6, 50, UI_WARN, "too many folders or");
    ui_text(6, 60, UI_WARN, "levels. None found yet.");
    ui_text(6, 152, UI_DIM, "B back");
    (void)mf_wait(KEY_B);
    return 0;
  }
  if (s->list.n == 0) {
    ui_clear();
    ui_text(6, 40, UI_WARN, "No other Gen-3 saves in");
    ui_text(6, 50, UI_WARN, "/torii/saves, /SAVER or this");
    ui_text(6, 60, UI_WARN, "save's folder.");
    ui_text(6, 152, UI_DIM, "B back");
    (void)mf_wait(KEY_B);
    return 0;
  }
  for (;;) {
    pk_draw(s, cur);
    uint16_t k = mf_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_L | KEY_R | KEY_START | KEY_B);
    if (k & KEY_B) return 0;
    if (k & KEY_START) return 1;
    if (k & KEY_A) s->list.tick ^= 1u << cur;
    cur = pk_move(cur, s->list.n, k);
  }
}
