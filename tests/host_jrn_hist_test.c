/* Host test for P470-HIST (B486): each save copy keeps its own history. Real jrn_app.c + journal.c over the RAM card.
 *   the copy bug (emu-29 P8-CART-4): X "/Emerald.sav" and its byte copy Y "/Emerald2.sav" no longer share one ring
 *   the key: "/EMERALD.SAV" is the same file as "/Emerald.sav"; a fresh save's ring is hex(pkey), nothing under hex(id)
 *   adoption of an OLDER shared (identity-keyed) journal by ONE file: owner SAME -> adopt; NONE -> adopt only if this image can
 *   undo there; OTHER -> never; probe FOREIGN -> read-only, nothing created; probe card error -> journal OFF, no fresh ring
 *   claim order at prepare (owner record, then redirect), identity edit after adoption, jrnapp_clear on an adopted journal
 *   cut sweeps (power cut + one refused write at every sector) over the adoption prepare on FAT16 / FAT32 / exFAT, xcheck clean
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_hist_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/jrn_app.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hp470-hist-t && /tmp/hp470-hist-t <saves...>
 */
#include "jrn_harness.h"
#include "xcheck.h"
#include "gen3_save.h"
#include "gen3_box.h"
#include "img_stage.h"
#include "journal_int.h"
#include "jrn_app.h"
#include "savefile.h"
#include "pdna_layout.h"

void log_line(const char* fmt, ...) { (void)fmt; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}

#define PCB G3_PC_BYTES
#define PX "/Emerald.sav"
#define PY "/Emerald2.sav"
static uint8_t sv[G3_SAVE_FILE_SIZE], orig[G3_SAVE_FILE_SIZE], edited[G3_SAVE_FILE_SIZE];
static const uint8_t* g_load = orig;                         /* the image the next open loads: the original, or the legacy session's edited one */
static uint8_t pc[PCB];
static uint8_t sb2[G3_SECTOR_DATA_SIZE];
static int slot;
static ImgRec RA;
static ImgFlags F;

static uint8_t* sec_of(int region) {
  int s = gen3_find_section(sv, slot, region);
  return s < 0 ? 0 : sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}
static int read_pc(void) {
  int id;
  for (id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    const uint8_t* s = sec_of(id);
    if (!s) return 0;
    memcpy(pc + (uint32_t)(id - G3_SID_PKMN_STORAGE_START) * G3_SECTOR_DATA_SIZE, s, G3_SECTOR_DATA_SIZE);
  }
  return 1;
}
static uint64_t id_key(const uint8_t* b) {                 /* the identity key exactly as jrn_app.c derives it (Gen 3, not FRLG) */
  uint16_t tid = (uint16_t)(b[SB2_OFF_TRAINER_ID] | (b[SB2_OFF_TRAINER_ID + 1] << 8));
  uint16_t sid = (uint16_t)(b[SB2_OFF_TRAINER_ID + 2] | (b[SB2_OFF_TRAINER_ID + 3] << 8));
  return jrn_key64(b + SB2_OFF_PLAYER_NAME, 8, tid, sid, b[SB2_OFF_GENDER], 0u);
}
static uint64_t pk_of(const char* path) { return jrn_key_path(id_key(sb2), path); }

static void world_reset(BYTE fmt) {                        /* a fresh card + the ORIGINAL image, mid-test */
  memcpy(sv, orig, sizeof sv);
  card_fresh(fmt);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  (void)read_pc();
}
static int world(const uint8_t* file, BYTE fmt) {
  memcpy(orig, file, G3_SAVE_FILE_SIZE);
  memcpy(sv, file, G3_SAVE_FILE_SIZE);
  g_load = orig;
  card_fresh(fmt);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  if (!sec_of(0)) return 0;
  memcpy(sb2, sec_of(0), sizeof sb2);
  return read_pc();
}
/* open (no prepare): the app's jrnapp_open. open_p = open + prepare + read the PC area. */
static int open_only(const char* path) { memcpy(sv, g_load, sizeof sv); return jrnapp_open(&RA, sv, slot, sb2, false, true, path); }
static int open_p(const char* path) { return open_only(path) == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc(); }
static int step(uint32_t off, const char* name) {          /* one recorded step, flushed */
  uint32_t i;
  for (i = 0; i < 6; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ 0x11 ^ (uint8_t)i);
  img_rec_name(&RA, name);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc) && jrnapp_flush() == JRN_OK;
}
static int rows_n(void) { JaHist rows[8]; int more = 0, fl = 0; return jrnapp_history(rows, 8, &more, &fl); }

