/* Host test for B490a (P470-JRNFIX part 2): the history ring is made at the FIRST RECORDED STEP, not at open. Real jrn_app.c +
 * journal*.c + img_stage.c over the real FatFs on a RAM disk.
 *   (a) open + the app's prepare on a fresh save: no ring dir, no owner record; pdna_main.c's sites name the _live prepares and
 *       have no "Preparing undo history" busy_panel call
 *   (b) the first recorded step makes the ring (17 slot files), the owner record names the file, undo restores the bytes
 *   (c) a first step that is a CHAIN; (d) the same for a Game Boy flat image
 *   (e) an existing ring: open + _live still runs the prepare; (f) adoption: the claim order is unchanged
 *   (g) a GB open on a card too small for the ring: the first edit's fill fails, journal OFF, step lost, never "recorded"; B493: the
 *       failed fill gives its clusters back (g1 space, g2 no ring dir) and the edit's own save write succeeds (g3)
 *   sweeps: a power cut and one refused write at every sector over (open, first step) on FAT16 / FAT32 / exFAT; kind 2 (B493): the same
 *       over the failed first fill + give-back of the GB world on the ~300 KiB-free card
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_defer_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/jrn_app.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hp470-defer-t && /tmp/hp470-defer-t <saves...>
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
#define TP "/PokeDNA/t.gb"
#define GKEY 0x1122334455667788ull
#define GB_LEN 0x8000u
#define GCAP 2u                                             /* the GB sweeps use a 3-slot ring (cap 2): thousands of cut points stay cheap */
static uint8_t sv[G3_SAVE_FILE_SIZE], orig[G3_SAVE_FILE_SIZE];
static uint8_t pc[PCB];
static uint8_t sb2[G3_SECTOR_DATA_SIZE];
static int slot;
static ImgRec RA;
static ImgFlags F;
static uint8_t gimg[GB_LEN], gorig[GB_LEN], gbase[GB_LEN];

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
static uint64_t id_key(const uint8_t* b) {
  uint16_t tid = (uint16_t)(b[SB2_OFF_TRAINER_ID] | (b[SB2_OFF_TRAINER_ID + 1] << 8));
  uint16_t sid = (uint16_t)(b[SB2_OFF_TRAINER_ID + 2] | (b[SB2_OFF_TRAINER_ID + 3] << 8));
  return jrn_key64(b + SB2_OFF_PLAYER_NAME, 8, tid, sid, b[SB2_OFF_GENDER], 0u);
}
static uint64_t pk_of(const char* path) { return jrn_key_path(id_key(sb2), path); }
static uint64_t gpk(void) { return jrn_key_path(GKEY, TP); }

static int world(const uint8_t* file, BYTE fmt) {
  memcpy(orig, file, G3_SAVE_FILE_SIZE);
  memcpy(sv, file, G3_SAVE_FILE_SIZE);
  card_fresh(fmt);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  (void)jrnapp_open_gb(&RA, gimg, GKEY, 0, true, TP);       /* jrnapp_open keeps the cap an earlier open set: the GB sweeps use cap 2, so reset it to the default */
  jrnapp_close(&RA);
  if (!sec_of(0)) return 0;
  memcpy(sb2, sec_of(0), sizeof sb2);
  return read_pc();
}
static int open_only(const char* path) { memcpy(sv, orig, sizeof sv); return jrnapp_open(&RA, sv, slot, sb2, false, true, path); }
/* The app's open: jrnapp_open then the _live prepare (app_journal_load). */
static int open_live(const char* path) { return open_only(path) == JA_OK && jrnapp_prepare_live(&RA, sb2, false) == JRN_OK && read_pc(); }
static int step(uint32_t off, const char* name) {          /* one recorded step, flushed */
  uint32_t i;
  for (i = 0; i < 6; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ 0x11 ^ (uint8_t)i);
  img_rec_name(&RA, name);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc) && jrnapp_flush() == JRN_OK;
}
static int big_step(uint32_t off, uint32_t n, const char* name) {   /* a diff of n contiguous bytes: more than one record holds */
  uint32_t i;
  for (i = 0; i < n; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ 0x5A ^ (uint8_t)(i * 7u));
  img_rec_name(&RA, name);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc) && jrnapp_flush() == JRN_OK;
}
static int rows_n(void) { JaHist rows[8]; int more = 0, fl = 0; return jrnapp_history(rows, 8, &more, &fl); }

