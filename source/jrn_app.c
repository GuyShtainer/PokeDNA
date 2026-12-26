/* SPDX-License-Identifier: GPL-3.0-or-later
 * jrn_app.c -- see jrn_app.h. The machine-facing half of the #234 journal wiring. */
#include "jrn_app.h"

#include <string.h>

#include "gen3_save.h"
#include "journal.h"
#include "journal_fs.h"
#include "ff.h"
#include "journal_int.h"   /* jrn_i_locate / jrn_i_src_read: READ-ONLY record access for the #303 swap-pair predicate (the frozen engine is not touched) */
#include "log.h"
#include "rmbl.h"
#include "savefile.h"   /* sf_write_verified: the 4250 owner record */
#include "sys.h"   /* EWRAM_BSS */

#define JA_ROOT "/PokeDNA/journal"
#define JA_GB_NREG  8u        /* slice 4: a Game Boy image = 8 regions ...                         */
#define JA_GB_REGSZ 4096u     /* ... of 4,096 bytes = the first 32,768 bytes (len is always >= that) */

/* Statics (all EWRAM_BSS: IWRAM holds the stack). The Jrn is 768 B on ARM (its pending buffer is the
 * design's 512). */
static Jrn      EWRAM_BSS s_j;
static ImgRec*  EWRAM_BSS s_r;          /* the recorder this session bound (NULL = none)            */
static uint64_t EWRAM_BSS s_key;        /* the key the journal was opened with (redirect compare)   */
static uint8_t  EWRAM_BSS s_state;      /* JA_* for the states the recorder cannot express          */
static uint32_t EWRAM_BSS s_saved;      /* the cursor seq the CARD's image sits on (slice 3: "recorded" vs "SAVED") */
static uint8_t  EWRAM_BSS s_ev_new;     /* an event is waiting for jrnapp_log_events                */
static int      EWRAM_BSS s_ev_rc;
static const char* EWRAM_BSS s_ev_what;
/* NAMED: `static struct {...} EWRAM_BSS x;` puts the attribute on the wrong side and lands in IWRAM (icon_store.c s_is).
 * slot >= 0: a Gen-3 image (regions = section IDs). slot < 0: a FLAT Game Boy image (slice 4): regions are
 * JA_GB_NREG consecutive JA_GB_REGSZ-byte windows of the first 32,768 bytes (the RTC tail is not journaled). */
typedef struct { uint8_t* save; int slot; } JaImg;
static JaImg EWRAM_BSS s_ai;   /* the image accessor's context */

static void ja_event(const char* what, int rc) { s_ev_what = what; s_ev_rc = rc; s_ev_new = 1; }

/* ---- #425 / 4250 (D1): which save file the history belongs to --------------------------------------------------------
 * An owner record <root>/r/<16 hex key>.pdo (OUTSIDE the ring folder: the ring directory never changes after its first fill,
 * journal.h:22-28; it lives beside the redirects in <root>/r, made at the first fill: a NEW directory in <root> or a change to
 * the first-fill sequence of the frozen engine is worse, see host_journal_cut_test): "PDOW", FNV-1a 32 of the full path (ASCII case-folded), the 24-char base name
 * (NUL padded; only for the log line), CRC32 of the preceding 32 bytes. A torn / foreign / short file reads as "no owner" (the
 * legacy behaviour). Read and written ONLY after the write_ok gate of the opens (an Everdrive never writes it). The writer is
 * sf_write_verified (.tmp, byte-compare, swap); it runs before the session's first record reaches the card (flush / chain). */
#define JA_OWN_EXT    ".pdo"
#define JA_OWN_LEN    36u
#define JA_OWN_CRCOFF 32u
enum { JA_OWN_NONE = 0, JA_OWN_SAME = 1, JA_OWN_OTHER = 2 };
/* NAMED struct + one EWRAM_BSS object: 8 B (ptr + four u8; four separate statics padded to 16). */
typedef struct {
  const char* path;     /* the save's path (the caller's buffer; cleared by every open/close)                      */
  uint8_t     st;       /* JA_OWN_*: what the card's owner record said at open (SAME after a write)                */
  uint8_t     other;    /* sticky for the session: the history was recorded on ANOTHER file                       */
  uint8_t     tries;    /* owner writes attempted this session (a failing card is not hammered)                    */
  uint8_t     adopt;    /* an older shared journal was adopted: its owner record, then the redirect, are owed at prepare */
} JaOwn;
static JaOwn EWRAM_BSS s_own;

static uint32_t ja_fnv32_path(const char* p) {
  uint32_t h = 2166136261u;
  uint32_t i;
  for (i = 0; p[i] && i < 255u; i++) {
    uint8_t c = (uint8_t)p[i];
    if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + ('a' - 'A'));
    h = (h ^ c) * 16777619u;
  }
  return h;
}

static void ja_wr32(uint8_t* b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24); }
static uint32_t ja_rd32(const uint8_t* b) { return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24); }

/* Build this save's record into out[36]. 0 = ok, -1 = no path. */
static int ja_own_build(uint8_t out[JA_OWN_LEN]) {
  const char* base;
  uint32_t i;
  if (!s_own.path || !s_own.path[0]) return -1;
  memset(out, 0, JA_OWN_LEN);
  memcpy(out, "PDOW", 4);
  ja_wr32(out + 4, ja_fnv32_path(s_own.path));
  base = strrchr(s_own.path, '/');
  base = base ? base + 1 : s_own.path;
  for (i = 0; i < 24u && base[i]; i++) out[8 + i] = (uint8_t)base[i];
  ja_wr32(out + JA_OWN_CRCOFF, jrn_crc32_update(0, out, JA_OWN_CRCOFF));
  return 0;
}

/* <root>/r/<16 hex key><ext> (ext = ".pdo", ".pdp" ...; the longest, ".pdp.tmp", is 43 bytes with the root). */
static void ja_rpath(char out[JRN_PATH_MAX], uint64_t key, const char* ext) {
  char hex[17];
  uint32_t n = 0;
  const char* r = JA_ROOT "/r/";
  jrn_key_hex(key, hex);
  while (*r) out[n++] = *r++;
  memcpy(out + n, hex, 16); n += 16u;
  while (*ext) out[n++] = *ext++;
  out[n] = 0;
}

static void ja_own_path(char out[JRN_PATH_MAX]) { ja_rpath(out, s_j.key, JA_OWN_EXT); }

/* Read the card's owner record (exactly 36 bytes) straight through FatFs (no JrnFs function-pointer call: the stack walker
 * cannot follow those). 1 = read, 0 = absent / wrong size / read error. The FIL is a local: nothing outlives the call. */
static int ja_own_load(const char* p, uint8_t out[JA_OWN_LEN]) {
  FIL f;
  UINT br = 0;
  int ok;
  if (f_open(&f, p, FA_READ) != FR_OK) return 0;
  ok = f_size(&f) == JA_OWN_LEN && f_read(&f, out, JA_OWN_LEN, &br) == FR_OK && br == JA_OWN_LEN;
  (void)f_close(&f);
  return ok;
}

/* The owner record of this save's key: 1 = the final <hex>.pdo, 2 = only its <hex>.pdo.tmp (4250 R1: a cut between
 * sf_write_verified's unlink and rename leaves just the .tmp), 0 = neither, or not a valid record (size / magic / CRC). */
static int ja_own_get(uint8_t have[JA_OWN_LEN], char p[JRN_PATH_MAX]) {
  int src = 1;
  size_t n;
  ja_own_path(p);
  if (!ja_own_load(p, have)) {
    n = strlen(p);
    if (n + 5u > JRN_PATH_MAX) return 0;
    memcpy(p + n, ".tmp", 5);
    if (!ja_own_load(p, have)) return 0;
    src = 2;
  }
  if (memcmp(have, "PDOW", 4) != 0 || ja_rd32(have + JA_OWN_CRCOFF) != jrn_crc32_update(0, have, JA_OWN_CRCOFF)) return 0;
  return src;
}

/* Open-time read: classify the card's owner record against this save. Absent / torn / wrong CRC = NONE (legacy). A lone .tmp
 * (the cut window of sf_write_verified) naming ANOTHER file means OTHER; one naming THIS file means NONE (H1, see below). */
static void ja_own_read(void) {
  uint8_t mine[JA_OWN_LEN], have[JA_OWN_LEN];
  char p[JRN_PATH_MAX];
  int src;
  s_own.st = JA_OWN_NONE; s_own.other = 0;
  if (ja_own_build(mine) != 0) return;
  src = ja_own_get(have, p);
  if (src == 0) return;
  /* A lone .tmp naming THIS file is its own interrupted adoption owner write (P470-HIST): it reads NONE and goes through the normal
   * adoption test (ja_own_sync rewrites the final record). A .tmp naming another file stays OTHER. */
  if (memcmp(have + 4, mine + 4, 4) == 0) { s_own.st = (src == 1) ? JA_OWN_SAME : JA_OWN_NONE; return; }
  s_own.st = JA_OWN_OTHER; s_own.other = 1;
}

/* Before the session's first record write: make the card's owner record this save's (only when it differs). Up to 3 writes per
 * session (a failing card is not hammered). 1 = the owner is SAME (or there is nothing to record: no path / read-only), 0 = it
 * could not be made so: a record written now would belong to the wrong file (F2), so the caller turns the journal off. */
static int ja_own_sync(void) {
  uint8_t mine[JA_OWN_LEN];
  char p[JRN_PATH_MAX];
  if (s_own.st == JA_OWN_SAME || s_j.readonly) return 1;
  if (ja_own_build(mine) != 0) return 1;
  ja_own_path(p);
  while (s_own.st != JA_OWN_SAME && s_own.tries < 3u) {
    s_own.tries++;
    if (sf_write_verified(p, mine, JA_OWN_LEN) == SF_OK) s_own.st = JA_OWN_SAME;
    else f_drop_window();                                                   /* B575: see journal_fs.c jfs_end */
  }
  return s_own.st == JA_OWN_SAME;
}

/* The one place a failed owner write ends the journal for the session (noinline: one log site, not two inlined copies). */
static __attribute__((noinline)) int ja_own_gate(void) {
  if (ja_own_sync()) return 1;
  ja_event("owner record write failed, journal off", -1);
  if (s_r) { s_r->j = 0; s_r->state = IREC_OFF; }
  s_state = JA_ERROR;
  return 0;
}

/* ---- B490b: the path record (.pdp) and the orphan sweep ------------------------------------------------------------------
 * The owner record keeps only a hash of the save's path, so a ring whose save was renamed or deleted could never be told apart from a
 * live one. <root>/r/<hex>.pdp = "PDOP", u8 len (1..254), the full path (no NUL), CRC32 of everything before it. It is written (verified,
 * through .pdp.tmp) once per session, after the ring exists and the owner is SAME. The sweep (a rest task, Omega only, once per boot)
 * removes up to JA_SW_CAND rings whose .pdp names a path that is gone (and whose .pdp/.pdo agree on it). No .pdp (an older build) or an
 * unreadable one: never swept. Every unlink is in journal_fs.c (jrnfs_sweep_key). */
#define JA_PDP_EXT   ".pdp"
#define JA_PDP_MAX   255u      /* a path of this many characters or more gets no record (the length is one byte, and the .tmp name must fit) */
#define JA_PDP_BUF   272u      /* "PDOP" + len + 254 + CRC = 263, then ".tmp" + NUL appended after the path in the sweep */
#define JA_SW_ENT    256u      /* directory entries read */
#define JA_SW_PDP    16u       /* .pdp files examined */
#define JA_SW_CAND   4u        /* rings removed per boot */
typedef struct { uint8_t pdp; uint8_t swept; uint8_t wip; uint8_t waits; } JaRest;   /* NAMED: 4 B, the only new EWRAM; pdp resets at open/close/clear, swept lasts the boot */
static JaRest EWRAM_BSS s_rest;

/* Read a .pdp: the path length (1..254) and the NUL-terminated path at b + 5, or 0 for absent / torn / wrong CRC. */
static uint32_t ja_pdp_load(const char* p, uint8_t b[JA_PDP_BUF]) {
  FIL f;
  UINT br = 0;
  uint32_t sz, len;
  int ok;
  if (f_open(&f, p, FA_READ) != FR_OK) return 0;
  sz = (uint32_t)f_size(&f);
  ok = sz >= 10u && sz <= 263u && f_read(&f, b, (UINT)sz, &br) == FR_OK && br == sz;
  (void)f_close(&f);
  if (!ok || memcmp(b, "PDOP", 4) != 0) return 0;
  len = b[4];
  if (len == 0 || sz != len + 9u || ja_rd32(b + 5 + len) != jrn_crc32_update(0, b, 5u + len)) return 0;
  b[5 + len] = 0;
  return strlen((const char*)b + 5) == len ? len : 0;
}

/* The rest-point half: write this session's path record when the ring exists and the owner is SAME (once per session). */
static __attribute__((noinline)) void ja_pdp_sync(void) {
  uint8_t b[JA_PDP_BUF];
  char p[JRN_PATH_MAX];
  size_t n;
  if (s_rest.pdp || !s_r || !s_r->j || s_state != JA_OK || s_j.readonly || s_j.stopped || !s_j.ring || s_own.st != JA_OWN_SAME || !s_own.path) return;
  s_rest.pdp = 1;
  n = strlen(s_own.path);
  if (n == 0 || n >= JA_PDP_MAX) return;
  ja_rpath(p, s_j.key, JA_PDP_EXT);
  if (ja_pdp_load(p, b) == n && memcmp(b + 5, s_own.path, n) == 0) return;   /* already there, naming this path */
  memcpy(b, "PDOP", 4);
  b[4] = (uint8_t)n;
  memcpy(b + 5, s_own.path, n);
  ja_wr32(b + 5 + n, jrn_crc32_update(0, b, 5u + (uint32_t)n));
  rmbl_pause();
  if (sf_write_verified(p, b, (uint32_t)n + 9u) != SF_OK) f_drop_window();   /* best effort: a failed write leaves the ring un-swept, which is the safe side */
  rmbl_resume();
}

/* 1 = absent, 0 = present, -1 = any other answer (a card error: the whole sweep stops). */
static int ja_gone(const char* p) {
  FRESULT fr = f_stat(p, 0);
  if (fr == FR_OK) return 0;
  return (fr == FR_NO_FILE || fr == FR_NO_PATH) ? 1 : -1;
}

/* Judge one .pdp (loaded in b, path at b + 5, `len` long) for the ring `key`. 1 = sweep it, 0 = leave it, -1 = stop the sweep. */
static __attribute__((noinline)) int ja_orphan(uint64_t key, uint8_t b[JA_PDP_BUF], uint32_t len) {
  uint8_t have[JA_OWN_LEN];
  char p[JRN_PATH_MAX], hex[17];
  int own_gone, dir_gone, g;
  uint32_t fnv;
  if (key == s_j.key) return 0;                                              /* the open save's own ring, whatever its path says */
  fnv = ja_fnv32_path((const char*)b + 5);
  ja_rpath(p, key, JA_OWN_EXT);
  own_gone = ja_gone(p);
  jrn_key_hex(key, hex);
  memcpy(p, JA_ROOT "/", sizeof JA_ROOT);                                    /* root + the slash (sizeof JA_ROOT = root + 1) */
  memcpy(p + sizeof JA_ROOT, hex, 17);
  dir_gone = ja_gone(p);
  if (own_gone < 0 || dir_gone < 0) return -1;
  if (!(own_gone && dir_gone)) {                                             /* the FULL rule: the owner record must exist, hold, and agree with the .pdp */
    ja_rpath(p, key, JA_OWN_EXT);
    if (own_gone || !ja_own_load(p, have) || memcmp(have, "PDOW", 4) != 0 ||
        ja_rd32(have + JA_OWN_CRCOFF) != jrn_crc32_update(0, have, JA_OWN_CRCOFF) || ja_rd32(have + 4) != fnv) return 0;
  }                                                                          /* else the COMPLETION rule: a cut sweep that already took the ring and the .pdo */
  g = ja_gone((const char*)b + 5);                                           /* the save itself ... */
  if (g != 1) return g;
  memcpy(b + 5 + len, ".tmp", 5);
  if (f_stat((const char*)b + 5, 0) == FR_INVALID_NAME) return 1;            /* a name too long for ".tmp" cannot have one (252-253 chars) */
  return ja_gone((const char*)b + 5);                                        /* ... and its .tmp (a half-finished verified write holds the user's bytes) */
}