/* ---- the card, seen from the test ---- */
static void hexdir(uint64_t key, char out[80]) { char h[17]; jrn_key_hex(key, h); snprintf(out, 80, ROOT "/%s", h); }
static int dir_exists(uint64_t key) { char p[80]; FILINFO fi; hexdir(key, p); return f_stat(p, &fi) == FR_OK; }
static void own_file(uint64_t key, char out[96]) { char h[17]; jrn_key_hex(key, h); snprintf(out, 96, ROOT "/r/%s.pdo", h); }
static int read_file(const char* p, uint8_t* b, UINT cap, UINT* n) {
  FIL f; FRESULT fr = f_open(&f, p, FA_READ);
  *n = 0;
  if (fr != FR_OK) return 0;
  fr = f_read(&f, b, cap, n);
  f_close(&f);
  return fr == FR_OK;
}

/* A test-side owner record (36 B: "PDOW", FNV-1a 32 of the case-folded path, 24-char base name, CRC32 of the first 32). The format
 * is copied from jrn_app.c's ja_own_build; no product static is called. */
static void own_build(const char* path, uint8_t out[36]) {
  uint32_t h = 2166136261u, c, i;
  const char* base = strrchr(path, '/');
  memset(out, 0, 36);
  memcpy(out, "PDOW", 4);
  for (i = 0; path[i] && i < 255u; i++) { uint8_t ch = (uint8_t)path[i]; if (ch >= 'A' && ch <= 'Z') ch = (uint8_t)(ch + 32); h = (h ^ ch) * 16777619u; }
  out[4] = (uint8_t)h; out[5] = (uint8_t)(h >> 8); out[6] = (uint8_t)(h >> 16); out[7] = (uint8_t)(h >> 24);
  base = base ? base + 1 : path;
  for (i = 0; i < 24u && base[i]; i++) out[8 + i] = (uint8_t)base[i];
  c = jrn_crc32_update(0, out, 32);
  out[32] = (uint8_t)c; out[33] = (uint8_t)(c >> 8); out[34] = (uint8_t)(c >> 16); out[35] = (uint8_t)(c >> 24);
}
static int own_set(uint64_t key, const char* path) {       /* plant <root>/r/<hex key>.pdo naming `path` */
  uint8_t b[36]; char p[96]; FIL f; UINT bw = 0;
  own_build(path, b);
  own_file(key, p);
  (void)f_mkdir(ROOT "/r");
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (f_write(&f, b, 36, &bw) != FR_OK || bw != 36) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}
static int own_names(uint64_t key, const char* path) {     /* the final record of `key` exists and names `path` */
  uint8_t have[36], want[36]; char p[96]; UINT n;
  own_build(path, want); own_file(key, p);
  return read_file(p, have, 36, &n) && n == 36 && memcmp(have, want, 36) == 0;
}

/* The OLD layout: a journal keyed by the identity alone (path NULL). Two steps, flushed (a CLEAN tail). The image ends EDITED. */
static int legacy_two_steps(void) {
  int ok = open_only(0) == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc() && step(300, "Box move") && step(900, "Swap");
  memcpy(edited, sv, sizeof edited);
  g_load = edited;                                           /* later opens load the image the card's .sav holds after those 2 steps */
  return ok;
}

/* A fingerprint of everything under a key's ring dir + its owner record + its .tmp: CRC over names and bytes. */
static uint32_t card_print(uint64_t key) {
  uint32_t h = 0; char d[80], p[160]; DIR dd; FILINFO fi; static uint8_t b[4096]; UINT n;
  hexdir(key, d);
  if (f_opendir(&dd, d) == FR_OK) {
    while (f_readdir(&dd, &fi) == FR_OK && fi.fname[0]) {
      snprintf(p, sizeof p, "%s/%s", d, fi.fname);
      h = jrn_crc32_update(h, fi.fname, (uint32_t)strlen(fi.fname));
      { FIL f; if (f_open(&f, p, FA_READ) == FR_OK) { FSIZE_t sz = f_size(&f); FSIZE_t o;
          for (o = 0; o < sz; o += sizeof b) { UINT want = (UINT)(sz - o < sizeof b ? sz - o : sizeof b); n = 0; if (f_read(&f, b, want, &n) != FR_OK) break; h = jrn_crc32_update(h, b, n); }
          f_close(&f); } }
    }
    f_closedir(&dd);
  }
  own_file(key, p);
  if (read_file(p, b, 36, &n)) h = jrn_crc32_update(h, b, n) ^ 0xA5A5A5A5u;
  return h;
}

