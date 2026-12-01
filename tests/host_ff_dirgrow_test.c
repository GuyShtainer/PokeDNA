/* P8 B462: FatFs directory growth must clear the new cluster BEFORE the FAT link to it reaches the card.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_ff_dirgrow_test.c tests/hostfat/xcheck.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hffdg && /tmp/hffdg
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
#include "ff.h"
#include "ramdisk.h"
#include "fatfix.h"

static int fails = 0, g_fi = 0, fails_fs[3];   /* g_fi: the FS type under test, for the per-type count */
#define CHECK(c, ...) do { if (!(c)) { fails_fs[g_fi]++; if (fails < 40) { printf("FAIL: " __VA_ARGS__); printf("\n"); } fails++; } } while (0)

#define FSZ 100u
static unsigned char s_buf[FSZ], s_rd[FSZ + 8];
static void body(unsigned i) { unsigned k; for (k = 0; k < FSZ; k++) s_buf[k] = (unsigned char)(i * 13u + k * 7u + 1u); }
static void fname(char* o, unsigned i) { snprintf(o, 32, "/d/file%03u.dat", i); }

static DWORD g_last;
/* build /d with n files */
static int build(int fi, unsigned n) {
  unsigned i; char p[32];
  if (!fx_fresh(fi)) return 0;
  if (f_mkdir("/d") != FR_OK) return 0;
  for (i = 0; i < n; i++) { body(i); fname(p, i); if (!fx_wr(p, s_buf, FSZ)) return 0; }
  g_last = fx_fs.last_clst;   /* a re-mount forgets it */
  fx_knobs_off(); fx_remount();
  return 1;
}

/* the index of the file whose creation makes the nth stretch of /d (1 = first, 2 = the already fragmented one): every file costs one data cluster, a stretch costs one more */
static unsigned find_stretch(int fi, unsigned nth) {
  unsigned i, hits = 0; char p[32]; DWORD nf = 0; FATFS* pf = 0; DWORD before, after;
  if (!fx_fresh(fi) || f_mkdir("/d") != FR_OK) return 0;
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
  Listing L; unsigned j, i, nf = (unsigned)fx_fs.csize * 16u / (fi == 2 ? 3u : 1u) + 2u; char q[32], p[32];
  if (nf > 200u) nf = 200u;
  for (j = 0; j < nf; j++) { snprintf(q, 32, "/d/fill%03u.dat", j); body(1000u + j); if (!fx_wr(q, s_buf, FSZ)) break; }
  fx_remount(); list_dir(&L, npre);
  CHECK(fi == 2 || j == nf, "%s var%d k=%lu tear=%d: deep fill stopped at %u of %u creates", fx_name[fi], variant, k, tear, j, nf);
  CHECK(L.foreign == 0 && L.dup == 0, "%s var%d k=%lu tear=%d: after %u more creates %u phantom %u dup", fx_name[fi], variant, k, tear, j, L.foreign, L.dup);
  for (i = 0; i < j; i++) {
    CHECK(fi == 2 ? L.fill[i] <= 1 : L.fill[i] == 1,   /* exFAT: a torn entry set (B463) can end the listing early */
           "%s var%d k=%lu tear=%d: fill%03u listed %d times", fx_name[fi], variant, k, tear, i, L.fill[i]);
    body(1000u + i); snprintf(q, 32, "/d/fill%03u.dat", i);
    CHECK(fx_holds(q, s_buf, FSZ, s_rd), "%s var%d k=%lu tear=%d: %s lost or changed", fx_name[fi], variant, k, tear, q);
  }
  for (i = 0; i < npre; i++) { body(i); fname(p, i); CHECK(fx_holds(p, s_buf, FSZ, s_rd), "%s var%d k=%lu tear=%d: %s lost after deep fill", fx_name[fi], variant, k, tear, p); }
  for (i = 0; i < j; i++) { snprintf(q, 32, "/d/fill%03u.dat", i); (void)f_unlink(q); }
  fx_remount();
}

static unsigned long g_points, g_linked, g_refuse_n[3];
static unsigned char g_refuse[3][2][64];   /* [variant][tear][k]: the folder refused the post-cut create */