/* The key in "<16 lowercase hex>.pdp", or 0 for any other name. */
static int ja_pdp_name(const char* nm, uint64_t* key) {
  uint64_t k = 0;
  uint32_t i;
  for (i = 0; i < 16u; i++) {
    char c = nm[i];
    uint32_t v = (c >= '0' && c <= '9') ? (uint32_t)(c - '0') : (c >= 'a' && c <= 'f') ? (uint32_t)(c - 'a' + 10) : 16u;
    if (v > 15u) return 0;
    k = (k << 4) | v;
  }
  if (strcmp(nm + 16, JA_PDP_EXT) != 0) return 0;
  *key = k;
  return 1;
}

/* The sweep: scan <root>/r (reads and f_stat only), collect up to JA_SW_CAND orphans, close the directory, THEN delete (a delete under an
 * open f_readdir would move the entries it walks). DIR, FILINFO and the record buffer are this frame's locals. */
static __attribute__((noinline)) void ja_sweep(void) {
  DIR d;
  FILINFO fi;
  uint8_t b[JA_PDP_BUF];
  char p[JRN_PATH_MAX];
  uint64_t cand[JA_SW_CAND], k;
  uint32_t seen, exam = 0, nc = 0, i, len;
  int v = 0, rc = 0, done = 0;
  if (f_opendir(&d, JA_ROOT "/r") != FR_OK) return;
  for (seen = 0; seen < JA_SW_ENT && exam < JA_SW_PDP && nc < JA_SW_CAND; seen++) {
    size_t n;
    if (f_readdir(&d, &fi) != FR_OK) { v = -1; break; }                      /* a directory read error deletes nothing collected so far */
    if (!fi.fname[0]) break;
    n = strlen(fi.fname);
    if (n < 4u || strcmp(fi.fname + n - 4u, JA_PDP_EXT) != 0) continue;
    exam++;
    if (!ja_pdp_name(fi.fname, &k)) continue;
    ja_rpath(p, k, JA_PDP_EXT);
    len = ja_pdp_load(p, b);
    if (!len) continue;                                                      /* unreadable: never swept */
    v = ja_orphan(k, b, len);
    if (v < 0) break;
    if (v) cand[nc++] = k;
  }
  (void)f_closedir(&d);
  if (v < 0) { ja_event("orphan sweep: card error", v); return; }          /* any other answer stops the whole sweep: nothing is deleted */
  for (i = 0; i < nc; i++) {
    rc = jrnfs_sweep_key(JA_ROOT, cand[i]);
    if (rc < 0) break;
    done += rc;
  }
  if (rc < 0) ja_event("orphan sweep stopped", rc);
  else if (done && !s_ev_new) ja_event("orphan history swept", done);
}

/* B490b: the rest-point tasks (app_journal_rest, Omega only): the path record of the open save's ring, then the bounded orphan sweep
 * (once per boot). Never inside a staging chain: a rest point is outside every step. */
void jrnapp_rest_tasks(bool can_edit) {
  if (!can_edit) return;
  ja_pdp_sync();
  if (!s_rest.wip && s_own.path) { s_rest.wip = 1; rmbl_pause(); sf_scratch_drop(s_own.path); sf_scratch_bakdrop(s_own.path); rmbl_resume(); }   /* B233: the open save's own .wip */
  if (s_rest.swept) return;
  s_rest.swept = 1;
  rmbl_pause();
  ja_sweep();
  (void)sf_scratch_sweep(SF_SCRATCH_DIRS, SF_SCRATCH_NDIRS);   /* B233: leftover <x>.wip in the /PokeDNA folders */
  rmbl_resume();
}

/* True when the history was recorded on ANOTHER file (the offer is withheld); name = that file's base name for the log. */
bool jrnapp_owner_other(char name[25]) {
  uint8_t have[JA_OWN_LEN];
  char p[JRN_PATH_MAX];
  if (name) name[0] = 0;
  if (!s_own.other || !s_r || !s_r->j) return false;
  if (name && ja_own_get(have, p)) { memcpy(name, have + 8, 24); name[24] = 0; }
  return true;
}

/* ---- the image accessor: regions are section IDs, spans are inside a section's 3,968 data bytes -- */
static uint8_t* ja_sec(int region) {
  int s;
  if (!s_ai.save || region < 0 || region > 13) return 0;
  s = gen3_find_section(s_ai.save, s_ai.slot, region);
  return s < 0 ? 0 : s_ai.save + (uint32_t)s_ai.slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}

/* The flat (Game Boy) window: region*4096 + off .. + n, all inside the 8 regions. NULL = out of range. */
static uint8_t* ja_flat(int region, uint16_t off, uint16_t n) {
  if (!s_ai.save || s_ai.slot >= 0 || region < 0 || region >= (int)JA_GB_NREG) return 0;
  if ((uint32_t)off + n > JA_GB_REGSZ) return 0;
  return s_ai.save + (uint32_t)region * JA_GB_REGSZ + off;
}

static int ja_get(void* ctx, uint8_t region, uint16_t off, uint8_t* dst, uint16_t n) {
  const uint8_t* sec;
  (void)ctx;
  if (s_ai.slot < 0) {
    sec = ja_flat(region, off, n);
    if (!sec || !dst) return -1;
    memcpy(dst, sec, n);
    return 0;
  }
  sec = ja_sec(region);
  if (!sec || !dst || (uint32_t)off + n > G3_SECTOR_DATA_SIZE) return -1;
  memcpy(dst, sec + off, n);
  return 0;
}

/* A span patch keeps the sector's checksum honest exactly as gen3_write_full_section does (over the
 * 3,968 data bytes), so a re-applied or undone section still verifies. */
static int ja_set(void* ctx, uint8_t region, uint16_t off, const uint8_t* src, uint16_t n) {
  uint8_t* sec;
  uint16_t cs;
  (void)ctx;
  if (s_ai.slot < 0) {                                       /* flat image: the spans carry the checksum bytes themselves */
    sec = ja_flat(region, off, n);
    if (!sec || !src) return -1;
    memcpy(sec, src, n);
    return 0;
  }
  sec = ja_sec(region);
  if (!sec || !src || (uint32_t)off + n > G3_SECTOR_DATA_SIZE) return -1;
  memcpy(sec + off, src, n);
  cs = gen3_checksum(sec, G3_SECTOR_DATA_SIZE);
  sec[G3_OFF_CHECKSUM] = (uint8_t)(cs & 0xFFu);
  sec[G3_OFF_CHECKSUM + 1] = (uint8_t)(cs >> 8);
  return 0;
}

static uint64_t ja_key(const uint8_t* sb2, bool frlg) {
  uint16_t tid = (uint16_t)(sb2[SB2_OFF_TRAINER_ID] | (sb2[SB2_OFF_TRAINER_ID + 1] << 8));
  uint16_t sid = (uint16_t)(sb2[SB2_OFF_TRAINER_ID + 2] | (sb2[SB2_OFF_TRAINER_ID + 3] << 8));
  return jrn_key64(sb2 + SB2_OFF_PLAYER_NAME, 8, tid, sid, sb2[SB2_OFF_GENDER], frlg ? 1u : 0u);
}

/* P470-HIST (B486): the directory key of THIS save file = the identity key folded with the save's path (each file keeps its own history). */
static uint64_t ja_pkey(uint64_t id) { return jrn_key_path(id, s_own.path); }

static int ja_do_open(ImgRec* r) {
  JrnCfg c;
  memset(&c, 0, sizeof c);
  c.fs = &jrn_fatfs; c.root = JA_ROOT; c.key = s_key;
  if (s_ai.slot < 0) { c.nreg = (uint8_t)JA_GB_NREG; c.reg_size = (uint16_t)JA_GB_REGSZ; }
  else { c.nreg = 14; c.reg_size = G3_SECTOR_DATA_SIZE; }
  c.max_segs = s_j.max_segs;                                 /* 0 = the engine default; set by jrnapp_open from the Settings cap, kept across a re-open */
  c.readonly = 0;
  r->img.ctx = &s_ai; r->img.get = ja_get; r->img.set = ja_set;
  return jrn_open(&s_j, &c, &r->img);
}

static int jrnapp_chain(const char* name, int crossed, const JrnBlk* blk, uint8_t nblk);   /* the funnel's chain hook (below) */
static int jrnapp_fill_flush(void);                                                        /* the funnel's flush hook: the first fill, then the flush (below) */

/* The shared tail of both opens: the accessor is bound and s_key is set; open (rumble paused: a torn tail is zeroed in
 * place, an SD write), then bind the recorder. */
static int ja_open_bound(ImgRec* r) {
  int rc;
  rmbl_pause();                                             /* open can zero a torn tail: an SD write */
  rc = ja_do_open(r);
  rmbl_resume();
  if (rc == JRN_E_VERSION) { s_state = JA_FOREIGN; ja_event("open: foreign journal, read-only", rc); return JA_FOREIGN; }
  if (rc != JRN_OK) { s_state = JA_ERROR; ja_event("open failed, journal off", rc); return JA_ERROR; }
  r->j = &s_j;
  s_saved = jrn_cursor(&s_j);                               /* the loaded image IS the card's: its anchor is the saved point */
  r->flush = jrnapp_fill_flush;                             /* B490a: the first fill of the ring is owed to the first recorded step */
  r->chain = jrnapp_chain;
  r->state = IREC_OK;
  s_state = JA_OK;
  ja_own_read();                                            /* only reachable past the write_ok gate of both opens */
  return JA_OK;
}

/* May THIS file adopt the older shared journal ja_open_bound just opened (state in s_own.st / s_j)? Owner SAME: it is this file's own
 * history. NONE (a pre-owner journal): only when this image can undo there -- MATCH past cursor 0 (cursor 0 = before every root: a
 * redo only) or BRANCH. OTHER: never. "Last writer keeps it": the one adopter claims it at prepare (owner record, then redirect). */
static int ja_adoptable(void) {
  if (s_own.st == JA_OWN_SAME) return 1;
  if (s_own.st != JA_OWN_NONE) return 0;
  return (s_j.anchor == JRN_ANCHOR_MATCH && jrn_cursor(&s_j) != 0) || s_j.anchor == JRN_ANCHOR_BRANCH;
}

/* Probe the older journal under key k over the same image. 1 = adopted (s_key = k, s_own.adopt set), 0 = none there or not adoptable,
 * -1 = JA_FOREIGN (read-only, state kept), -2 = JA_ERROR (journal off: never a fresh ring under the path key). */
static int ja_probe(ImgRec* r, uint64_t k) {
  int st;
  s_key = k;
  st = ja_open_bound(r);
  if (st == JA_FOREIGN) return -1;
  if (st != JA_OK) return -2;
  if (s_j.ring == 0 || !ja_adoptable()) return 0;
  s_own.adopt = 1;
  return 1;
}

/* B498: the file's own key holds slot files but no live header (a first fill that never finished, or a cut inside a clear): clear it, so the
 * probes run as for a fresh save and a fresh ring is made. The owner and path state go with it, as in jrnapp_clear (the .pdo/.pdp went too).
 * Omega-only: both opens return before ja_open_adopt when !write_ok. */
static int ja_stale_clear(ImgRec* r) {
  int n, st = ja_open_bound(r);                             /* B501: open once more first: a header the card read badly once must never count as absent */
  if (st != JA_OK || !s_j.stale) return st;                 /* the second look found the ring (or failed): nothing is cleared */
  rmbl_pause();
  n = jrnfs_clear_key(JA_ROOT, s_j.key);
  rmbl_resume();
  s_j.stale = 0;
  s_own.st = JA_OWN_NONE; s_own.other = 0; s_own.tries = 0; s_own.adopt = 0; s_rest.pdp = 0;
  if (n < 0) ja_event("stale ring: clear failed", n);
  return st;
}

/* The one open both formats use. Open under pk (the file's own ring); only when that finds no journal at all, probe the identity-key
 * journal an older build shared between copies (GB: then the #308 legacy key) and adopt it by ja_adoptable. The GB legacy key is probed
 * whenever the identity probe returns 0: that is "no ring" AND "a ring exists but is not adoptable" (OTHER owner, cursor 0). EVERY outcome except
 * adopted / FOREIGN / ERROR ends bound to pk (review L1: a fresh save must never leave s_key = id, or its ring would be made under
 * hex(id) and the next prepare would redirect pk -> id: the shared ring by a side door). */
static int ja_open_adopt(ImgRec* r, uint64_t pk, uint64_t id, uint64_t legacy) {
  int st, pr;
  s_key = pk;
  st = ja_open_bound(r);
  if (st == JA_OK && s_j.stale) st = ja_stale_clear(r);       /* B498: only at the file's own key, never inside ja_probe */
  if (st != JA_OK || s_j.ring != 0 || id == pk) return st;
  pr = ja_probe(r, id);
  if (pr == 0 && legacy && legacy != id) pr = ja_probe(r, legacy);
  if (pr == 1) { if (legacy && s_key == legacy) ja_event("gb: continuing the old-key journal (a redirect follows)", 0); return JA_OK; }
  if (pr < 0) { r->j = 0; r->state = IREC_OFF; return pr == -1 ? JA_FOREIGN : JA_ERROR; }   /* as a failed open: never bound */
  s_key = pk;                                               /* nothing adopted: a fresh ring under the file's own key */
  return ja_open_bound(r);
}

int jrnapp_open(ImgRec* r, uint8_t* save, int slot, const uint8_t* sb2, bool frlg, bool write_ok, const char* path) {
  uint64_t id;
  if (!r) return JA_OFF;
  memset(r, 0, sizeof *r);
  s_r = r; s_state = JA_OFF; s_ev_new = 0;
  s_own.path = path; s_own.st = JA_OWN_NONE; s_own.other = 0; s_own.tries = 0; s_own.adopt = 0; s_rest.pdp = 0; s_rest.wip = 0;
  s_ai.save = save; s_ai.slot = slot;
  if (!write_ok || !save || !sb2 || slot < 0) return JA_OFF;   /* Everdrive / hack ROM / no image: never opens, never says "recorded" */
  id = ja_key(sb2, frlg);
  return ja_open_adopt(r, ja_pkey(id), id, 0);
}

/* Slice 4: a Game Boy image. `key` = gb_journal_key() of the loaded save's identity; `cap` = the Settings retention cap in
 * segments (0 = the engine default). Everdrive / read-only: never opens. `legacy` = see jrnapp_open_gb_compat (0 = none). */
static int ja_open_gb(ImgRec* r, uint8_t* img, uint64_t key, uint64_t legacy, uint8_t cap, bool write_ok, const char* path) {
  if (!r) return JA_OFF;
  memset(r, 0, sizeof *r);
  s_r = r; s_state = JA_OFF; s_ev_new = 0;
  s_own.path = path; s_own.st = JA_OWN_NONE; s_own.other = 0; s_own.tries = 0; s_own.adopt = 0; s_rest.pdp = 0; s_rest.wip = 0;
  s_ai.save = img; s_ai.slot = -1;
  if (!write_ok || !img) return JA_OFF;
  s_j.max_segs = cap;                                       /* ja_do_open reads it (the engine clamps to 16, 0 = default) */
  return ja_open_adopt(r, ja_pkey(key), key, legacy);
}

int jrnapp_open_gb(ImgRec* r, uint8_t* img, uint64_t key, uint8_t cap, bool write_ok, const char* path) {
  return ja_open_gb(r, img, key, 0, cap, write_ok, path);
}

/* #308: the Game Boy open with the OLD-key compatibility duty. `key` = gb_journal_key() (new), `legacy` = gb_journal_key_legacy()
 * (the key every earlier build used; equal to `key` for names without a '9', 0 = none). Under P470-HIST the file's directory key is
 * pkey(key) and the older journals are probed through ja_open_adopt in the order identity key, then `legacy`, by the one rule
 * ja_adoptable (owner SAME, or NONE and this image can undo there; OTHER never). MECHANISM = REDIRECT (the engine's own .pdr, the
 * one an identity edit writes), never a copy or a rename: an adopted journal keeps s_key = the old directory key, so the next
 * safe moment (jrnapp_prepare_key(r, key)) claims it (owner record, then the redirect pkey -> old directory). */