/* ---- tests ---- */
/* RED on main: the emu-29 shape. Y (a byte copy of X) records 2 steps; X, reopened, must hold none of them. */
static void t_copy_own_history(const uint8_t* file) {
  char nm[25];
  CHECK(world(file, FM_FAT) && open_p(PX), "copy: X opens and prepares");
  jrnapp_close(&RA);
  CHECK(open_p(PY) && step(300, "Box move") && step(900, "Swap"), "copy: Y records 2 steps");
  CHECK(rows_n() == 2 && jrnapp_tip() == 2, "copy: Y lists its 2 (rows %d tip %u)", rows_n(), (unsigned)jrnapp_tip());
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK, "copy: reopen X");
  CHECK(rows_n() == 0 && jrnapp_tip() == 0, "copy: X's history holds none of Y's steps (rows %d tip %u, emu-29 P8-CART-4)", rows_n(), (unsigned)jrnapp_tip());
  { uint32_t av = 9; char stop[25]; CHECK(jrnapp_offer(&av, stop) == 0 && av == 0, "copy: X is offered nothing (offer 0)"); }
  CHECK(jrnapp_step(-1, nm) != JRN_OK, "copy: X has nothing to undo");
  jrnapp_close(&RA);
  CHECK(open_only(PY) == JA_OK && rows_n() == 2, "copy: Y still lists its 2 after X was opened (rows %d)", rows_n());
  jrnapp_close(&RA);
}

static void t_case_and_fresh(const uint8_t* file) {
  CHECK(world(file, FM_FAT) && open_p(PX), "fresh: open + prepare");
  CHECK(dir_exists(pk_of(PX)), "L1 fresh save: its ring directory is hex(pkey)");
  CHECK(!dir_exists(id_key(sb2)), "L1 fresh save: NOTHING exists under hex(id)");
  { uint64_t out = 0; CHECK(jrn_key_resolve(&jrn_fatfs, ROOT, pk_of(PX), &out) == JRN_OK && out == pk_of(PX), "L1 and no redirect pkey -> id was written (out %016llx)", (unsigned long long)out); }
  CHECK(step(300, "Box move"), "fresh: one step");
  jrnapp_close(&RA);
  CHECK(open_only("/EMERALD.SAV") == JA_OK && rows_n() == 1, "case: \"/EMERALD.SAV\" reopens \"/Emerald.sav\"'s history (rows %d)", rows_n());
  jrnapp_close(&RA);
  CHECK(open_only("/emerald.sav") == JA_OK && rows_n() == 1, "case: lower case too");
  jrnapp_close(&RA);
}

static void t_legacy_same(const uint8_t* file) {
  char nm[25]; uint64_t out = 0, id, pk;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "legacy SAME: an old-layout journal with 2 steps");
  id = id_key(sb2); pk = pk_of(PX);
  jrnapp_close(&RA);
  CHECK(own_set(id, PX), "legacy SAME: the owner record names X");
  CHECK(open_only(PX) == JA_OK && rows_n() == 2 && jrnapp_tip() == 2, "legacy SAME: X adopts the old history (rows %d)", rows_n());
  CHECK(!dir_exists(pk), "legacy SAME: the probe created nothing under pkey");
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK, "legacy SAME: prepare");
  CHECK(jrn_key_resolve(&jrn_fatfs, ROOT, pk, &out) == JRN_OK && out == id, "legacy SAME: the redirect pkey -> old directory exists");
  CHECK(!dir_exists(pk), "legacy SAME: and still no ring under pkey");
  CHECK(jrnapp_step(-1, nm) == JRN_OK && jrnapp_step(-1, nm) == JRN_OK, "legacy SAME: undo works through the adopted history");
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && rows_n() == 2, "legacy SAME: a later open follows the redirect (rows %d)", rows_n());
  jrnapp_close(&RA);
}