/* ---- the card, seen from the test ---- */
static void hexdir(uint64_t key, char out[80]) { char h[17]; jrn_key_hex(key, h); snprintf(out, 80, ROOT "/%s", h); }
static int dir_exists(uint64_t key) { char p[80]; FILINFO fi; hexdir(key, p); return f_stat(p, &fi) == FR_OK; }
static void own_file(uint64_t key, char out[96]) { char h[17]; jrn_key_hex(key, h); snprintf(out, 96, ROOT "/r/%s.pdo", h); }
static int own_exists(uint64_t key) { char p[96]; FILINFO fi; own_file(key, p); return f_stat(p, &fi) == FR_OK; }
static int read_file(const char* p, uint8_t* b, UINT cap, UINT* n) {
  FIL f; FRESULT fr = f_open(&f, p, FA_READ);
  *n = 0;
  if (fr != FR_OK) return 0;
  fr = f_read(&f, b, cap, n);
  f_close(&f);
  return fr == FR_OK;
}
static void own_build(const char* path, uint8_t out[36]) {   /* test-side copy of ja_own_build's format */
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
static int own_names(uint64_t key, const char* path) {
  uint8_t have[36], want[36]; char p[96]; UINT n;
  own_build(path, want); own_file(key, p);
  return read_file(p, have, 36, &n) && n == 36 && memcmp(have, want, 36) == 0;
}
static int own_set(uint64_t key, const char* path) {
  uint8_t b[36]; char p[96]; FIL f; UINT bw = 0;
  own_build(path, b);
  own_file(key, p);
  (void)f_mkdir(ROOT "/r");
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (f_write(&f, b, 36, &bw) != FR_OK || bw != 36) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}
static int slot_files(uint64_t key) {                       /* the ring's *.pdj slot files */
  char d[80]; DIR dd; FILINFO fi; int n = 0;
  hexdir(key, d);
  if (f_opendir(&dd, d) != FR_OK) return -1;
  while (f_readdir(&dd, &fi) == FR_OK && fi.fname[0]) { size_t l = strlen(fi.fname); if (l > 4 && strcmp(fi.fname + l - 4, ".pdj") == 0) n++; }
  f_closedir(&dd);
  return n;
}

/* ---- GB flat image helpers ---- */
static int gb_world(BYTE fmt) {
  uint32_t i;
  for (i = 0; i < GB_LEN; i++) gorig[i] = (uint8_t)(i * 29u + (i >> 8) + 3u);
  card_fresh(fmt);
  rd_fattime_hook = jrn_fattime_filter;
  return 1;
}
static int gb_open(uint8_t cap) { memcpy(gimg, gorig, GB_LEN); memcpy(gbase, gorig, GB_LEN); return jrnapp_open_gb(&RA, gimg, GKEY, cap, true, TP) == JA_OK; }
static int gb_open_live(uint8_t cap) { return gb_open(cap) && jrnapp_prepare_live_key(&RA, GKEY) == JRN_OK; }
static void gb_edit(uint32_t off, uint32_t n, const char* name) {   /* the app's commit: change n bytes, record vs the baseline, re-baseline */
  uint32_t i;
  for (i = 0; i < n; i++) gimg[off + i] = (uint8_t)(gimg[off + i] ^ 0x3C ^ (uint8_t)i);
  (void)img_rec_flat(&RA, gbase, gimg, 8, 4096, name);
  memcpy(gbase, gimg, GB_LEN);
}
static int gb_step(uint32_t off, const char* name) { gb_edit(off, 8, name); return jrnapp_flush() == JRN_OK; }

/* ---- the text pin: pdna_main.c's journal prepare sites ---- */
static int count_in(const char* hay, size_t n, const char* needle) {
  size_t k = strlen(needle), i; int c = 0;
  for (i = 0; i + k <= n; i++) if (hay[i] == needle[0] && memcmp(hay + i, needle, k) == 0) c++;
  return c;
}
static void t_text_pin(void) {
  FILE* fp = fopen("source/pdna_main.c", "rb"); size_t n; char* buf; long sz;
  if (!fp) { CHECK(0, "text pin: source/pdna_main.c not readable (run from the project root)"); return; }
  fseek(fp, 0, SEEK_END); sz = ftell(fp); fseek(fp, 0, SEEK_SET);
  buf = sz > 1000 ? (char*)malloc((size_t)sz) : NULL;
  if (!buf) { fclose(fp); CHECK(0, "text pin: pdna_main.c size %ld", sz); return; }
  n = fread(buf, 1, (size_t)sz, fp); fclose(fp);
  CHECK(n == (size_t)sz, "text pin: read pdna_main.c (%lu B)", (unsigned long)n);
  CHECK(count_in(buf, n, "jrnapp_prepare(") == 0 && count_in(buf, n, "jrnapp_prepare_key(") == 0, "text pin: pdna_main.c has no plain jrnapp_prepare / jrnapp_prepare_key call left");
  CHECK(count_in(buf, n, "jrnapp_prepare_live(") == 3 && count_in(buf, n, "jrnapp_prepare_live_key(") == 3,
        "text pin: the four sites name the _live prepares (live %d, live_key %d; load / rest / clear and gb open / rest / clear)",
        count_in(buf, n, "jrnapp_prepare_live("), count_in(buf, n, "jrnapp_prepare_live_key("));
  CHECK(count_in(buf, n, "busy_panel(\"Preparing undo history") == 0, "text pin: no busy_panel(\"Preparing undo history...\") call is left");
  free(buf);
}

/* ---- (a)..(f) ---- */
static void t_fresh_no_ring(const uint8_t* file) {
  CHECK(world(file, FM_FAT), "(a) world");
  CHECK(open_only(PX) == JA_OK, "(a) open");
  CHECK(jrnapp_first_fill_owed(), "(a) a fresh open owes the first fill");
  CHECK(jrnapp_prepare_live(&RA, sb2, false) == JRN_OK, "(a) _live returns OK");
  CHECK(jrnapp_first_fill_owed(), "(a) and the fill is STILL owed (nothing made at open)");
  jrnapp_close(&RA);
  CHECK(!dir_exists(pk_of(PX)) && !dir_exists(id_key(sb2)), "(a) no ring dir under pkey or id");
  CHECK(!own_exists(pk_of(PX)) && !own_exists(id_key(sb2)), "(a) no owner record");
  /* the guard also keeps the card untouched: a read fault from the first read changes nothing for a fresh open */
  CHECK(open_only(PX) == JA_OK, "(a) reopen");
  rd_fail_reads_after = 0;
  CHECK(jrnapp_prepare_live(&RA, sb2, false) == 0, "(a) _live on a fresh open reads nothing (it returned at the guard)");
  rd_fail_reads_after = -1;
  jrnapp_close(&RA);
  CHECK(!dir_exists(pk_of(PX)), "(a) still no ring dir");
}

static void t_first_step_makes_ring(const uint8_t* file) {
  char nm[25]; static uint8_t pc0[PCB]; int rc;
  CHECK(world(file, FM_FAT) && open_live(PX), "(b) open + _live");
  memcpy(pc0, pc, sizeof pc0);
  CHECK(!dir_exists(pk_of(PX)), "(b) before the step: no dir");
  CHECK(step(300, "Box move"), "(b) the first step records and flushes");
  CHECK(RA.state == IREC_OK && RA.lost == 0 && jrnapp_state(&RA) == JA_OK, "(b) state OK, none lost (state %d lost %u ja %d)", RA.state, (unsigned)RA.lost, jrnapp_state(&RA));
  CHECK(dir_exists(pk_of(PX)) && slot_files(pk_of(PX)) == 17, "(b) the dir exists with 17 slot files (%d)", slot_files(pk_of(PX)));
  CHECK(own_names(pk_of(PX), PX), "(b) the owner record names the file");
  CHECK(!jrnapp_first_fill_owed() && rows_n() == 1, "(b) one row, no fill owed (rows %d)", rows_n());
  rc = jrnapp_step(-1, nm);
  CHECK(rc == JRN_OK && read_pc() && memcmp(pc, pc0, sizeof pc) == 0, "(b) undo restores the bytes (rc %d)", rc);
  CHECK(jrnapp_state(&RA) == JA_OK, "(b) state JA_OK after undo");
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && rows_n() == 1, "(b) a reopen lists the step (rows %d)", rows_n());
  jrnapp_close(&RA);
}

static int g_chain_calls;
static int (*g_real_chain)(const char*, int, const JrnBlk*, uint8_t);
static int chain_spy(const char* name, int crossed, const JrnBlk* blk, uint8_t nblk) { g_chain_calls++; return g_real_chain(name, crossed, blk, nblk); }
static void t_first_step_chain(const uint8_t* file) {
  char nm[25]; static uint8_t pc0[PCB]; int rc;
  CHECK(world(file, FM_FAT) && open_live(PX), "(c) open + _live");
  memcpy(pc0, pc, sizeof pc0);
  g_real_chain = RA.chain; g_chain_calls = 0;
  CHECK(g_real_chain != NULL, "(c) the recorder has a chain hook");
  RA.chain = chain_spy;
  CHECK(big_step(300, 1500, "Box move"), "(c) the first step is a chain");
  CHECK(g_chain_calls >= 1, "(c) it went through the chain hook (%d call(s))", g_chain_calls);
  CHECK(RA.state == IREC_OK && RA.lost == 0, "(c) recorded, none lost (state %d lost %u)", RA.state, (unsigned)RA.lost);
  CHECK(slot_files(pk_of(PX)) == 17 && own_names(pk_of(PX), PX), "(c) ring made, owner names the file");
  rc = jrnapp_step(-1, nm);
  CHECK(rc == JRN_OK && read_pc() && memcmp(pc, pc0, sizeof pc) == 0, "(c) one undo restores all 1500 bytes (rc %d)", rc);
  jrnapp_close(&RA);
}

static void t_first_step_gb(void) {
  char nm[25]; int rc;
  CHECK(gb_world(FM_FAT) && gb_open_live(0), "(d) GB open + _live_key");
  CHECK(!dir_exists(gpk()) && !own_exists(gpk()), "(d) a fresh GB open makes no ring");
  CHECK(gb_step(0x1234, "Box move"), "(d) the first GB step records");
  CHECK(RA.state == IREC_OK && RA.lost == 0, "(d) recorded, none lost (state %d lost %u)", RA.state, (unsigned)RA.lost);
  CHECK(slot_files(gpk()) == 17 && own_names(gpk(), TP), "(d) 17 slot files, owner names the file (%d)", slot_files(gpk()));
  rc = jrnapp_step(-1, nm);
  CHECK(rc == JRN_OK && memcmp(gimg, gorig, GB_LEN) == 0, "(d) undo restores the GB image (rc %d)", rc);
  jrnapp_close(&RA);
  /* the same for a first step that is a chain */
  CHECK(gb_world(FM_FAT) && gb_open_live(0), "(d) GB open again");
  g_real_chain = RA.chain; g_chain_calls = 0; RA.chain = chain_spy;
  gb_edit(0x500, 1500, "Edit");
  CHECK(jrnapp_flush() == JRN_OK && g_chain_calls >= 1 && RA.lost == 0, "(d) a first GB step that is a chain records (%d chain call(s), lost %u)", g_chain_calls, (unsigned)RA.lost);
  rc = jrnapp_step(-1, nm);
  CHECK(rc == JRN_OK && memcmp(gimg, gorig, GB_LEN) == 0, "(d) and undoes (rc %d)", rc);
  jrnapp_close(&RA);
}