static void check_after_cut(int fi, unsigned npre, unsigned long k, int tear, int variant) {
  Listing L; unsigned i; char p[32];
  fx_knobs_off(); fx_remount();
  list_dir(&L, npre);
  CHECK(L.foreign == 0, "%s var%d k=%lu tear=%d: %u phantom entries listed (stale bytes visible)", fx_name[fi], variant, k, tear, L.foreign);
  CHECK(L.dup == 0, "%s var%d k=%lu tear=%d: %u duplicate names listed", fx_name[fi], variant, k, tear, L.dup);
  for (i = 0; i < npre; i++) {
    body(i); fname(p, i);
    CHECK(fx_holds(p, s_buf, FSZ, s_rd), "%s var%d k=%lu tear=%d: %s lost or changed", fx_name[fi], variant, k, tear, p);
  }
  if (L.seen[npre]) g_linked++;
  deep_fill(fi, npre, k, tear, variant);
  /* still usable: a new file lands and lists exactly once */
  if (fx_wr("/d/post.dat", s_buf, FSZ)) {
    fx_remount(); list_dir(&L, npre);
    CHECK(L.seen[500] == 1 && L.foreign == 0 && L.dup == 0, "%s var%d k=%lu tear=%d: post-cut create lists %d times, foreign %u dup %u", fx_name[fi], variant, k, tear, L.seen[500], L.foreign, L.dup);
  } else {
    /* exFAT only: a cut that lands the first entries of the new 85/C0/C1 set in the old cluster's last sector but not
     * the rest in the new one leaves a torn set, and every later create returns FR_INT_ERR. That needs no stale
     * bytes (the zero-cluster control variant refuses the same cuts), so it is counted, not failed here; the
     * subset check in main() proves stale bytes add no refusal. FAT never refuses. */
    g_refuse[variant][tear ? 1 : 0][k < 64 ? k : 63] = 1; g_refuse_n[variant]++;
    CHECK(fi == 2, "%s var%d k=%lu tear=%d: folder refuses a new file after the cut", fx_name[fi], variant, k, tear);
  }
}

static void sweep(int fi, unsigned npre, int variant, unsigned ntear, int fail_mode) {
  static const int TEARS[2] = { 0, 256 };
  unsigned long w0, span, k; unsigned t; char p[32];
  CHECK(build(fi, npre), "%s: build", fx_name[fi]);
  stale_fill(variant);
  rd_snapshot();
  body(npre); fname(p, npre);
  w0 = rd_writes; (void)fx_wr(p, s_buf, FSZ); span = rd_writes - w0;
  CHECK(span >= 3, "%s var%d: the stretching create wrote only %lu sectors", fx_name[fi], variant, span);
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
  printf("  %s var%d: npre=%u csize=%u span=%lu sectors, %lu cut points so far\n", fx_name[fi], variant, npre, (unsigned)fx_fs.csize, span, g_points);
}

int main(void) {
  int fi, v, pass; unsigned nth;
  for (fi = 0; fi < FX_NFMT; fi++) {
    g_fi = fi;
    /* nth 1: the first stretch (contiguous on exFAT). nth 2: an already fragmented directory stretched again (stock
     * exFAT is RED here: its FAT chain is read, so a stale 0x85 in the linked cluster poisons load_xdir; and the
     * shorn 256-byte tear of the FAT sector is the B464 sweep: link landed, EOC not, next create cross-links). */
    for (nth = 1; nth <= 2; nth++) {
      unsigned npre = find_stretch(fi, nth);
      CHECK(npre >= 3, "%s stretch %u: no stretching create found (npre=%u)", fx_name[fi], nth, npre);
      if (npre < 3) continue;
      for (pass = 0; pass < 2; pass++) {   /* pass 0: power cuts (tear 0 and 256); pass 1: one transient write error */
        g_points = 0; g_linked = 0;
        memset(g_refuse, 0, sizeof g_refuse); memset(g_refuse_n, 0, sizeof g_refuse_n);
        for (v = 2; v >= 0; v--) sweep(fi, npre, v, pass ? 1u : 2u, pass);
        for (v = 0; v < 2; v++) {
          unsigned t, k;
          for (t = 0; t < 2; t++) for (k = 0; k < 64; k++)
            CHECK(!g_refuse[v][t][k] || g_refuse[2][t][k], "%s var%d k=%u tear=%u: refused, but the zero-cluster control did not (stale bytes caused it)", fx_name[fi], v, k, t ? 256 : 0);
        }
        if (g_refuse_n[2]) printf("  %s: %lu points leave a torn entry set the control also refuses (separate exFAT hazard, not stale bytes)\n", fx_name[fi], g_refuse_n[2]);
        printf("%s stretch %u %s: %lu points, %lu of them leave the new file listed\n", fx_name[fi], nth, pass ? "transient error" : "power cut", g_points, g_linked);
        CHECK(g_linked >= 1, "%s stretch %u pass %d: no point reached the after-state (sweep too short)", fx_name[fi], nth, pass);
      }
    }
  }
  rd_free();
  if (fails) { printf("host_ff_dirgrow_test: %d FAILED (FAT16 %d, FAT32 %d, exFAT %d)\n", fails, fails_fs[0], fails_fs[1], fails_fs[2]); return 1; }
  printf("host_ff_dirgrow_test: all passed\n");
  return 0;
}