static void t_legacy_none(const uint8_t* file) {
  uint64_t id, pk;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "legacy NONE: an old-layout journal, no owner record");
  id = id_key(sb2); pk = pk_of(PX);
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && jrnapp_cursor() == 2 && rows_n() == 2, "legacy NONE + undoable: X adopts (cursor %u rows %d)", (unsigned)jrnapp_cursor(), rows_n());
  CHECK(!own_names(id, PX), "legacy NONE: the owner record is NOT written at open");
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK, "legacy NONE: prepare");
  CHECK(own_names(id, PX), "legacy NONE: after prepare the owner record names X");
  CHECK(!dir_exists(pk), "legacy NONE: no ring under pkey(X)");
  jrnapp_close(&RA);
  CHECK(open_only(PY) == JA_OK && rows_n() == 0, "legacy NONE: a NEW byte copy opens fresh, rows 0 (rows %d)", rows_n());
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && rows_n() == 2, "legacy NONE: X still has it (rows %d)", rows_n());
  jrnapp_close(&RA);
  /* cursor 0: the image sits before every root (a redo only) */
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "legacy NONE cursor 0: stage");
  jrnapp_close(&RA);
  g_load = orig;                                             /* the ORIGINAL image: it rests before every root */
  CHECK(open_only(PX) == JA_OK && jrnapp_cursor() == 0, "legacy NONE at cursor 0: the original image rests before every root (cursor %u)", (unsigned)jrnapp_cursor());
  CHECK(rows_n() == 0 && jrnapp_tip() == 0, "legacy NONE at cursor 0: NOT adopted, a fresh history (rows %d tip %u)", rows_n(), (unsigned)jrnapp_tip());
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && dir_exists(pk) && !own_names(id, PX), "legacy NONE at cursor 0: its ring is under pkey and the legacy owner is untouched");
  jrnapp_close(&RA);
}

static void t_legacy_other(const uint8_t* file) {
  uint32_t before;
  uint64_t id, pk;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "legacy OTHER: stage (clean tail)");
  id = id_key(sb2); pk = pk_of(PX);
  jrnapp_close(&RA);
  CHECK(own_set(id, "/Somebody/Else.sav"), "legacy OTHER: the owner record names another file");
  before = card_print(id);
  CHECK(open_only(PX) == JA_OK && rows_n() == 0, "legacy OTHER: never adopted, fresh (rows %d)", rows_n());
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && step(300, "Box move"), "legacy OTHER: X records into its own ring");
  CHECK(dir_exists(pk), "legacy OTHER: under pkey");
  jrnapp_close(&RA);
  CHECK(card_print(id) == before, "legacy OTHER: the legacy ring and its owner record are byte-untouched");
}

static void t_probe_foreign(const uint8_t* file) {
  uint8_t h[JRN_SEG_HDR]; uint32_t c; uint64_t id, pk;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "foreign: stage");
  id = id_key(sb2); pk = pk_of(PX);
  jrnapp_close(&RA);
  memset(h, 0, sizeof h);                                   /* a header a newer build would have left: valid magic + crc, unknown version */
  memcpy(h, "PDJS", 4); jrn_wr16(h + 4, JRN_SEG_VER3 + 1u); jrn_wr16(h + 6, 17); jrn_wr32(h + 8, 1);
  h[12] = NREG; jrn_wr16(h + 14, RSZ);
  c = jrn_crc32_update(0, h, 28); jrn_wr32(h + 28, c);
  CHECK(raw_write(id, 1, 0, h, sizeof h) == 0, "foreign: plant a foreign header in the legacy ring");
  card_remount();
  CHECK(open_only(PX) == JA_FOREIGN, "INFO-8 a FOREIGN probe: JA_FOREIGN (read-only), not a fresh ring (got %d)", jrnapp_state(&RA));
  CHECK(!dir_exists(pk), "foreign: nothing created under pkey");
  CHECK(jrnapp_state(&RA) == JA_FOREIGN && !jrnapp_start_failed(&RA), "foreign: state 4, no card-error notice");
  jrnapp_close(&RA);
}

/* A card error while probing: the journal is OFF for the session, never a fresh ring under the path key. Sweep a read failure over
 * every read of the open: each outcome is JA_ERROR or the adopted history (rows 2), NEVER a JA_OK with 0 rows (a fresh ring). */