static void t_existing_ring(const uint8_t* file) {
  int rc;
  CHECK(world(file, FM_FAT) && open_live(PX) && step(300, "Box move"), "(e) a ring exists after one step");
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && !jrnapp_first_fill_owed(), "(e) reopen: the ring is there, no fill owed");
  rd_fail_reads_after = 0;
  rc = jrnapp_prepare_live(&RA, sb2, false);
  rd_fail_reads_after = -1;
  CHECK(rc != 0, "(e) _live on an existing ring still runs the prepare (a refused read shows rc %d)", rc);
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && jrnapp_prepare_live(&RA, sb2, false) == JRN_OK && RA.j && RA.j->seg_last > RA.j->tail_seg,
        "(e) and a clean _live leaves the spare segment (tail %u last %u)", RA.j ? (unsigned)RA.j->tail_seg : 0u, RA.j ? (unsigned)RA.j->seg_last : 0u);
  jrnapp_close(&RA);
}

/* (f) adoption: an old identity-keyed journal; the claim order (owner record, then redirect) is unchanged through _live. */
static int legacy_two_steps(void) {
  int ok = open_only(0) == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc() && step(300, "Box move") && step(900, "Swap");
  memcpy(orig, sv, sizeof orig);
  return ok;
}
static void t_adoption(const uint8_t* file) {
  char nm[25]; uint64_t out = 0, id, pk;
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "(f) an old-layout journal with 2 steps");
  id = id_key(sb2); pk = pk_of(PX);
  jrnapp_close(&RA);
  CHECK(own_set(id, PX), "(f) the owner record names X");
  CHECK(open_only(PX) == JA_OK && rows_n() == 2 && !jrnapp_first_fill_owed(), "(f) X adopts the old history (rows %d)", rows_n());
  CHECK(!dir_exists(pk), "(f) the probe created nothing under pkey");
  CHECK(jrnapp_prepare_live(&RA, sb2, false) == JRN_OK, "(f) _live on the adopted journal");
  CHECK(jrn_key_resolve(&jrn_fatfs, ROOT, pk, &out) == JRN_OK && out == id, "(f) the redirect pkey -> old directory is written");
  CHECK(!dir_exists(pk), "(f) and still no ring under pkey");
  CHECK(jrnapp_step(-1, nm) == JRN_OK && jrnapp_step(-1, nm) == JRN_OK, "(f) undo works through the adopted history");
  jrnapp_close(&RA);
  /* owner NONE: the claim is the prepare's (owner record absent before, present after) */
  CHECK(world(file, FM_FAT) && legacy_two_steps(), "(f) NONE: an old journal, no owner record");
  id = id_key(sb2);
  jrnapp_close(&RA);
  CHECK(open_only(PX) == JA_OK && rows_n() == 2 && !own_names(id, PX), "(f) NONE: X adopts, owner record NOT written at open");
  CHECK(jrnapp_prepare_live(&RA, sb2, false) == JRN_OK && own_names(id, PX), "(f) NONE: after _live the owner record names X");
  CHECK(jrn_key_resolve(&jrn_fatfs, ROOT, pk_of(PX), &out) == JRN_OK && out == id, "(f) NONE: the redirect follows the owner record");
  jrnapp_close(&RA);
  CHECK(open_only(PY) == JA_OK && rows_n() == 0, "(f) NONE: a byte copy opens fresh after the claim (rows %d)", rows_n());
  jrnapp_close(&RA);
  /* a refused write at every sector of the adoption _live: X always reopens with its undo (claim order intact) */
  {
    unsigned long w0, W, k; int bad = 0;
    CHECK(world(file, FM_FAT) && legacy_two_steps(), "(f) sweep: stage");
    jrnapp_close(&RA);
    rd_snapshot();
    CHECK(open_only(PX) == JA_OK, "(f) sweep: measure open");
    w0 = rd_writes; (void)jrnapp_prepare_live(&RA, sb2, false); W = rd_writes - w0;
    jrnapp_close(&RA);
    for (k = 0; k <= W + 1; k++) {
      rd_restore(); card_remount();
      if (open_only(PX) != JA_OK) { bad++; continue; }
      rd_cut_sectors = (long)k; rd_cut_torn = 0;
      (void)jrnapp_prepare_live(&RA, sb2, false);
      rd_cut_sectors = -1; rd_cut_fired = 0;
      jrnapp_close(&RA);
      card_remount();
      if (open_only(PY) != JA_OK || (own_names(id, PX) && rows_n() != 0)) { bad++; printf("FAIL: (f) cut k %lu: a byte copy adopted a claimed history\n", k); }
      jrnapp_close(&RA);
      if (open_only(PX) != JA_OK || rows_n() != 2 || jrnapp_prepare_live(&RA, sb2, false) != JRN_OK || jrnapp_step(-1, nm) != JRN_OK) { bad++; printf("FAIL: (f) cut k %lu: X lost its undo\n", k); }
      jrnapp_close(&RA);
    }
    CHECK(bad == 0, "(f) adoption cut sweep (%lu writes): %d bad", W, bad);
  }
}

/* (g) F7: a GB-shaped open on a card that cannot take the ring. The open reads OK (hold live); the first edit's fill fails: journal
 * OFF, the step lost, state not OK, and the flush hook returned the fill's rc (F8). */
static int g_flush_rc, g_flush_calls;
static int (*g_real_flush)(void);
static int flush_spy(void) { int rc = g_real_flush(); g_flush_calls++; if (rc) g_flush_rc = rc; return rc; }
static int fill_card_to(unsigned long keep_bytes) {         /* leave about keep_bytes free on the RAM card */
  FATFS* fsp; DWORD fc = 0; FIL f; unsigned long csz, want;
  if (f_getfree("", &fc, &fsp) != FR_OK) return 0;
  csz = (unsigned long)fsp->csize * 512ul;
  if ((unsigned long)fc * csz <= keep_bytes + csz) return 0;
  want = ((unsigned long)fc * csz - keep_bytes);
  if (f_open(&f, "/filler.bin", FA_WRITE | FA_CREATE_NEW) != FR_OK) return 0;
  if (f_lseek(&f, want) != FR_OK || f_tell(&f) != want) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}
