/* Host test for P470-JRNFIX part 3 (B490b): the path record (.pdp) and the bounded orphan-ring sweep. Real jrn_app.c (INCLUDED, so the test can
 * reboot the once-per-boot flags) + journal.c + journal_fs.c over the RAM card.
 *   the .pdp: "PDOP", u8 len, the path, CRC32; written once the ring exists and the owner is SAME; a path of 255+ chars gets none;
 *             Clear history removes it and the next rest point after the new ring writes it again (R3)
 *   the sweep: a ring whose save is gone (renamed) is removed whole (slots, dir, .pdo, .pdp); a ring whose save exists, or exists only as
 *             .tmp, the open save's own ring, a ring with no .pdp / a bad-CRC .pdp / a .pdo-.pdp FNV mismatch / no .pdo / a bad .pdo: untouched
 *   bounded: 6 orphans -> 4 removed on boot 1, 2 on boot 2
 *   completion rule: a cut after the .pdo unlink leaves a lone .pdp the next boot removes (path gone) or keeps (path back)
 *   cut sweeps (power cut + one refused write at every write of the sweep, FAT16 / FAT32 / exFAT): the live ring and its save byte-identical,
 *             the orphan intact / partly removed with its .pdp present / gone, the next sweep completes it, xcheck clean, and a half-swept
 *             ring reopened by its own path never lists, offers or undoes past a missing slot
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_orphan_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hp470-orphan-t && /tmp/hp470-orphan-t <saves...>
 */
#include "jrn_harness.h"
#include "xcheck.h"
#include "gen3_save.h"
#include "gen3_box.h"
#include "img_stage.h"
#include "journal_int.h"
#include "savefile.h"
#include "pdna_layout.h"
#include "jrn_app.c"        /* the unit under test, included for its statics (s_rest, s_j): the test reboots by clearing s_rest.swept */

void log_line(const char* fmt, ...) { (void)fmt; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}

#define PCB G3_PC_BYTES
#define NSEG 2u                                             /* retention cap of every test ring: 3 slot files of ~55 KB */
#define NSLOT (NSEG + 1u)
static uint8_t sv[G3_SAVE_FILE_SIZE], orig[G3_SAVE_FILE_SIZE];
static uint8_t pc[PCB];
static uint8_t sb2[G3_SECTOR_DATA_SIZE];
static int slot;
static ImgRec RA;
static ImgFlags F;
static const BYTE FMTS[3] = { FM_FAT, FM_FAT32, FM_EXFAT };
static const char* fmt_name(unsigned fi) { return fi == 0 ? "FAT16" : fi == 1 ? "FAT32" : "exFAT"; }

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

static int world(const uint8_t* file, BYTE fmt) {
  memcpy(orig, file, G3_SAVE_FILE_SIZE);
  memcpy(sv, file, G3_SAVE_FILE_SIZE);
  card_fresh(fmt);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  s_j.max_segs = (uint8_t)NSEG;
  s_rest.swept = 1; s_rest.pdp = 0;
  if (!sec_of(0)) return 0;
  memcpy(sb2, sec_of(0), sizeof sb2);
  return read_pc();
}
static int open_only(const char* path) { memcpy(sv, orig, sizeof sv); s_j.max_segs = (uint8_t)NSEG; return jrnapp_open(&RA, sv, slot, sb2, false, true, path); }
static int open_p(const char* path) { return open_only(path) == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc(); }
static int step(uint32_t off, const char* name) {
  uint32_t i;
  for (i = 0; i < 6; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ 0x11 ^ (uint8_t)i);
  img_rec_name(&RA, name);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc) && jrnapp_flush() == JRN_OK;
}
static int rows_n(void) { JaHist rows[8]; int more = 0, fl = 0; return jrnapp_history(rows, 8, &more, &fl); }

