/* P8 B462: FatFs directory growth must clear the new cluster BEFORE the FAT link to it reaches the card.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_ff_dirgrow_test.c tests/hostfat/xcheck.c \
 *      lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hffdg && /tmp/hffdg
 *
 * (ff.c is #included below, not linked: the G1 case calls the static cc_zero directly.)
 *
 * A folder whose first cluster is full of live entries; one more file is created, so dir_next stretches the
 * directory into a free cluster. That free cluster holds STALE bytes (variant A: a verbatim copy of the live
 * directory sectors, so a leaked cluster shows live names with live start clusters, and no 0x00 end marker;
 * variant B: 0xA5 noise, also 0x00-free). The power is cut at EVERY sector of the create (rd_cut_sectors, shorn
 * tear at 0 and 256 bytes) on FAT16, FAT32 and exFAT. After each cut + re-mount:
 *   - f_readdir returns no entry that is not one of the live files (+ the new one), and none twice;
 *   - every pre-existing file reads back byte-exact;
 *   - the folder still takes a new file, which then lists exactly once.
 * The sweep also counts the cut points whose after-state links the stretched cluster (so a green run
 * cannot be a sweep that never reached the stretch). */
#include <stdio.h>
#include <string.h>
#include "ff.c"   /* the real FatFs, textually included so the G1 case can call the static cc_zero */
#include "ramdisk.h"
#include "fatfix.h"

/* Layouts under test. The shared fatfix.h row called "FAT16" is really FAT12 (8192 sectors, auto cluster: fs_type 1; the
 * P8 re-check measured it), so this test carries its own table with an honest FAT12 row AND a real FAT16 (32768 sectors,
 * 2048-byte clusters: 8192 clusters, fs_type 2), and asserts the fs_type it got. */
enum { L_FAT12, L_FAT16, L_FAT32, L_EXFAT, NLAY };
static const char* const lay_name[NLAY] = { "FAT12", "FAT16", "FAT32", "exFAT" };
static const BYTE     lay_fmt[NLAY]  = { FM_FAT, FM_FAT, FM_FAT32, FM_EXFAT };
static const unsigned lay_sec[NLAY]  = { 8192u, 32768u, 163840u, 8192u };
static const unsigned lay_au[NLAY]   = { 0u, 2048u, 0u, 0u };
static const BYTE     lay_type[NLAY] = { FS_FAT12, FS_FAT16, FS_FAT32, FS_EXFAT };
static int lay_fresh(int fi) {
  MKFS_PARM o; o.fmt = (BYTE)(lay_fmt[fi] | FM_SFD); o.n_fat = 1; o.align = 0; o.n_root = 0; o.au_size = lay_au[fi];
  f_mount(0, "", 0);
  rd_init(lay_sec[fi]);
  if (f_mkfs("", &o, fx_work, sizeof fx_work) != FR_OK) return 0;
  return f_mount(&fx_fs, "", 1) == FR_OK && fx_fs.fs_type == lay_type[fi];
}

static int fails = 0, g_fi = 0, fails_fs[NLAY];   /* g_fi: the FS type under test, for the per-type count */
#define CHECK(c, ...) do { if (!(c)) { fails_fs[g_fi]++; if (fails < 40) { printf("FAIL: " __VA_ARGS__); printf("\n"); } fails++; } } while (0)


#define FSZ 100u
static unsigned char s_buf[FSZ], s_rd[FSZ + 8];
static void body(unsigned i) { unsigned k; for (k = 0; k < FSZ; k++) s_buf[k] = (unsigned char)(i * 13u + k * 7u + 1u); }
static void fname(char* o, unsigned i) { snprintf(o, 32, "/d/file%03u.dat", i); }