static unsigned long free_kib(void) {
  FATFS* fsp; DWORD fc = 0;
  s_fs.free_clst = 0xFFFFFFFFul;                            /* a true count: rescan the FAT, never the FSInfo hint a power cut leaves stale */
  if (f_getfree("", &fc, &fsp) != FR_OK) return 99999999ul;
  return (unsigned long)fc * (unsigned long)fsp->csize / 2ul;
}
static void t_small_card(void) {
  unsigned long l0, kb0, kb1; SfStatus wr;
  CHECK(gb_world(FM_FAT) && fill_card_to(300ul * 1024ul), "(g) a card with about 300 KiB free (the ring needs 1.1 MB)");
  CHECK(gb_open_live(0), "(g) the GB open reads OK and _live returns OK (hold live)");
  CHECK(jrnapp_state(&RA) == JA_OK && RA.j != NULL, "(g) before the first edit: state OK, journal bound");
  g_real_flush = RA.flush; g_flush_rc = 0; g_flush_calls = 0;
  CHECK(g_real_flush != NULL, "(g) the recorder has a flush hook");
  RA.flush = flush_spy;
  l0 = RA.lost; kb0 = free_kib();
  gb_edit(0x1234, 8, "Box move");
  kb1 = free_kib();
  CHECK(g_flush_calls >= 1 && g_flush_rc != 0, "(g) the flush hook returned the fill's rc (calls %d rc %d)", g_flush_calls, g_flush_rc);
  CHECK(jrnapp_state(&RA) != JA_OK, "(g) jrnapp_state is not JA_OK afterwards (so app_gb_hold_live() is false): %d", jrnapp_state(&RA));
  CHECK(RA.j == NULL, "(g) r->j == NULL: the journal went off");
  CHECK(RA.lost > l0 || RA.state == IREC_OFF, "(g) the step is lost and never says recorded (lost %u state %d)", (unsigned)RA.lost, RA.state);
  CHECK(RA.state != IREC_OK, "(g) the recorder state is not IREC_OK (%d)", RA.state);
  CHECK(sav_intact(), "(g) the .sav is untouched");
  /* B493: the failed first fill (a fresh key, nothing adopted) gives its clusters back: the card keeps only the mkdir'd /PokeDNA/journal
   * and r/, no ring dir and no slot file, and the edit's own verified write goes through. */
  { char d[80]; FILINFO fno; hexdir(gpk(), d);
    CHECK(kb0 >= 250 && kb0 <= 350 && kb1 + 8 >= kb0, "(g1) the failed first fill gives its space back: %lu KiB free before, %lu after", kb0, kb1);
    CHECK(f_stat(d, &fno) == FR_NO_FILE, "(g2) the key's ring dir is gone (no slot file, no ring dir)"); }
  wr = sf_write_verified(TP, gimg, GB_LEN);
  CHECK(wr == SF_OK, "(g3) the next save write on the card succeeds (status %d)", (int)wr);
  { static uint8_t rb[GB_LEN]; FIL f; UINT br = 0; int ok = f_open(&f, TP, FA_READ) == FR_OK;
    if (ok) { ok = f_read(&f, rb, GB_LEN, &br) == FR_OK && br == GB_LEN; f_close(&f); }
    CHECK(ok && memcmp(rb, gimg, GB_LEN) == 0, "(g3) the .sav reads back as the edited image"); }
  jrnapp_close(&RA);
}

/* ---- the cut / refused-write sweeps over (open, first step) ---- */
typedef struct { long runs, bad, lost, recorded, alias, completed; } SweepN;
static const char* fmt_name(unsigned fi) { return fi == 0 ? "FAT16" : fi == 1 ? "FAT32" : "exFAT"; }

/* One scenario: kind 0 = Gen-3, 1 = GB. Opens, prepares (the app's way) and records the first step; returns 1 iff the step reads
 * as recorded (flushed, state OK, none lost). */
static int scn_first(int kind) {
  if (kind == 0) { if (!open_live(PX)) return 0; return step(300, "Box move") && RA.state == IREC_OK && RA.lost == 0 && jrnapp_state(&RA) == JA_OK; }
  if (!gb_open_live(GCAP)) return 0;
  return gb_step(0x1234, "Box move") && RA.state == IREC_OK && RA.lost == 0 && jrnapp_state(&RA) == JA_OK;
}
static uint64_t scn_key(int kind) { return kind == 0 ? pk_of(PX) : gpk(); }
static int scn_ring(int kind) { return kind == 0 ? 17 : (int)GCAP + 1; }

static void sweep_run(unsigned fi, int kind, int mode, unsigned long k, SweepN* s, unsigned long stride_unused) {
  XcheckReport xr; int ok_rec = 0; int st, rows;
  char nm[25];
  (void)stride_unused;
  rd_restore(); card_remount();
  imgf_clear(&F);
  if (mode == 0) { rd_cut_sectors = (long)k; rd_cut_torn = 0; } else rd_fail_at = (long)k;
  ok_rec = scn_first(kind);
  rd_cut_sectors = -1; rd_cut_fired = 0; rd_fail_at = -1;
  { int claimed = ok_rec; jrnapp_close(&RA); ok_rec = claimed; }
  s->runs++;
  f_mount(0, "", 0);
  if (f_mount(&s_fs, "", 1) != FR_OK) { s->bad++; printf("FAIL: %s %s k %lu: the card does not mount\n", fmt_name(fi), mode ? "refuse" : "cut", k); return; }
  if (xcheck_fs(&s_fs, &xr, NULL) != 0) {
    if (fi == 2 && xr.crosslinks == xr.errors && strstr(xr.first, ".pdo")) s->alias++;      /* the known exFAT owner-record swap window (hist test) */
    else { s->bad++; printf("FAIL: %s %s k %lu: xcheck: %s\n", fmt_name(fi), mode ? "refuse" : "cut", k, xr.first); }
  }
  sf_alias_heal_session_reset();
  if (!sav_intact()) { s->bad++; printf("FAIL: %s k %lu: the .sav changed\n", fmt_name(fi), k); }
  if (ok_rec) {                                             /* the step claimed "recorded": the card must agree */
    int opened = kind == 0 ? open_only(PX) == JA_OK : gb_open(GCAP);
    rows = opened ? rows_n() : -1;
    if (rows != 1) { s->bad++; printf("FAIL: %s %s k %lu: the step read as recorded but the card lists %d rows\n", fmt_name(fi), mode ? "refuse" : "cut", k, rows); }
    else s->recorded++;
    jrnapp_close(&RA);
  } else s->lost++;
  /* reopen, record, undo: the journal must work afterwards (a cut leftover is completed by ring_ensure at the next fill) */
  if (kind == 0) {
    static uint8_t pc0[PCB];
    st = open_only(PX);
    if (st != JA_OK) { s->bad++; printf("FAIL: %s %s k %lu: reopen state %d\n", fmt_name(fi), mode ? "refuse" : "cut", k, st); jrnapp_close(&RA); return; }
    rows = rows_n();
    if (jrnapp_prepare_live(&RA, sb2, false) != JRN_OK || !read_pc()) { s->bad++; printf("FAIL: %s k %lu: _live after remount\n", fmt_name(fi), k); jrnapp_close(&RA); return; }
    memcpy(pc0, pc, sizeof pc0);
    if (!step(900, "Swap")) { s->bad++; printf("FAIL: %s %s k %lu: the step after remount does not record\n", fmt_name(fi), mode ? "refuse" : "cut", k); jrnapp_close(&RA); return; }
    if (jrnapp_step(-1, nm) != JRN_OK || !read_pc() || memcmp(pc, pc0, sizeof pc) != 0) { s->bad++; printf("FAIL: %s %s k %lu: undo after remount does not restore\n", fmt_name(fi), mode ? "refuse" : "cut", k); }
  } else {
    st = gb_open(GCAP);
    if (!st) { s->bad++; printf("FAIL: %s %s k %lu: GB reopen\n", fmt_name(fi), mode ? "refuse" : "cut", k); jrnapp_close(&RA); return; }
    rows = rows_n();
    if (jrnapp_prepare_live_key(&RA, GKEY) != JRN_OK) { s->bad++; printf("FAIL: %s k %lu: GB _live after remount\n", fmt_name(fi), k); jrnapp_close(&RA); return; }
    {
      static uint8_t before[GB_LEN];
      memcpy(before, gimg, GB_LEN);
      if (!gb_step(0x2000, "Swap")) { s->bad++; printf("FAIL: %s %s k %lu: the GB step after remount does not record\n", fmt_name(fi), mode ? "refuse" : "cut", k); jrnapp_close(&RA); return; }
      if (jrnapp_step(-1, nm) != JRN_OK || memcmp(gimg, before, GB_LEN) != 0) { s->bad++; printf("FAIL: %s %s k %lu: GB undo after remount does not restore\n", fmt_name(fi), mode ? "refuse" : "cut", k); }
    }
  }
  if (slot_files(scn_key(kind)) == scn_ring(kind)) s->completed++;
  else { s->bad++; printf("FAIL: %s %s k %lu: the ring holds %d slot files after the next step (want %d)\n", fmt_name(fi), mode ? "refuse" : "cut", k, slot_files(scn_key(kind)), scn_ring(kind)); }
  jrnapp_close(&RA);
}