int jrnapp_open_gb_compat(ImgRec* r, uint8_t* img, uint64_t key, uint64_t legacy, uint8_t cap, bool write_ok, const char* path) {
  return ja_open_gb(r, img, key, legacy, cap, write_ok, path);
}

/* Settings > Clear history: delete this save's slot files + directory (rumble paused; Omega-only is the caller's gate),
 * then reopen the journal EMPTY under `cap` and keep recording from the image as it is now. Redirect files stay (a later
 * identity that redirects here just starts a new directory). Returns the files removed or a negative JRN_E_*; a failed
 * delete may have removed SOME slot files, so it turns the journal off and reads ERROR (a half ring must never be misread as a
 * history); a failed reopen does the same (never claims what is not recorded). */
int jrnapp_clear(ImgRec* r, uint8_t cap) {
  int n, rc;
  if (!r || !r->j || s_state != JA_OK || s_j.readonly) return JRN_E_ARG;
  rmbl_pause();
  n = jrnfs_clear_key(JA_ROOT, s_j.key);
  rmbl_resume();
  if (n < 0) { ja_event("clear history failed", n); r->j = 0; r->state = IREC_OFF; s_state = JA_ERROR; return n; }
  s_j.max_segs = cap;
  r->state = IREC_OK; r->lost = 0; r->epoch = 0; r->epoch_seen = 0; r->mask = 0; r->depth = 0; r->name = 0;
  rmbl_pause();
  rc = ja_do_open(r);
  rmbl_resume();
  if (rc != JRN_OK) { r->j = 0; r->state = IREC_OFF; s_state = JA_ERROR; ja_event("re-open after clear failed", rc); return rc; }
  s_saved = jrn_cursor(&s_j);
  s_own.st = JA_OWN_NONE; s_own.other = 0; s_own.tries = 0; s_own.adopt = 0;   /* the owner went with the history: the next flush rewrites it (F3) */
  s_rest.pdp = 0;                                                                /* B490b R3: so does the path record (.pdp): the next rest point after the new ring writes it */
  return n;
}

/* Drop the recorder (the session it was bound to is over): nothing is written, the state reads OFF. */
void jrnapp_close(ImgRec* r) {
  if (r) { r->j = 0; r->state = IREC_OFF; r->depth = 0; r->mask = 0; }
  s_state = JA_OFF;
  s_ai.save = 0; s_ai.slot = 0;
  s_own.path = 0; s_own.st = JA_OWN_NONE; s_own.other = 0; s_own.adopt = 0; s_rest.pdp = 0; s_rest.wip = 0;
}

bool jrnapp_start_failed(const ImgRec* r) { return jrnapp_state(r) == JA_ERROR; }

int jrnapp_state(const ImgRec* r) {
  if (s_state != JA_OK) return s_state;
  if (!r || !r->j) return JA_OFF;
  if (r->state == IREC_STOPPED) return JA_STOPPED;
  if (r->state == IREC_GAP) return JA_GAP;
  return r->state == IREC_OK ? JA_OK : JA_OFF;
}

/* #339: read-only -- did a failed write/apply-verify latch the engine (j->stopped)? A stopped journal refuses every later verb
 * (JRN_E_STOPPED), so no second undo/redo press can follow. jrnapp_state() does NOT show it on the step path. */
bool jrnapp_stopped(void) { return s_j.stopped != 0; }

/* NEWROOT is set ONLY when the walk saw records (sc->have) and none matched; no records at all is JRN_ANCHOR_EMPTY (journal.c anchor_cursor). */
bool jrnapp_changed_outside(void) {
  return s_state == JA_OK && s_own.other == 0 && s_j.anchor == JRN_ANCHOR_NEWROOT && jrn_tip(&s_j) == 0;
}

uint32_t jrnapp_cursor(void) { return jrn_cursor(&s_j); }
uint32_t jrnapp_tip(void) { return jrn_tip(&s_j); }

bool jrnapp_first_fill_owed(void) { return s_r && s_r->j && s_state == JA_OK && !s_j.ring; }

/* An identity edit (trainer rename / TID / SID / gender) moves the key: a redirect keeps the history. */
static void ja_redirect_key(uint64_t nk) {
  int rc;
  if (nk == s_key) return;
  rc = jrn_redirect_write(&jrn_fatfs, JA_ROOT, nk, s_j.key);
  if (rc == JRN_OK) s_key = nk; else ja_event("redirect write failed", rc);
}

/* B579: 1 = the next clean-up would drop the part the cursor or the card's .sav sits in: the drop waits until a new step finds no room. */
static int ja_waits(void) {
  if (s_j.seg_last != s_j.tail_seg) return 0;                /* a spare exists: nothing would be dropped */
  if ((s_j.cursor || s_j.tip) && jrn_drops_next(&s_j, s_j.cursor)) return 1;
  if (s_saved) return jrn_drops_next(&s_j, s_saved);
  return s_j.anchor == JRN_ANCHOR_MATCH && s_j.seg_first == 1u && jrn_drops_next(&s_j, 0);   /* the .sav is the very start */
}

static int ja_prepare(ImgRec* r, uint64_t nk, bool have_key) {
  int rc;
  if (!r || !r->j || s_state != JA_OK || s_j.readonly || s_j.stopped) return 0;
  rmbl_pause();
  s_rest.waits = (uint8_t)ja_waits();                        /* remembered: only a drop owed by a save or an open may run later */
  rc = s_rest.waits ? jrn_prepare_first(&s_j) : jrn_prepare(&s_j);
  if (rc == JRN_OK && have_key && s_own.adopt && nk != s_key) {
    /* Adopted older journal: the owner record FIRST, then the redirect. A cut between them leaves a journal only this file can
     * re-adopt (SAME); the reverse order would leave a redirect with no owner that the next byte copy could adopt (NONE). */
    if (!ja_own_gate()) { rmbl_resume(); return JRN_E_IO; }
    s_own.adopt = 0;
  }
  if (rc == JRN_OK && have_key) ja_redirect_key(nk);
  rmbl_resume();
  if (rc != JRN_OK) {                                        /* no tail segment: recording cannot work this session */
    ja_event("prepare failed, journal off", rc);
    if (!s_j.tail_seg) { r->j = 0; r->state = IREC_OFF; s_state = JA_ERROR; }
  }
  return rc;
}

int jrnapp_prepare(ImgRec* r, const uint8_t* sb2, bool frlg) {
  return ja_prepare(r, sb2 ? ja_pkey(ja_key(sb2, frlg)) : 0u, sb2 != 0);
}

/* Slice 4: the same safe-moment work for a Game Boy image; `key` = gb_journal_key() of the CURRENT identity (a trainer
 * rename / ID edit moves it: the redirect keeps the history). */
int jrnapp_prepare_key(ImgRec* r, uint64_t key) { return ja_prepare(r, ja_pkey(key), true); }

/* B490a: what the app calls at an open, a rest point and Clear history. While the ring's first fill is still owed (nothing was ever
 * recorded for this file) it does NOTHING: the ring is made by the first recorded step (jrnapp_fill_flush), so a save that is only
 * viewed leaves no 1.1 MB history on the card. Every other state (an existing ring, an adopted journal) runs the plain prepare. */
int jrnapp_prepare_live(ImgRec* r, const uint8_t* sb2, bool frlg) {
  if (jrnapp_first_fill_owed()) return 0;
  return jrnapp_prepare(r, sb2, frlg);
}
int jrnapp_prepare_live_key(ImgRec* r, uint64_t key) {
  if (jrnapp_first_fill_owed()) return 0;
  return jrnapp_prepare_key(r, key);
}

/* The funnel's chain hook (z9, D10): a step beyond one record, recorded straight to the tail segment as a chain. Rumble paused for the card
 * transfers (this can retire + re-activate the spare, or make one); a card error stops recording exactly as a failed flush does. */