/* ---- the card, seen from the test ---- */
static void rpath(uint64_t key, const char* ext, char out[96]) { char h[17]; jrn_key_hex(key, h); snprintf(out, 96, ROOT "/r/%s%s", h, ext); }
static void dpath(uint64_t key, char out[96]) { char h[17]; jrn_key_hex(key, h); snprintf(out, 96, ROOT "/%s", h); }
static int present(const char* p) { FILINFO fi; return f_stat(p, &fi) == FR_OK; }
static int dir_there(uint64_t key) { char p[96]; dpath(key, p); return present(p); }
static int rec_there(uint64_t key, const char* ext) { char p[96]; rpath(key, ext, p); return present(p); }
static int nslots(uint64_t key) {
  char d[96], p[120]; unsigned s; int n = 0;
  dpath(key, d);
  for (s = 1; s <= JRN_RING_MAX; s++) { snprintf(p, sizeof p, "%s/%04u.pdj", d, s); if (present(p)) n++; }
  return n;
}
static int ring_gone(uint64_t key) {
  return !dir_there(key) && !rec_there(key, ".pdo") && !rec_there(key, ".pdo.tmp") && !rec_there(key, ".pdp") && !rec_there(key, ".pdp.tmp");
}
static int read_file(const char* p, uint8_t* b, UINT cap, UINT* n) {
  FIL f; FRESULT fr = f_open(&f, p, FA_READ);
  *n = 0;
  if (fr != FR_OK) return 0;
  fr = f_read(&f, b, cap, n);
  f_close(&f);
  return fr == FR_OK;
}
static int touch(const char* p) {
  FIL f; UINT bw = 0;
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (f_write(&f, "SAVE", 4, &bw) != FR_OK || bw != 4) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}
static int put(const char* p, const uint8_t* b, UINT n) {   /* plant a file with these bytes */
  FIL f; UINT bw = 0;
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (n && (f_write(&f, b, n, &bw) != FR_OK || bw != n)) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}
/* Everything that belongs to one key: the ring dir's names and bytes, and the four record files. */
static uint32_t ring_print(uint64_t key) {
  uint32_t h = 0; char d[96], p[160]; DIR dd; FILINFO fi; static uint8_t b[4096]; UINT n; unsigned i;
  static const char* const ext[4] = { ".pdo", ".pdo.tmp", ".pdp", ".pdp.tmp" };
  dpath(key, d);
  if (f_opendir(&dd, d) == FR_OK) {
    while (f_readdir(&dd, &fi) == FR_OK && fi.fname[0]) {
      snprintf(p, sizeof p, "%s/%s", d, fi.fname);
      h = jrn_crc32_update(h, fi.fname, (uint32_t)strlen(fi.fname));
      { FIL f; if (f_open(&f, p, FA_READ) == FR_OK) { FSIZE_t sz = f_size(&f), o;
          for (o = 0; o < sz; o += sizeof b) { UINT want = (UINT)(sz - o < sizeof b ? sz - o : sizeof b); n = 0; if (f_read(&f, b, want, &n) != FR_OK) break; h = jrn_crc32_update(h, b, n); }
          f_close(&f); } }
    }
    f_closedir(&dd);
  }
  for (i = 0; i < 4; i++) { rpath(key, ext[i], p); if (read_file(p, b, sizeof b, &n)) h = jrn_crc32_update(h, b, n) ^ (0xA5A5A5A5u + i); }
  return h;
}
static int vol_clean(void) {                                 /* remount from the bytes and run the structural check */
  XcheckReport xr;
  f_mount(0, "", 0);
  if (f_mount(&s_fs, "", 1) != FR_OK) { printf("  (mount failed)\n"); return 0; }
  if (xcheck_fs(&s_fs, &xr, NULL) != 0) { printf("  xcheck: %s\n", xr.first); return 0; }
  return 1;
}
static void pdp_want(const char* path, uint8_t* out, UINT* n) {
  uint32_t len = (uint32_t)strlen(path), c;
  memcpy(out, "PDOP", 4); out[4] = (uint8_t)len; memcpy(out + 5, path, len);
  c = jrn_crc32_update(0, out, 5 + len);
  out[5 + len] = (uint8_t)c; out[6 + len] = (uint8_t)(c >> 8); out[7 + len] = (uint8_t)(c >> 16); out[8 + len] = (uint8_t)(c >> 24);
  *n = len + 9u;
}
static int pdp_names(uint64_t key, const char* path) {
  uint8_t want[300], have[300]; UINT wn, hn; char p[96];
  pdp_want(path, want, &wn);
  rpath(key, ".pdp", p);
  return read_file(p, have, sizeof have, &hn) && hn == wn && memcmp(have, want, wn) == 0;
}

