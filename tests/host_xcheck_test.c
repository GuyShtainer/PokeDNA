/* P8 lane A step 1: xcheck (tests/hostfat/xcheck.c) and `vsd_img xcheck` -- proven RED on a hand-made shared-cluster
 * image and on the docs/probes/p8probe.c scenario (ONE refused directory write inside sf_write_verified leaves
 * `P` and `P.tmp` on one chain), on FAT16, FAT32 (163,840 sectors) and exFAT (NoFatChain chains counted by size).
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -DVSD_IMG_NO_MAIN -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source -I tools \
 *      tests/host_xcheck_test.c tools/vsd_img.c tools/host_walk.c source/pdna_romver.c tests/hostfat/xcheck.c \
 *      source/savefile.c source/log.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hxcheck && /tmp/hxcheck
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ff.h"
#include "savefile.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "fatfix.h"
#include "vsd_img.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define N 4096u
static unsigned char s_a[N], s_b[N];
static void fill(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 7u + (i >> 9)); }

/* Dump the RAM disk to a raw image and run `vsd_img xcheck` on it (the CLI's own entry point). */
static int cli_xcheck(void) {
  char path[] = "/tmp/hxcheck_XXXXXX";
  int fd = mkstemp(path), rc;
  unsigned s, n = rd_sector_count();
  FILE* f;
  if (fd < 0) return -1;
  f = fdopen(fd, "wb");
  f_mount(0, "", 0);
  for (s = 0; s < n; s++) fwrite(rd_sector(s), 1, 512, f);
  fclose(f);
  { FILE* nul = fopen("/dev/null", "w"); rc = vsdimg_xcheck(path, nul); fclose(nul); }
  unlink(path);
  f_mount(&fx_fs, "", 1);
  return rc;
}

static void t_clean_and_handmade(int fi) {
  XcheckReport r;
  fx_knobs_off();
  CHECK(fx_fresh(fi), "%s: fresh volume", fx_name[fi]);
  fill(s_a, N, 1); fill(s_b, N, 2);
  CHECK(f_mkdir("/D") == FR_OK, "%s: mkdir", fx_name[fi]);
  CHECK(fx_wr("/D/AAA.TXT", s_a, N) && fx_wr("/D/BBB.TXT", s_b, N), "%s: write", fx_name[fi]);
  CHECK(fx_wr("/D/CCC.TXT", s_a, 100), "%s: write ccc", fx_name[fi]);
  r = fx_xcheck("clean");
  CHECK(r.errors == 0 && r.crosslinks == 0, "%s: a healthy volume must be clean (%s)", fx_name[fi], r.first);
  CHECK(r.files == 3 && r.owned >= 1, "%s: xcheck saw %ld files / %ld clusters", fx_name[fi], r.files, r.owned);
  CHECK(cli_xcheck() == 0, "%s: vsd_img xcheck must pass a healthy image", fx_name[fi]);

  /* hand-made shared cluster: BBB's directory entry now names AAA's start cluster */
  {
    DWORD a = fx_sclust("/D/AAA.TXT");
    CHECK(a >= 2, "%s: AAA start cluster", fx_name[fi]);
    CHECK(fx_poke_sclust(fi, "BBB     TXT", "BBB.TXT", a), "%s: poke", fx_name[fi]);
  }
  r = fx_xcheck("shared");
  CHECK(r.crosslinks >= 1, "%s: xcheck missed a hand-made shared cluster (errors=%ld)", fx_name[fi], r.errors);
  CHECK(r.lost >= 1, "%s: BBB's old chain should now be lost (lost=%ld)", fx_name[fi], r.lost);
  CHECK(cli_xcheck() == 1, "%s: vsd_img xcheck must fail a cross-linked image", fx_name[fi]);
}

/* A broken chain: truncate a FAT-chained file's FAT entry to FREE. (exFAT NoFatChain has no FAT chain; the
 * shared-cluster case above is its test.) */