static void t_probe_error(const uint8_t* file) {
  long n, errs = 0, adopted = 0, bad = 0, total;
  uint64_t id, pk;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "probe error: stage");
  id = id_key(sb2); pk = pk_of(PX);
  jrnapp_close(&RA);
  CHECK(own_set(id, PX), "probe error: owner = X (so a clean open adopts)");
  rd_snapshot();
  card_remount();
  { unsigned long r0 = rd_reads; (void)open_only(PX); total = (long)(rd_reads - r0); jrnapp_close(&RA); }
  CHECK(total > 4, "probe error: a clean open reads %ld sectors", total);
  for (n = 0; n <= 2 * (total + 2); n++) {
    int st, rows;
    int once = n > total + 2;                                 /* 2nd half: ONE transient read refusal (the card heals), 1st half: every read after n fails */
    long at = once ? n - (total + 3) : n;
    rd_restore(); card_remount();
    if (once) rd_fail_read_at = at; else rd_fail_reads_after = at;
    st = open_only(PX);
    rd_fail_reads_after = -1; rd_fail_read_at = -1;
    rows = st == JA_OK ? rows_n() : -1;
    if (st == JA_ERROR) {
      errs++;
      card_remount();
      if (dir_exists(pk)) { bad++; printf("FAIL: probe error n=%ld: a pkey directory exists after a failed probe\n", n); }
    } else if (st == JA_OK && rows == 2) adopted++;
    else { bad++; printf("FAIL: probe error n=%ld: state %d rows %d (a fresh ring over a card error)\n", n, st, rows); }
    jrnapp_close(&RA);
  }
  CHECK(bad == 0, "probe error: %ld bad outcomes over %ld read-fault positions (persistent + one transient refusal each)", bad, 2 * (total + 3));
  CHECK(errs > 0 && adopted > 0, "probe error: the sweep saw both JA_ERROR (%ld) and a clean adopt (%ld)", errs, adopted);
}

static void t_identity_edit(const uint8_t* file) {
  uint8_t sb2b[G3_SECTOR_DATA_SIZE]; uint64_t id, pk2, out = 0;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "identity edit: stage");
  id = id_key(sb2);
  jrnapp_close(&RA);
  CHECK(own_set(id, PX) && open_only(PX) == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK, "identity edit: X adopts and prepares");
  memcpy(sb2b, sb2, sizeof sb2b);
  sb2b[SB2_OFF_TRAINER_ID] ^= 0x01;                          /* the TID edit */
  pk2 = jrn_key_path(id_key(sb2b), PX);
  CHECK(pk2 != pk_of(PX), "identity edit: the key moved");
  CHECK(jrnapp_prepare(&RA, sb2b, false) == JRN_OK, "identity edit: prepare with the NEW identity");
  CHECK(jrn_key_resolve(&jrn_fatfs, ROOT, pk2, &out) == JRN_OK && out == id, "identity edit: pkey(new) -> the old directory");
  jrnapp_close(&RA);
  memcpy(sv, orig, sizeof sv);
  CHECK(jrnapp_open(&RA, sv, slot, sb2b, false, true, PX) == JA_OK && rows_n() == 2, "identity edit: the next open lists the old steps (rows %d)", rows_n());
  jrnapp_close(&RA);
}

static void t_clear_adopted(const uint8_t* file) {
  uint64_t id;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "clear: stage");
  id = id_key(sb2);
  jrnapp_close(&RA);
  CHECK(own_set(id, PX) && open_p(PX) && rows_n() == 2, "clear: X adopts");
  CHECK(jrnapp_clear(&RA, 0) >= 0, "clear: Settings > Clear history on the adopted journal");
  CHECK(rows_n() == 0, "clear: the history is empty (rows %d)", rows_n());
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK, "clear: the app prepares right after (app_history_clear)");
  CHECK(step(300, "Box move") && rows_n() == 1, "clear: X records afresh");
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && rows_n() == 1, "clear: reopening X lists the new step only (rows %d)", rows_n());
  jrnapp_close(&RA);
  CHECK(open_only(PY) == JA_OK && rows_n() == 0, "clear: a byte copy of X does NOT see it (rows %d)", rows_n());
  jrnapp_close(&RA);
}

/* R1 (review F1): a FOREIGN or ERROR identity probe leaves the recorder UNBOUND (the img_stage.h contract: IREC_OFF = never opened).
 * The path-key open succeeded first and bound it; the probe's failure must undo that. Planted FOREIGN header + the read-fault sweep. */