static int jrnapp_chain(const char* name, int crossed, const JrnBlk* blk, uint8_t nblk) {
  int rc;
  if (!s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  rmbl_pause();
  if (!ja_own_gate()) { rmbl_resume(); return JRN_E_IO; }     /* the owner record lands before the first record of the session */
  rc = jrn_chain_record(&s_j, name, crossed, blk, nblk);
  rmbl_resume();
  if (rc != JRN_OK && rc != JRN_NOOP && rc != JRN_E_TOOBIG && rc != JRN_E_FULL && rc != JRN_E_DIVERGED) ja_event("chained step failed", rc);
  if (s_j.stopped) s_r->state = IREC_STOPPED;                 /* the UI must never say "recorded" again */
  return rc;
}

int jrnapp_flush(void) {
  int rc;
  if (!s_r || !s_r->j || s_state != JA_OK) return 0;
  if (!jrn_pending(&s_j)) return 0;
  rmbl_pause();                                              /* no motor on the cart bus mid-transfer */
  if (!ja_own_gate()) { rmbl_resume(); return JRN_E_IO; }    /* the owner record lands before the first record of the session */
  rc = jrn_flush(&s_j);
  rmbl_resume();
  if (rc) {
    ja_event("flush failed", rc);
    if (s_j.stopped) s_r->state = IREC_STOPPED;              /* the UI must never say "recorded" again */
  }
  return rc;
}

/* B579: a flush; when it (or `need`: a chained step) found no room because the drop is waiting, the drop runs now, then the flush again. */
int jrnapp_flush_room(bool need) {
  int rc = jrnapp_flush();
  if ((!need && rc != JRN_E_FULL) || !s_r || !s_r->j || s_state != JA_OK || s_j.stopped || !s_rest.waits) return rc;
  rmbl_pause(); rc = jrn_prepare(&s_j); rmbl_resume();
  if (rc) { ja_event("no room, drop failed", rc); return rc; }
  s_rest.waits = 0;
  return jrnapp_flush();
}

/* The funnel's flush hook (B490a). The funnel calls it when a record is refused JRN_E_NOSEG (no ring yet: the first recorded step) and
 * when a record is refused FULL. For the first it makes the ring first (the fresh key: no adoption, no redirect to write), then flushes.
 * A fill that put the journal OFF returns its rc: the step is lost, never recorded into nothing (F8). */
static int jrnapp_fill_flush(void) {
  if (jrnapp_first_fill_owed()) {
    int rc = ja_prepare(s_r, s_key, true);
    if (rc != JRN_OK && (!s_r || !s_r->j)) {
      int n; rmbl_pause(); n = jrnfs_clear_key(JA_ROOT, s_j.key); rmbl_resume();   /* B493: a failed FIRST fill (fresh key, nothing adopted) gives its clusters back */
      if (n < 0) ja_event("first fill: give-back failed", n);
      return rc;
    }
  }
  return jrnapp_flush_room(!jrn_pending(&s_j));   /* nothing pending: a chained step found no place */
}

void jrnapp_idle(void) {
  if (s_r && s_r->j && jrn_flush_wanted(&s_j)) (void)jrnapp_flush();
}

void jrnapp_log_events(ImgRec* r) {
  if (r && r->last_what) {
    log_line("journal: %s (rc %d)", r->last_what, r->last_rc);
    r->last_what = 0;
  }
  if (s_ev_new) {
    s_ev_new = 0;
    log_line("journal: %s (rc %d, state %d)", s_ev_what ? s_ev_what : "?", s_ev_rc, (int)s_state);
  }
}

/* ---- load-time re-apply ----------------------------------------------------------------------------- */
/* B567 f7: TAKE ITEM then GIVE ITEM is one move of an item.
 * B570: how many transfers are open below this step, going DOWN the parent chain: a Give opens one, its Take closes it; a Swap keeps the count, but a Swap met
 * with none open was the last step of one (the hand was lost at a close). */
static uint32_t ja_item_depth(uint32_t d, const char* name) {
  if (strcmp(name, "Give item") == 0) return d + 1u;
  if (strcmp(name, "Take item") == 0) return d ? d - 1u : 0u;
  return (!d && strcmp(name, "Swap item") == 0) ? 1u : d;
}

/* #406: the re-apply must never end on the OLDER half of a swap whose newer half is not on the card. A swap is two drops (drop 1 = the step named "Swap", #314a; the
 * displaced mon sits only in the RAM hand until drop 2, a "Box move"/"Party add"): re-applying drop 1 alone deletes the displaced mon from the image. The step named
 * "Swap" (Gen-3, ANY shape: plain or a chain head -- mGBA found that an unprimed save's drop 1 is a chain, written straight to the card) IS the older half by
 * construction -- every pair/chain link below the newest carries it -- so a trailing run of them (the newest `av` re-appliable steps, walked back from the tip) has no
 * partner on the card and is cut. *cut = how many. Game Boy images never carry the name. B567 f8: a "Take item" / "Swap item" with no give after it is the same
 * half: the item was in the RAM hand, so re-applying it alone would leave the item on no Pokemon.
 * B570-D: all != 0 (the card lacks recorded steps: the load's offer is open, or a transfer lies above) also cuts from the lowest Take / "Swap item" with no Give
 * above it, however many edits lie on top: every step rests on the one below it. all == 0 is the trailing run only, so undo and redo within one session are as
 * before; a trailing "Swap item" is cut down to and including its own Take (`open`). */
static int ja_cut_walk(uint32_t from, uint32_t av, uint32_t total, int all, uint32_t* cut) {
  JrnRec w;
  uint32_t t = from, idx = total, n = 0, c = 0, d = 0;
  int rc, open = 0;
  *cut = 0;
  if (s_ai.slot < 0 || !av || av > total) return 0;
  while (idx > av) {                                          /* from the tip down to the newest re-appliable step */
    if (!t) return JRN_E_DIVERGED;
    rc = jrn_find(&s_j, t, &w);
    if (rc) return rc;
    t = w.parent; idx--;
  }
  while (n < av) {
    if (!t) return JRN_E_DIVERGED;
    rc = jrn_find(&s_j, t, &w);
    if (rc) return rc;
    int step = w.kind == JRN_KIND_STEP;   /* a CHAIN head counts too: a swap's drop 1 beyond one record (an unprimed save) is written straight to the card, so it is the usual lone half */
    if (step && ((!d && (strcmp(w.name, "Take item") == 0 || strcmp(w.name, "Swap item") == 0)) || (n == c && strcmp(w.name, "Swap") == 0))) { c = n + 1u; d = 0; open = strcmp(w.name, "Swap item") == 0; }
    else if (!all && !open) break;
    else if (step) d = ja_item_depth(d, w.name);
    n++; t = w.parent;
  }
  *cut = c;
  return 0;
}
static int ja_cut_tail(uint32_t av, uint32_t total, uint32_t* cut) { return ja_cut_walk(jrn_tip(&s_j), av, total, jrn_offer(&s_j) || av < total, cut); }

/* How many recorded steps the load holds back (0 = none, or a read fault). */
static uint32_t ja_held(uint32_t* total) {
  uint32_t av = 0, cut = 0;
  *total = 0;
  if (!s_r || !s_r->j || s_state != JA_OK || s_own.other) return 0;           /* 4250: another file's steps are never discarded from here */
  if (jrn_redo_info(&s_j, &av, total, 0) < 0 || ja_cut_tail(av, *total, &cut) != 0) return 0;
  return cut;
}
static uint32_t EWRAM_BSS s_held;                             /* what the last jrnapp_offer held back: the dialog asks for it without a second walk of the card */
uint32_t jrnapp_held(void) { return s_held; }

/* How many trailing half-swap steps the offer is holding back (0 = none). Only meaningful after jrnapp_offer returned 0: the load turns it into the "cut off" note. */
uint32_t jrnapp_cutoff(void) {
  uint32_t total, cut;
  if (!s_r || !s_r->j || s_state != JA_OK) return 0;
  if (jrn_tip(&s_j) == jrn_cursor(&s_j) && !jrn_offer(&s_j)) return 0;       /* the same test as jrnapp_offer, spelled differently on purpose: host_g3_stage_sites_test mutates the offer's line */
  cut = ja_held(&total);
  return cut == total ? cut : 0;   /* only when the cut is ALL there is: an offer that read 0 under a fault must not discard real steps */
}

uint32_t jrnapp_offer(uint32_t* avail, char stop[25]) {
  JrnRec st;
  uint32_t av = 0, total = 0, cut = 0;
  int rc;
  s_held = 0;
  if (avail) *avail = 0;
  if (stop) stop[0] = 0;
  if (!s_r || !s_r->j || s_state != JA_OK || s_own.other) return 0;   /* 4250: the history belongs to another file: no offer */
  if (!jrn_offer(&s_j) && jrn_tip(&s_j) == jrn_cursor(&s_j)) return 0;   /* an UNDONE tail (cursor < tip) is offered too */
  memset(&st, 0, sizeof st);
  rc = jrn_redo_info(&s_j, &av, &total, &st);
  if (rc < 0 || !total) return 0;
  if (ja_cut_tail(av, total, &cut) != 0) return 0;                  /* a read fault: no offer THIS load (never a half swap, never the crossed "A forgets" dialog); the next load asks again */
  s_held = cut; av -= cut; total -= cut;
  if (!total) return 0;
  if (avail) *avail = av;
  if (stop && rc == 1) { memcpy(stop, st.name, 24); stop[24] = 0; }
  return total;
}

/* ---- B487: the redo walk (History jump toward the tip, and the load-time re-apply) ------------------------------------------
 * jrn_redo found the child above the cursor by walking from the tip every time (D hops a step: N steps cost N*D locates). This walks tip ->
 * cursor ONCE per pass, keeping every 64th seq in a 64-entry ring (the 64 blocks nearest the cursor survive); then per block, cursor side
 * first, it collects <= 64 seqs from the block's checkpoint down and redoes them cursor-side first with jrn_redo_child (which does not scan).
 * About D + 2N locates per pass. More than 4,096 steps behind the cursor: the next pass takes the next 4,096.
 * It stops exactly like the loops it replaces: `room` reached -> JRN_NOOP; the cursor on `target` -> 0; the tip reached first -> JRN_NOOP (the
 * redo of jrnapp_step at the tip); any other rc stops and is returned. *moved = steps applied (a TORN step counts for the jump).
 * Policy (the two callers differ): per_step_full_retry 1 = flush and retry JRN_E_FULL once PER STEP (jrnapp_step), 0 = once in TOTAL
 * (jrnapp_reapply). torn_is_ok 1 = the jump's: a TORN step is counted, `nm` = "partial step", JRN_E_TORN returned; 0 = the re-apply's:
 * JRN_E_TORN returned, not counted. Either way the image is PARTIAL: the next recorded step is a floor (img_rec_cross). */
#define JA_CK 64u
#define JA_CAP 4096u
/* The half-move marks of one run of steps (a History jump, the load's re-apply): bit j = "resting after j steps of this run is inside a move". A swap: resting on
 * "Swap" (a monster on nobody). An item: an open Take..Give span (the item on nobody), counted as the run goes, so an edit between the two is inside too. Kept as
 * the run goes, because a card whose reads have died cannot be asked for a name afterwards. */
static void ja_rest_mark(uint32_t j, uint32_t span, const char* name);
static int ja_leave_half(int dir, int* n);
/* ja_item_depth for a run that goes UP the history (oldest first). */
static uint32_t ja_item_depth_up(uint32_t d, const char* name) {
  if (strcmp(name, "Take item") == 0) return d + 1u;
  if (strcmp(name, "Give item") == 0) return d ? d - 1u : 0u;
  return (!d && strcmp(name, "Swap item") == 0) ? 1u : d;
}
static int ja_redo_step(uint32_t child, int* retried, int per_step, int torn_is_ok, char nm[25], uint32_t* span, uint32_t at) {
  JrnRec rec;
  int rc;
  if (per_step) *retried = 0;
  rc = jrn_redo_child(&s_j, &s_r->img, child, &rec);
  if (rc == JRN_E_FULL && !*retried) { *retried = 1; (void)jrnapp_flush(); rc = jrn_redo_child(&s_j, &s_r->img, child, &rec); }
  if (rc == JRN_E_TORN) {                                    /* a chained step failed AND its rollback failed (z9): the image holds part of it */
    img_rec_cross(s_r);
    ja_event(torn_is_ok ? "redo: chain rollback failed, image PARTIAL" : "re-apply: a chain's rollback failed, image PARTIAL", rc);
    if (torn_is_ok) memcpy(nm, "partial step", 13);
    return JRN_E_TORN;
  }
  if (rc != JRN_OK && (rc != JRN_NOOP || !torn_is_ok)) ja_event(torn_is_ok ? "redo refused" : "re-apply stopped", rc);
  if (rc == JRN_OK) { *span = ja_item_depth_up(*span, rec.name); ja_rest_mark(at, *span, rec.name); }
  return rc;
}

static int __attribute__((noinline)) ja_redo_walk(uint32_t target, uint32_t room, int per_step_full_retry, int torn_is_ok, int* moved, char nm[25]) {
  uint32_t ck[JA_CK], blk[JA_CK];
  uint32_t limit = torn_is_ok ? JA_CAP : 0xFFFFFFFFu;        /* the jump's old loop gave up after 4,096 steps (rc 0 -> JRN_E_NOTHING); the re-apply is bounded by its count */
  uint32_t span = 0;
  int n = 0, retried = 0, rc;
  *moved = 0;
  for (;;) {                                                 /* one pass per iteration */
    JrnRec w;
    uint32_t cur0 = jrn_cursor(&s_j), t = jrn_tip(&s_j), d = 0, b, bmax, nb, first, last, m, open = 0, cut_open = 0;
    int i;
    if (cur0 == target) return 0;
    if ((uint32_t)n >= room || cur0 == t) return JRN_NOOP;
    if ((uint32_t)n >= limit) return 0;
    for (;;) {                                               /* tip -> the cursor's child: one locate per hop */
      if (!t) return JRN_E_DIVERGED;                         /* the tip is not below the cursor */
      if (d >= JRN_WALK_MAX) return JRN_E_LOOP;
      rc = jrn_find(&s_j, t, &w);
      if (rc) return rc;
      if (d % JA_CK == 0) ck[(d / JA_CK) % JA_CK] = t;
      d++;
      if (torn_is_ok && !n) {                                /* B570: a History jump may not END inside a transfer (these steps stay unapplied above its stop) */
        if (t == target) cut_open = open;
        open = ja_item_depth(open, w.name);
        if (w.crossed && t <= target) cut_open = open;       /* the redo stops below this one */
      }
      if (w.parent == cur0) break;
      t = w.parent;
    }
    if (cut_open) { memcpy(nm, "Give item", 10); return JRN_E_CROSSED; }   /* before anything moves */
    bmax = (d - 1u) / JA_CK;                                 /* block b = hops [64b, 64b+63] from the tip; the highest block touches the cursor */
    nb = bmax + 1u > JA_CK ? JA_CK : bmax + 1u;
    for (b = bmax; nb; b--, nb--) {
      first = b * JA_CK;
      last = first + JA_CK - 1u;
      if (last > d - 1u) last = d - 1u;
      m = last - first + 1u;
      t = ck[b % JA_CK];
      for (i = 0; (uint32_t)i < m; i++) {
        blk[i] = t;
        rc = jrn_find(&s_j, t, &w);
        if (rc) return rc;
        t = w.parent;
      }
      for (i = (int)m - 1; i >= 0; i--) {                    /* the cursor-side seq first */
        rc = ja_redo_step(blk[i], &retried, per_step_full_retry, torn_is_ok, nm, &span, (uint32_t)n + 1u);
        if (rc == JRN_E_TORN && torn_is_ok) { n++; *moved = n; return rc; }
        if (rc != JRN_OK) return rc;
        n++;
        *moved = n;
        if (jrn_cursor(&s_j) == target) return 0;
        if ((uint32_t)n >= room) return JRN_NOOP;
        if ((uint32_t)n >= limit) return 0;
      }
    }
  }
}

int jrnapp_reapply(void) {
  uint32_t av = 0, total = 0, cut = 0;
  char nm[25];
  int rc, n = 0;
  if (!s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  rc = jrn_redo_info(&s_j, &av, &total, 0);
  if (rc < 0) return rc;
  const bool alone = av == total;                              /* B570-D: nothing recorded lies above the re-appliable steps (no transfer) */
  if (ja_cut_tail(av, total, &cut) != 0) return JRN_E_IO;      /* #406: never re-apply a swap's older half without its partner; a fault: nothing applied, NOTHING discarded */
  av -= cut;
  rc = ja_redo_walk(0xFFFFFFFFu, av, 0, 0, &n, nm);          /* av steps, no target (the offer's own count is the stop); JRN_NOOP at `room` is the normal end */
  if (rc == JRN_E_TORN) return JRN_E_TORN;                   /* NOT a count: the caller re-derives its copies AND says the image is partial */
  if (rc == JRN_NOOP && (uint32_t)n == av) rc = 0;
  if (rc < 0) { const int left = ja_leave_half(1, &n); if (left) return left; }   /* stopped inside a move: back out, or say so */
  if (cut && alone && (uint32_t)n == av) jrnapp_decline();    /* #406: the held-back half is thrown away (marked discarded): redo / the next load never offers a lone half. B570-D: with a transfer above, nothing is discarded (the dialog named only the held-back steps) */
  return (n == 0 && rc < 0) ? rc : n;
}

void jrnapp_decline(void) {
  int rc;
  if (!s_r || !s_r->j || s_state != JA_OK) return;
  rc = jrn_mark_discarded(&s_j);
  if (rc == JRN_E_FULL) { (void)jrnapp_flush(); rc = jrn_mark_discarded(&s_j); }
  if (rc != JRN_OK) { ja_event("discard marker failed", rc); return; }
  (void)jrnapp_flush();
}

void jrnapp_after_discard(ImgRec* r) {
  int rc;
  if (!r || !r->j || s_state != JA_OK || s_j.stopped) return;
  if (r->depth) r->depth = 0;
  r->mask = 0;
  (void)jrnapp_flush();                                      /* the thrown-away steps stay in the history, marked */
  if (s_j.stopped) return;
  rmbl_pause();
  rc = ja_do_open(r);                                        /* re-anchor against the restored card image */
  rmbl_resume();
  if (rc != JRN_OK) { ja_event("re-open after discard failed", rc); r->j = 0; r->state = IREC_OFF; s_state = JA_ERROR; return; }
  s_saved = jrn_cursor(&s_j);                                /* the card holds the restored image */
  jrnapp_decline();
}

void jrnapp_step_name(uint32_t seq, char out[25]) {
  JrnRec rec;
  out[0] = 0;
  if (!s_r || !s_r->j) return;
  if (jrn_find(&s_j, seq, &rec) == 0) { memcpy(out, rec.name, 24); out[24] = 0; }
}

/* ---- slice 3: undo / redo / history (design D5/D7) ----------------------------------------------------- */
void jrnapp_mark_saved(void) {
  if (s_r && s_r->j && s_state == JA_OK) s_saved = jrn_cursor(&s_j);
}

/* One undo (dir < 0) or redo (dir > 0) through the engine's cursor rule. A full pending buffer flushes once and
 * retries. Returns JRN_OK (name = the step, "" when unknown) or a JRN_E_* / JRN_NOOP: nothing was patched unless 0. */
/* child, for a redo: the step directly above the cursor, already found by the caller's walk, so the engine does not scan down from the tip
 * again (jrn_redo_child refuses a child whose parent is not the cursor); 0 = walk as before.
 * child, for an undo: non-zero = a later step of a group whose first step already flushed the pending records. No flush here: a card fault
 * while writing the cursor note mid-group would stop the journal and the rollback with it, leaving the item on nobody. */
static int ja_step(int dir, uint32_t child, char name[25]) {
  JrnRec rec;
  int rc, retried = 0;
  if (name) name[0] = 0;
  if (!s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  if (s_r->depth) return JRN_E_STATE;                        /* a scope is open: a staged copy is mid-edit */
  memset(&rec, 0, sizeof rec);
  /* DEVIATION FROM THE BRIEF (isolated in its own commit, one line to revert): the engine pops a still-PENDING record on
   * undo with no SD I/O, which throws the redo target away -- and a swap is TWO drops, so with the first drop on disk and
   * the second pending an undo/redo round trip lands on the half-swap (the displaced mon in nobody's hands, 29/30) with
   * no way to redo the second half. One verified flush before an undo keeps every step redoable. */
  if (dir < 0 && !child && jrn_pending(&s_j)) {
    rc = jrnapp_flush();
    if (rc == JRN_E_IO && jrn_pending(&s_j)) return rc;      /* B572: the step is still only in RAM: undoing it would throw it away. The next press tries again. */
  }
  for (;;) {
    rc = dir < 0 ? jrn_undo(&s_j, &s_r->img, &rec)
         : child ? jrn_redo_child(&s_j, &s_r->img, child, &rec) : jrn_redo(&s_j, &s_r->img, &rec);
    if (rc == JRN_E_FULL && !retried) { retried = 1; (void)jrnapp_flush(); continue; }
    break;
  }
  /* #319 RULING: recording while the PARTIAL latch is set is SAFE AND WANTED -- do NOT refuse records on a latched image.
   * (1) the epoch crosses on TORN (here and in jrnapp_reapply) so the NEXT record is a floor: offer/redo stop before it
   * (journal_undo.c); (2) re-apply memcmp-verifies every byte against the image it was recorded over (span_walk,
   * journal_undo.c:49-52) and stops DIVERGED, never patching; (3) GB relatches its baseline (gb_relatch), so only the user's
   * own edit is recorded. Refusing would strip undo coverage from the user's post-partial edits for no safety gain. The
   * latch clears only on a FULL-image discard (app_discard_staged's short-read predicate, #319) or a fresh load. */
  if (rc == JRN_E_TORN) {                                    /* z9: a chained undo/redo failed part way and its rollback failed too: the image is PARTIAL */
    img_rec_cross(s_r);                                      /* floor: the next recorded step is crossed, so a later re-apply stops before it */
    ja_event(dir < 0 ? "undo: chain rollback failed, image PARTIAL" : "redo: chain rollback failed, image PARTIAL", rc);
    if (name) memcpy(name, "partial step", 13);              /* #303's contract: JRN_OK + a distinct name, the caller re-derives its copies */
    return JRN_OK;
  }
  if (rc == JRN_OK && name) { memcpy(name, rec.name, 24); name[24] = 0; }
  if (rc == JRN_E_CROSSED && name) {                         /* name the floor: undo stops AT the cursor's step, redo BEFORE the next crossed one */
    if (dir < 0) jrnapp_step_name(jrn_cursor(&s_j), name);
    else {
      uint32_t av = 0, tot = 0;
      if (jrn_redo_info(&s_j, &av, &tot, &rec) == 1) { memcpy(name, rec.name, 24); name[24] = 0; }
    }
  }
  if (rc != JRN_OK && rc != JRN_NOOP) ja_event(dir < 0 ? "undo refused" : "redo refused", rc);
  return rc;
}

int jrnapp_step(int dir, char name[25]) { return ja_step(dir, 0, name); }

/* ---- #303: a swap is two journal steps; the chords treat the pair as one -------------------------------------------
 * THE PREDICATE (derived from what the recorder writes, not guessed). A swap = two drops (pdna_box.c drop_held, SWAP tail):
 *   drop 1  step N  : the held mon X lands on the occupied PC slot B (slot B: Y -> X), the source slot A is cleared
 *                     (A: X -> 0), the displaced Y goes into the RAM hand (it is in NO image);
 *   drop 2  step N+1: Y is placed into an EMPTY slot C (C: 0 -> Y) -- by the A press (a "Box move" scope) or by the B put-
 *                     away (B482: one scoped "Box move" step, like the A press).
 * Both steps are named "Box move" and carry no other name or scope tag, so the NAME alone cannot pair them (two plain moves
 * in a row look identical). The SPANS can: step N+1 is a swap's second half iff, in the PC regions (sections 5..13,
 * 80-byte mon slots from byte 4 of the reassembled PC buffer):
 *   (1) N+1 is a plain step (not crossed), named "Box move", and N is its parent, also plain and "Box move";
 *   (2) N+1 touches exactly ONE mon slot, every BEFORE byte there is zero (an empty slot) and nothing outside the mon area;
 *   (3) N has exactly ONE REPLACED slot (a slot whose spans hold both a non-zero before byte and a non-zero after byte --
 *       a plain move into an empty slot has no such slot), and touches at most 4 slots;
 *   (4) wherever both are known (a byte inside a span of both), N's BEFORE bytes of the replaced slot equal N+1's AFTER bytes
 *       of its slot, with zero mismatches and at least JA_MATCH_MIN bytes compared.
 * Bytes outside every span are UNKNOWN (never assumed). The chord pairs only along the parent chain, so a floor between the
 * halves (a crossed record) fails (1) and the press behaves exactly as before. Gen-3 only: a Game Boy image has no 80-byte
 * slots and its swaps are refused outright (the dialog says why), so a GB session never pairs. */
#define JA_PC_FIRST    5u
#define JA_PC_LAST    13u
#define JA_MON_BASE    4u
#define JA_MON_BYTES  80u
#define JA_MON_AREA   (14u * 30u * JA_MON_BYTES)
#define JA_PAIR_SLOTS  4u
#define JA_MATCH_MIN  48u
#define JA_REDO_HOPS  64u   /* redo walks tip -> cursor to find the next two steps; farther than this = no pairing, a plain redo */

typedef struct { uint8_t region; uint16_t off, len, before, after; } JaSpan;
typedef struct { int32_t slot; uint8_t ok; uint8_t after[JA_MON_BYTES]; uint8_t known[JA_MON_BYTES / 8u + 2u]; } JaSig;
/* EWRAM_BSS: the record read once (<= 512 B) + the newer half's signature (~100 B). No stack, no IWRAM. */
/* s_rec has one user at a time, in this order on a jump onto a branch (B578): the branch-end runs -> the cut walk (no s_rec) -> the fork
 * counts -> the sibling page -> the pair labels -> the half-move marks. Never two at once. */
static uint8_t EWRAM_BSS s_rec[JRN_REC_MAX] __attribute__((aligned(4)));   /* aligned: the History tree reads JrnKid / u32 views of it (#304) */
static JaSig   EWRAM_BSS s_sig;

/* See the declarations above ja_redo_step. */
_Static_assert(JA_CAP <= JRN_REC_MAX * 8u, "one half-move bit per step of a run");
static void ja_rest_mark(uint32_t j, uint32_t span, const char* name) {
  const uint8_t bit = (uint8_t)(1u << (j & 7u));
  if (j >= JA_CAP) return;
  if (span || strcmp(name, "Swap") == 0) s_rec[j >> 3] = (uint8_t)(s_rec[j >> 3] | bit);
  else                                   s_rec[j >> 3] = (uint8_t)(s_rec[j >> 3] & ~bit);
}
/* A card fault stopped a run: while it rests inside a move, take back the run's own last step. *n = the steps that stay. 0 = whole now; JRNAPP_E_HALF = a step
 * back failed, the image holds half a move; JRN_E_TORN = a step back was only partly applied. No card write between the steps (child=1 = an undo does not flush).
 * Gen-3 only: a Game Boy session records no swap. A run longer than JA_CAP (the re-apply has no cap) counts as inside one, and steps back to a marked point. */
static int __attribute__((noinline)) ja_leave_half(int dir, int* n) {
  char nm[25];
  for (; s_ai.slot >= 0 && *n > 0 && ((uint32_t)*n >= JA_CAP || (s_rec[*n >> 3] & (1u << (*n & 7)))); --*n) {
    if (ja_step(-dir, dir > 0 ? 1u : 0u, nm) != JRN_OK) return JRNAPP_E_HALF;
    if (strcmp(nm, "partial step") == 0) return JRN_E_TORN;
  }
  return 0;
}

static int ja_rec_load(const JrnSrc* src, const JrnRec* r) {
  if (!src || !r || r->len < JRN_REC_MIN || r->len > JRN_REC_MAX) return -1;
  return jrn_i_src_read(&s_j, src, 0, s_rec, r->len);
}

/* The next span of the record in s_rec: 0 ok, -1 malformed (never trust a length that leaves the record). */
static int ja_span_at(const JrnRec* r, uint16_t* pos, JaSpan* sp) {
  uint16_t end = (uint16_t)(r->len - 4u);
  if (*pos + JRN_SPAN_HDR > end) return -1;
  sp->region = s_rec[*pos];
  sp->off = jrn_rd16(s_rec + *pos + 2u);
  sp->len = jrn_rd16(s_rec + *pos + 4u);
  sp->before = (uint16_t)(*pos + JRN_SPAN_HDR);
  sp->after = (uint16_t)(sp->before + sp->len);
  if ((uint32_t)sp->after + sp->len > end) return -1;
  *pos = (uint16_t)(sp->after + sp->len);
  return 0;
}

/* Byte i of a span -> 0 = not a PC region (ignored), 1 = a mon byte (*slot, *q set), 2 = a PC byte outside the mon area. */
static int ja_mon_at(const JaSpan* sp, uint16_t i, uint32_t* slot, uint8_t* q) {
  uint32_t p;
  if (sp->region < JA_PC_FIRST || sp->region > JA_PC_LAST) return 0;
  p = (uint32_t)(sp->region - JA_PC_FIRST) * G3_SECTOR_DATA_SIZE + sp->off + i;
  if (p < JA_MON_BASE || p >= JA_MON_BASE + JA_MON_AREA) return 2;
  p -= JA_MON_BASE;
  *slot = p / JA_MON_BYTES; *q = (uint8_t)(p % JA_MON_BYTES);
  return 1;
}

/* A record that may be a pair's half: a plain step (not crossed, not a chain head: aux != 0 holds only part of the spans, D10) on a Gen-3 image.
 * The NEWER half is named "Box move" (the drop-2 scope: the A press and, since B482, the B put-away); the OLDER half carries the name drop_held's SWAP tail
 * gives it ("Swap", #314a) -- the name that separates a real swap from two same-shaped plain commits (the R1 mislabel). */
static int ja_plain_step(const JrnRec* r) {
  return s_ai.slot >= 0 && r->kind == JRN_KIND_STEP && !r->aux && !r->crossed;
}
/* #320: the NEWER (last) half is a "Box move" (a mon into an empty PC slot) OR a "Party add" (the displaced mon landing in the PARTY: pdna_main.c's party_place_held
 * ADD arm names that step, only that tail does). The name picks the signature maker: a Party add has no empty-slot rule and no PC slot. */
static int ja_party_step(const JrnRec* r) { return ja_plain_step(r) && strcmp(r->name, "Party add") == 0; }
static int ja_newer_eligible(const JrnRec* r) { return ja_plain_step(r) && (strcmp(r->name, "Box move") == 0 || strcmp(r->name, "Party add") == 0); }
static int ja_older_eligible(const JrnRec* r) { return ja_plain_step(r) && strcmp(r->name, "Swap") == 0; }

/* #406(b): a swap's pair just completed (the tip is a "Box move"/"Party add" whose parent is the "Swap") -- flush NOW (rumble-paused, verified), so the card holds the
 * whole swap instead of waiting for the next rest point. This shrinks the lone-half window; the offer's cut (ja_cut_tail) is the guarantee. Cheap: one tip lookup per step. */
void jrnapp_pair_flush(void) {
  JrnRec w;
  if (!s_r || !s_r->j || s_state != JA_OK || s_ai.slot < 0 || !jrn_pending(&s_j)) return;
  if (jrn_find(&s_j, jrn_tip(&s_j), &w) != 0 || !ja_newer_eligible(&w)) return;
  if (jrn_find(&s_j, w.parent, &w) != 0 || w.kind != JRN_KIND_STEP || strcmp(w.name, "Swap") != 0) return;   /* the cut's predicate: a CHAIN-shaped drop 1 (unprimed save) pairs too */
  (void)jrnapp_flush();
}

/* From the record in s_rec (the NEWER half): fill s_sig. Returns s_sig.ok = "this step adds one mon into ONE slot" -- an EMPTY one when need_empty (a swap's
 * last half), any one for a chained Swap (#314b: the displaced mon dropped on another occupied slot; the replaced slot's own pairing is ja_older_pairs's job). */
static int ja_sig_make(const JrnRec* r, int need_empty) {
  JaSpan sp;
  uint16_t pos = JRN_REC_HDR, i;
  uint32_t slot = 0;
  uint8_t sn, q = 0;
  int k;
  memset(&s_sig, 0, sizeof s_sig);
  s_sig.slot = -1; s_sig.ok = 1;
  for (sn = 0; sn < r->nspans; sn++) {
    if (ja_span_at(r, &pos, &sp)) { s_sig.ok = 0; return 0; }
    for (i = 0; i < sp.len; i++) {
      k = ja_mon_at(&sp, i, &slot, &q);
      if (k == 0) continue;
      if (k == 2) { s_sig.ok = 0; return 0; }
      if (s_sig.slot < 0) s_sig.slot = (int32_t)slot;
      else if ((uint32_t)s_sig.slot != slot) { s_sig.ok = 0; return 0; }
      if (need_empty && s_rec[sp.before + i] != 0) { s_sig.ok = 0; return 0; }   /* not an empty slot (the final Box move; a chained Swap replaces an occupied one) */
      s_sig.after[q] = s_rec[sp.after + i];
      s_sig.known[q >> 3] = (uint8_t)(s_sig.known[q >> 3] | (1u << (q & 7u)));
    }
  }
  if (s_sig.slot < 0) s_sig.ok = 0;
  return s_sig.ok;
}

/* #320: the signature of a PARTY landing (the record in s_rec, named "Party add"): the displaced mon's 100-byte party record, whose first 80 bytes ARE its box record
 * (box_to_party widens the box record; the prefix is byte-identical -- host-checked over species 1..411). Span-located, NO game knowledge: the landing's ONE SaveBlock1
 * span of >= 80 added bytes carries the record (the party count byte is its own 1-byte span, the dex flags sit in section 0), and its FIRST 80 added bytes are the
 * signature (all 80 known). A landing that touches a PC section, or holds two such spans, is not this shape. The empty-slot rule does NOT apply here (a stale party slot
 * may hold bytes); the Box move path keeps it through ja_sig_make(r, 1). */
#define JA_SB1_FIRST 1u
#define JA_SB1_LAST  4u
#define JA_PARTY_PREFIX JA_MON_BYTES
static int ja_sig_party(const JrnRec* r) {
  JaSpan sp;
  uint16_t pos = JRN_REC_HDR, i;
  uint8_t sn;
  int found = 0;
  memset(&s_sig, 0, sizeof s_sig);
  s_sig.slot = -1;
  for (sn = 0; sn < r->nspans; sn++) {
    if (ja_span_at(r, &pos, &sp)) return 0;
    if (sp.region >= JA_PC_FIRST && sp.region <= JA_PC_LAST) return 0;           /* a landing never touches the PC */
    if (sp.region < JA_SB1_FIRST || sp.region > JA_SB1_LAST || sp.len < JA_PARTY_PREFIX) continue;
    if (found) return 0;
    found = 1;
    for (i = 0; i < JA_PARTY_PREFIX; i++) {
      s_sig.after[i] = s_rec[sp.after + i];
      s_sig.known[i >> 3] = (uint8_t)(s_sig.known[i >> 3] | (1u << (i & 7u)));
    }
  }
  if (!found) return 0;
  s_sig.slot = -2; s_sig.ok = 1;
  return 1;
}
/* The signature of the NEWEST half of a group, by its name. */
static int ja_sig_newest(const JrnRec* r) { return ja_party_step(r) ? ja_sig_party(r) : ja_sig_make(r, 1); }

/* The record in s_rec is the OLDER half: does it pair with the newer half's signature in s_sig? (predicate 3 + 4) */
static int ja_older_pairs(const JrnRec* r) {
  struct { int32_t slot; uint8_t bnz, anz; } tab[JA_PAIR_SLOTS];
  JaSpan sp;
  uint16_t pos, i;
  uint32_t slot = 0, match = 0;
  uint8_t sn, q = 0, nt = 0, t, nrep = 0, rep = 0;
  int k;
  if (!s_sig.ok) return 0;
  memset(tab, 0, sizeof tab);
  pos = JRN_REC_HDR;
  for (sn = 0; sn < r->nspans; sn++) {
    if (ja_span_at(r, &pos, &sp)) return 0;
    for (i = 0; i < sp.len; i++) {
      k = ja_mon_at(&sp, i, &slot, &q);
      if (k != 1) continue;
      for (t = 0; t < nt && tab[t].slot != (int32_t)slot; t++) {}
      if (t == nt) { if (nt >= JA_PAIR_SLOTS) return 0; tab[nt].slot = (int32_t)slot; nt++; }
      if (s_rec[sp.before + i]) tab[t].bnz = 1;
      if (s_rec[sp.after + i]) tab[t].anz = 1;
    }
  }
  for (t = 0; t < nt; t++) if (tab[t].bnz && tab[t].anz) { nrep++; rep = t; }
  if (nrep != 1u) return 0;
  pos = JRN_REC_HDR;
  for (sn = 0; sn < r->nspans; sn++) {
    if (ja_span_at(r, &pos, &sp)) return 0;
    for (i = 0; i < sp.len; i++) {
      if (ja_mon_at(&sp, i, &slot, &q) != 1 || tab[rep].slot != (int32_t)slot) continue;
      if (!(s_sig.known[q >> 3] & (1u << (q & 7u)))) continue;
      if (s_rec[sp.before + i] != s_sig.after[q]) return 0;                    /* a mismatch refutes the pair outright */
      match++;
    }
  }
  return match >= JA_MATCH_MIN;
}

static void ja_label(char name[25], const char* suffix) {
  size_t n = strlen(name);
  if (n + strlen(suffix) <= 24u) memcpy(name + n, suffix, strlen(suffix) + 1u);
}

static void ja_relabel(char name[25], const char* suffix) {   /* swap the 4-char " x/y" tail a pair label put there */
  size_t n = strlen(name);
  if (n >= 4u && name[n - 4u] == ' ' && name[n - 2u] == '/') name[n - 4u] = 0;
  ja_label(name, suffix);
}

#define JA_GROUP_MAX 3u   /* a press takes at most Swap + Swap + Box move (#314b): a longer chain is taken in groups, never past the cap */

/* #322: the walk's reads. 0 = ok; 1 = the step is simply not a usable half (compacted away, malformed record -- a legitimate "no group"); JRN_E_IO = a read
 * FAULT, which the press must refuse (a fault read as "no group" would take a smaller group with a success toast, on a half state). */
static int ja_walk_locate(uint32_t seq, JrnRec* r, JrnSrc* s) {
  int rc = jrn_i_locate(&s_j, seq, r, s);
  return rc == 0 ? 0 : (rc == JRN_E_IO ? JRN_E_IO : 1);
}
static int ja_walk_load(const JrnSrc* src, const JrnRec* r) {
  int rc;
  if (!src || !r || r->len < JRN_REC_MIN || r->len > JRN_REC_MAX) return 1;
  rc = jrn_i_src_read(&s_j, src, 0, s_rec, r->len);
  return rc == 0 ? 0 : (rc == JRN_E_IO ? JRN_E_IO : 1);
}

/* The swap group whose NEWEST step is `newest` and whose steps all lie on its parent chain: 0 = none, 2 = Swap + Box move (#303), 3 = Swap + Swap + Box move
 * (#314b, only when max >= 3); a negative return is a read fault (JRN_E_IO, #322: the press is refused, nothing moves). Every link is byte-matched (the replaced bytes of the older step == the bytes the newer one adds, zero mismatches, >= JA_MATCH_MIN),
 * so two unrelated steps that merely carry the names never group: a Swap's displaced mon can only be placed by the NEXT drop, and the bytes say it was. One record
 * buffer, read in turn newest -> oldest: each older_pairs() runs against the signature of the step above it BEFORE that signature is replaced.
 * #321: every link must also be ADJACENT in sequence (older.seq + 1 == newer.seq): a real swap is two back-to-back commits, so a step with another branch's
 * records (an orphaned sibling, a cursor marker) between its seq and its parent's is two user actions that merely byte-match, and never pairs. */
static int ja_group_at(uint32_t newest, unsigned max, uint32_t* below) {
  JrnRec rm, rn, rp;
  JrnSrc sm, sn, sp;
  int rc;
  if (below) *below = 0;
  rc = ja_walk_locate(newest, &rm, &sm);
  if (rc) return rc < 0 ? rc : 0;
  if (below) *below = rm.parent;                              /* a plain step lands on its own parent: the caller need not locate it again */
  if (!ja_newer_eligible(&rm)) return 0;
  rc = ja_walk_load(&sm, &rm);
  if (rc) return rc < 0 ? rc : 0;
  if (!ja_sig_newest(&rm)) return 0;
  if (!rm.parent || rm.parent + 1u != newest) return 0;
  rc = ja_walk_locate(rm.parent, &rn, &sn);
  if (rc) return rc < 0 ? rc : 0;
  if (!ja_older_eligible(&rn)) return 0;
  rc = ja_walk_load(&sn, &rn);
  if (rc) return rc < 0 ? rc : 0;
  if (!ja_older_pairs(&rn)) return 0;
  if (below) *below = rn.parent;                              /* #325: the step an undo of this pair LANDS on */
  if (max < 3u || !rn.parent || rn.parent + 1u != rm.parent) return 2;
  rc = ja_walk_locate(rn.parent, &rp, &sp);
  if (rc) return rc < 0 ? rc : 2;
  if (!ja_older_eligible(&rp)) return 2;
  if (!ja_sig_make(&rn, 0)) return 2;                         /* s_rec still holds rn: its own signature, the chain link's newer side */
  rc = ja_walk_load(&sp, &rp);
  if (rc) return rc < 0 ? rc : 2;
  if (!ja_older_pairs(&rp)) return 2;
  if (below) *below = rp.parent;
  return 3;
}

/* How many steps does the NEXT chord press take (0 = one plain step; < 0 = a read fault, refuse -- #322)? dir < 0: the group at the cursor, newest-first; dir > 0: the group that BEGINS at the first
 * step toward the tip (c1): (c1,c2) when c2 is a Box move, (c1,c2,c3) when c3 is. The caller has flushed (an undo of a pending record pops it with no SD I/O:
 * see jrnapp_step). */
/* #325: *land (an undo only) = 1 when the step the press LANDS on is named "Swap" -- an applied older half whose partner the press undoes -- so the image is on a half swap.
 * It is resolved HERE, before anything moves: a read fault in the lookup is a refusal (JRN_E_IO, nothing moved), never a wrong toast. */
static int ja_land_swap(uint32_t landing, int* land) {
  JrnRec w;
  int rc;
  if (!landing) return 0;                                     /* the base image: nothing applied below */
  rc = jrn_find(&s_j, landing, &w);
  if (rc == JRN_E_IO) return rc;
  if (rc == 0 && strcmp(w.name, "Swap") == 0) *land = 1;
  return 0;
}
/* B570: `top` is a plain "Give item"/"Swap item": the span goes down to the Take that closes the count (two hands can nest), with any other edit inside it.
 * Returns its length in steps (*others = the steps in it that move no item), 0 when `top` ends no transfer, JRN_E_CROSSED when the whole span cannot be undone
 * (a chain, a floor, a lost or renumbered step, more than JA_REDO_HOPS): then NOTHING may be undone, one step alone would leave the item nowhere. <0 also = a
 * read fault. */
static int ja_item_run(uint32_t top, uint32_t* others) {
  JrnRec r;
  JrnSrc src;
  uint32_t d = 1;
  int n, rc;
  *others = 0;
  if (!top) return 0;
  rc = ja_walk_locate(top, &r, &src);
  if (rc) return rc < 0 ? rc : 0;
  if (!ja_plain_step(&r) || !ja_item_depth(0, r.name)) return 0;
  for (n = 2;; n++) {
    uint32_t was = d;
    if (!r.parent || r.parent + 1u != top || n > (int)JA_REDO_HOPS) return JRN_E_CROSSED;
    top = r.parent;
    rc = ja_walk_locate(top, &r, &src);
    if (rc) return rc < 0 ? rc : JRN_E_CROSSED;
    if (!ja_plain_step(&r)) return JRN_E_CROSSED;
    d = ja_item_depth(d, r.name);
    if (!d) return n;
    if (d == was && strcmp(r.name, "Swap item") != 0) (*others)++;
  }
}

/* A redo: c1 (the step just above the cursor) is a "Take item" -- the longest run on the way to the tip that begins there. */
static int ja_item_ahead(uint32_t c1, uint32_t* others) {
  uint32_t t, cur = jrn_cursor(&s_j), open = 0;
  JrnRec w;
  int n;
  for (t = jrn_tip(&s_j); t != cur; t = w.parent) {
    n = jrn_find(&s_j, t, &w);
    if (n) return n == JRN_E_IO ? n : 0;
    if (t == c1) return open ? JRN_E_CROSSED : 0;              /* a Give above closes this Take, but not as one press */
    if (!open && ja_item_depth(0, w.name)) {                   /* the top of an outermost transfer */
      n = ja_item_run(t, others);
      if (n == JRN_E_CROSSED) n = 0;
      if (n < 0 || (n && t + 1u == c1 + (uint32_t)n)) return n;
    }
    open = ja_item_depth(open, w.name);
  }
  return 0;
}

/* kid[] (a redo only): the steps found directly above the cursor, lowest first; all 0 on entry and on every early return, cap or fault. It is filled only
 * after the walk reached the cursor. Returns 1 = a plain redo whose step is not a "Swap": it cannot pair (a pair's older half is a "Swap") and it cannot be
 * the offer's cut tail (every step of that is a "Swap"), so the caller skips both checks. */
#define JA_AHEAD_TAKE 4   /* ja_chord_pair: a plain redo whose step is a "Take item" (the name is read in its walk: no extra card read) */
static int ja_chord_pair(int dir, int* land, uint32_t kid[3]) {
  uint32_t t, cur = jrn_cursor(&s_j), p2 = 0, p3 = 0, hops, p1 = 0, below = 0;
  int g, rc, last_swap = 0, take = 0;
  kid[0] = kid[1] = kid[2] = 0;
  *land = 0;
  if (s_ai.slot < 0) return 0;                                /* Game Boy: no 80-byte slots, swaps are refused outright */
  if (dir < 0) {
    if (!cur) return 0;
    g = ja_group_at(cur, JA_GROUP_MAX, &below);               /* below: where the press lands, a plain step's own parent included */
    if (g < 0) return g;
    rc = ja_land_swap(below, land);
    return rc ? rc : g;
  }
  for (t = jrn_tip(&s_j), hops = 0; t != cur; hops++) {
    JrnRec w;
    if (!t || hops >= JA_REDO_HOPS) return 0;
    p3 = p2; p2 = p1; p1 = t;                                 /* ends with p1 = c1 (just above the cursor), p2 = c2, p3 = c3 */
    rc = jrn_find(&s_j, t, &w);
    if (rc != 0) return rc == JRN_E_IO ? rc : 0;
    last_swap = strcmp(w.name, "Swap") == 0;                  /* ends on p1's name */
    take = strcmp(w.name, "Take item") == 0;
    t = w.parent;
  }
  kid[0] = p1; kid[1] = p2; kid[2] = p3;
  if (p1 && !last_swap) return take ? JA_AHEAD_TAKE : 1;
  if (!p1) return 0;
  if (p3) {
    g = ja_group_at(p3, JA_GROUP_MAX, 0);
    if (g < 0 || g == 3) return g;                            /* (p3,p2,p1) are exactly the three newest-first parent links; a fault refuses */
  }
  if (p2) {
    g = ja_group_at(p2, 2u, 0);
    if (g < 0) return g;
    if (g == 2) return 2;
  }
  return 0;
}

/* #410: 1 = the next step lies in the load-time offer's cut tail (an unpaired older half: the redo chord must not step onto it), 0 = it is
 * allowed (or there is none -- jrnapp_step reports that), <0 = a read fault in the walk (the caller refuses; never a half swap). After a re-apply refused with JRN_E_IO (nothing
 * applied, nothing discarded) the cursor still sits BELOW a swap's drop 1 whose partner is not on the card; stepping it would delete the displaced mon from the image. */
static int __attribute__((noinline)) ja_redo_in_cut(int item) {
  uint32_t av = 0, total = 0, cut = 0;
  int rc = jrn_redo_info(&s_j, &av, &total, 0);
  if (rc < 0) return rc;                                     /* fail CLOSED */
  if (!av || (item && av == total && !jrn_offer(&s_j))) return 0;   /* the card lacks nothing: a Take is redone as before */
  rc = ja_cut_tail(av, total, &cut);
  if (rc) return rc < 0 ? rc : JRN_E_STATE;
  return cut >= av ? 1 : 0;
}

/* B570: "Give item", or "Give item +N" when the press took N other edits with it (N <= JA_REDO_HOPS). 17 letters at most. */
static void ja_give_name(char name[25], uint32_t n) {
  char* p = name + 9;
  memcpy(name, "Give item", 10);
  if (!n) return;
  *p++ = ' '; *p++ = '+';
  if (n >= 10u) *p++ = (char)('0' + n / 10u);
  *p++ = (char)('0' + n % 10u);
  *p = 0;
}

/* #303/#314b: ONE chord press. A swap's halves (ja_chord_pair: two steps, or three for a chained swap) undo/redo together -- one toast, name "Swap" -- so a press
 * does not strand the image on a swap's half state (the limits are listed in jrn_app.h). All-or-nothing: if a later half is refused after earlier ones moved, every
 * one already applied is rolled back through the opposite step; only if THAT fails is the half state reported (name "half a swap", JRN_OK so the caller re-derives
 * its copies; each step is whole, so the image is a CONSISTENT half state, never a torn one). Everything else is exactly jrnapp_step. */
int jrnapp_step_pair(int dir, char name[25]) {
  char n1[25], n2[25];
  int rc, rb = JRN_OK;
  unsigned d, k;
  int g, land = 0, item = 0;
  uint32_t kid[3], c1 = 0, others = 0;
  if (name) name[0] = 0;
  if (!s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  if (s_r->depth) return JRN_E_STATE;
  if (dir < 0 && jrn_pending(&s_j)) (void)jrnapp_flush();      /* same single flush jrnapp_step does, BEFORE the lookup (the src pointers must outlive it) */
  g = ja_chord_pair(dir, &land, kid);
  if (s_ai.slot >= 0 && g >= 0 && (dir < 0 || g == JA_AHEAD_TAKE)) {   /* B567 f7: a Take + Give run is one press, its steps adjacent from c1 */
    c1 = kid[0];
    item = dir < 0 ? ja_item_run(jrn_cursor(&s_j), &others) : ja_item_ahead(c1, &others);
    if (item || g == JA_AHEAD_TAKE) g = item ? item : 1;
  }
  if (g == JRN_E_CROSSED) { if (name) memcpy(name, "Give item", 10); return g; }   /* B570: nothing moved */
  if (g < 0) { ja_event("swap pair: a read fault in the group walk, the press is refused", g); return g; }   /* #322: nothing moved, never a smaller group */
  if (dir > 0 && (g < 1 || c1 || jrn_offer(&s_j))) {           /* #410: see ja_redo_in_cut. B570-D: a redo that begins at a Take asks too, and any redo while the load's offer is open */
    rc = ja_redo_in_cut(c1 != 0);
    if (rc < 0) { ja_event("redo: a read fault in the half-swap guard, the press is refused", rc); return rc; }
    if (rc > 0) return JRN_NOOP;                                /* nothing moved */
  }
  if (g < 2) {
    rc = ja_step(dir, dir > 0 ? kid[0] : 0, n1);
    /* B570: a redo of a "Take item" found no Give only past the hop cap: step back (History to the tip still works). */
    if (rc == JRN_OK && dir > 0 && !g && s_ai.slot >= 0 && strcmp(n1, "Take item") == 0 && jrnapp_step(-1, 0) == JRN_OK) rc = JRN_E_CROSSED;
    if (name) memcpy(name, n1, 25);
    /* #323/#325: a whole swap press (g >= 2) names itself "Swap" below. A plain REDO that moved a step carrying the older half's name ("Swap", given only by drop_held's
     * SWAP tail) applied ONE half without its partner (the redo hop cap, a History jump): the image sits on a half swap, so the toast says so (#323). A plain UNDO of a
     * Swap lands pre-swap -- a whole image, plain name -- UNLESS the step it lands on is itself a Swap (a 4+-step chain, a History jump into a mid-chain Swap): that Swap is applied
     * while its partner is undone, a half. ja_chord_pair resolved the landing step's name BEFORE anything moved (`land`; a read fault there refused the press), so the undo marks it
     * the same way (#325). The party landing no longer needs the exception: it is a "Party add" and pairs (#320). History's own labels are untouched. */
    if (rc == JRN_OK && name && strcmp(name, "Swap") == 0 && (dir > 0 || land)) memcpy(name, "Swap (half)", 12);
    return rc;
  }
  rc = ja_step(dir, dir > 0 ? (item ? c1 : kid[0]) : 0, n1);
  if (rc != JRN_OK) { if (name) memcpy(name, n1, 25); return rc; }   /* nothing moved */
  if (strcmp(n1, "partial step") == 0) { if (name) memcpy(name, n1, 25); return JRN_OK; }   /* B570: never step on from a half-applied step */
  for (d = 1; d < (unsigned)g; d++) {                                    /* g <= JA_GROUP_MAX, or an item run: the loop is bounded */
    rc = ja_step(dir, dir > 0 ? (item ? c1 + d : kid[d]) : 1u, n2);
    if (rc == JRN_OK && strcmp(n2, "partial step") == 0) { if (name) memcpy(name, n2, 25); return JRN_OK; }
    if (rc == JRN_OK) continue;
    for (k = 0; k < d && rb == JRN_OK; k++) {                          /* roll back every step already applied, newest first */
      rb = ja_step(-dir, dir > 0 ? 1u : 0, n1);
      if (rb == JRN_OK && strcmp(n1, "partial step") == 0) { if (name) memcpy(name, n1, 25); return JRN_OK; }
    }
    ja_event("swap pair: a later half refused, the applied ones rolled back", rc);
    if (rb != JRN_OK) {
      ja_event("swap pair: rollback failed, image on the half-swap", rb);
      if (name) { memcpy(name, "half a swap", 12); }
      return JRN_OK;                                           /* the image DID change: the caller must re-derive */
    }
    if (name) memcpy(name, n2, 25);
    return rc;
  }
  if (name) { if (item) ja_give_name(name, others); else if (dir < 0 && land) memcpy(name, "Swap (half)", 12); else memcpy(name, "Swap", 5); }   /* #325: a group undo that lands ON a Swap leaves a half */
  return JRN_OK;
}

/* The current branch, newest first: from the tip down the parent chain, at most `max` steps. A swap's two halves are
 * labelled "Box move 1/2" (older) and "Box move 2/2" (newer) when ja_older_pairs() says they are one swap (#303). */
/* A History list's page start is `seq | (flags & 7) << 29`: what the walk had already passed above it. The other bits pick the list. */
#define JA_PF_BELOW   1u                                     /* the cursor is above: these rows are in the image */
#define JA_PF_SAVED   2u                                     /* the card's step is above: these rows read SAVED */
#define JA_PF_INSIDE  4u                                     /* opened branch: inside a Take..Give */
#define JA_PF_PAGED   8u
#define JA_PF_ROW0   16u                                     /* a fork row at the top for the steps that leave the tip */
#define JA_PF_BRANCH 32u                                     /* an opened branch: a row whose plain name is "Swap" gets open = 1 */
#define JA_SEQ_BITS  29u
#define JA_SEQ_MASK  ((1u << JA_SEQ_BITS) - 1u)

/* The steps from `from` down the parent chain to (not including) `stop` (0 = the root), at most `max` rows. */
static int ja_hist(JaHist* rows, int max, uint32_t from, uint32_t stop, unsigned fl, int* more, int* floor_hit) {
  JrnRec rec;
  JrnSrc src;
  uint32_t t, cur, hops = 0, prev_parent = 0;
  int n = 0, ahead = !(fl & JA_PF_BELOW), saved_seen = !!(fl & JA_PF_SAVED), sig_ok = 0, sig_kind = 0, gl_prev = 0, gl_head = 0;
  if (more) *more = 0;
  if (floor_hit) *floor_hit = 0;
  if (!rows || max < 1 || !s_r || !s_r->j || s_state != JA_OK) return 0;
  t = from; cur = jrn_cursor(&s_j);
  while (t && t != stop && n < max && hops++ < JRN_WALK_MAX) {
    if (jrn_i_locate(&s_j, t, &rec, &src) != 0) { if (floor_hit) *floor_hit = 1; return n; }
    if (t == cur) ahead = 0;                                 /* this row and every older one are IN the image */
    if (t == s_saved) saved_seen = 1;
    rows[n].seq = t;
    rows[n].parent = rec.parent;
    rows[n].kind = JH_STEP; rows[n].open = 0; rows[n].nsib = 0; rows[n].disc = 0;
    rows[n].crossed = rec.crossed ? 1 : 0;
    rows[n].at_cursor = (t == cur) ? 1 : 0;
    rows[n].ahead = (uint8_t)ahead;
    rows[n].saved = (uint8_t)saved_seen;
    memcpy(rows[n].name, rec.name, 24); rows[n].name[24] = 0;
    if (fl & JA_PF_BRANCH) rows[n].open = (uint8_t)(strcmp(rows[n].name, "Swap") == 0);   /* before the pair label is put on */
    if ((ja_older_eligible(&rec) || ja_newer_eligible(&rec)) && ja_rec_load(&src, &rec) == 0) {   /* one record read serves both the older-half test and the next newer-half signature */
      int linked = sig_ok && prev_parent == t && n > 0 && rows[n - 1].seq == t + 1u && ja_older_eligible(&rec) && ja_older_pairs(&rec);
      gl_prev = 0;
      if (linked && sig_kind == 1) {                         /* Swap + Box move */
        ja_label(rows[n - 1].name, " 2/2");
        ja_label(rows[n].name, " 1/2");
        gl_prev = 1;
      } else if (linked && sig_kind == 2 && gl_head) {       /* Swap + Swap + Box move (#314b): relabel the pair as the tail of a triple */
        ja_relabel(rows[n - 2].name, " 3/3");
        ja_relabel(rows[n - 1].name, " 2/3");
        ja_label(rows[n].name, " 1/3");
      }
      sig_kind = 0;
      if (ja_newer_eligible(&rec) && ja_sig_newest(&rec)) sig_kind = 1;
      else if (gl_prev && ja_sig_make(&rec, 0)) sig_kind = 2;   /* the head of a pair may itself be the newer side of a chain link */
      sig_ok = sig_kind != 0;
      prev_parent = rec.parent;
      gl_head = gl_prev;
    } else { sig_ok = 0; sig_kind = 0; gl_head = 0; }
    n++;
    t = rec.parent;
  }
  if (t && t != stop && more) *more = 1;
  return n;
}

int jrnapp_history(JaHist* rows, int max, int* more, int* floor_hit) { return ja_hist(rows, max, jrn_tip(&s_j), 0, 0, more, floor_hit); }

/* 1 when the row is not the older end of its pair: a page must not end on it. */
static int ja_pair_tail(const char* name) {
  size_t n = strlen(name);
  if (n < 4u) return 0;
  name += n - 4u;
  return strcmp(name, " 2/2") == 0 || strcmp(name, " 3/3") == 0 || strcmp(name, " 2/3") == 0;
}
/* The packed start of the page after `last`; 0 = the list ends here (a number too wide for the start word ends it too). */
static uint32_t ja_next_start(const JaHist* last, unsigned fl) {
  if (!last->parent || last->parent > JA_SEQ_MASK) return 0;
  return last->parent | ((uint32_t)(fl & 7u) << JA_SEQ_BITS);
}

/* ---- #304: the TREE. See jrn_app.h. s_rec is idle here (the branch walk is over), so it holds the three small arrays of jrn_kid_counts
 * (par u32[48] | skip u32[48] | cnt u16[48] = 480 B) and, later, the JrnKid page (16 x 32 B): no new static, no stack. ---- */
#define JA_TREE_ROWS 48
_Static_assert(JA_TREE_ROWS * (4 + 4 + 2) <= (int)JRN_REC_MAX, "the tree's count arrays must fit s_rec");
_Static_assert(16 * sizeof(JrnKid) <= JRN_REC_MAX, "one page of 16 JrnKid must fit s_rec");

static int ja_is_open(const uint32_t* open_forks, int nopen, uint32_t p) {
  int i;
  for (i = 0; i < nopen && i < (int)JA_OPEN_MAX; i++) if (open_forks[i] == p) return 1;
  return 0;
}
/* What one build of the tree asks for. v = the paged view (0 for jrnapp_history_tree); next = the following page's start. */
typedef struct JaReq { const JaView* v; const uint32_t* open_forks; int nopen; uint32_t from; unsigned fl; uint32_t next; } JaReq;
/* Where the sibling list of fork `p` starts (0 = the newest 8 page; a start past the end falls back to 0). */
static uint16_t ja_first(const JaReq* q, uint32_t p, uint16_t nsib) {
  int i;
  for (i = 0; q->v && i < q->nopen && i < (int)JA_OPEN_MAX; i++) if (q->open_forks[i] == p) return q->v->first[i] < nsib ? q->v->first[i] : 0u;
  return 0u;
}
/* How many rows a fork point's branch row carries BELOW it: 0 (no fork), 1 (the collapsed summary), or 1 + the siblings shown (opened). */
static int ja_ins(uint16_t nsib, int open, int max) {
  int shown;
  if (!nsib) return 0;
  if (!open) return 1;
  shown = nsib < JA_SIB_SHOW ? (int)nsib : (int)JA_SIB_SHOW;
  if (shown > max - 2) shown = max - 2;                       /* the newest branch row + its summary always fit */
  return shown < 0 ? 1 : 1 + shown;
}

/* #397: the EMPTY branch (tip == 0: nothing on the current branch) after "Save changes?" -> NO. jrn_mark_discarded keeps the thrown-away steps as children of the root, so
 * the branch walk reads 0 rows and the screen said "Nothing recorded". Here they are ONE collapsed JH_FORK row (parent 0, disc = 1: "N discarded branches"), and, when the
 * root fork is opened, up to JA_SIB_SHOW JH_SIB rows (their first steps). READ-ONLY (jrn_kid_counts / jrn_kid_list); returns the row count, 0 = nothing to show. */
static int ja_tree_discarded(JaHist* rows, int max, const JaReq* q) {
  const uint32_t* open_forks = q->open_forks;
  const int nopen = q->nopen;
  uint32_t zero = 0;
  uint16_t cnt = 0, first;
  int shown = 0, filled = 0, k;
  if (max < 1 || !s_r || !s_r->j || s_state != JA_OK || jrn_tip(&s_j) != 0) return 0;
  if (jrn_kid_counts(&s_j, &zero, &zero, &cnt, 1) != JRN_OK || !cnt) return 0;
  memset(&rows[0], 0, sizeof rows[0]);
  rows[0].kind = JH_FORK; rows[0].nsib = cnt; rows[0].disc = 1;
  if (!ja_is_open(open_forks, nopen, 0)) return 1;
  rows[0].open = 1;
  first = ja_first(q, 0, cnt);
  shown = ja_ins((uint16_t)(cnt - first), 1, max) - 1;         /* the siblings that fit under the summary */
  while (filled < shown) {
    JrnKid* kid = (JrnKid*)(void*)s_rec;
    uint8_t got = 0;
    int want = shown - filled > 16 ? 16 : shown - filled;
    if (jrn_kid_list(&s_j, 0, 0, (uint16_t)(first + filled), kid, (uint8_t)want, &got) != JRN_OK || !got) break;
    for (k = 0; k < (int)got; k++, filled++) {
      JaHist* sb = &rows[1 + filled];
      memset(sb, 0, sizeof *sb);
      sb->kind = JH_SIB; sb->disc = 1;
      sb->seq = kid[k].seq;
      sb->crossed = kid[k].crossed;
      sb->saved = (uint8_t)(kid[k].seq == s_saved);
      memcpy(sb->name, kid[k].name, 24); sb->name[24] = 0;
    }
  }
  for (; filled < shown; filled++) {                           /* the journal changed under us: never a hole */
    memset(&rows[1 + filled], 0, sizeof rows[0]);
    rows[1 + filled].kind = JH_SIB; rows[1 + filled].disc = 1;
    strcpy(rows[1 + filled].name, "(gone)");
  }
  return 1 + shown;
}

/* The rows the fork at `p` with `cnt` other branches takes under its step. */
static int ja_fork_ins(const JaReq* q, uint32_t p, uint16_t cnt, int max) {
  return ja_ins((uint16_t)(cnt - ja_first(q, p, cnt)), ja_is_open(q->open_forks, q->nopen, p), max);
}
/* Row 0's fork: the steps that leave the tip itself. The siblings are placeholders until the fill. */
static void ja_tip_fork(JaHist* rows, uint32_t tip, uint16_t cnt, int ins) {
  int mm;
  memset(&rows[0], 0, sizeof rows[0]);
  rows[0].kind = JH_FORK; rows[0].parent = tip; rows[0].nsib = cnt; rows[0].open = ins > 1 ? 1 : 0;
  for (mm = 1; mm < ins; mm++) {
    memset(&rows[mm], 0, sizeof rows[0]);
    rows[mm].kind = JH_SIB; rows[mm].parent = tip;
  }
}
/* Fill each opened fork's sibling rows: one short pass per fork (pages of 16). */
static void ja_fill_sibs(JaHist* rows, int total, const JaReq* q) {
  int i;
  for (i = 0; i < total; i++) {
    int m, filled = 0;
    uint16_t first;
    if (rows[i].kind != JH_FORK || !rows[i].open) continue;
    first = ja_first(q, rows[i].parent, rows[i].nsib);
    for (m = 0; i + 1 + m < total && rows[i + 1 + m].kind == JH_SIB; m++) {}
    while (filled < m) {
      JrnKid* kid = (JrnKid*)(void*)s_rec;
      uint8_t got = 0;
      int k, want = m - filled > 16 ? 16 : m - filled;
      if (jrn_kid_list(&s_j, rows[i].parent, i ? rows[i - 1].seq : 0u, (uint16_t)(first + filled), kid, (uint8_t)want, &got) != JRN_OK || !got) break;
      for (k = 0; k < (int)got; k++, filled++) {
        JaHist* sb = &rows[i + 1 + filled];
        sb->seq = kid[k].seq;
        sb->crossed = kid[k].crossed;
        sb->at_cursor = (kid[k].seq == jrn_cursor(&s_j)) ? 1 : 0;
        sb->saved = (kid[k].seq == s_saved) ? 1 : 0;
        memcpy(sb->name, kid[k].name, 24); sb->name[24] = 0;
      }
    }
    for (; filled < m; filled++) strcpy(rows[i + 1 + filled].name, "(gone)");   /* the journal changed under us: never a hole with a stale seq */
  }
}

static int ja_tree(JaHist* rows, int max, int* more, int* floor_hit, JaReq* q) {
  uint32_t* par = (uint32_t*)(void*)s_rec;
  uint32_t* skip = par + JA_TREE_ROWS;
  uint16_t* cnt = (uint16_t*)(void*)(skip + JA_TREE_ROWS);
  const int paged = !!(q->fl & JA_PF_PAGED);
  int nb, i, total, pre, mm, r0, ins0 = 0, older = 0, cut = 0;
  uint16_t n0 = 0;
  uint32_t tip = 0;
  if (max > JA_TREE_ROWS) max = JA_TREE_ROWS;
  nb = ja_hist(rows, max, q->from, 0, q->fl, &older, floor_hit);
  if (more) *more = older;
  q->next = 0;
  if (!q->open_forks || q->nopen < 0) q->nopen = 0;
  if (nb == 0 && !(floor_hit && *floor_hit)) return ja_tree_discarded(rows, max, q);   /* #397 */
  if (nb <= 0 || max < 3) return nb;
  if (paged && nb > max - 2) { nb = max - 2; cut = 1; }       /* the last two fetched rows only label the pair above them */
  r0 = (q->fl & JA_PF_ROW0) && nb < JA_TREE_ROWS;
  if (r0) { tip = jrn_tip(&s_j); par[0] = tip; skip[0] = 0; par++; skip++; cnt++; }   /* par[] stays strictly descending */
  for (i = 0; i < nb; i++) { par[i] = rows[i].parent; skip[i] = rows[i].seq; }
  if (jrn_kid_counts(&s_j, par - r0, skip - r0, cnt - r0, (uint8_t)(nb + r0)) != JRN_OK) {
    ja_event("history tree: the children walk failed (branch only)", 0);
    memset(cnt - r0, 0, (size_t)(nb + r0) * sizeof cnt[0]);
  }
  if (r0) { n0 = cnt[-1]; ins0 = ja_fork_ins(q, tip, n0, max); }
  for (total = nb + ins0, i = 0; i < nb; i++) total += ja_fork_ins(q, par[i], cnt[i], max);
  while (total > max && nb > 1) {                              /* the window: older branch rows give way, each with the rows hanging under it */
    nb--;
    total -= 1 + ja_fork_ins(q, par[nb], cnt[nb], max);
    cut = 1;
  }
  while (paged && (older || cut) && nb > 1 && ja_pair_tail(rows[nb - 1].name)) {   /* a pair is never split across pages */
    nb--;
    total -= 1 + ja_fork_ins(q, par[nb], cnt[nb], max);
    cut = 1;
  }
  if (cut) {
    older = 1;
    if (more) *more = 1;
    if (paged && floor_hit) *floor_hit = 0;                    /* the floor is met on a later page */
  }
  if (paged && older) q->next = ja_next_start(&rows[nb - 1], (rows[nb - 1].ahead ? 0u : JA_PF_BELOW) | (rows[nb - 1].saved ? JA_PF_SAVED : 0u));
  for (pre = total - nb, i = nb - 1; i >= 0; i--) {            /* back to front, in place: a row only ever moves to a HIGHER index */
    int ins = ja_fork_ins(q, par[i], cnt[i], max), dest;
    pre -= ins;
    dest = i + pre;
    if (dest != i) memmove(&rows[dest], &rows[i], sizeof rows[0]);
    if (ins) {
      JaHist* f = &rows[dest + 1];
      memset(f, 0, sizeof *f);
      f->kind = JH_FORK; f->parent = par[i]; f->nsib = cnt[i];
      f->open = ins > 1 ? 1 : 0;
      for (mm = 1; mm < ins; mm++) {                           /* placeholders, filled below */
        JaHist* sb = &rows[dest + 1 + mm];
        memset(sb, 0, sizeof *sb);
        sb->kind = JH_SIB; sb->parent = par[i];
      }
    }
  }
  if (ins0) ja_tip_fork(rows, tip, n0, ins0);
  ja_fill_sibs(rows, total, q);
  return total;
}

int jrnapp_history_tree(JaHist* rows, int max, int* more, int* floor_hit, const uint32_t* open_forks, int nopen) {
  JaReq q = { 0, open_forks, nopen, 0, 0, 0 };
  q.from = jrn_tip(&s_j);
  return ja_tree(rows, max, more, floor_hit, &q);
}

/* One page of an opened branch: its steps from the newest down to the fork point. Sets *next to the following page's start. */
static int __attribute__((noinline)) ja_branch_rows(const JaView* v, JaHist* rows, int max, int* more, int* floor_hit, uint32_t from,
                                                    unsigned fl, uint32_t* next) {
  uint32_t* par = (uint32_t*)(void*)s_rec;                    /* the branch walk is over before the counts are asked */
  uint32_t* skip = par + JA_TREE_ROWS;
  uint16_t* cnt = (uint16_t*)(void*)(skip + JA_TREE_ROWS);
  uint32_t depth = (fl & JA_PF_INSIDE) ? 1u : 0u;
  int i, n, cut = 0;
  *next = 0;
  if (max > JA_TREE_ROWS) max = JA_TREE_ROWS;
  n = ja_hist(rows, max, from, v->stop, fl | JA_PF_BRANCH, more, floor_hit);
  if (n > max - 2) { n = max - 2; cut = 1; }
  while ((*more || cut) && n > 1 && ja_pair_tail(rows[n - 1].name)) { n--; cut = 1; }
  if (cut) { *more = 1; *floor_hit = 0; }
  if (n <= 0) return 0;
  for (i = 0; i < n; i++) {
    par[i] = rows[i].seq; skip[i] = 0;
    if (rows[i].seq > v->w) rows[i].open = 1;                  /* cut off: above the newest whole step */
    else {
      if (depth) rows[i].open = 1;
      depth = ja_item_depth(depth, rows[i].name);
    }
  }
  if (*more) *next = ja_next_start(&rows[n - 1], (rows[n - 1].saved ? JA_PF_SAVED : 0u) | (depth ? JA_PF_INSIDE : 0u));
  if (jrn_kid_counts(&s_j, par, skip, cnt, (uint8_t)n) != JRN_OK) {
    ja_event("history branch: the children walk failed (no split marks)", 0);
    memset(cnt, 0, (size_t)n * sizeof cnt[0]);
  }
  for (i = 0; i < n; i++) {
    rows[i].nsib = (uint16_t)(cnt[i] && rows[i].seq != v->end ? cnt[i] - 1u : cnt[i]);   /* not counting the step on this line */
    rows[i].ahead = 1; rows[i].disc = v->disc;
  }
  return n;
}

int jrnapp_view_rows(JaView* v, JaHist* rows, int max, int* more, int* floor_hit) {
  JaReq q = { 0, 0, 0, 0, JA_PF_PAGED, 0 };
  uint32_t from, next = 0;
  unsigned fl = 0;
  int n, older = 0, lost = 0, last;
  if (more) *more = 0;
  if (floor_hit) *floor_hit = 0;
  if (!v || !rows || max < JA_VIEW_MIN_ROWS || !v->starts || v->page >= v->cap || !s_r || !s_r->j || s_state != JA_OK) return 0;
  if (v->page) {
    if (v->page >= v->npages) return 0;
    from = v->starts[v->page] & JA_SEQ_MASK;
    fl = (unsigned)(v->starts[v->page] >> JA_SEQ_BITS);
  } else {
    from = v->end ? v->end : jrn_tip(&s_j);
    v->starts[0] = from & JA_SEQ_MASK;
  }
  last = v->page + 1u >= v->cap;                              /* the last page-start slot: one row is kept back to say so */
  if (v->end) n = ja_branch_rows(v, rows, last ? max - 1 : max, &older, &lost, from, fl, &next);
  else {
    q.v = v; q.open_forks = v->open; q.nopen = v->nopen; q.from = from;
    q.fl = fl | JA_PF_PAGED | (v->page ? 0u : JA_PF_ROW0);
    n = ja_tree(rows, last ? max - 1 : max, &older, &lost, &q);
    next = q.next;
  }
  v->npages = (uint16_t)(v->page + 1u);
  if (older && next) {
    if (last) {
      memset(&rows[n], 0, sizeof rows[0]);                     /* JH_STEP, seq 0, open: the screen draws JA_HIST_CUT_TEXT */
      rows[n].kind = JH_STEP; rows[n].open = 1;
      n++;
    } else {
      v->starts[v->page + 1u] = next;
      v->npages = (uint16_t)(v->page + 2u);
      if (more) *more = 1;
    }
  }
  if (floor_hit) *floor_hit = lost;
  return n;
}

/* Undo or redo along the current branch until the cursor sits on `target`, stopping at a floor. *moved = steps
 * applied. Returns 0 (arrived), or the JRN_E_* / JRN_NOOP that stopped the chain (`stop` = the step it stopped at). */
int jrnapp_jump(uint32_t target, char stop[25], int* moved) {
  JrnRec rec;
  uint32_t t, hops, room = 0xFFFFFFFFu, open = 0;
  int rc = 0, dir, n = 0, floored = 0;
  if (stop) stop[0] = 0;
  if (moved) *moved = 0;
  if (!s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  if (target == jrn_cursor(&s_j)) return 0;
  dir = 1;                                                   /* an ancestor of the cursor means UNDO, else REDO */
  for (t = jrn_cursor(&s_j), hops = 0; t && hops < 4096u; hops++) {
    if (t == target) { dir = -1; break; }
    if (t < target) break;                                   /* a parent's number is always lower: nothing below here is the target, so it is a redo */
    rc = jrn_find(&s_j, t, &rec);
    if (rc == JRN_E_IO) { ja_event("history jump: a read fault in the direction probe, the jump is refused", rc); return rc; }   /* #326: a fault is NOT "not an ancestor" -- that would jump the wrong way; nothing moved */
    /* unlocatable (compacted / malformed): not an ancestor -> redo. But a parent's seq is always LOWER than its child's, so a lower target can never
     * be a redo: refuse. A damaged record between would otherwise send the jump the wrong way (B305: History lists rows found behind it). */
    if (rc != 0) { if (target && target < jrn_cursor(&s_j)) return rc; break; }
    if (rec.crossed) floored = 1;                            /* an undo stops here: B570 counts only what it would take back */
    ja_rest_mark(hops, open, rec.name);                      /* an undo of `hops` steps rests on this record */
    if (!floored) open = ja_item_depth(open, rec.name);
    t = rec.parent;
  }
  rc = 0;
  if (target == 0) dir = -1;
  if (dir < 0 && open) {                                     /* B570: the jump would END inside a transfer -- the item would be nowhere. Nothing has moved. */
    if (stop) memcpy(stop, "Give item", 10);
    return JRN_E_CROSSED;
  }
  if (s_ai.slot >= 0 && target) {                            /* B573: "Swap" is the older half of a swap: resting on it leaves a monster on nobody. Nothing has moved. */
    rc = jrn_find(&s_j, target, &rec);
    if (rc) { ja_event("history jump: the target's name cannot be read, the jump is refused", rc); return rc; }
    if (strcmp(rec.name, "Swap") == 0) { if (stop) memcpy(stop, "half a swap", 12); return JRN_E_CROSSED; }
  }
  if (dir > 0) {                                             /* #410: the redo budget, measured ONCE -- the cut tail is fixed while the cursor climbs (cut_i = min(cut0, av0 - i)) */
    uint32_t av = 0, tot = 0, cut = 0;
    rc = jrn_redo_info(&s_j, &av, &tot, 0);
    if (rc < 0) { ja_event("history jump: a read fault in the half-swap guard, the jump is refused", rc); return rc; }   /* fail CLOSED: a faulted walk is not "no cut" */
    if (av) {
      rc = ja_cut_tail(av, tot, &cut);
      if (rc) { ja_event("history jump: a read fault in the half-swap guard, the jump is refused", rc); return rc < 0 ? rc : JRN_E_STATE; }
      if (cut) room = av - cut;                              /* no cut: the step itself reports the floor (JRN_E_CROSSED + its name) or the tip (JRN_NOOP) */
    }
    rc = 0;
  }
  if (dir > 0) {                                             /* B487: the redo walks tip -> cursor once, not once per step */
    char nm[25];
    nm[0] = 0;
    if (s_r->depth) rc = JRN_E_STATE;                        /* a scope is open: a staged copy is mid-edit (jrnapp_step's guard) */
    else rc = ja_redo_walk(target, room, 1, 1, &n, nm);
    if (rc == JRN_E_CROSSED && stop && nm[0]) memcpy(stop, nm, 10);   /* B570: the span refusal, the only case the walk names */
  }
  for (hops = 0; dir < 0 && hops < 4096u && jrn_cursor(&s_j) != target; hops++) {
    char nm[25];
    if (dir < 0 && jrn_cursor(&s_j) == 0) break;
    rc = n ? ja_step(dir, 1u, nm) : jrnapp_step(dir, nm);     /* the first step flushed; no card write between the steps */
    if (rc != JRN_OK) break;
    n++;
    if (strcmp(nm, "partial step") == 0) { rc = JRN_E_TORN; break; }   /* z9: the image holds PART of a chain: stop and say so */
  }
  if (rc != JRN_OK && rc != JRN_E_TORN) { const int left = ja_leave_half(dir, &n); if (left) rc = left; }
  if (moved) *moved = n;
  if (rc == JRN_E_CROSSED && stop && dir < 0) jrnapp_step_name(jrn_cursor(&s_j), stop);   /* the floor is the step at the cursor */
  if (rc == JRN_E_CROSSED && stop && dir > 0 && !stop[0]) {  /* redo stopped before a crossed record: name it */
    uint32_t av = 0, tot = 0;
    JrnRec st;
    memset(&st, 0, sizeof st);
    if (jrn_redo_info(&s_j, &av, &tot, &st) == 1) { memcpy(stop, st.name, 24); stop[24] = 0; }
  }
  if (rc == JRN_OK && jrn_cursor(&s_j) != target) rc = JRN_E_NOTHING;
  return rc;
}

/* ---- B578: the jump onto an undone branch. Order: check, jrnapp_jump(q), jrnapp_branch_aim(w), jrnapp_jump(x). ---------------------------- */
#define JA_LEG_MAX 4096u
_Static_assert(JRN_REC_MAX >= 64u * sizeof(JrnRun), "64 runs of jrn_branch_end fit s_rec");

/* *w = the newest whole step of the line `end` -> `parent` (`steps` long); 0 = none. */
static int ja_whole_top(uint32_t end, uint32_t steps, uint32_t* w) {
  JrnRec r;
  uint32_t cut = 0, t = end, i;
  int rc = ja_cut_walk(end, steps, steps, 1, &cut);
  *w = 0;
  if (rc) return rc;
  if (cut >= steps) return 0;
  for (i = 0; i < cut; i++) {
    rc = jrn_find(&s_j, t, &r);
    if (rc) return rc;
    t = r.parent;
  }
  *w = t;
  return 0;
}

int __attribute__((noinline)) jrnapp_branch_open(JaView* v, uint32_t parent, uint32_t skip, uint32_t k, uint32_t* steps) {
  JrnRec r;
  uint32_t end = 0, t, n = 0, w = 0;
  int rc;
  if (!v || !steps || !s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  *steps = 0;
  if (!k) {                                                  /* a lone fork: its one other child */
    JrnKid kid;
    uint8_t got = 0;
    rc = jrn_kid_list(&s_j, parent, skip, 0, &kid, 1, &got);
    if (rc) return rc;
    if (!got) return JRN_E_NOTHING;
    k = kid.seq;
  }
  rc = jrn_branch_end(&s_j, k, (JrnRun*)(void*)s_rec, (uint16_t)(JRN_REC_MAX / sizeof(JrnRun)), &end);
  if (rc) return rc;
  for (t = end; t != parent; t = r.parent, n++) {
    if (t < parent) return JRN_E_DIVERGED;                    /* `k` does not hang from `parent` */
    if (n >= JRN_WALK_MAX) return JRN_E_LOOP;
    rc = jrn_find(&s_j, t, &r);
    if (rc) return rc;
  }
  rc = ja_whole_top(end, n, &w);
  if (rc) return rc;
  v->end = end; v->stop = parent; v->w = w; v->page = 0; v->npages = 0;
  *steps = n;
  return 0;
}

/* One leg of the check: a walk down the parent chain. pre = what the next (lower) step's post must be, when `has`; depth = open items. */
typedef struct JaLeg { uint32_t t, pre, n, depth; uint8_t has; } JaLeg;
typedef struct JaChk { char name[25]; uint8_t crossed, half, item, diverged; } JaChk;
/* The record at l->t, judged into `c`; the leg moves to its parent. *r is the record that was read. */
static int ja_leg_step(JaLeg* l, JaChk* c, JrnRec* r) {
  int rc;
  if (l->n >= JA_LEG_MAX) return JRN_E_LOOP;
  rc = jrn_find(&s_j, l->t, r);
  if (rc) return rc;                                         /* a read fault stays JRN_E_IO; a retired step JRN_E_FLOOR */
  if (r->crossed && !c->crossed) { memcpy(c->name, r->name, 24); c->name[24] = 0; c->crossed = 1; }
  if (l->has && r->post != l->pre) c->diverged = 1;
  l->pre = r->pre; l->has = 1;
  l->depth = ja_item_depth(l->depth, r->name);
  l->n++;
  l->t = r->parent;
  return 0;
}
/* The items open just above `x`, walked down from the branch's newest whole step `w` (JRN_E_ARG when x is not on that line). */
static int ja_depth_above(uint32_t w, uint32_t x, uint32_t* depth) {
  JrnRec r;
  uint32_t t = w, n = 0;
  *depth = 0;
  for (; t != x; t = r.parent, n++) {
    int rc;
    if (t < x) return JRN_E_ARG;                              /* x is above w (cut off) or on another line */
    if (n >= JA_LEG_MAX) return JRN_E_LOOP;
    rc = jrn_find(&s_j, t, &r);
    if (rc) return rc;
    *depth = ja_item_depth(*depth, r.name);
  }
  return 0;
}
static int ja_half_name(const char* name) { return s_ai.slot >= 0 && strcmp(name, "Swap") == 0; }
/* Two legs, from the cursor and from x, the higher number first, until they meet at q. 0, or the walk's JRN_E_*. */
static int ja_meet(JaLeg* a, JaLeg* b, uint32_t x, JaChk* c) {
  JrnRec r;
  int rc;
  while (a->t != b->t) {
    if (a->t > b->t) {
      rc = ja_leg_step(a, c, &r);
      if (rc) return rc;
    } else {
      const uint32_t t = b->t, above = b->depth;
      rc = ja_leg_step(b, c, &r);
      if (rc) return rc;
      if (t == x && ja_half_name(r.name)) c->half = 1;        /* x itself: the step the jump rests on */
      if (t == x && above) c->item = 1;
    }
  }
  return 0;
}
/* The step both lines share: it must still be there, hold the hash both legs expect and be a whole place to rest. */
static int ja_meet_point(const JaLeg* a, const JaLeg* b, JaChk* c) {
  JrnRec r;
  int rc;
  if (a->depth || b->depth) c->item = 1;                      /* resting on q would leave an item on nobody */
  if (!a->t) {                                                /* the root: both lines start from the same image */
    if (a->has && b->has && a->pre != b->pre) c->diverged = 1;
    return 0;
  }
  rc = jrn_find(&s_j, a->t, &r);
  if (rc) return rc;                                         /* JRN_E_FLOOR: the shared step is no longer kept */
  if ((a->has && r.post != a->pre) || (b->has && r.post != b->pre)) c->diverged = 1;
  if (ja_half_name(r.name)) c->half = 1;
  return 0;
}

int __attribute__((noinline)) jrnapp_branch_check(uint32_t x, uint32_t w, uint32_t* q, int* down, int* up, char stop[25]) {
  JaLeg a = { 0, 0, 0, 0, 1 }, b = { 0, 0, 0, 0, 0 };
  JaChk c;
  int rc;
  if (stop) stop[0] = 0;
  if (!q || !down || !up || !s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  *q = 0; *down = 0; *up = 0;
  rc = jrnapp_flush();                                       /* the line being left is on the card before anything moves */
  if (rc || jrn_pending(&s_j)) return rc ? rc : JRN_E_STATE;
  if (!w || !x) return JRN_E_ARG;
  memset(&c, 0, sizeof c);
  a.t = jrn_cursor(&s_j); a.pre = jrn_hash(&s_j);             /* C's post must be the image's hash */
  b.t = x;
  rc = ja_depth_above(w, x, &b.depth);
  if (rc) return rc;
  rc = ja_meet(&a, &b, x, &c);
  if (rc) return rc;
  rc = ja_meet_point(&a, &b, &c);
  if (rc) return rc;
  if (c.crossed) { if (stop) memcpy(stop, c.name, 25); return JRN_E_CROSSED; }
  if (c.half) { if (stop) memcpy(stop, "half a swap", 12); return JRN_E_CROSSED; }
  if (c.item) { if (stop) memcpy(stop, "Give item", 10); return JRN_E_CROSSED; }
  if (c.diverged) return JRN_E_DIVERGED;
  *q = a.t; *down = (int)a.n; *up = (int)b.n;
  return jrn_drops_next(&s_j, a.t) ? JRNAPP_ASK_DROP : 0;
}

int __attribute__((noinline)) jrnapp_branch_aim(uint32_t w) {
  if (!w || !s_r || !s_r->j || s_state != JA_OK) return JRN_E_ARG;
  if (s_r->depth) return JRN_E_STATE;                        /* a scope is open: a staged copy is mid-edit */
  return jrn_aim(&s_j, w);
}