static DWORD g_last;
/* build /d with n files */
static int build(int fi, unsigned n) {
  unsigned i; char p[32];
  if (!lay_fresh(fi)) return 0;
  if (f_mkdir("/d") != FR_OK) return 0;
  for (i = 0; i < n; i++) { body(i); fname(p, i); if (!fx_wr(p, s_buf, FSZ)) return 0; }
  g_last = fx_fs.last_clst;   /* a re-mount forgets it */
  fx_knobs_off(); fx_remount();
  return 1;
}

/* the index of the file whose creation makes the nth stretch of /d (1 = first, 2 = the already fragmented one): every file costs one data cluster, a stretch costs one more */
static unsigned find_stretch(int fi, unsigned nth) {
  unsigned i, hits = 0; char p[32]; DWORD nf = 0; FATFS* pf = 0; DWORD before, after;
  if (!lay_fresh(fi) || f_mkdir("/d") != FR_OK) return 0;
  f_getfree("", &nf, &pf);
  for (i = 0; i < 4000; i++) {
    before = fx_fs.free_clst; body(i); fname(p, i);
    if (!fx_wr(p, s_buf, FSZ)) return 0;
    after = fx_fs.free_clst;
    if (before - after >= 2 && ++hits == nth) return i;
  }
  return 0;
}

static unsigned dir_first_sector(void) {
  DIR d; unsigned s;
  if (f_opendir(&d, "/d") != FR_OK) return 0;
  s = (unsigned)(fx_fs.database + (LBA_t)(d.obj.sclust - 2) * fx_fs.csize);
  f_closedir(&d);
  return s;
}

/* fill the 64 clusters after the last allocated one with stale bytes. variant 0: the live directory sectors
 * copied round-robin; variant 1: 0xA5 noise; variant 2: zeros (control) */
static void stale_fill(int variant) {
  unsigned cs = fx_fs.csize, c, s, src = dir_first_sector(), n = 64u * cs;
  unsigned first = (unsigned)(fx_fs.database + (LBA_t)(g_last + 1 - 2) * cs);
  for (s = 0; s < n && first + s < rd_sector_count(); s++) {
    unsigned char* d = rd_sector(first + s);
    if (variant == 0) memcpy(d, rd_sector(src + (s % cs)), 512);
    else memset(d, variant == 1 ? 0xA5 : 0x00, 512);   /* variant 2: the CONTROL, a zero cluster (a clean card) */
  }
  (void)c;
}

typedef struct { int seen[512]; int fill[256]; unsigned total, dup, foreign; } Listing;
static void list_dir(Listing* L, unsigned npre) {
  DIR d; FILINFO fi; unsigned k;
  memset(L, 0, sizeof *L);
  if (f_opendir(&d, "/d") != FR_OK) { L->foreign = 9999; return; }
  for (k = 0; k < 4096; k++) {
    unsigned idx; char tail;
    if (f_readdir(&d, &fi) != FR_OK || fi.fname[0] == 0) break;
    L->total++;
    if (sscanf(fi.fname, "file%03u.dat%c", &idx, &tail) == 1 && idx <= npre && strlen(fi.fname) == 11) {
      if (L->seen[idx]++) L->dup++;
    } else if (sscanf(fi.fname, "fill%03u.dat%c", &idx, &tail) == 1 && idx < 256 && strlen(fi.fname) == 11) {
      if (L->fill[idx]++) L->dup++;
    } else if (strcmp(fi.fname, "post.dat") == 0) {
      L->seen[500]++;
    } else L->foreign++;
  }
  f_closedir(&d);
}

/* D-1 deep fill (review p8-ff): a zero SECTOR 0 puts an end marker at slot 0, so one create never reaches the stale
 * sectors 1..csize-1 of a half-cleared cluster. Create enough files to fill the whole stretched cluster, re-mount,
 * then list (no phantom, no duplicate, every fill file listed once) and read every file back. */