/* One ring for `path`: opened, prepared, `nsteps` recorded, the rest tasks run (so its .pdp is written), closed. No sweep runs while building. */
static int mk_ring(const char* path, int nsteps) {
  int ok = 1;
  s_rest.swept = 1;
  ok = open_p(path) && (nsteps < 1 || step(300, "Box move")) && (nsteps < 2 || step(900, "Swap"));
  jrnapp_rest_tasks(true);
  jrnapp_close(&RA);
  return ok;
}
static void sweep_now(void) { s_rest.swept = 0; jrnapp_rest_tasks(true); }   /* a new boot: the once-per-boot flag is clear */

/* ---- tests ---- */
static void t_pdp_record(const uint8_t* file) {
  uint64_t k; char p[96]; static char lp[300]; int i;
  CHECK(world(file, FM_FAT), "pdp: world");
  k = pk_of("/Emerald.sav");
  s_rest.swept = 1;
  CHECK(open_p("/Emerald.sav"), "pdp: open + prepare");
  jrnapp_rest_tasks(true);
  CHECK(!rec_there(k, ".pdp"), "pdp: no record before the owner is SAME (nothing recorded yet) ");
  CHECK(step(300, "Box move"), "pdp: one step");
  jrnapp_rest_tasks(false);
  CHECK(!rec_there(k, ".pdp"), "pdp: !can_edit writes nothing");
  jrnapp_rest_tasks(true);
  CHECK(pdp_names(k, "/Emerald.sav"), "pdp: the record = PDOP, len, the path, CRC32");
  rpath(k, ".pdp.tmp", p);
  CHECK(!present(p), "pdp: no .pdp.tmp is left");
  { char q[96]; uint32_t before = ring_print(k); rpath(k, ".pdp", q); jrnapp_close(&RA); CHECK(open_p("/Emerald.sav"), "pdp: reopen"); jrnapp_rest_tasks(true);
    CHECK(ring_print(k) == before, "pdp: a record that already names this path is not rewritten"); }
  /* Clear history removes it; the next rest point after the new ring writes it again (R3) */
  CHECK(step(900, "Swap"), "pdp: a step in the reopened session");
  jrnapp_rest_tasks(true);
  CHECK(jrnapp_clear(&RA, (uint8_t)NSEG) >= 0, "pdp: Clear history");
  CHECK(!rec_there(k, ".pdp") && !rec_there(k, ".pdo") && !dir_there(k), "pdp: Clear history removed the .pdp with the ring and the owner record");
  jrnapp_rest_tasks(true);
  CHECK(!rec_there(k, ".pdp"), "pdp: a rest point right after the clear (no ring yet) writes nothing");
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc(), "pdp: the app prepares the new ring");
  jrnapp_rest_tasks(true);
  CHECK(!rec_there(k, ".pdp"), "pdp: ring made but nothing recorded (owner NONE): still no record");
  CHECK(step(300, "Box move"), "pdp: the new ring's first step");
  jrnapp_rest_tasks(true);
  CHECK(pdp_names(k, "/Emerald.sav"), "pdp: after the clear the next rest point writes it again");
  jrnapp_close(&RA);
  /* the length limit: 254 characters get a record, 255 do not */
  for (i = 0; i < 2; i++) {
    uint32_t n = i == 0 ? 254u : 255u; uint64_t lk;
    CHECK(world(file, FM_FAT), "pdp len: world");
    memset(lp, 'a', n); lp[0] = '/'; lp[n] = 0;
    lk = pk_of(lp);
    CHECK(mk_ring(lp, 1) && dir_there(lk), "pdp len %u: ring made", (unsigned)n);
    CHECK(rec_there(lk, ".pdp") == (i == 0), "pdp len %u: record %s (strlen < 255 only)", (unsigned)n, i == 0 ? "written" : "NOT written");
    if (i == 0) CHECK(pdp_names(lk, lp), "pdp len 254: the full path is in it");
  }
}