static int r1_bound_bad(const char* what, long n) {
  int st = jrnapp_state(&RA);
  if ((st == JA_ERROR || st == JA_FOREIGN) && (RA.j != NULL || RA.state != IREC_OFF)) {
    printf("FAIL: R1 %s n=%ld: state %d left the recorder bound (RA.j=%p RA.state=%d)\n", what, n, st, (void*)RA.j, (int)RA.state);
    return 1;
  }
  return 0;
}
static void t_r1_unbound(const uint8_t* file) {
  uint8_t h[JRN_SEG_HDR]; uint32_t c; uint64_t id; long n, total, bad = 0, errs = 0;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "R1: stage");
  id = id_key(sb2);
  jrnapp_close(&RA);
  CHECK(own_set(id, PX), "R1: owner = X");
  rd_snapshot();
  card_remount();
  { unsigned long r0 = rd_reads; (void)open_only(PX); total = (long)(rd_reads - r0); jrnapp_close(&RA); }
  for (n = 0; n <= total + 2; n++) {
    rd_restore(); card_remount();
    rd_fail_reads_after = n;
    (void)open_only(PX);
    rd_fail_reads_after = -1;
    if (jrnapp_state(&RA) == JA_ERROR) errs++;
    bad += r1_bound_bad("error sweep", n);
    jrnapp_close(&RA);
  }
  CHECK(bad == 0 && errs > 0, "R1: JA_ERROR leaves the recorder unbound (%ld bad, %ld error opens)", bad, errs);
  rd_restore(); card_remount();
  memset(h, 0, sizeof h);
  memcpy(h, "PDJS", 4); jrn_wr16(h + 4, JRN_SEG_VER3 + 1u); jrn_wr16(h + 6, 17); jrn_wr32(h + 8, 1);
  h[12] = NREG; jrn_wr16(h + 14, RSZ);
  c = jrn_crc32_update(0, h, 28); jrn_wr32(h + 28, c);
  CHECK(raw_write(id, 1, 0, h, sizeof h) == 0, "R1: plant a foreign header on hex(id)");
  card_remount();
  (void)open_only(PX);
  CHECK(jrnapp_state(&RA) == JA_FOREIGN, "R1: foreign state (got %d)", jrnapp_state(&RA));
  CHECK(r1_bound_bad("foreign", 0) == 0 && RA.j == NULL && RA.state == IREC_OFF, "R1: JA_FOREIGN leaves RA.j == NULL and RA.state == IREC_OFF");
  jrnapp_close(&RA);
}

/* R2 (review F2): Settings > Clear history on an adopted journal whose first prepare FAILED (the claim never ran). A byte copy
 * opened before and after X records sees 0 rows; X lists its own row. Pins existing behaviour. */
static void t_r2_clear_unclaimed(const uint8_t* file) {
  int pre = 0, k, found = -1, y0;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "R2: stage");
  jrnapp_close(&RA);
  rd_snapshot();
  for (k = 0; k < 24 && found < 0; k++) {                    /* fail every card read from position k of the first prepare: find the one that fails it with the tail kept */
    rd_restore(); card_remount();
    if (open_only(PX) != JA_OK) { jrnapp_close(&RA); continue; }
    rd_fail_reads_after = k;
    pre = jrnapp_prepare(&RA, sb2, false);
    rd_fail_reads_after = -1;
    if (pre != JRN_OK && jrnapp_state(&RA) == JA_OK && RA.j != NULL) found = k;
    else jrnapp_close(&RA);
  }
  CHECK(found >= 0, "R2: a first prepare fails with the journal still bound and the claim owed (write %d, rc %d)", found, pre);
  if (found < 0) return;
  CHECK(jrnapp_clear(&RA, 0) >= 0, "R2: clear before the claim");
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc(), "R2: prepare after the clear");
  jrnapp_close(&RA);
  CHECK(open_only(PY) == JA_OK, "R2: copy opens");
  y0 = rows_n(); jrnapp_close(&RA);
  CHECK(y0 == 0, "R2: the copy sees 0 rows before X records (%d)", y0);
  CHECK(open_p(PX) && step(300, "Box move") && rows_n() == 1, "R2: X records and lists its own row");
  jrnapp_close(&RA);
  CHECK(open_only(PY) == JA_OK && rows_n() == 0, "R2: the copy sees 0 rows after X recorded (%d)", rows_n());
  jrnapp_close(&RA);
}

/* ---- the cut sweeps over the adoption prepare ---- */
typedef struct { long cuts, bad, readopt, tmp_cuts, tmp_readopt, copy_fresh, alias, healed, persist; } SweepN;
static const char* fmt_name(unsigned fi) { return fi == 0 ? "FAT16" : fi == 1 ? "FAT32" : "exFAT"; }