static void deep_fill(int fi, unsigned npre, unsigned long k, int tear, int variant) {
  Listing L; unsigned j, i, nf = (unsigned)fx_fs.csize * 16u / (fi == L_EXFAT ? 3u : 1u) + 2u; char q[32], p[32];
  if (nf > 200u) nf = 200u;
  for (j = 0; j < nf; j++) { snprintf(q, 32, "/d/fill%03u.dat", j); body(1000u + j); if (!fx_wr(q, s_buf, FSZ)) break; }
  fx_remount(); list_dir(&L, npre);
  CHECK(fi == L_EXFAT || j == nf, "%s var%d k=%lu tear=%d: deep fill stopped at %u of %u creates", lay_name[fi], variant, k, tear, j, nf);
  CHECK(L.foreign == 0 && L.dup == 0, "%s var%d k=%lu tear=%d: after %u more creates %u phantom %u dup", lay_name[fi], variant, k, tear, j, L.foreign, L.dup);
  for (i = 0; i < j; i++) {
    CHECK(fi == L_EXFAT ? L.fill[i] <= 1 : L.fill[i] == 1,   /* exFAT: a torn entry set (B463) can end the listing early */
           "%s var%d k=%lu tear=%d: fill%03u listed %d times", lay_name[fi], variant, k, tear, i, L.fill[i]);
    body(1000u + i); snprintf(q, 32, "/d/fill%03u.dat", i);
    CHECK(fx_holds(q, s_buf, FSZ, s_rd), "%s var%d k=%lu tear=%d: %s lost or changed", lay_name[fi], variant, k, tear, q);
  }
  for (i = 0; i < npre; i++) { body(i); fname(p, i); CHECK(fx_holds(p, s_buf, FSZ, s_rd), "%s var%d k=%lu tear=%d: %s lost after deep fill", lay_name[fi], variant, k, tear, p); }
  for (i = 0; i < j; i++) { snprintf(q, 32, "/d/fill%03u.dat", i); (void)f_unlink(q); }
  fx_remount();
}

static unsigned long g_points, g_linked, g_refuse_n[3];
static unsigned char g_refuse[3][2][64];   /* [variant][tear][k]: the folder refused the post-cut create */

static void check_after_cut(int fi, unsigned npre, unsigned long k, int tear, int variant) {
  Listing L; unsigned i; char p[32];
  fx_knobs_off(); fx_remount();
  list_dir(&L, npre);
  CHECK(L.foreign == 0, "%s var%d k=%lu tear=%d: %u phantom entries listed (stale bytes visible)", lay_name[fi], variant, k, tear, L.foreign);
  CHECK(L.dup == 0, "%s var%d k=%lu tear=%d: %u duplicate names listed", lay_name[fi], variant, k, tear, L.dup);
  for (i = 0; i < npre; i++) {
    body(i); fname(p, i);
    CHECK(fx_holds(p, s_buf, FSZ, s_rd), "%s var%d k=%lu tear=%d: %s lost or changed", lay_name[fi], variant, k, tear, p);
  }
  if (L.seen[npre]) g_linked++;
  deep_fill(fi, npre, k, tear, variant);
  /* still usable: a new file lands and lists exactly once */
  if (fx_wr("/d/post.dat", s_buf, FSZ)) {
    fx_remount(); list_dir(&L, npre);
    CHECK(L.seen[500] == 1 && L.foreign == 0 && L.dup == 0, "%s var%d k=%lu tear=%d: post-cut create lists %d times, foreign %u dup %u", lay_name[fi], variant, k, tear, L.seen[500], L.foreign, L.dup);
  } else {
    /* exFAT only: a cut that lands the first entries of the new 85/C0/C1 set in the old cluster's last sector but not
     * the rest in the new one leaves a torn set, and every later create returns FR_INT_ERR. That needs no stale
     * bytes (the zero-cluster control variant refuses the same cuts), so it is counted, not failed here; the
     * subset check in main() proves stale bytes add no refusal. FAT never refuses. */
    g_refuse[variant][tear == 256 ? 1 : 0][k < 64 ? k : 63] = 1; g_refuse_n[variant]++;
    CHECK(fi == L_EXFAT, "%s var%d k=%lu tear=%d: folder refuses a new file after the cut", lay_name[fi], variant, k, tear);
  }
}