/* (h) F4: the first fill makes segment 1 and then a write is refused (segment 2, the spare): ja_prepare fails but the journal STAYS bound
 * (tail_seg != 0). The give-back must NOT run: the live ring, its dir and slot 1 stay, the state is still OK and the next step records.
 * Swept over a refused write at every sector of the first edit on a roomy card; at least one point must reach the bound-journal state. */
static void t_bound_fail(void) {
  unsigned long w0, W, k, bound = 0, bad = 0; XcheckReport xr;
  CHECK(gb_world(FM_FAT) && gb_open_live(0), "(h) world + open");
  rd_snapshot();
  w0 = rd_writes; gb_edit(0x1234, 8, "Box move"); W = rd_writes - w0; jrnapp_close(&RA);
  CHECK(W > 4, "(h) the uncut first edit writes %lu sectors", W);
  for (k = 0; k <= W + 1; k++) {
    int rc, fired;
    rd_restore(); card_remount(); imgf_clear(&F);
    if (!gb_open_live(0)) { bad++; continue; }
    rd_fail_at = (long)k;
    gb_edit(0x1234, 8, "Box move");
    fired = rd_fail_at < 0;                               /* the one refusal was spent inside this edit */
    rd_fail_at = -1;
    if (!(fired && RA.j != NULL)) { jrnapp_close(&RA); continue; }   /* the journal went off, or no refusal: not this state */
    bound++;
    if (slot_files(gpk()) != 17) { bad++; printf("FAIL: (h) k %lu: the ring has %d slot files\n", k, slot_files(gpk())); }
    if (jrnapp_state(&RA) != JA_OK) { bad++; printf("FAIL: (h) k %lu: state %d, not JA_OK\n", k, jrnapp_state(&RA)); }
    if (!dir_exists(gpk())) { bad++; printf("FAIL: (h) k %lu: the live ring dir was deleted under a bound journal\n", k); }
    gb_edit(0x1234, 8, "Box move 2");
    rc = jrnapp_flush();
    if (rc != JRN_OK || RA.state != IREC_OK) { bad++; printf("FAIL: (h) k %lu: the next step did not record (rc %d state %d)\n", k, rc, RA.state); }
    jrnapp_close(&RA);
    card_remount();
    if (xcheck_fs(&s_fs, &xr, NULL) != 0 && xr.errors != xr.crosslinks) { bad++; printf("FAIL: (h) k %lu: xcheck: %s\n", k, xr.first); }
  }
  printf("  (h) bound-journal refusal points: %lu of %lu\n", bound, W + 2);
  CHECK(bound > 0, "(h) no fault point reached the bound-journal failure (swept %lu)", W + 2);
  CHECK(bad == 0, "(h) %lu bad of %lu bound-journal points", bad, bound);
}
static void t_sweeps(const uint8_t* file, int kind, unsigned long stride) {
  static const BYTE fmts[3] = { FM_FAT, FM_FAT32, FM_EXFAT };
  unsigned fi; int mode;
  for (fi = 0; fi < 3; fi++) for (mode = 0; mode < 2; mode++) {
    SweepN s; unsigned long w0, W, k;
    memset(&s, 0, sizeof s);
    CHECK(kind == 0 ? world(file, fmts[fi]) : gb_world(fmts[fi]), "%s sweep: world", fmt_name(fi));
    rd_snapshot();
    w0 = rd_writes;
    CHECK(scn_first(kind), "%s sweep: the uncut open + first step records", fmt_name(fi));
    W = rd_writes - w0;
    jrnapp_close(&RA);
    for (k = 0; k <= W + (mode ? 2u : 0u); k++) {
      if (stride > 1 && k > 24 && k + 24 < W && (k % stride) != 0) continue;
      sweep_run(fi, kind, mode, k, &s, 0);
    }
    CHECK(s.bad == 0, "%s %s %s sweep: %ld bad of %ld", kind ? "GB" : "Gen-3", fmt_name(fi), mode ? "refused-write" : "power-cut", s.bad, s.runs);
    CHECK(s.runs > 0 && s.completed == s.runs - s.bad, "%s %s: after remount the next step records, undoes and the ring is whole (%ld of %ld)", fmt_name(fi), mode ? "refuse" : "cut", s.completed, s.runs);
    CHECK(s.lost > 0 && s.recorded > 0, "%s %s: the sweep saw lost steps (%ld) and recorded ones (%ld)", fmt_name(fi), mode ? "refuse" : "cut", s.lost, s.recorded);
    printf("  defer sweep %s %s %s: %lu writes, %ld runs, step lost %ld, recorded (card agrees) %ld, ring whole after the next step %ld, exFAT swap-window cross-links %ld, bad %ld\n",
           kind ? "GB" : "Gen-3", fmt_name(fi), mode ? "refuse" : "cut", W, s.runs, s.lost, s.recorded, s.completed, s.alias, s.bad);
  }
}

/* kind 2 (B493): the GB world on the ~300 KiB-free card; a power cut / one refused write at every sector over the FIRST EDIT (the failed
 * fill and its give-back). After each remount: the card is clean (xcheck), the .sav is byte-identical, a reopen lists no rows (state OK with
 * the first fill owed, or ERROR), and a clean second first edit ends with the free space within 8 KiB of the pre-edit figure. */