static void t_broken_chain(int fi) {
  XcheckReport r;
  unsigned char* s;
  DWORD c;
  if (fx_fmt[fi] == FM_EXFAT) return;
  fx_knobs_off();
  CHECK(fx_fresh(fi), "%s: fresh", fx_name[fi]);
  fill(s_a, N, 3);
  CHECK(fx_wr("/AAA.TXT", s_a, N), "%s: write", fx_name[fi]);
  c = fx_sclust("/AAA.TXT");
  f_mount(0, "", 0);
  s = rd_sector((unsigned)fx_fs.fatbase + (fi == 0 ? (c * 2) / 512 : (c * 4) / 512));
  if (fi == 0) { s[(c * 2) % 512] = 0; s[(c * 2) % 512 + 1] = 0; }
  else { memset(s + (c * 4) % 512, 0, 4); }
  r = fx_xcheck("freed");
  CHECK(r.errors >= 1 && r.crosslinks == 0, "%s: a chain running into a free cluster must be an error (errors=%ld)", fx_name[fi], r.errors);
}

/* The p8probe scenario: sf_write_verified(box07) over 16 LFN siblings with ONE refused write at k. */
#define P "/d/box07.box.dat"
static void probe_setup(int fi) {
  int i;
  fx_knobs_off();
  fx_fresh(fi);
  f_mkdir("/d");
  fill(s_a, N, 1);
  for (i = 0; i < 16; i++) { char p[64]; snprintf(p, sizeof p, "/d/box%02d.box.dat", i); fx_wr(p, s_a, N); }
  fx_remount();
}
static void t_probe_scenario(int fi) {
  unsigned long w0, span, k;
  int aliased = 0, cut = 0, wip_twin = 0;   /* the review's pinned write index (13/15/13) is not a property: B464's extra EOC flush shifts it (FAT16 14, FAT32 18) */
  fill(s_b, N, 2);
  probe_setup(fi);
  rd_snapshot();
  w0 = rd_writes;
  sf_write_verified(P, s_b, N);
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    rd_restore();
    fx_knobs_off();
    fx_remount();
    rd_fail_at = (long)k;
    /* as the app does: a refused swap is followed by the where-are-my-bytes reads (they retry the dirty window) */
    if (sf_write_verified(P, s_b, N) == SF_ERR_RENAME) (void)sf_where_are_the_bytes(P, s_b, N);
    r = fx_xcheck("probe");
    /* B233: a refused sync of the .wip -> .tmp rename (exFAT) leaves the benign twin {wip,tmp}; the old {tmp,path} swap
     * alias is what B475 E4 forbids. (SF_ERR_WRITE there, so no where-are-my-bytes reads flush the window.) */
    if (r.crosslinks) {
      if (fx_sclust(P ".wip") != 0 && fx_sclust(P ".wip") == fx_sclust(P ".tmp")) { wip_twin++; printf("    wip/tmp twin at one-shot k=%lu\n", k); }
      else { aliased++; printf("    alias at one-shot k=%lu\n", k); }
    }
  }
  { for (k = 0; k <= span + 1; k++) { XcheckReport r; rd_restore(); fx_knobs_off(); fx_remount(); rd_cut_sectors = (long)k;
      (void)sf_write_verified(P, s_b, N); fx_knobs_off(); fx_remount(); r = fx_xcheck("cut"); if (r.crosslinks) cut++; }
    printf("  %s: power-cut aliases at %d points\n", fx_name[fi], cut); }
  printf("  %s: span=%lu writes, one-shot refusal aliases at %d points\n", fx_name[fi], span, aliased);
  CHECK(aliased + cut + wip_twin >= 1, "%s: the p8probe scenario produced no cross-link (one refused write or power cut) -- xcheck cannot be shown RED", fx_name[fi]);
  CHECK(fx_fmt[fi] != FM_EXFAT || aliased == 0, "%s: exFAT one refused write aliased (B475 E4)", fx_name[fi]);
}

int main(void) {
  int fi;
  for (fi = 0; fi < FX_NFMT; fi++) {
    t_clean_and_handmade(fi);
    t_broken_chain(fi);
    t_probe_scenario(fi);
  }
  printf(fails ? "host_xcheck_test: %d FAILED\n" : "host_xcheck_test: all passed\n", fails);
  return fails ? 1 : 0;
}