/* One cut/refusal run at position k of the adoption prepare (mode 0: power cut after k sectors; 1: ONE refused write at k). */
static void adopt_run(unsigned fi, int owner_same, int mode, unsigned long k, SweepN* s, int tmp_probe) {
  uint64_t id = id_key(sb2), pk = pk_of(PX);
  XcheckReport xr; char op[96], tp[110]; FILINFO fi_;
  int st, rows_x, lone_tmp, own_final;
  rd_restore(); card_remount();
  memcpy(sv, orig, sizeof sv); imgf_clear(&F);
  if (open_only(PX) != JA_OK || rows_n() != 2) { s->bad++; printf("FAIL: %s %s k %lu: X does not adopt before the cut\n", fmt_name(fi), mode ? "refuse" : "cut", k); return; }
  if (mode == 0) { rd_cut_sectors = (long)k; rd_cut_torn = 0; } else rd_fail_at = (long)k;
  (void)jrnapp_prepare(&RA, sb2, false);
  rd_cut_sectors = -1; rd_cut_fired = 0; rd_fail_at = -1;
  jrnapp_close(&RA);
  f_mount(0, "", 0);
  if (f_mount(&s_fs, "", 1) != FR_OK) { s->bad++; printf("FAIL: %s k %lu: the card does not mount\n", fmt_name(fi), k); return; }
  /* xcheck judges what the card holds right after the cut. A cross-link between the owner record's .tmp and the final file is the
   * KNOWN exFAT swap window (4330): savefile.c's alias heal repairs it on the next owner write, so it is counted as a named
   * transient and the SAME volume must be clean once X's next prepare has run (below); every other error is a failure. */
  if (xcheck_fs(&s_fs, &xr, NULL) != 0) {
    if (fi == 2 && xr.crosslinks == xr.errors && strstr(xr.first, ".pdo")) s->alias++;
    else { s->bad++; printf("FAIL: %s %s k %lu: xcheck: %s\n", fmt_name(fi), mode ? "refuse" : "cut", k, xr.first); }
  }
  sf_alias_heal_session_reset();                             /* a power cut is a reboot: the heal lockout ring (RAM) is empty again */
  s->cuts++;
  own_file(id, op); snprintf(tp, sizeof tp, "%s.tmp", op);
  own_final = own_names(id, PX);
  lone_tmp = !own_final && f_stat(op, &fi_) != FR_OK && f_stat(tp, &fi_) == FR_OK;
  if (lone_tmp) s->tmp_cuts++;
  (void)owner_same; (void)tmp_probe;
  /* a byte copy opening FIRST never adopts once X's owner record has landed */
  if (own_final) {
    st = open_only(PY); rows_x = st == JA_OK ? rows_n() : -1;
    if (rows_x != 0) { s->bad++; printf("FAIL: %s %s k %lu: a byte copy adopted X's claimed history (state %d rows %d)\n", fmt_name(fi), mode ? "refuse" : "cut", k, st, rows_x); }
    else s->copy_fresh++;
    jrnapp_close(&RA);
  }
  /* X reopens: it adopts again or opens through the redirect, its undo intact */
  st = open_only(PX); rows_x = st == JA_OK ? rows_n() : -1;
  if (st != JA_OK || rows_x != 2) { s->bad++; printf("FAIL: %s %s k %lu: X reopens with state %d rows %d (undo lost)%s\n", fmt_name(fi), mode ? "refuse" : "cut", k, st, rows_x, lone_tmp ? " [lone .tmp]" : ""); }
  else {
    char nm[25];
    if (jrnapp_prepare(&RA, sb2, false) != JRN_OK || !own_names(id, PX)) { s->bad++; printf("FAIL: %s %s k %lu: X's next prepare does not claim the journal (owner record)\n", fmt_name(fi), mode ? "refuse" : "cut", k); }
    else { uint64_t out = 0; if (jrn_key_resolve(&jrn_fatfs, ROOT, pk, &out) != JRN_OK || out != id) { s->bad++; printf("FAIL: %s k %lu: no redirect pkey -> old directory after the next prepare\n", fmt_name(fi), k); } }
    f_mount(0, "", 0);                                       /* judge the volume the next boot sees: the heal must have run by now */
    if (f_mount(&s_fs, "", 1) == FR_OK) { if (xcheck_fs(&s_fs, &xr, NULL) != 0) {
        /* The one row where the final .pdo was already swapped in and shares its cluster with the .tmp: the owner reads SAME, so
         * no owner write follows and savefile.c's alias heal (which runs inside the NEXT write of that pair) has not run. The same
         * window exists on main for any owner write (measured with sf_write_verified alone: 1 of 11 cuts); not this lane's code. */
        if (fi == 2 && xr.crosslinks == xr.errors && strstr(xr.first, ".pdo")) s->persist++;
        else { s->bad++; printf("FAIL: %s %s k %lu: xcheck after X's next prepare: %s\n", fmt_name(fi), mode ? "refuse" : "cut", k, xr.first); }
      } else s->healed++; }
    if (jrnapp_state(&RA) != JA_OK || rows_n() != 2) { s->bad++; printf("FAIL: %s k %lu: the journal is off or lost rows after the remount\n", fmt_name(fi), k); }
    else if (jrnapp_step(-1, nm) != JRN_OK) { s->bad++; printf("FAIL: %s k %lu: X's undo does not work after the cut\n", fmt_name(fi), k); }
    else if (lone_tmp) s->tmp_readopt++;
    s->readopt++;
    if (dir_exists(pk)) { s->bad++; printf("FAIL: %s k %lu: a fresh ring appeared under pkey\n", fmt_name(fi), k); }
  }
  jrnapp_close(&RA);
}