static void sweep(int fi, unsigned npre, int variant, unsigned ntear, int fail_mode) {
  static const int TEARS[3] = { 0, 256, 128 };   /* 128: only the FAT layouts (exFAT: B463/R-2 loses the folder at 128, identical on stock) */
  unsigned long w0, span, k; unsigned t; char p[32];
  CHECK(build(fi, npre), "%s: build", lay_name[fi]);
  stale_fill(variant);
  rd_snapshot();
  body(npre); fname(p, npre);
  w0 = rd_writes; (void)fx_wr(p, s_buf, FSZ); span = rd_writes - w0;
  CHECK(span >= 3, "%s var%d: the stretching create wrote only %lu sectors", lay_name[fi], variant, span);
  for (t = 0; t < ntear; t++)
    for (k = 0; k <= span + 1; k++) {
      rd_restore(); fx_knobs_off(); fx_remount();
      if (fail_mode) {
        /* D-2: ONE transient write error at sector k (EZ-Flash writes have no retry), power stays on. The app's next
         * FatFs call on the SAME mount (a stat, then a cleanup unlink of the half-made file) must not flush a dirty
         * link onto a half-zeroed cluster; check_after_cut then re-mounts and lists. */
        rd_fail_at = (long)k;
        (void)fx_wr(p, s_buf, FSZ);
        (void)f_stat("/d/file000.dat", 0);
        (void)f_unlink(p);
      } else {
        rd_cut_sectors = (long)k; rd_cut_torn = TEARS[t]; rd_cut_garbage = 0;
        (void)fx_wr(p, s_buf, FSZ);
      }
      g_points++;
      check_after_cut(fi, npre, k, TEARS[t], variant);
    }
  printf("  %s var%d: npre=%u csize=%u span=%lu sectors, %lu cut points so far\n", lay_name[fi], variant, npre, (unsigned)fx_fs.csize, span, g_points);
}

/* B464 file-data growth (re-check D-1). log.txt / journal files grow through create_chain: a torn FAT sector that lands the
 * link A->ncl but not ncl's EOC leaves ncl looking free, so the next file written (a save) is handed ncl and the next append
 * to A follows the old link into it: the save is destroyed (or cross-linked). The probe puts A's last cluster just before a
 * 256-byte boundary of its FAT sector (link entry in the first half, EOC entry in the second), cuts the append at EVERY
 * sector with a shorn tear at 256 and 128, re-mounts, writes B (one cluster), appends two more clusters to A, and requires
 * B byte-exact and xcheck clean (0 errors, 0 cross-links). */