/* The basic sweep on one format: X orphan, everything else untouched. */
static void t_sweep_basic(const uint8_t* file, unsigned fi) {
  const char* PL = "/Live.sav";           /* the OPEN save: its path is absent on purpose */
  uint64_t kx, ky, kz, kn, kb, km, kd, kg, kl, kfake, kdn;
  uint32_t py, pz, pn, pb, pm, pd, pg, pl;
  uint8_t b[300]; UINT n; char p[96], q[96];
  CHECK(world(file, FMTS[fi]), "%s basic: world", fmt_name(fi));
  kx = pk_of("/Renamed.sav"); ky = pk_of("/Y.sav"); kz = pk_of("/Z.sav"); kn = pk_of("/N.sav"); kb = pk_of("/B.sav");
  km = pk_of("/M.sav"); kd = pk_of("/D.sav"); kg = pk_of("/G.sav"); kl = pk_of(PL); kfake = pk_of("/Other.sav");
  kdn = pk_of("/Denied.sav");
  CHECK(mk_ring("/Denied.sav", 1), "basic: the denied orphan's ring");
  CHECK(mk_ring("/Renamed.sav", 2) && mk_ring("/Y.sav", 1) && mk_ring("/Z.sav", 1) && mk_ring("/N.sav", 1) && mk_ring("/B.sav", 1) &&
        mk_ring("/M.sav", 1) && mk_ring("/D.sav", 1) && mk_ring("/G.sav", 1) && mk_ring(PL, 2), "%s basic: nine rings", fmt_name(fi));
  CHECK(nslots(kx) == (int)NSLOT && pdp_names(kx, "/Renamed.sav"), "%s basic: X has %d slots and its .pdp", fmt_name(fi), (int)NSLOT);
  CHECK(touch("/Y.sav"), "basic: Y's save exists");
  CHECK(touch("/Z.sav.tmp"), "basic: Z's save exists only as .tmp");
  rpath(kn, ".pdp", p); CHECK(f_unlink(p) == FR_OK, "basic: N has no .pdp (an older build)");
  rpath(kb, ".pdp", p); { UINT hn; CHECK(read_file(p, b, sizeof b, &hn) && hn > 9, "basic: read B's .pdp"); b[hn - 1] ^= 0x40; CHECK(put(p, b, hn), "basic: B's .pdp CRC is bad"); }
  { uint8_t w[300]; UINT wn; pdp_want("/Gone-elsewhere.sav", w, &wn); rpath(km, ".pdp", p); CHECK(put(p, w, wn), "basic: M's .pdp names another path (FNV mismatch with its .pdo)"); }
  rpath(kd, ".pdo", p); CHECK(f_unlink(p) == FR_OK, "basic: D has its ring but no .pdo");
  rpath(kg, ".pdo", p); { UINT hn; CHECK(read_file(p, b, sizeof b, &hn) && hn == 36, "basic: read G's .pdo"); b[35] ^= 0x01; CHECK(put(p, b, hn), "basic: G's .pdo CRC is bad"); }
  (void)kfake;
  { FIL jf; UINT jw = 0; char jp[160]; dpath(kdn, jp); strcat(jp, "/junk.txt");
    CHECK(f_open(&jf, jp, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK && f_write(&jf, "x", 1, &jw) == FR_OK && f_close(&jf) == FR_OK, "basic: a foreign file in the denied orphan's ring dir"); }
  py = ring_print(ky); pz = ring_print(kz); pn = ring_print(kn); pb = ring_print(kb); pm = ring_print(km); pd = ring_print(kd); pg = ring_print(kg); pl = ring_print(kl);
  CHECK(open_only(PL) == JA_OK, "basic: the live save is open");
  rpath(kl, ".pdo", q);
  sweep_now();
  jrnapp_close(&RA);
  CHECK(ring_gone(kx), "%s basic: X (its save was renamed) is gone: dir, slots, .pdo, .pdp (slots left %d)", fmt_name(fi), nslots(kx));
  CHECK(dir_there(kdn) && rec_there(kdn, ".pdo") && rec_there(kdn, ".pdp") && nslots(kdn) == 0,
        "basic: an orphan whose ring dir the card refuses to remove (FR_DENIED) keeps its .pdo and .pdp, with 0 slots (slots %d)", nslots(kdn));
  CHECK(ring_print(ky) == py && nslots(ky) == (int)NSLOT, "basic: Y (file present) is byte-identical");
  CHECK(ring_print(kz) == pz, "basic: Z (only the .tmp exists) is byte-identical");
  CHECK(ring_print(kn) == pn, "basic: N (no .pdp) is byte-identical");
  CHECK(ring_print(kb) == pb, "basic: B (bad-CRC .pdp) is byte-identical");
  CHECK(ring_print(km) == pm, "basic: M (.pdo/.pdp FNV mismatch) is byte-identical");
  CHECK(ring_print(kd) == pd, "basic: D (no .pdo) is byte-identical");
  CHECK(ring_print(kg) == pg, "basic: G (bad .pdo) is byte-identical");
  CHECK(ring_print(kl) == pl && nslots(kl) == (int)NSLOT, "basic: the open save's own ring is byte-identical although its path is absent");
  CHECK(vol_clean(), "%s basic: xcheck clean", fmt_name(fi));
  (void)n;
}

/* 6 orphans -> 4 on the first boot, 2 on the second; the live ring and a ring whose file exists stay. */
static void t_bounded(const uint8_t* file) {
  char nm[40]; int i, gone; uint64_t k[6], kl, ky;
  CHECK(world(file, FM_FAT), "bounded: world");
  for (i = 0; i < 6; i++) { snprintf(nm, sizeof nm, "/O%d.sav", i); k[i] = pk_of(nm); CHECK(mk_ring(nm, 1), "bounded: orphan %d", i); }
  kl = pk_of("/Live.sav"); ky = pk_of("/Y.sav");
  CHECK(mk_ring("/Y.sav", 1) && touch("/Y.sav") && mk_ring("/Live.sav", 1), "bounded: Y and the live ring");
  CHECK(open_only("/Live.sav") == JA_OK, "bounded: live open");
  sweep_now();
  for (gone = 0, i = 0; i < 6; i++) gone += ring_gone(k[i]);
  CHECK(gone == 4, "bounded: boot 1 removed %d of 6 orphans (4 per boot)", gone);
  jrnapp_rest_tasks(true);
  for (gone = 0, i = 0; i < 6; i++) gone += ring_gone(k[i]);
  CHECK(gone == 4, "bounded: a second rest point in the same boot removes nothing more (%d gone)", gone);
  sweep_now();
  for (gone = 0, i = 0; i < 6; i++) gone += ring_gone(k[i]);
  CHECK(gone == 6, "bounded: boot 2 removed the other 2 (%d gone)", gone);
  CHECK(nslots(ky) == (int)NSLOT && nslots(kl) == (int)NSLOT, "bounded: Y and the live ring kept");
  jrnapp_close(&RA);
  CHECK(vol_clean(), "bounded: xcheck clean");
}

/* P470 review F2: one card read error at any read of the sweep never removes a ring whose save exists (the "card error stops the sweep" rule). */
static void t_readfault(const uint8_t* file) {
  uint64_t ky, kl, kx; uint32_t py, pl; unsigned long r0, R, k; long bad = 0;
  CHECK(world(file, FM_FAT), "rf: world");
  ky = pk_of("/Y.sav"); kl = pk_of("/Live.sav"); kx = pk_of("/Renamed.sav");
  CHECK(mk_ring("/Y.sav", 1) && touch("/Y.sav") && mk_ring("/Live.sav", 1) && mk_ring("/Renamed.sav", 1), "rf: rings");
  py = ring_print(ky); pl = ring_print(kl);
  rd_snapshot();
  CHECK(open_only("/Live.sav") == JA_OK, "rf: live"); r0 = rd_read_calls; sweep_now(); R = rd_read_calls - r0; jrnapp_close(&RA);
  CHECK(ring_gone(kx), "rf: an unfaulted sweep removes the orphan (%lu read calls)", R);
  for (k = 0; k <= R; k++) {
    rd_restore(); card_remount(); memcpy(sv, orig, sizeof sv);
    if (open_only("/Live.sav") != JA_OK) { bad++; continue; }
    rd_fail_read_at = (long)k; sweep_now(); rd_fail_read_at = -1; jrnapp_close(&RA);
    if (ring_print(ky) != py || nslots(ky) != (int)NSLOT || ring_print(kl) != pl) { bad++; printf("FAIL: rf k %lu: Y or Live touched\n", k); }
  }
  CHECK(bad == 0, "rf: one read error at any read of the sweep never removes a ring whose save exists (%ld bad)", bad);
}

/* P470 review F6: a directory read error in the sweep deletes nothing collected so far. The orphan's records come first, then enough foreign
 * files that the listing needs a second sector read. One read error at every read of the sweep: after the first fault the sweep absorbs
 * (a best-effort path-record rewrite), the orphan must survive every fault of the collection phase (33 reads; the mutant that deletes what
 * it collected before a directory error leaves only 22 in a row). */
static void t_dirfault(const uint8_t* file) {
  uint64_t kx; unsigned long r0, R, k, run = 0, best = 0; long i; char nm[64]; FIL f; UINT bw = 0;
  CHECK(world(file, FM_FAT), "df: world");
  kx = pk_of("/Renamed.sav");
  CHECK(mk_ring("/Renamed.sav", 1), "df: orphan ring");
  for (i = 0; i < 24; i++) { snprintf(nm, sizeof nm, ROOT "/r/foreign-file-%02ld.txt", i); CHECK(f_open(&f, nm, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK && f_write(&f, "x", 1, &bw) == FR_OK && f_close(&f) == FR_OK, "df: filler %ld", i); }
  CHECK(mk_ring("/Live.sav", 1), "df: live ring");
  rd_snapshot();
  CHECK(open_only("/Live.sav") == JA_OK, "df: live"); r0 = rd_read_calls; sweep_now(); R = rd_read_calls - r0; jrnapp_close(&RA);
  CHECK(ring_gone(kx), "df: an unfaulted sweep removes the orphan (%lu read calls)", R);
  for (k = 0; k <= R; k++) {
    int intact;
    rd_restore(); card_remount(); memcpy(sv, orig, sizeof sv);
    if (open_only("/Live.sav") != JA_OK) { run = 0; continue; }
    rd_fail_read_at = (long)k; sweep_now(); rd_fail_read_at = -1; jrnapp_close(&RA);
    intact = nslots(kx) == (int)NSLOT && rec_there(kx, ".pdo");
    run = intact ? run + 1 : 0;
    if (run > best) best = run;
  }
  /* B233: jrnapp_rest_tasks now first reads <x>.wip's folder (sf_scratch_drop), which also warms the sector ja_sweep reads next, so
   * the collection phase is one disk read shorter: 32 (the mutant that deletes what it collected still leaves 22). */
  CHECK(best >= 32, "df: one read error anywhere in the collection phase leaves the orphan whole (longest intact run %lu of %lu reads, want >= 32)", best, R + 1);
}

/* P470 review F7: a save name component of 252-253 characters has no room for ".tmp"; that probe's INVALID_NAME means "absent", so the
 * orphan is swept (it used to stop every boot's sweep at that entry). */
static void t_longname(const uint8_t* file) {
  char path[300]; uint64_t kx; int i;
  CHECK(world(file, FM_FAT), "ln: world");
  path[0] = '/'; for (i = 1; i <= 252; i++) path[i] = (char)('a' + (i % 20)); path[253] = 0;
  kx = pk_of(path);
  CHECK(mk_ring(path, 1) && mk_ring("/Live.sav", 1) && rec_there(kx, ".pdp"), "ln: a 252-character save name has a ring and a .pdp");
  CHECK(open_only("/Live.sav") == JA_OK, "ln: live open");
  sweep_now(); jrnapp_close(&RA);
  CHECK(ring_gone(kx), "ln: the orphan with a 252-character name is swept");
}

/* The completion rule: the sweep's own order, cut right after the .pdo unlink. */
static void t_completion(const uint8_t* file) {
  uint64_t kx; char p[96], d[96]; unsigned s;
  CHECK(world(file, FM_FAT), "completion: world");
  kx = pk_of("/Renamed.sav");
  CHECK(mk_ring("/Renamed.sav", 1) && mk_ring("/Live.sav", 1), "completion: rings");
  dpath(kx, d);
  for (s = 1; s <= NSLOT; s++) { snprintf(p, sizeof p, "%s/%04u.pdj", d, s); CHECK(f_unlink(p) == FR_OK, "completion: slot %u", s); }
  CHECK(f_unlink(d) == FR_OK, "completion: the dir");
  rpath(kx, ".pdo.tmp", p); (void)f_unlink(p);
  rpath(kx, ".pdo", p); CHECK(f_unlink(p) == FR_OK, "completion: the .pdo (the cut point: only the .pdp is left)");
  CHECK(rec_there(kx, ".pdp") && !dir_there(kx) && !rec_there(kx, ".pdo"), "completion: the lone .pdp");
  CHECK(open_only("/Live.sav") == JA_OK, "completion: live open");
  sweep_now();
  CHECK(ring_gone(kx), "completion: the next boot removes the lone .pdp (path gone)");
  jrnapp_close(&RA);
  /* the same lone .pdp for a path that exists again: kept (the completion rule needs the path gone) */
  CHECK(world(file, FM_FAT), "completion: world 2");
  kx = pk_of("/Back.sav");
  CHECK(mk_ring("/Back.sav", 1) && mk_ring("/Live.sav", 1), "completion: rings 2");
  dpath(kx, d);
  for (s = 1; s <= NSLOT; s++) { snprintf(p, sizeof p, "%s/%04u.pdj", d, s); (void)f_unlink(p); }
  (void)f_unlink(d); rpath(kx, ".pdo", p); (void)f_unlink(p);
  CHECK(touch("/Back.sav") && open_only("/Live.sav") == JA_OK, "completion: the save is back");
  sweep_now();
  CHECK(rec_there(kx, ".pdp"), "completion: a lone .pdp whose path exists is kept");
  jrnapp_close(&RA);
}

/* ---- the cut / refused-write sweeps ---- */
typedef struct { long runs, bad, intact, partial, gone, reopen_bad, completed, half_open, half_err, whole_offer; } CutN;

/* The reopen oracle: X's ring reopened by its own path (the save came back). A ring that lost any slot must list nothing, offer nothing and undo nothing. */
static void reopen_oracle(const char* px, uint64_t kx, CutN* c, unsigned fi, int mode, unsigned long k) {
  int st, all = nslots(kx) == (int)NSLOT && rec_there(kx, ".pdo");
  uint32_t av = 0, off; char stop[25], nm[25];
  st = open_only(px);
  if (st != JA_OK) { if (!all) c->half_err++; jrnapp_close(&RA); return; }   /* ERROR / FOREIGN: nothing offered, nothing undone */
  off = jrnapp_offer(&av, stop);
  if (all && off) c->whole_offer++;
  if (!all) c->half_open++;
  if (!all && (off != 0 || rows_n() != 0)) { c->reopen_bad++; printf("FAIL: %s %s k %lu: a half-swept ring (%d of %u slots) lists %d rows / offers %u\n", fmt_name(fi), mode ? "refuse" : "cut", k, nslots(kx), (unsigned)NSLOT, rows_n(), (unsigned)off); }
  else if (!all && jrnapp_step(-1, nm) == JRN_OK) { c->reopen_bad++; printf("FAIL: %s %s k %lu: a half-swept ring undid a step\n", fmt_name(fi), mode ? "refuse" : "cut", k); }
  jrnapp_close(&RA);
}

static void cut_run(unsigned fi, int mode, unsigned long k, int pass, CutN* c, uint64_t kx, uint64_t kl, uint32_t px0, uint32_t pl0) {
  const char* tag = mode ? "refuse" : "cut";
  int again;
  rd_restore(); card_remount();
  memcpy(sv, orig, sizeof sv); imgf_clear(&F);
  if (open_only("/Live.sav") != JA_OK) { c->bad++; printf("FAIL: %s %s k %lu: the live save does not open\n", fmt_name(fi), tag, k); return; }
  if (mode == 0) { rd_cut_sectors = (long)k; rd_cut_torn = 0; } else rd_fail_at = (long)k;
  sweep_now();
  rd_cut_sectors = -1; rd_cut_fired = 0; rd_fail_at = -1;
  jrnapp_close(&RA);
  c->runs++;
  if (!vol_clean()) { c->bad++; printf("FAIL: %s %s k %lu: xcheck after the cut\n", fmt_name(fi), tag, k); return; }
  if (ring_print(kl) != pl0 || nslots(kl) != (int)NSLOT || !sav_intact()) { c->bad++; printf("FAIL: %s %s k %lu: the live ring or its save changed\n", fmt_name(fi), tag, k); return; }
  if (ring_gone(kx)) c->gone++;
  else if (ring_print(kx) == px0) c->intact++;
  else if (rec_there(kx, ".pdp")) c->partial++;
  else { c->bad++; printf("FAIL: %s %s k %lu: the orphan is partly removed and its .pdp is already gone (slots %d dir %d .pdo %d)\n", fmt_name(fi), tag, k, nslots(kx), dir_there(kx), rec_there(kx, ".pdo")); return; }
  if (pass == 1) { reopen_oracle("/Renamed.sav", kx, c, fi, mode, k); return; }
  /* the next sweep (a later boot) completes it */
  again = open_only("/Live.sav") == JA_OK;
  sweep_now();
  jrnapp_close(&RA);
  if (!again || !ring_gone(kx)) { c->bad++; printf("FAIL: %s %s k %lu: the next sweep did not complete the ring (slots %d dir %d .pdo %d .pdp %d)\n", fmt_name(fi), tag, k, nslots(kx), dir_there(kx), rec_there(kx, ".pdo"), rec_there(kx, ".pdp")); return; }
  if (!vol_clean() || ring_print(kl) != pl0 || !sav_intact()) { c->bad++; printf("FAIL: %s %s k %lu: after the completing sweep the volume or the live ring is not clean\n", fmt_name(fi), tag, k); return; }
  c->completed++;
}

static void t_cut_sweeps(const uint8_t* file) {
  unsigned fi; int mode;
  for (fi = 0; fi < 3; fi++) for (mode = 0; mode < 2; mode++) {
    CutN c; unsigned long w0, W, k; uint64_t kx, kl; uint32_t px0, pl0;
    memset(&c, 0, sizeof c);
    CHECK(world(file, FMTS[fi]), "%s cut: world", fmt_name(fi));
    kx = pk_of("/Renamed.sav"); kl = pk_of("/Live.sav");
    CHECK(mk_ring("/Renamed.sav", 2) && mk_ring("/Live.sav", 2), "%s cut: rings", fmt_name(fi));
    px0 = ring_print(kx); pl0 = ring_print(kl);
    rd_snapshot();
    CHECK(open_only("/Live.sav") == JA_OK, "%s cut: live open", fmt_name(fi));
    w0 = rd_writes; sweep_now(); W = rd_writes - w0;
    jrnapp_close(&RA);
    CHECK(ring_gone(kx) && W > 6, "%s cut: an uncut sweep removes the orphan in %lu writes", fmt_name(fi), W);
    for (k = 0; k <= W + (mode ? 2u : 0u); k++) { cut_run(fi, mode, k, 0, &c, kx, kl, px0, pl0); cut_run(fi, mode, k, 1, &c, kx, kl, px0, pl0); }
    CHECK(c.bad == 0 && c.reopen_bad == 0, "%s %s sweep: %ld bad, %ld reopen-oracle bad of %ld runs", fmt_name(fi), mode ? "refused-write" : "power-cut", c.bad, c.reopen_bad, c.runs);
    /* B233: in the refuse sweep the first refused write now falls on the dirty-window flush of the new .wip drop read, so no refuse position is "intact" any more (inferred from the first-write backtrace, not proven); the cut sweep still shows intact orphans. */
    CHECK(c.completed > 0 && c.partial > 0 && (mode || c.intact > 0), "%s %s: the sweep saw intact (%ld), partly removed (%ld) and gone (%ld) orphans, %ld completed", fmt_name(fi), mode ? "refuse" : "cut", c.intact, c.partial, c.gone, c.completed);
    printf("  orphan sweep %s %s: %lu writes, %ld runs (two passes per position), intact %ld, partial-with-.pdp %ld, gone %ld, next sweep completed %ld, reopen-oracle bad %ld (half rings opened OK %ld, opened as ERROR/FOREIGN %ld, whole rings offering a re-apply %ld), bad %ld\n",
           fmt_name(fi), mode ? "refuse" : "cut", W, c.runs, c.intact, c.partial, c.gone, c.completed, c.reopen_bad, c.half_open, c.half_err, c.whole_offer, c.bad);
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
    unsigned fi;
    if (!fp) continue;
    if (fread(file, 1, sizeof file, fp) != sizeof file) { fclose(fp); continue; }
    fclose(fp);
    if (!gen3_parse_into(file, sizeof file, &info, scratch)) continue;
    slot = info.slot;
    printf("== %s (slot %d)\n", argv[a], slot);
    t_pdp_record(file);
    for (fi = 0; fi < 3; fi++) t_sweep_basic(file, fi);
    t_bounded(file); t_completion(file);
    if (a == 1) t_readfault(file);
    if (a == 1) t_dirfault(file);
    t_longname(file);
    if (a == 1) t_cut_sweeps(file);                        /* the cut sweeps run on the first save only (they are long) */
  }
  CHECK(checks > 0, "no saves given");
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