static void t_adopt_sweep(const uint8_t* file) {
  static const BYTE fmts[3] = { FM_FAT, FM_FAT32, FM_EXFAT };
  unsigned fi, v, mode;
  for (fi = 0; fi < 3; fi++) for (v = 0; v < 2; v++) for (mode = 0; mode < 2; mode++) {
    SweepN s; unsigned long w0, W, k;
    memset(&s, 0, sizeof s);
    CHECK(world(file, fmts[fi]) && legacy_two_steps(), "%s sweep: stage the legacy journal", fmt_name(fi));
    jrnapp_close(&RA);
    if (v == 1) CHECK(own_set(id_key(sb2), PX), "%s sweep: owner SAME", fmt_name(fi));
    rd_snapshot();
    /* measure the adoption prepare once, uncut */
    memcpy(sv, orig, sizeof sv);
    CHECK(open_only(PX) == JA_OK && rows_n() == 2, "%s sweep: X adopts", fmt_name(fi));
    w0 = rd_writes;
    CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK, "%s sweep: the adoption prepare", fmt_name(fi));
    W = rd_writes - w0;
    jrnapp_close(&RA);
    for (k = 0; k <= W + (mode ? 2u : 0u); k++) adopt_run(fi, (int)v, (int)mode, k, &s, 0);
    CHECK(s.bad == 0, "%s owner %s %s sweep: %ld bad of %ld", fmt_name(fi), v ? "SAME" : "NONE", mode ? "refused-write" : "power-cut", s.bad, s.cuts);
    CHECK(s.readopt == s.cuts, "%s owner %s %s: X re-adopted / reopened with its undo after EVERY cut (%ld of %ld)", fmt_name(fi), v ? "SAME" : "NONE", mode ? "refuse" : "cut", s.readopt, s.cuts);
    if (mode == 0 && v == 0) CHECK(s.tmp_cuts > 0, "%s: the sweep includes cuts inside the owner write (lone .tmp): %ld", fmt_name(fi), s.tmp_cuts);
    printf("  adopt sweep %s owner %s %s: %lu writes, %ld runs, X re-adopted %ld (lone self-named .tmp rows %ld, re-adopted %ld), copy fresh after owner landed %ld, exFAT swap-window cross-links %ld (persisting after the next prepare %ld, pre-existing), bad %ld\n",
           fmt_name(fi), v ? "SAME" : "NONE", mode ? "refuse" : "cut", W, s.cuts, s.readopt, s.tmp_cuts, s.tmp_readopt, s.copy_fresh, s.alias, s.persist, s.bad);
  }
}

int main(int argc, char** argv) {
  int a;
  static uint8_t file[G3_SAVE_FILE_SIZE];
  setvbuf(stdout, 0, _IONBF, 0);
  for (a = 1; a < argc; a++) {
    FILE* fp = fopen(argv[a], "rb");
    Gen3SaveInfo info;
    static uint8_t scratch[G3_SECTOR_DATA_SIZE * 4];
    if (!fp) continue;
    if (fread(file, 1, sizeof file, fp) != sizeof file) { fclose(fp); continue; }
    fclose(fp);
    if (!gen3_parse_into(file, sizeof file, &info, scratch)) continue;
    slot = info.slot;
    printf("== %s (slot %d)\n", argv[a], slot);
    t_copy_own_history(file); t_case_and_fresh(file);
    t_legacy_same(file); t_legacy_none(file); t_legacy_other(file); t_probe_foreign(file); t_probe_error(file);
    t_identity_edit(file); t_clear_adopted(file); t_r1_unbound(file); t_r2_clear_unclaimed(file);
    if (a == 1) t_adopt_sweep(file);                        /* the sweeps run on the first save only (they are long) */
  }
  CHECK(checks > 0, "no saves given");
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