#define CL_MAX 4096u
static unsigned char s_cl[CL_MAX], s_cl2[CL_MAX * 3u];
static void cl_body(unsigned seed, unsigned n) { unsigned i; for (i = 0; i < n; i++) s_cl[i] = (unsigned char)(seed * 29u + i * 5u + 3u); }
static int append_n(const char* path, const unsigned char* b, unsigned n) {
  FIL f; UINT bw = 0;
  if (f_open(&f, path, FA_WRITE | FA_OPEN_APPEND) != FR_OK) return 0;
  (void)f_write(&f, b, n, &bw);
  return f_close(&f) == FR_OK && bw == n;
}
static void filegrow(int fi) {
  static const unsigned TARGET[4] = { 63u, 127u, 169u, 170u };   /* link cluster just before the 256-byte boundary (FAT32 / FAT16 / FAT12 x2) */
  static const int TEARS2[2] = { 256, 128 };
  unsigned ti, t, cs, i, pts = 0, reach = 0; unsigned long k, w0, span;
  for (ti = 0; ti < 4; ti++) {
    DWORD want = TARGET[ti]; char q[32]; XcheckReport r; unsigned long bad0 = fails_fs[fi];
    if (!lay_fresh(fi)) { CHECK(0, "%s: filegrow fresh", lay_name[fi]); return; }
    cs = (unsigned)fx_fs.csize * 512u;
    if (cs > CL_MAX) return;
    for (i = 0; i < 3000 && fx_fs.last_clst + 1 < want; i++) { snprintf(q, 32, "/fil%04u.dat", i); cl_body(i, cs); if (!fx_wr(q, s_cl, cs)) break; }
    if (fx_fs.last_clst + 1 != want) continue;                      /* this layout cannot put the link there */
    cl_body(77, cs); if (!fx_wr("/A.log", s_cl, cs) || fx_sclust("/A.log") != want) { CHECK(0, "%s: filegrow A.log not at %u", lay_name[fi], (unsigned)want); continue; }
    fx_knobs_off(); fx_remount(); rd_snapshot();
    w0 = rd_writes; cl_body(78, 8); (void)append_n("/A.log", s_cl, 8); span = rd_writes - w0;
    for (t = 0; t < 2; t++) for (k = 0; k <= span + 1; k++) {
      rd_restore(); fx_knobs_off(); fx_remount();
      rd_cut_sectors = (long)k; rd_cut_torn = TEARS2[t]; rd_cut_garbage = 0;
      cl_body(78, 8); (void)append_n("/A.log", s_cl, 8);
      if (rd_cut_fired) reach++;
      fx_knobs_off(); fx_remount(); pts++;
      cl_body(91, cs); (void)fx_wr("/B.sav", s_cl, cs);              /* the save: handed ncl if its EOC never landed */
      { unsigned j; for (j = 0; j < cs * 2u; j++) s_cl2[j] = (unsigned char)(j * 3u + 1u); }
      (void)append_n("/A.log", s_cl2, cs * 2u);                        /* the next log append follows the old link */
      fx_knobs_off(); fx_remount();
      cl_body(91, cs);
      CHECK(fx_holds("/B.sav", s_cl, cs, s_cl2), "%s filegrow link@%u k=%lu tear=%d: B.sav DESTROYED by the next log append", lay_name[fi], (unsigned)want, k, TEARS2[t]);
      r = fx_xcheck("filegrow");
      CHECK(r.crosslinks == 0 && r.errors == 0, "%s filegrow link@%u k=%lu tear=%d: xcheck %ld errors, %ld cross-links (%s)", lay_name[fi], (unsigned)want, k, TEARS2[t], r.errors, r.crosslinks, r.first);
    }
    (void)bad0;
  }
  printf("%s filegrow: %u cut points over the FAT-sector boundary, %u of them fired\n", lay_name[fi], pts, reach);
  CHECK(pts >= 1, "%s filegrow: no target cluster reachable (sweep vacuous)", lay_name[fi]);
}

/* P470-ENDFIX-A (end-review G1): cc_zero's pre-sync (ff.c, `sync_window(fs)` before the zeroing memset). A file H held open
 * and written across a cluster boundary leaves its FAT link DIRTY in the shared window (no f_sync, no f_close yet). The next
 * f_open that creates a file in a FULL folder stretches that folder: create_chain -> cc_zero reuses the window as the zero
 * buffer. Without the pre-sync the dirty link is thrown away (winsect = -1 discards it), H's chain stays one cluster long and
 * its bytes past it are lost although every call returned OK. The test must be RED when that sync is dropped. */
