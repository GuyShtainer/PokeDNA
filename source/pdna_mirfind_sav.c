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
#define SV_MIN_SIZE  0x1C000u        /* 28 sectors: a Gen-3 save (a Game Boy battery file is 32 KB, never listed) */
#define SV_MAX_FILES 24
#define SV_MAX_ENT   4096
#define SV_MAX_KEYS  512u            /* 6 party + 420 PC records at most; the stage holds 512 keys of 2 bytes */
#define SV_ENT_B     14u             /* owner stage entry: set, box, slot, name[11] */

_Static_assert(MF_WORK_BYTES >= SV_SECT + 2u * SV_MAX_KEYS, "the work area holds the sector plus the key stage");
_Static_assert(SV_MIN_SIZE == 28u * SV_SECT, "a Gen-3 save is 28 sectors");

/* The 12 sections read per file: ids 1,2,3 then 5..13 (id 0 = the trainer info and 4 = the team/items are never read). */
static int sv_id(unsigned k) { return k < 3u ? (int)k + 1 : (int)k + 2; }

static uint8_t* sv_stage(MfState* s) { return s->work + SV_SECT; }

static char sv_lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static bool sv_ci_eq(const char* a, const char* b) {
  for (int i = 0; i < 260; i++) {
    if (sv_lower(a[i]) != sv_lower(b[i])) return false;
    if (!a[i]) return true;
  }
  return false;
}

/* The folder of the open save (never g_cwd): "/a/b/x.sav" -> "/a/b", "/x.sav" -> "/". */
static void sv_dirname(char* out, unsigned cap) {
  const char* p = app_current_save_path();
  int last = -1;
  unsigned n = 0;
  if (!p) p = "";
  while (p[n] && n < cap - 1u) { if (p[n] == '/') last = (int)n; n++; }
  if (last <= 0) { out[0] = '/'; out[1] = 0; return; }
  for (int i = 0; i < last; i++) out[i] = p[i];
  out[last] = 0;
}

/* The directory entry in c->fi: a Gen-3-sized .sav that is not the open save? Builds c->path as a side effect. */
static bool __attribute__((noinline)) sv_eligible(MfSavCtx* c) {
  const char* nm = c->fi.fname;
  unsigned n = (unsigned)strlen(nm), d = (unsigned)strlen(c->dirp);
  if (c->fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) return false;
  if (c->fi.fsize < SV_MIN_SIZE) return false;                       /* the Game Boy saves are skipped here */
  if (n < 5u || !sv_ci_eq(nm + n - 4u, ".sav")) return false;
  if (d + 1u + n + 1u > sizeof c->path) return false;
  memcpy(c->path, c->dirp, d);
  unsigned o = d;
  if (!(d == 1u && c->dirp[0] == '/')) c->path[o++] = '/';
  memcpy(c->path + o, nm, n + 1u);
  const char* open_path = app_current_save_path();
  return !(open_path && sv_ci_eq(c->path, open_path));              /* the open save is skipped by path */
}

/* Next eligible file (c->fi, c->path filled) or false at the end of the folder. */
static bool __attribute__((noinline)) sv_next(MfSavCtx* c) {
  for (int g = 0; g < SV_MAX_ENT; g++) {
    if (f_readdir(&c->dir, &c->fi) != FR_OK || !c->fi.fname[0]) return false;
    if (sv_eligible(c)) return true;
  }
  return false;
}

static int __attribute__((noinline)) sv_count(MfSavCtx* c) {
  int n = 0;
  if (f_opendir(&c->dir, c->dirp) != FR_OK) return 0;
  while (n < SV_MAX_FILES && sv_next(c)) n++;
  (void)f_closedir(&c->dir);
  return n;
}

static void __attribute__((noinline)) sv_progress(const MfSavCtx* c, int k, int n) {
  char b[32];
  ui_clear();
  siprintf(b, "Reading %d of %d: %.11s", k, n, c->fi.fname);
  ui_text(6, 60, UI_DIM, b);
}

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
    unsigned j = 0;
    while (j < MF_SAVNAME_BYTES - 1u && s->sav.fi.fname[j]) { s->sav_owner[i][j] = s->sav.fi.fname[j]; j++; }
    s->sav_owner[i][j] = 0;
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

int __attribute__((noinline)) mf_sav_walk(MfState* s, int mode) {
  int total, k = 0, ok = 0, skipped = 0;
  if (!s || (mode != MF_MODE_COLLECT && mode != MF_MODE_OWNERS)) return 0;
  if (mode == MF_MODE_COLLECT && (s->sav_n > 0 || s->sav_skip > 0)) return s->sav_n;   /* SELECT again: keys are in, never count twice */
  sv_dirname(s->sav.dirp, sizeof s->sav.dirp);
  total = sv_count(&s->sav);
  if (total > 0 && f_opendir(&s->sav.dir, s->sav.dirp) == FR_OK) {
    while (k < total && sv_next(&s->sav)) {
      if (mode == MF_MODE_OWNERS && sv_all_owned(s)) break;
      k++;
      sv_progress(&s->sav, k, total);                      /* between files: no file is open here */
      if (sv_file(s, mode)) ok++; else skipped++;
    }
    (void)f_closedir(&s->sav.dir);
  }
  if (mode == MF_MODE_COLLECT) { s->sav_skip = (uint8_t)skipped; return ok; }
  return 0;
}