static void t_sweep_giveback(unsigned long stride) {
  static const BYTE fmts[3] = { FM_FAT, FM_FAT32, FM_EXFAT };
  unsigned fi; int mode;
  for (fi = 0; fi < 3; fi++) for (mode = 0; mode < 2; mode++) {
    long runs = 0, bad = 0, alias = 0, gave = 0, kept = 0, freed_leak = 0, lost_runs = 0; unsigned long w0, W, k, kb0;
    CHECK(gb_world(fmts[fi]) && fill_card_to(300ul * 1024ul), "%s give-back sweep: world", fmt_name(fi));
    rd_snapshot(); kb0 = free_kib();
    CHECK(gb_open_live(0), "%s give-back sweep: open", fmt_name(fi));
    w0 = rd_writes; gb_edit(0x1234, 8, "Box move"); W = rd_writes - w0; jrnapp_close(&RA);
    CHECK(W > 0 && jrnapp_state(&RA) != JA_OK, "%s give-back sweep: the uncut first edit fails its fill and writes (%lu sectors)", fmt_name(fi), W);
    for (k = 0; k <= W + (mode ? 2u : 0u); k++) {
      XcheckReport xr; int st, rows = 0; unsigned long kb_r; const char* mn = mode ? "refuse" : "cut";
      if (stride > 1 && k > 24 && k + 24 < W && (k % stride) != 0) continue;
      rd_restore(); card_remount(); imgf_clear(&F);
      if (!gb_open_live(0)) { bad++; printf("FAIL: %s %s k %lu: GB open\n", fmt_name(fi), mn, k); runs++; jrnapp_close(&RA); continue; }
      if (mode == 0) { rd_cut_sectors = (long)k; rd_cut_torn = 0; } else rd_fail_at = (long)k;
      gb_edit(0x1234, 8, "Box move");
      rd_cut_sectors = -1; rd_cut_fired = 0; rd_fail_at = -1;
      jrnapp_close(&RA); runs++;
      f_mount(0, "", 0);
      if (f_mount(&s_fs, "", 1) != FR_OK) { bad++; printf("FAIL: %s %s k %lu: the card does not mount\n", fmt_name(fi), mn, k); continue; }
      if (xcheck_fs(&s_fs, &xr, NULL) != 0) {
        if (fi == 2 && xr.crosslinks == xr.errors && strstr(xr.first, ".pdo")) alias++;
        else { bad++; printf("FAIL: %s %s k %lu: xcheck: %s\n", fmt_name(fi), mn, k, xr.first); }
      }
      sf_alias_heal_session_reset();
      if (!sav_intact()) { bad++; printf("FAIL: %s %s k %lu: the .sav changed\n", fmt_name(fi), mn, k); }
      st = gb_open(0) ? JA_OK : jrnapp_state(&RA);
      rows = st == JA_OK ? rows_n() : 0;
      if (!((st == JA_OK && rows == 0 && jrnapp_first_fill_owed()) || st == JA_ERROR)) { bad++; printf("FAIL: %s %s k %lu: the reopen shows state %d rows %d\n", fmt_name(fi), mn, k, st, rows); }
      jrnapp_close(&RA);
      kb_r = free_kib();
      /* B498: the reopen clears a half-made ring, so right after it the space is back (within 8 KiB) -- except a run where xcheck reports lost
       * clusters (a fault inside a chain free), each lost cluster excuses its own size (never more) and the runs are counted. No slot file may survive the reopen (an EMPTY ring dir may:
       * d.hi == 0 is not stale, and it holds no clusters worth a pass). */
      if (slot_files(gpk()) > 0) { bad++; printf("FAIL: %s %s k %lu: the reopen left %d slot files behind\n", fmt_name(fi), mn, k, slot_files(gpk())); }
      if (xr.lost > 0) lost_runs++;
      if (kb_r + 8 + ((unsigned long)xr.lost * (unsigned long)s_fs.csize + 1ul) / 2ul < kb0) { bad++; printf("FAIL: %s %s k %lu: %lu KiB free right after the reopen, was %lu (lost clusters %lu)\n", fmt_name(fi), mn, k, kb_r, kb0, (unsigned long)xr.lost); }
      if (gb_open_live(0)) {
        unsigned long kb1 = kb_r, kb2;
        gb_edit(0x1234, 8, "Box move"); kb2 = free_kib();
        if (kb1 + 8 >= kb0 && kb2 + 8 >= kb0 && kb2 <= kb0 + 8) gave++;
        else if (xr.lost > 0 && kb2 + 8 >= kb1) freed_leak++;   /* a fault inside the give-back's own chain free: xcheck reports the lost clusters (the known, allowed leak) */
        else { bad++; printf("FAIL: %s %s k %lu: %lu KiB free after remount, %lu after a second first edit, was %lu\n", fmt_name(fi), mn, k, kb1, kb2, kb0); }
      } else if (jrnapp_state(&RA) == JA_ERROR) gave++;
      else { bad++; printf("FAIL: %s %s k %lu: the second open\n", fmt_name(fi), mn, k); }
      jrnapp_close(&RA);
    }
    CHECK(bad == 0, "GB %s %s give-back sweep: %ld bad of %ld", fmt_name(fi), mode ? "refused-write" : "power-cut", bad, runs);
    CHECK(runs > 0 && gave + kept + freed_leak == runs - bad && gave > 0, "GB %s %s give-back: every run is clean (within 8 KiB of the pre-edit space: %ld) or (never, B498: %ld kept) lost clusters from a fault in the give-back's own chain free (%ld), never leaked further, of %ld", fmt_name(fi), mode ? "refuse" : "cut", gave, kept, freed_leak, runs);
    printf("  give-back sweep GB %s %s: %lu writes, %ld runs, space back within 8 KiB %ld, partial ring kept after the reopen %ld (B498: none), lost clusters from a fault in the give-back's chain free %ld (runs with xcheck-lost clusters %ld; never leaked further), exFAT swap-window cross-links %ld, bad %ld (stride %lu)\n",
           fmt_name(fi), mode ? "refuse" : "cut", W, runs, gave, kept, freed_leak, lost_runs, alias, bad, stride);
  }
}

/* B497: sector reads for one GB open on a 17-slot ring. The figure below was measured on main f7b85936 (two path walks per slot). */
#define RD_READS_F7B85936 233ul
#define RD_VIEW_F7B85936 24ul                    /* a fresh Gen-3 open (jrnapp_open, nothing on the card), measured on f7b85936 */
static unsigned long open_reads(void) {
  unsigned long r0;
  CHECK(gb_world(FM_FAT) && gb_open_live(0) && gb_step(0x1234, "Box move"), "reads: world + a ring");
  jrnapp_close(&RA);
  r0 = rd_reads;
  CHECK(gb_open(0), "reads: reopen with a ring");
  r0 = rd_reads - r0;
  CHECK(slot_files(gpk()) == 17, "reads: a 17-slot ring");
  jrnapp_close(&RA);
  return r0;
}
static void t_rd_reads(void) {
  unsigned long r = open_reads();
  printf("  rd_reads for one GB open on a 17-slot ring: %lu (f7b85936: %lu)\n", r, (unsigned long)RD_READS_F7B85936);
  CHECK(r + 17ul <= RD_READS_F7B85936, "B497: at least 17 fewer sector reads than f7b85936 (%lu now, %lu then)", r, (unsigned long)RD_READS_F7B85936);
}