static void heldopen_stretch(int fi) {
  unsigned npre = find_stretch(fi, 1), cs, hn, i; char p[32]; FIL h, g; UINT bw = 0; XcheckReport r;
  static unsigned char hb[CL_MAX + 16];
  CHECK(npre >= 3, "%s held-open: no stretching create found", lay_name[fi]);
  if (npre < 3 || !build(fi, npre)) { CHECK(npre < 3, "%s held-open: build", lay_name[fi]); return; }
  cs = (unsigned)fx_fs.csize * 512u;
  if (cs + 8u > CL_MAX) return;
  hn = cs + 8u;                                                  /* one cluster and a bit: the write crosses ONE boundary, so ONE link is made */
  for (i = 0; i < hn; i++) hb[i] = (unsigned char)(i * 7u + 11u);
  CHECK(f_open(&h, "/H.dat", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK, "%s held-open: open H", lay_name[fi]);
  CHECK(f_write(&h, hb, hn, &bw) == FR_OK && bw == hn, "%s held-open: write H across the boundary", lay_name[fi]);
  body(npre); fname(p, npre);                                    /* H still open and unsynced: the folder stretch happens NOW */
  CHECK(f_open(&g, p, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK, "%s held-open: the stretching create", lay_name[fi]);
  CHECK(f_write(&g, s_buf, FSZ, &bw) == FR_OK && bw == FSZ, "%s held-open: write the new file", lay_name[fi]);
  CHECK(f_close(&g) == FR_OK, "%s held-open: close the new file", lay_name[fi]);
  CHECK(f_close(&h) == FR_OK, "%s held-open: close H", lay_name[fi]);
  fx_knobs_off(); fx_remount();
  CHECK(fx_holds("/H.dat", hb, hn, s_cl2), "%s held-open: H lost its second cluster (a dirty FAT link was dropped by the folder stretch)", lay_name[fi]);
  CHECK(fx_holds(p, s_buf, FSZ, s_rd), "%s held-open: the new file holds its bytes", lay_name[fi]);
  r = fx_xcheck("held-open");
  CHECK(r.errors == 0 && r.crosslinks == 0, "%s held-open: xcheck %ld errors, %ld cross-links (%s)", lay_name[fi], r.errors, r.crosslinks, r.first);
  printf("%s held-open file + folder stretch: H %u bytes over a cluster of %u, checked\n", lay_name[fi], hn, cs);
}

/* G1, direct. Instrumenting every cc_zero call of this whole file (3,116 calls) shows the window is NEVER dirty at entry through the
 * public API: the directory scan and get_fat move the window first, which flushes it. So the pre-sync is defence in depth that no
 * f_* sequence can exercise, and heldopen_stretch above cannot go RED on its own. This case makes the dirty window explicit: H's
 * link is dirty in the window (wflag set, asserted), then cc_zero zeroes an unrelated free cluster. Dropping the pre-sync discards
 * that link (winsect = -1 never flushes it), H keeps one cluster, and its tail is lost. */
static void cczero_dirty_window(int fi) {
  unsigned cs, hn, i; FIL h; UINT bw = 0; DWORD far_clst; XcheckReport r;
  static unsigned char hb[CL_MAX + 16];
  if (!lay_fresh(fi)) { CHECK(0, "%s cc_zero: fresh", lay_name[fi]); return; }
  cs = (unsigned)fx_fs.csize * 512u;
  if (cs + 8u > CL_MAX) return;
  hn = cs + 8u;
  for (i = 0; i < hn; i++) hb[i] = (unsigned char)(i * 5u + 9u);
  CHECK(f_open(&h, "/H.dat", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK, "%s cc_zero: open H", lay_name[fi]);
  CHECK(f_write(&h, hb, hn, &bw) == FR_OK && bw == hn, "%s cc_zero: write H across the boundary", lay_name[fi]);
  CHECK(fx_fs.wflag != 0, "%s cc_zero: the setup left the window dirty (H's link) -- else this case proves nothing", lay_name[fi]);
  far_clst = fx_fs.last_clst + 5u;                                /* free, and reading its sector number touches no window */
  CHECK(cc_zero(&fx_fs, far_clst) == FR_OK, "%s cc_zero: zeroing an unrelated free cluster", lay_name[fi]);
  CHECK(fx_fs.wflag == 0, "%s cc_zero: the dirty window was not flushed before it became the zero buffer", lay_name[fi]);
  fx_fs.wflag = 0;                                               /* RED only: a window still dirty at winsect -1 would write past the RAM disk */
  CHECK(f_close(&h) == FR_OK, "%s cc_zero: close H", lay_name[fi]);
  fx_knobs_off(); fx_remount();
  CHECK(fx_holds("/H.dat", hb, hn, s_cl2), "%s cc_zero: H lost its second cluster (cc_zero dropped the dirty window it reused as the zero buffer)", lay_name[fi]);
  r = fx_xcheck("cc_zero");
  CHECK(r.errors == 0 && r.crosslinks == 0, "%s cc_zero: xcheck %ld errors, %ld cross-links (%s)", lay_name[fi], r.errors, r.crosslinks, r.first);
  printf("%s cc_zero over a dirty window: H %u bytes checked\n", lay_name[fi], hn);
}

int main(void) {
  int fi, v, pass, fg_fails = 0; unsigned nth;
  for (fi = 0; fi < NLAY; fi++) {
    g_fi = fi;
    if (fi != L_EXFAT) { int b0 = fails_fs[fi]; filegrow(fi); fg_fails += fails_fs[fi] - b0; heldopen_stretch(fi); cczero_dirty_window(fi); }
    /* nth 1: the first stretch (contiguous on exFAT). nth 2: an already fragmented directory stretched again (stock
     * exFAT is RED here: its FAT chain is read, so a stale 0x85 in the linked cluster poisons load_xdir; and the
     * shorn 256-byte tear of the FAT sector is the B464 sweep: link landed, EOC not, next create cross-links). */
    for (nth = 1; nth <= 2; nth++) {
      unsigned npre = find_stretch(fi, nth);
      CHECK(npre >= 3, "%s stretch %u: no stretching create found (npre=%u)", lay_name[fi], nth, npre);
      if (npre < 3) continue;
      for (pass = 0; pass < 2; pass++) {   /* pass 0: power cuts (tear 0 and 256); pass 1: one transient write error */
        g_points = 0; g_linked = 0;
        memset(g_refuse, 0, sizeof g_refuse); memset(g_refuse_n, 0, sizeof g_refuse_n);
        for (v = 2; v >= 0; v--) sweep(fi, npre, v, pass ? 1u : (fi == L_EXFAT ? 2u : 3u), pass);
        for (v = 0; v < 2; v++) {
          unsigned t, k;
          for (t = 0; t < 2; t++) for (k = 0; k < 64; k++)
            CHECK(!g_refuse[v][t][k] || g_refuse[2][t][k], "%s var%d k=%u tear=%u: refused, but the zero-cluster control did not (stale bytes caused it)", lay_name[fi], v, k, t ? 256 : 0);
        }
        if (g_refuse_n[2]) printf("  %s: %lu points leave a torn entry set the control also refuses (separate exFAT hazard, not stale bytes)\n", lay_name[fi], g_refuse_n[2]);
        printf("%s stretch %u %s: %lu points, %lu of them leave the new file listed\n", lay_name[fi], nth, pass ? "transient error" : "power cut", g_points, g_linked);
        CHECK(g_linked >= 1, "%s stretch %u pass %d: no point reached the after-state (sweep too short)", lay_name[fi], nth, pass);
      }
    }
  }
  rd_free();
  if (fails) { printf("host_ff_dirgrow_test: %d FAILED (FAT12 %d, FAT16 %d, FAT32 %d, exFAT %d; %d of them from the file-growth probe)\n", fails, fails_fs[0], fails_fs[1], fails_fs[2], fails_fs[3], fg_fails); return 1; }
  printf("host_ff_dirgrow_test: all passed\n");
  return 0;
}