/* ---- B497: the slot-header classification (slot_hdr's ONE open per slot) ---------------------------------------------- */
#define SK 0x5A5A1234ull
static void slot_put(uint64_t key, unsigned slot, uint32_t size, const uint8_t* hdr) {   /* a slot file of `size` bytes, hdr (32 bytes or NULL = zeros) first */
  char p[96], hex[17]; FIL f; UINT bw; static uint8_t z[512]; uint32_t left = size;
  jrn_key_hex(key, hex);
  snprintf(p, sizeof p, ROOT "/%s/%04u.pdj", hex, slot);
  CHECK(f_open(&f, p, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK, "slot_put: create %s", p);
  if (hdr && left >= 32u) { (void)f_write(&f, hdr, 32, &bw); left -= 32u; }
  while (left) { UINT n = left > sizeof z ? (UINT)sizeof z : (UINT)left; (void)f_write(&f, z, n, &bw); left -= n; }
  CHECK(f_close(&f) == FR_OK, "slot_put: close");
}
static void mk_hdr(uint8_t h[32], uint32_t idx, uint16_t ring, uint16_t ver) {
  memset(h, 0, 32); memcpy(h, "PDJS", 4); jrn_wr16(h + 4, ver); jrn_wr16(h + 6, ring); jrn_wr32(h + 8, idx);
  h[12] = NREG; jrn_wr16(h + 14, RSZ); jrn_wr32(h + 28, jrn_crc32_update(0, h, 28));
}
static void key_dir_fresh(uint64_t key) {
  char p[96], hex[17];
  card_fresh(FM_FAT); rd_fattime_hook = jrn_fattime_filter;
  (void)f_mkdir("/PokeDNA"); (void)f_mkdir(ROOT);
  jrn_key_hex(key, hex); snprintf(p, sizeof p, ROOT "/%s", hex); (void)f_mkdir(p);
}
static int slot_open(Jrn* j) { JrnCfg c = cfg_for(SK, 0, 1); return jrn_open(j, &c, &IMG); }

static void t_slot_table(void) {
  static const struct { int kind; const char* what; } T[] = {
    { 0, "absent" }, { 1, "0-byte" }, { 2, "short" }, { 3, "full size, zero header" }, { 4, "live" }, { 5, "foreign layout" } };
  unsigned k; uint8_t h[32]; Jrn j;
  for (k = 0; k < sizeof T / sizeof T[0]; k++) {
    int rc;
    key_dir_fresh(SK);
    slot_put(SK, 2, 0u, NULL);                              /* a later slot file, so the directory scan reaches slot 1 */
    if (T[k].kind == 1) slot_put(SK, 1, 0u, NULL);
    if (T[k].kind == 2) slot_put(SK, 1, 100u, NULL);
    if (T[k].kind == 3) slot_put(SK, 1, JRN_SEG_SIZE, NULL);
    if (T[k].kind == 4) { mk_hdr(h, 1, 17, 1); slot_put(SK, 1, JRN_SEG_SIZE, h); }
    if (T[k].kind == 5) { mk_hdr(h, 1, 17, JRN_SEG_VER3 + 1u); slot_put(SK, 1, JRN_SEG_SIZE, h); }
    rc = slot_open(&j);
    if (T[k].kind == 5) CHECK(rc == JRN_E_VERSION && j.foreign, "slot %s: JRN_E_VERSION (%d)", T[k].what, rc);
    else if (T[k].kind == 4) CHECK(rc == JRN_OK && j.ring == 17 && j.seg_first == 1, "slot %s: a ring of 17 (rc %d ring %u)", T[k].what, rc, (unsigned)j.ring);
    else CHECK(rc == JRN_OK && j.ring == 0 && j.stale == 1, "slot %s: FREE, no ring, and the half-made ring is flagged stale (rc %d ring %u stale %u)", T[k].what, rc, (unsigned)j.ring, (unsigned)j.stale);
    if (T[k].kind >= 4) CHECK(j.stale == 0, "slot %s: a live or foreign ring is never stale", T[k].what);
  }
  /* the seam's own contract (read_hdr): the size, and the n bytes only when the file holds them */
  { char p[96], hex[17]; uint8_t b[32]; long sz; int rc; unsigned i;
    key_dir_fresh(SK); jrn_key_hex(SK, hex);
    mk_hdr(h, 1, 17, 1);
    slot_put(SK, 1, 0u, NULL); slot_put(SK, 2, 20u, NULL); slot_put(SK, 3, 32u, h); slot_put(SK, 4, JRN_SEG_SIZE, h);
    for (i = 1; i <= 5; i++) {
      snprintf(p, sizeof p, ROOT "/%s/%04u.pdj", hex, i); memset(b, 0xEE, sizeof b); sz = 77;
      rc = jrn_fatfs.read_hdr(0, p, b, 32, &sz);
      if (i == 1) CHECK(rc == 0 && sz == 0 && b[0] == 0xEE, "read_hdr 0-byte: rc 0 size 0, buffer untouched (rc %d size %ld)", rc, sz);
      if (i == 2) CHECK(rc == 0 && sz == 20 && b[0] == 0xEE, "read_hdr short: rc 0 size 20, buffer untouched (rc %d size %ld)", rc, sz);
      if (i == 3 || i == 4) CHECK(rc == 0 && sz >= 32 && memcmp(b, h, 32) == 0, "read_hdr %u: the 32 header bytes (rc %d size %ld)", i, rc, sz);
      if (i == 5) CHECK(rc == 0 && sz == -1, "read_hdr absent: rc 0 size -1 (rc %d size %ld)", rc, sz);
    }
  }
  /* an unreadable header is NEVER absent/free: fail each read of the open in turn on a card that holds a live slot 1 */
  { unsigned long R, r0, i; unsigned io = 0, wrong = 0;
    key_dir_fresh(SK); slot_put(SK, 2, 0u, NULL); slot_put(SK, 3, 0u, NULL); mk_hdr(h, 1, 17, 1); slot_put(SK, 1, JRN_SEG_SIZE, h);
    card_remount(); r0 = rd_reads; CHECK(slot_open(&j) == JRN_OK && j.ring == 17, "refuse sweep: the clean open sees the ring"); R = rd_reads - r0;
    for (i = 0; i <= R + 1; i++) {
      int rc;
      card_remount(); rd_fail_read_at = (long)i;
      rc = slot_open(&j);
      rd_fail_read_at = -1;
      if (rc != JRN_OK) CHECK(j.stale == 0, "refuse sweep point %lu: an error return never sets stale (rc %d)", i, rc);
      if (rc == JRN_E_IO) io++;
      else if (!(rc == JRN_OK && j.ring == 17)) wrong++;   /* ring 0 / stale: the refused read was taken for an absent or free slot */
    }
    CHECK(io > 0 && wrong == 0, "refuse sweep: a refused read is JRN_E_IO or the true ring, never absent/free (%u IO, %u wrong, of %lu points)", io, wrong, R + 2);
  }
}

/* ---- B498: a stale first ring (slot files, no live header) is cleared at the file's own key ---------------------------- */
static void half_ring(uint64_t key, unsigned n) {            /* n slot files of full size with a ZERO header (a first fill that never finished) */
  char d[96]; unsigned i;
  (void)f_mkdir("/PokeDNA"); (void)f_mkdir(ROOT);
  hexdir(key, d); (void)f_mkdir(d);
  for (i = 1; i <= n; i++) slot_put(key, i, JRN_SEG_SIZE, NULL);
}
static void t_stale(const uint8_t* file) {
  unsigned long r0, r;
  /* (g5) a partial ring: slots with no header. Reopen: the key dir is gone, the .sav is byte-identical, the first fill is owed. */
  CHECK(world(file, FM_FAT), "(g5) world");
  half_ring(pk_of(PX), 5);
  CHECK(open_only(PX) == JA_OK, "(g5) open");
  CHECK(!dir_exists(pk_of(PX)) && slot_files(pk_of(PX)) <= 0, "(g5) the stale key dir is gone (%d slot files)", slot_files(pk_of(PX)));
  CHECK(sav_intact() && memcmp(sv, orig, sizeof sv) == 0, "(g5) the .sav is byte-identical");
  CHECK(jrnapp_first_fill_owed(), "(g5) the first fill is owed");
  jrnapp_close(&RA);
  /* (g6) a stale ring with a .pdo naming THIS file (a cut inside clear_key after the slots): reopen, edit, flush -> the .pdo names this file */
  CHECK(world(file, FM_FAT), "(g6) world");
  half_ring(pk_of(PX), 5);
  CHECK(own_set(pk_of(PX), PX) && own_names(pk_of(PX), PX), "(g6) a .pdo naming this file");
  CHECK(open_live(PX), "(g6) open + _live");
  CHECK(step(300, "Box move"), "(g6) the first step records");
  CHECK(slot_files(pk_of(PX)) == 17 && own_names(pk_of(PX), PX), "(g6) a fresh ring and the .pdo names this file (%d slots)", slot_files(pk_of(PX)));
  jrnapp_close(&RA);
  /* (g7) a key with a .pdo and NO slot files: d.hi == 0 is not stale, the .pdo stays */
  CHECK(world(file, FM_FAT), "(g7) world");
  { char d[96]; (void)f_mkdir("/PokeDNA"); (void)f_mkdir(ROOT); hexdir(pk_of(PX), d); (void)f_mkdir(d); }
  CHECK(own_set(pk_of(PX), PX), "(g7) a .pdo");
  CHECK(open_only(PX) == JA_OK && own_names(pk_of(PX), PX) && dir_exists(pk_of(PX)), "(g7) a key dir with no slot files keeps its .pdo and dir");
  jrnapp_close(&RA);
  /* (g8) B501 findings 8-9: no path (id == pk): a stale first ring is still cleared, and the open ends clean (owner state NONE) */
  CHECK(world(file, FM_FAT), "(g8) world");
  half_ring(id_key(sb2), 5);
  CHECK(open_only(NULL) == JA_OK && !dir_exists(id_key(sb2)) && jrnapp_first_fill_owed(), "(g8) a stale ring under the identity key (no path) is cleared, first fill owed (%d slots)", slot_files(id_key(sb2)));
  CHECK(jrnapp_owner_other(NULL) == false, "(g8) the owner state is not OTHER after the clear");
  jrnapp_close(&RA);
  /* (g9) B501 finding 8: every header read bad once (a silent read corruption), fine on the re-open: the ring is KEPT. Twice bad: cleared. */
  CHECK(world(file, FM_FAT) && open_live(PX) && step(300, "Box move"), "(g9) a live ring");
  jrnapp_close(&RA);
  {
    char sp[96]; FIL ff; long n17; int k, m;
    unsigned long hsec[32]; int nh = 0;
    hexdir(pk_of(PX), sp); m = (int)strlen(sp);
    for (k = 1; k <= 17; k++) {                             /* the header sector of every slot file */
      snprintf(sp + m, sizeof sp - (size_t)m, "/%04d.pdj", k);
      if (f_open(&ff, sp, FA_READ) != FR_OK) continue;
      hsec[nh++] = (unsigned long)(s_fs.database + (LBA_t)s_fs.csize * (ff.obj.sclust - 2u));
      (void)f_close(&ff);
    }
    n17 = slot_files(pk_of(PX));
    CHECK(nh == 17 && n17 == 17, "(g9) 17 slot files (%d, %ld)", nh, n17);
    rd_snapshot();
    for (k = 0; k < nh; k++) { rd_flip_sec[k] = hsec[k]; rd_flip_left[k] = 100; } rd_flip_n = nh; rd_flip_seen = 0;
    CHECK(open_only(PX) == JA_OK && slot_files(pk_of(PX)) <= 0 && rd_flip_seen >= 34, "(g9) two bad looks: the ring is stale and cleared (%d of %ld slots left, %lu header reads)", slot_files(pk_of(PX)), n17, rd_flip_seen);
    rd_flip_n = 0; jrnapp_close(&RA);
    rd_restore(); card_remount();
    for (k = 0; k < nh; k++) { rd_flip_sec[k] = hsec[k]; rd_flip_left[k] = 1; } rd_flip_n = nh; rd_flip_seen = 0;
    CHECK(open_only(PX) == JA_OK && slot_files(pk_of(PX)) == n17 && RA.j && RA.j->ring != 0 && rd_flip_seen >= 17, "(g9) the first look bad, the re-open fine: the ring is kept (%d of %ld slots, ring %u, %lu header reads)", slot_files(pk_of(PX)), n17, RA.j ? (unsigned)RA.j->ring : 0u, rd_flip_seen);
    rd_flip_n = 0; jrnapp_close(&RA);
  }
  /* M7 pin: the probe opens (identity key) never clear: a stale ring dir under the identity key is left alone */
  CHECK(world(file, FM_FAT), "(probe) world");
  half_ring(id_key(sb2), 3);
  CHECK(open_only(PX) == JA_OK && slot_files(id_key(sb2)) == 3, "(probe) the identity-key probe leaves another key's stale dir alone (%d slots)", slot_files(id_key(sb2)));
  jrnapp_close(&RA);
  /* rd_reads: a view-only open of a never-edited save adds 0 reads over main f7b85936 (24 sector reads), and a clear of a never-edited key does nothing */
  CHECK(world(file, FM_FAT), "reads world");
  r0 = rd_reads; (void)open_only(PX); r = rd_reads - r0; jrnapp_close(&RA);
  printf("  view-only open of a never-edited save: %lu sector reads (f7b85936: %lu)\n", r, (unsigned long)RD_VIEW_F7B85936);
  CHECK(r <= RD_VIEW_F7B85936, "a view-only open of a never-edited save reads %lu sectors, f7b85936 read %lu", r, (unsigned long)RD_VIEW_F7B85936);
}
/* (g4) B493's M3: a BIG card, a refused write scanned across the first edit; where it lands inside the spare's activation (seg_activate(2)
 * after a good first fill) the journal stays bound: the ring dir, all 17 slots and the step's row must survive. */
static void t_g4(void) {
  unsigned long w0, W, k, bound = 0, bad = 0;
  CHECK(gb_world(FM_FAT) && gb_open_live(0), "(g4) world + open");
  rd_snapshot();
  w0 = rd_writes; gb_edit(0x1234, 8, "Box move"); W = rd_writes - w0; jrnapp_close(&RA);
  for (k = 0; k <= W + 1; k++) {
    int fired, rows;
    rd_restore(); card_remount(); imgf_clear(&F);
    if (!gb_open_live(0)) { jrnapp_close(&RA); continue; }
    rd_fail_at = (long)k;
    gb_edit(0x1234, 8, "Box move");
    fired = rd_fail_at < 0; rd_fail_at = -1;
    if (!(fired && RA.j != NULL && slot_files(gpk()) == 17)) { jrnapp_close(&RA); continue; }   /* the ring was made and the journal stayed bound */
    bound++;
    jrnapp_close(&RA);
    card_remount();
    rows = gb_open(0) ? rows_n() : -1;
    if (!dir_exists(gpk()) || slot_files(gpk()) != 17) { bad++; printf("FAIL: (g4) k %lu: the ring was deleted (%d slots)\n", k, slot_files(gpk())); }
    if (rows < 0 || rows > 1) { bad++; printf("FAIL: (g4) k %lu: rows %d\n", k, rows); }
    jrnapp_close(&RA);
  }
  printf("  (g4) bound-journal refusal points with a full ring: %lu of %lu\n", bound, W + 2);
  CHECK(bound > 0 && bad == 0, "(g4) %lu bad of %lu bound points", bad, bound);
}

int main(int argc, char** argv) {
  int a;
  static uint8_t file[G3_SAVE_FILE_SIZE];
  setvbuf(stdout, 0, _IONBF, 0);
  t_text_pin();
  t_rd_reads();
  t_slot_table();
  t_first_step_gb();
  t_small_card();
  t_bound_fail();
  t_g4();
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
    t_fresh_no_ring(file); t_first_step_makes_ring(file); t_first_step_chain(file); t_existing_ring(file); t_adoption(file); t_stale(file);
    if (a == 1) { t_sweeps(file, 0, 61); t_sweeps(file, 1, 5); t_sweep_giveback(1); }   /* the sweeps run on the first save only: every sector of the first and last 24, then every 61st (Gen-3, a 17-slot ring) / 5th (GB, a 3-slot ring) */
  }
  CHECK(checks > 0, "no saves given");
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
