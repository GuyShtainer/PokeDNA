/* B233 (P470-cardfix part 2): unverified scratch is `<x>.wip`, a `.tmp` is only ever a verified copy, the rest point
 * sweeps `.wip`. Real source/savefile.c (+ fuse_write.c for S7) over the real lib/fatfs on a RAM disk, FAT16 / FAT32 /
 * exFAT. 4 KiB writes, a fault at EVERY sector write (stride 1; no stride was needed).
 *   S1 normal (path=A, write B)   S2 TMP_ONLY start (path absent, .tmp=A, write B)   S3 TMP_AND_OLD (path=A, .tmp=B, write C)
 *   S4 new file                   S5 decoys (empty e.tmp goes)  S6 a .wip on a verified .tmp's chain       S7 the fuse writer is unchanged
 *   S8 the empty-`.tmp` sweep rule (F2)
 *   S1-S4 also through sf_write_verified_stream on FAT16. Faults per sector: power cut, one refused write, lie-after-k.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_wip_test.c source/fuse_write.c source/fuse_core.c source/savefile.c source/rom_map.c source/pdna_romver.c \
 *      source/icon_store.c source/rom_fil_read.c source/art_icons_cache.c source/fastseek.c source/rom_mon.c source/log.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hwip && /tmp/hwip
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "fuse_write.h"
#include "log.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "fatfix.h"
#include "perf.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

bool fused_rom_present(uint32_t* size) { (void)size; return false; }
#if PDNA_PERF
PerfSd perf_sd;
PerfIcons perf_icons;
#endif
void rumble_io_suspend(void) {}
void rumble_io_resume(void) {}
/* icon_store.c (linked for fuse_write.c) wants the app arena; this test never borrows it */
uint8_t* app_arena_acquire(uint32_t need) { (void)need; return NULL; }
void app_arena_release(void) {}
bool app_arena_held(void) { return true; }

#define N 4096u
#define SF_HEAL_MAX_TEST 8u   /* savefile.c's SF_HEAL_MAX */
#define P "/d/x.sav"
#define T P ".tmp"
#define W P ".wip"
static unsigned char s_a[N], s_b[N], s_c[N], s_t[N + 8];
static const char* const k_dirs[] = { "/d" };
static void fill(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 7u + (i >> 9)); }

static bool stream_src(void* ctx, uint32_t off, uint8_t* dst, uint32_t want) { memcpy(dst, (const unsigned char*)ctx + off, want); return true; }
static int g_stream;
static const unsigned char* g_new;
static SfStatus g_st;                         /* what the last do_write returned */
static unsigned long g_where_pts;             /* F1: fault points where a refused promote left the newest bytes in .wip */
static void do_write(void) {
  uint8_t scratch[512];
  if (g_stream) g_st = sf_write_verified_stream(P, stream_src, (void*)g_new, N, scratch, sizeof scratch);
  else g_st = sf_write_verified(P, g_new, N);
}

/* what is under `p`: 0 absent, 1 A, 2 B, 3 C, 9 something else (0 bytes, torn) */
static int what(const char* p) {
  if (!fx_exists(p)) return 0;
  if (fx_holds(p, s_a, N, s_t)) return 1;
  if (fx_holds(p, s_b, N, s_t)) return 2;
  if (fx_holds(p, s_c, N, s_t)) return 3;
  return 9;
}

typedef enum { S1, S2, S3, S4 } Scn;
static const char* const scn_name[] = { "S1", "S2", "S3", "S4" };

static void scn_setup(int fi, Scn s) {
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  if (s == S1 || s == S3) fx_wr(P, s_a, N);
  if (s == S2) fx_wr(T, s_a, N);
  if (s == S3) fx_wr(T, s_b, N);
  fx_remount();
  g_new = (s == S3) ? s_c : s_b;
}

static int g_prepa, g_pret, g_prew;           /* what the card held just BEFORE the sweep */
static unsigned long g_unrem, g_benign_x;     /* .wip files the CARD refuses to unlink (exFAT torn entry set); benign twin cross-links */

/* Judge the card after the sweep. Returns NULL when fine, else a reason. A `.wip` may remain only where the keep rule
 * says so (path absent, `.tmp` present: the sweep cannot tell a verified `.wip` from a partial one) or where the card
 * itself refuses the unlink (the same refusal the writer's own cleanup meets). */
static const char* judge(Scn s) {
  int pa = what(P), t = what(T), w = what(W), nw = (s == S3) ? 3 : 2;
  if (pa == 9 || t == 9) return "path or .tmp holds something that is neither A, B nor C (0 bytes or torn)";
  if (w && !(pa == 0 && t)) {
    if (f_unlink(W) == FR_OK) return ".wip left behind by the sweep";
    g_unrem++;
    w = 0;
  }
  switch (s) {
    case S1: case S3:
      if (pa == 0 && t != nw) return "path gone and .tmp is not the new bytes";
      if (pa && pa != 1 && pa != nw) return "path is neither old nor new";
      if (t && t != (s == S1 ? 1 : 2) && t != nw) return ".tmp is neither the old copy nor the new bytes";
      return NULL;
    case S2:
      if (g_prepa == 0 && g_pret == 1 && g_prew == nw && pa != nw && w != nw && what(W) != nw)
        return "the sweep deleted a complete .wip while path was gone: the newest edit is lost";
      if (pa == nw) return (t == 0 || t == 1 || t == nw) ? NULL : ".tmp not A/B";
      if (pa == 0 && t == 1) return NULL;                         /* A under .tmp; B kept under .wip, or never verified */
      return "S2 end state";
    default:
      if (pa && pa != nw) return "path is not B";
      if (t && t != nw) return ".tmp is not B (0 bytes?)";
      return NULL;
  }
}

static void do_write_c(uint8_t* scratch) {
  if (g_stream) (void)sf_write_verified_stream(P, stream_src, s_c, N, scratch, 512);
  else (void)sf_write_verified(P, s_c, N);
}

static void t_sweep(int fi, Scn s, int stream) {
  unsigned long w0, span, k, bad = 0, runs = 0;
  int kind;
  static const char* const kn[] = { "cut", "refuse", "lie" };
  g_stream = stream;
  scn_setup(fi, s);
  rd_snapshot();
  fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
  w0 = rd_writes; do_write(); span = rd_writes - w0;
  CHECK(span > 4, "%s %s: clean run wrote only %lu sectors", fx_name[fi], scn_name[s], span);
  for (kind = 0; kind < 3; kind++) {
    for (k = 0; k <= span + 1; k++) {
      const char* why;
      XcheckReport r;
      rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      g_new = (s == S3) ? s_c : s_b;
      if (kind == 0) { rd_cut_sectors = (long)k; rd_cut_torn = 0; } else if (kind == 1) rd_fail_at = (long)k; else rd_lie_after = (long)k;
      do_write();
      fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      g_prepa = what(P); g_pret = what(T); g_prew = what(W);
      if (s == S2 && g_st == SF_ERR_RENAME && g_prew == 2) {       /* F1: the bytes ARE on the card: never "neither copy" */
        g_where_pts++;
        if (sf_where_are_the_bytes(P, g_new, N) == SF_WHERE_NEITHER) { if (bad < 6) printf("    %s S2 kind %d k=%lu: where=NEITHER but .wip holds the new bytes\n", fx_name[fi], kind, k); bad++; }
        fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      }
      (void)sf_scratch_sweep(k_dirs, 1);
      fx_remount();
      runs++;
      why = judge(s);
      r = fx_xcheck("wip");
      if (!why && r.errors && r.errors == r.crosslinks) {      /* a torn rename left two names on one chain: same bytes, healed by the next write */
        int pa = what(P), t = what(T), w = what(W);
        if ((pa && pa == t) || (t && t == w)) { g_benign_x++; r.errors = 0; }
      }
      if (why || r.errors) {
        if (bad < 6) printf("    %s %s%s %s k=%lu: %s (P=%d T=%d W=%d errors=%ld %s)\n", fx_name[fi], scn_name[s], stream ? "s" : "", kn[kind], k,
                            why ? why : "xcheck", what(P), what(T), what(W), r.errors, r.errors ? r.first : "");
        bad++;
      }
    }
  }
  if (s == S2 && !stream) CHECK(g_where_pts > 0, "%s S2: F1 pin never reached a refused promote", fx_name[fi]);
  printf("  %s %s%s: span=%lu runs=%lu bad=%lu (card-unremovable .wip so far %lu, benign twin cross-links %lu)\n", fx_name[fi], scn_name[s], stream ? " (stream)" : "", span, runs, bad, g_unrem, g_benign_x);
  CHECK(bad == 0, "%s %s%s: %lu of %lu fault points broke an oracle", fx_name[fi], scn_name[s], stream ? " stream" : "", bad, runs);
}

static void t_decoys(int fi) {
  XcheckReport r;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr("/d/notes.tmp", s_a, N); fx_wr(P ".tmp", s_a, N); fx_wr("/d/a.wipe", s_a, N); fx_wr("/d/e.tmp", s_a, 0);
  f_mkdir("/d/wip"); f_mkdir("/d/x.wip");
  fx_wr("/d/b.wip", s_b, N); fx_wr("/d/A.WIP", s_b, N);
  fx_remount();
  (void)sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  CHECK(fx_exists("/d/notes.tmp") && fx_exists(P ".tmp") && fx_exists("/d/a.wipe"), "%s S5: a decoy file went", fx_name[fi]);
  CHECK(!fx_exists("/d/e.tmp"), "%s S5: the empty e.tmp (no base, no .wip) survived the sweep", fx_name[fi]);
  CHECK(fx_exists("/d/wip") && fx_exists("/d/x.wip"), "%s S5: a folder went", fx_name[fi]);
  CHECK(!fx_exists("/d/b.wip"), "%s S5: b.wip survived", fx_name[fi]);
  CHECK(!fx_exists("/d/A.WIP"), "%s S5: A.WIP (upper case) survived", fx_name[fi]);
  r = fx_xcheck("decoys");
  CHECK(r.errors == 0, "%s S5: volume bad (%s)", fx_name[fi], r.first);
  printf("  %s S5 decoys: done\n", fx_name[fi]);
}

static int poke_name(int fi, const char* dir, const char* name, DWORD to);
/* S8 (F2): the sweep also removes an old EMPTY `.tmp` (size 0 and start cluster 0), under the base-or-no-.wip rule. */
static void t_empty_tmp(int fi) {
  XcheckReport r;
  int pass;
  static const char fz[] = "/PokeDNA/fused/fusing.tmp";
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d"); f_mkdir("/PokeDNA"); f_mkdir("/PokeDNA/fused");
  fx_wr("/d/e.sav", s_a, N); fx_wr("/d/e.sav.tmp", s_a, 0);              /* base present: gone */
  fx_wr("/d/E2", s_a, N); fx_wr("/d/E2.TMP", s_a, 0);                    /* base present, upper case: gone */
  fx_wr("/d/n.tmp", s_a, 0);                                             /* no base, no .wip: gone */
  fx_wr("/d/k.tmp", s_a, 0); fx_wr("/d/k.wip", s_b, N);                  /* no base, a .wip waits: both stay */
  fx_wr("/d/notes.tmp", s_a, N);                                         /* non-empty: untouched */
  fx_wr("/d/x.sav.tmp", s_a, N);                                         /* TMP_ONLY: untouched */
  f_mkdir("/d/d.tmp");                                                   /* a folder */
  fx_wr("/d/a.baktmp", s_a, 0);                                          /* not ".tmp" */
  fx_wr(fz, s_a, 0);                                                     /* outside the swept folders */
  fx_remount();
  for (pass = 0; pass < 2; pass++) {
    (void)sf_scratch_sweep(k_dirs, 1);
    fx_remount();
    if (pass == 0) {
      CHECK(!fx_exists("/d/e.sav.tmp") && fx_exists("/d/e.sav"), "%s S8: empty e.sav.tmp (base present) not removed", fx_name[fi]);
      CHECK(!fx_exists("/d/E2.TMP") && fx_exists("/d/E2"), "%s S8: empty E2.TMP (upper case) not removed", fx_name[fi]);
      CHECK(!fx_exists("/d/n.tmp"), "%s S8: empty n.tmp (no base, no .wip) not removed", fx_name[fi]);
    }
    CHECK(fx_exists("/d/k.tmp") && fx_holds("/d/k.wip", s_b, N, s_t), "%s S8 sweep %d: k.tmp/k.wip pair lost", fx_name[fi], pass + 1);
    CHECK(fx_holds("/d/notes.tmp", s_a, N, s_t), "%s S8 sweep %d: non-empty notes.tmp changed", fx_name[fi], pass + 1);
    CHECK(fx_holds("/d/x.sav.tmp", s_a, N, s_t), "%s S8 sweep %d: TMP_ONLY x.sav.tmp changed", fx_name[fi], pass + 1);
    CHECK(fx_exists("/d/d.tmp"), "%s S8 sweep %d: folder d.tmp went", fx_name[fi], pass + 1);
    CHECK(fx_exists("/d/a.baktmp"), "%s S8 sweep %d: empty a.baktmp went", fx_name[fi], pass + 1);
    CHECK(fx_exists(fz), "%s S8 sweep %d: /PokeDNA/fused/fusing.tmp went", fx_name[fi], pass + 1);
  }
  r = fx_xcheck("emptytmp");
  CHECK(r.errors == 0, "%s S8: volume bad (%s)", fx_name[fi], r.first);
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");                            /* size 0 but a start cluster: owns a chain, kept */
  fx_wr("/d/c.dat", s_a, N); fx_wr("/d/e.sav", s_a, N); fx_wr("/d/z.sav.tmp", s_a, 0); fx_wr("/d/y.sav.tmp", s_b, N);
  CHECK(poke_name(fi, "/d", "z.sav.tmp", fx_sclust("/d/c.dat")) != 0, "%s S8: could not poke z.sav.tmp", fx_name[fi]);
  CHECK(poke_name(fi, "/d", "y.sav.tmp", 0) != 0, "%s S8: could not poke y.sav.tmp", fx_name[fi]);   /* size N, start cluster 0: size alone keeps it */
  fx_remount();
  (void)sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  CHECK(fx_exists("/d/y.sav.tmp"), "%s S8: a .tmp with size > 0 (start cluster 0) was removed", fx_name[fi]);
  CHECK(fx_exists("/d/z.sav.tmp") && fx_holds("/d/c.dat", s_a, N, s_t), "%s S8: a 0-byte .tmp that owns a chain was removed", fx_name[fi]);
  printf("  %s S8 empty .tmp: done\n", fx_name[fi]);
}

/* S8b: a cut or refusal at every sector over the sweep: no non-empty file may change. */
static void t_empty_tmp_fault(int fi) {
  unsigned long w0, span, k, bad = 0, runs = 0;
  int kind;
  XcheckReport r;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr("/d/e.sav", s_a, N); fx_wr("/d/e.sav.tmp", s_a, 0); fx_wr("/d/n.tmp", s_a, 0);
  fx_wr("/d/notes.tmp", s_b, N); fx_wr("/d/x.sav.tmp", s_c, N); fx_wr("/d/k.tmp", s_a, 0); fx_wr("/d/k.wip", s_b, N);
  fx_remount();
  rd_snapshot();
  w0 = rd_writes; (void)sf_scratch_sweep(k_dirs, 1); span = rd_writes - w0;
  for (kind = 0; kind < 3; kind++) {
    for (k = 0; k <= span + 1; k++) {
      rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      if (kind == 0) { rd_cut_sectors = (long)k; rd_cut_torn = 0; } else if (kind == 1) rd_fail_at = (long)k; else rd_lie_after = (long)k;
      (void)sf_scratch_sweep(k_dirs, 1);
      fx_knobs_off(); fx_remount();
      r = fx_xcheck("emptytmpf");
      runs++;
      if (!fx_holds("/d/e.sav", s_a, N, s_t) || !fx_holds("/d/notes.tmp", s_b, N, s_t) || !fx_holds("/d/x.sav.tmp", s_c, N, s_t) ||
          !fx_holds("/d/k.wip", s_b, N, s_t) || !fx_exists("/d/k.tmp") || r.errors) {
        if (bad < 4) printf("    %s S8b kind %d k=%lu: a non-empty file changed (errors=%ld)\n", fx_name[fi], kind, k, r.errors);
        bad++;
      }
    }
  }
  CHECK(span > 0, "%s S8b: the sweep wrote nothing", fx_name[fi]);
  CHECK(bad == 0, "%s S8b: %lu of %lu fault points changed a non-empty file", fx_name[fi], bad, runs);
  printf("  %s S8b: span=%lu runs=%lu bad=%lu\n", fx_name[fi], span, runs, bad);
}

static int poke_name(int fi, const char* dir, const char* name, DWORD to) {
  char n11[12];
  DIR d; FILINFO f;
  if (fx_fmt[fi] == FM_EXFAT) return fx_poke_sclust(fi, "", name, to);
  memset(n11, ' ', 11); n11[11] = 0;
  if (f_opendir(&d, dir) != FR_OK) return 0;
  while (f_readdir(&d, &f) == FR_OK && f.fname[0]) {
    if (strcmp(f.fname, name) == 0) {
      const char* an = f.altname[0] ? f.altname : f.fname;
      const char* dot = strchr(an, '.');
      size_t j, e;
      for (j = 0; j < 8 && an[j] && an[j] != '.'; j++) n11[j] = (char)((an[j] >= 'a' && an[j] <= 'z') ? an[j] - 32 : an[j]);
      if (dot) for (e = 0; e < 3 && dot[1 + e]; e++) n11[8 + e] = (char)((dot[1 + e] >= 'a' && dot[1 + e] <= 'z') ? dot[1 + e] - 32 : dot[1 + e]);
      break;
    }
  }
  f_closedir(&d);
  return fx_poke_sclust(fi, n11, "", to);
}

static void t_alias(int fi) {
  XcheckReport pre, r;
  SfStatus st;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(P, s_a, N); fx_wr(T, s_b, N); fx_wr(W, s_a, N);
  poke_name(fi, "/d", "x.sav.wip", fx_sclust(T));                 /* the torn .wip -> .tmp rename: two names, one chain */
  fx_remount(); sf_alias_heal_session_reset();
  xcheck_fs(&fx_fs, &pre, NULL);
  CHECK(pre.crosslinks >= 1, "%s S6: the fixture must be cross-linked", fx_name[fi]);
  (void)sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  CHECK(!fx_exists(W), "%s S6: the .wip name must go", fx_name[fi]);
  CHECK(fx_holds(T, s_b, N, s_t), "%s S6: the verified .tmp must stay intact", fx_name[fi]);
  r = fx_xcheck("alias");
  CHECK(r.errors == 0, "%s S6: volume bad after the sweep (%s)", fx_name[fi], r.first);
  st = sf_write_verified("/d/other.sav", s_c, N);
  CHECK(st == SF_OK, "%s S6: an unrelated write after the sweep heal returned %d", fx_name[fi], (int)st);
  st = sf_write_verified(P, s_c, N);
  CHECK(st == SF_OK && fx_holds(P, s_c, N, s_t), "%s S6: the save write after the sweep heal returned %d", fx_name[fi], (int)st);
  r = fx_xcheck("alias after write");
  CHECK(r.errors == 0, "%s S6: volume bad after the writes (%s)", fx_name[fi], r.first);
  printf("  %s S6 alias: done\n", fx_name[fi]);
}

/* S6b: the WRITER's own step-2 heal. A torn `.wip -> path` rename (route (b)) leaves `.wip` on the save's own chain; the next
 * write (no sweep has run) creates `.wip` with CREATE_ALWAYS, which frees the save's chain: it must heal the name first.
 * Visible only when the write FAILS part way, so a fault at every sector: path=B, .tmp=A, .wip aliased on path; write C. */
static void t_alias_write(int fi, int stream) {
  unsigned long w0, span, k, bad = 0, runs = 0;
  int kind;
  uint8_t scratch[512];
  g_stream = stream;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(P, s_b, N); fx_wr(T, s_a, N); fx_wr(W, s_a, N);
  poke_name(fi, "/d", "x.sav.wip", fx_sclust(P));
  fx_remount(); sf_alias_heal_session_reset();
  rd_snapshot();
  w0 = rd_writes; do_write_c(scratch); span = rd_writes - w0;
  for (kind = 0; kind < 2; kind++) {
    for (k = 0; k <= span + 1; k++) {
      XcheckReport r;
      int pa, t;
      rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      if (kind == 0) { rd_cut_sectors = (long)k; rd_cut_torn = 0; } else rd_fail_at = (long)k;
      do_write_c(scratch);
      fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      (void)sf_scratch_sweep(k_dirs, 1);
      fx_remount();
      pa = what(P); t = what(T);
      r = fx_xcheck("alias write");
      runs++;
      if (!(pa == 2 || pa == 3 || (pa == 0 && t == 3)) || (r.errors && r.errors != r.crosslinks)) {
        if (bad < 4) printf("    %s S6b%s kind %d k=%lu: P=%d T=%d errors=%ld %s\n", fx_name[fi], stream ? "s" : "", kind, k, pa, t, r.errors, r.first);
        bad++;
      }
    }
  }
  printf("  %s S6b alias write%s: span=%lu runs=%lu bad=%lu\n", fx_name[fi], stream ? " (stream)" : "", span, runs, bad);
  CHECK(bad == 0, "%s S6b: %lu of %lu fault points lost the save over a .wip on its chain", fx_name[fi], bad, runs);
}

/* S7: the fuse writer keeps its fixed FW_TMP and fw_cleanup still sweeps it; no .wip appears */
static unsigned char s_arena[40000] __attribute__((aligned(4)));
static unsigned char s_cmp7[512] __attribute__((aligned(4)));
static void t_fuse(void) {
  unsigned long w0, span, k, bad = 0;
  uint8_t scratch[512];
  SfStreamEx ex;
  FuseJob* j;
  fx_knobs_off(); fx_fresh(0); f_mkdir("/PokeDNA"); f_mkdir(FW_DIR);
  rd_snapshot(); fx_remount();
  memset(&ex, 0, sizeof ex); ex.tmp = FW_TMP; ex.cmp = s_cmp7;
  w0 = rd_writes; (void)sf_write_verified_stream_ex(FW_DIR "/f.gba", stream_src, s_b, N, scratch, 512, &ex); span = rd_writes - w0;
  CHECK(span > 4, "S7: clean run wrote %lu sectors", span);
  for (k = 0; k <= span + 1; k++) {
    rd_restore(); fx_knobs_off(); fx_remount();
    memset(&ex, 0, sizeof ex); ex.tmp = FW_TMP; ex.cmp = s_cmp7;
    rd_lie_after = (long)k;
    (void)sf_write_verified_stream_ex(FW_DIR "/f.gba", stream_src, s_b, N, scratch, 512, &ex);
    fx_knobs_off(); fx_remount();
    j = fw_job_init(s_arena, sizeof s_arena, 0x1000u, NULL);
    if (!j || fw_cleanup(j) != FW_OK || fx_exists(FW_TMP) || fx_exists(FW_DIR "/fusing.wip")) {
      if (bad < 4) printf("    S7 k=%lu: cleanup left tmp=%d wip=%d\n", k, fx_exists(FW_TMP), fx_exists(FW_DIR "/fusing.wip"));
      bad++;
    }
  }
  printf("  S7 fuse: span=%lu bad=%lu\n", span, bad);
  CHECK(bad == 0, "S7: %lu fuse points left fusing.tmp/.wip or a cleanup refusal", bad);
}

/* F1b: the FIRST where pass cannot decide (one refused read -> UNKNOWN), the re-mount pass then reads a healthy card and
 * finds neither name while <x>.wip holds the new bytes: the final answer must be UNKNOWN, never NEITHER. */
static void t_where_remount(int fi) {
  long k;
  unsigned long reached = 0, wipio = 0;
  for (k = 0; k < 12; k++) {
    SfWhere w;
    unsigned long rf0;
    fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
    fx_wr(W, s_b, N);
    fx_remount(); sf_alias_heal_session_reset();
    sf_set_volume(&fx_fs); sf_remount_session_reset();
    rd_fail_read_at = k; rf0 = rd_read_fails;
    w = sf_where_are_the_bytes(P, s_b, N);
    fx_knobs_off();
    if (sf_remount_count() == 0) {                   /* no re-mount: either the fault missed everything, or it hit the .wip open/read itself */
      if (rd_read_fails > rf0) { wipio++; CHECK(w == SF_WHERE_UNKNOWN, "%s F1c k=%ld: an unreadable .wip gave where=%d, want UNKNOWN", fx_name[fi], k, (int)w); }
      continue;
    }
    reached++;
    CHECK(w != SF_WHERE_NEITHER, "%s F1b k=%ld: where=NEITHER (remounts=%u) but .wip holds the new bytes", fx_name[fi], k, sf_remount_count());
  }
  CHECK(reached > 0, "%s F1b: no refused read ever drove the re-mount pass", fx_name[fi]);
  CHECK(wipio > 0, "%s F1c: no refused read ever hit the .wip open/read", fx_name[fi]);
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d"); fx_remount(); sf_set_volume(&fx_fs); sf_remount_session_reset();
  CHECK(sf_where_are_the_bytes(P, s_b, N) == SF_WHERE_NEITHER, "%s F1c control: no .wip, no fault must stay NEITHER", fx_name[fi]);
  fx_wr(W, s_a, N); fx_remount();
  CHECK(sf_where_are_the_bytes(P, s_b, N) == SF_WHERE_NEITHER, "%s F1c control: a .wip of other bytes must stay NEITHER", fx_name[fi]);
  printf("  %s F1b where-after-remount: re-mount reached at %lu, .wip-read fault at %lu of 12 read-fault points\n", fx_name[fi], reached, wipio);
}

/* B496: the three folders added to the boot sweep (battles, art, sidecar), each over the real SF_SCRATCH_DIRS list: a cut
 * `.wip` is dropped when its target verifies, and kept when it is the only copy (base absent, base.tmp present). */
static void t_newdirs(int fi) {
  static const char* const nd[] = { "/PokeDNA/battles", "/PokeDNA/art", "/PokeDNA/sidecar" };
  char a[64], b[64], c[64], d[64];
  unsigned i;
  XcheckReport r;
  CHECK(SF_SCRATCH_NDIRS == 8u, "%s B496: SF_SCRATCH_NDIRS is %u", fx_name[fi], (unsigned)SF_SCRATCH_NDIRS);
  CHECK(strcmp(SF_SCRATCH_DIRS[7], "/PokeDNA/xfer/more") == 0, "%s B547: xfer/more is swept", fx_name[fi]);
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/PokeDNA");
  for (i = 0; i < 3; i++) {
    f_mkdir(nd[i]);
    snprintf(a, sizeof a, "%s/v.sav", nd[i]); snprintf(b, sizeof b, "%s/v.sav.wip", nd[i]);
    snprintf(c, sizeof c, "%s/o.sav.tmp", nd[i]); snprintf(d, sizeof d, "%s/o.sav.wip", nd[i]);
    fx_wr(a, s_a, N); fx_wr(b, s_b, N);                       /* target verifies: the .wip goes */
    fx_wr(c, s_a, N); fx_wr(d, s_b, N);                       /* base absent, .tmp present: the only copy, kept */
  }
  fx_remount(); sf_alias_heal_session_reset();
  (void)sf_scratch_sweep(SF_SCRATCH_DIRS, SF_SCRATCH_NDIRS);
  fx_remount();
  for (i = 0; i < 3; i++) {
    snprintf(a, sizeof a, "%s/v.sav", nd[i]); snprintf(b, sizeof b, "%s/v.sav.wip", nd[i]);
    snprintf(c, sizeof c, "%s/o.sav.tmp", nd[i]); snprintf(d, sizeof d, "%s/o.sav.wip", nd[i]);
    CHECK(fx_holds(a, s_a, N, s_t) && !fx_exists(b), "%s B496 %s: the .wip of a verified target survived (or the target changed)", fx_name[fi], nd[i]);
    CHECK(fx_holds(c, s_a, N, s_t) && fx_holds(d, s_b, N, s_t), "%s B496 %s: the only-copy .wip/.tmp pair was touched", fx_name[fi], nd[i]);
  }
  r = fx_xcheck("newdirs");
  CHECK(r.errors == 0, "%s B496: volume bad (%s)", fx_name[fi], r.first);
  printf("  %s B496 new sweep folders: done\n", fx_name[fi]);
}

/* B495: backup scratch judged by BYTE EQUALITY, for both suffixes. Per-open (sf_scratch_bakdrop) and the boot sweep over
 * /PokeDNA/bank. (a) equal: removed, x identical  (b) differs: kept  (c) x absent: kept  (d) a read refused at every sector
 * inside the judge: a differing scratch is always kept  (e) a 0-byte .bak plus a differing scratch: kept  (f) the Bank sweep
 * (g) a scratch cross-linked onto x's chain: the heal drops that second name (plan said "kept"; the heal removes it, x
 * keeps the chain), x intact and the volume clean. */
static void t_bak(int fi, const char* sfx) {
  char sc[64], bx[64], bk[64];
  static const char* const bn = "/PokeDNA/bank/box03.dat";
  unsigned long span, k, bad = 0;
  XcheckReport r;
  snprintf(sc, sizeof sc, "%s%s", P, sfx);
  snprintf(bx, sizeof bx, "%s%s", bn, sfx);
  snprintf(bk, sizeof bk, "%s.bak", P);
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d"); f_mkdir("/PokeDNA"); f_mkdir("/PokeDNA/bank");
  fx_wr(P, s_a, N); fx_wr(sc, s_a, N);                                       /* (a) */
  fx_remount(); sf_alias_heal_session_reset();
  sf_scratch_bakdrop(P); fx_remount();
  CHECK(!fx_exists(sc) && fx_holds(P, s_a, N, s_t), "%s B495 (a) %s: equal scratch not removed / x changed", fx_name[fi], sfx);
  fx_wr(P, s_a, N); fx_wr(bk, s_a, N); fx_wr(sc, s_b, N);                    /* (b) a .bak is present, the scratch differs */
  fx_remount(); sf_alias_heal_session_reset();
  sf_scratch_bakdrop(P); fx_remount();
  f_unlink(bk);
  CHECK(fx_holds(sc, s_b, N, s_t) && fx_holds(P, s_a, N, s_t), "%s B495 (b) %s: a differing scratch went / x changed", fx_name[fi], sfx);
  f_unlink(P); fx_wr(sc, s_a, N);                                            /* (c) */
  fx_remount(); sf_alias_heal_session_reset();
  sf_scratch_bakdrop(P); fx_remount();
  CHECK(fx_holds(sc, s_a, N, s_t) && !fx_exists(P), "%s B495 (c) %s: the only copy (x absent) was touched", fx_name[fi], sfx);
  fx_wr(P, s_a, N); fx_wr(sc, s_b, N);                                       /* (d) */
  fx_remount(); sf_alias_heal_session_reset(); rd_snapshot();
  k = rd_reads; sf_scratch_bakdrop(P); span = rd_reads - k;
  CHECK(span > 0, "%s B495 (d) %s: the judge read nothing", fx_name[fi], sfx);
  for (k = 0; k <= span + 1; k++) {
    rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
    rd_fail_read_at = (long)k;
    sf_scratch_bakdrop(P);
    fx_knobs_off(); fx_remount();
    if (!fx_holds(sc, s_b, N, s_t) || !fx_holds(P, s_a, N, s_t)) bad++;
  }
  CHECK(bad == 0, "%s B495 (d) %s: %lu of %lu read-fault points lost a differing scratch or changed x", fx_name[fi], sfx, bad, span + 2);
  fx_wr(P, s_a, N); fx_wr(bk, s_a, 0); fx_wr(sc, s_b, N);                    /* (e) */
  fx_remount(); sf_alias_heal_session_reset();
  sf_scratch_bakdrop(P); fx_remount();
  CHECK(fx_holds(sc, s_b, N, s_t) && fx_holds(P, s_a, N, s_t), "%s B495 (e) %s: 0-byte .bak + differing scratch: scratch went", fx_name[fi], sfx);
  f_unlink(bk); f_unlink(sc);
  fx_wr(P, s_a, N); fx_wr(sc, s_a, N);                                       /* the bak sweep leaves the other names alone */
  fx_wr(bn, s_a, N); fx_wr(bx, s_a, N);                                      /* (f) equal box scratch */
  fx_wr("/PokeDNA/bank/box04.dat", s_b, N);
  snprintf(bk, sizeof bk, "/PokeDNA/bank/box04.dat%s", sfx); fx_wr(bk, s_c, N);   /* differing */
  fx_remount(); sf_alias_heal_session_reset();
  (void)sf_scratch_sweep(SF_SCRATCH_DIRS, SF_SCRATCH_NDIRS); fx_remount();
  CHECK(!fx_exists(bx) && fx_holds(bn, s_a, N, s_t), "%s B495 (f) %s: equal Bank scratch not removed", fx_name[fi], sfx);
  CHECK(fx_holds(bk, s_c, N, s_t) && fx_holds("/PokeDNA/bank/box04.dat", s_b, N, s_t), "%s B495 (f) %s: differing Bank scratch went", fx_name[fi], sfx);
  CHECK(fx_exists(sc), "%s B495 (f) %s: /d is not a swept folder, its scratch must stay", fx_name[fi], sfx);
  f_unlink(sc);
  fx_wr(P, s_a, N); fx_wr(sc, s_b, N);                                       /* (g) cross-linked */
  CHECK(poke_name(fi, "/d", strrchr(sc, '/') + 1, fx_sclust(P)) != 0, "%s B495 (g) %s: could not poke", fx_name[fi], sfx);
  fx_remount(); sf_alias_heal_session_reset();
  sf_scratch_bakdrop(P); fx_remount();
  CHECK(fx_holds(P, s_a, N, s_t), "%s B495 (g) %s: x changed under a cross-linked scratch", fx_name[fi], sfx);
  CHECK(!fx_exists(sc), "%s B495 (g) %s: a cross-linked scratch name survived the heal", fx_name[fi], sfx);
  r = fx_xcheck("bak");
  CHECK(r.errors == 0, "%s B495 (g) %s: volume bad (%s)", fx_name[fi], sfx, r.first);
  printf("  %s B495 %s: done (d span=%lu)\n", fx_name[fi], sfx, span);
}

/* B501 finding 1: a THREE-way cross-link {x.bak, x, scratch} with .bak FIRST in directory order. The heal must keep the
 * base `x` by name (heal(p, x)); heal(p, p) keeps the first twin that is not p, i.e. the .bak, and unlinks the save's name.
 * `sc_sfx` is ".baktmp"/".bakftmp" (bak_judge, per-open) or ".wip" (wip_judge, boot sweep). */
static void t_x3(int fi, const char* sc_sfx) {
  char sc[64], bk[64];
  XcheckReport r;
  bool wip = strcmp(sc_sfx, ".wip") == 0;
  snprintf(sc, sizeof sc, "%s%s", P, sc_sfx);
  snprintf(bk, sizeof bk, "%s.bak", P);
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(bk, s_a, N); fx_wr(P, s_a, N); fx_wr(sc, s_b, N);                    /* .bak listed first */
  CHECK(poke_name(fi, "/d", "x.sav", fx_sclust(bk)) != 0, "%s B501 x3 %s: could not poke x", fx_name[fi], sc_sfx);
  CHECK(poke_name(fi, "/d", strrchr(sc, '/') + 1, fx_sclust(bk)) != 0, "%s B501 x3 %s: could not poke scratch", fx_name[fi], sc_sfx);
  fx_remount(); sf_alias_heal_session_reset();
  if (wip) (void)sf_scratch_sweep(k_dirs, 1); else sf_scratch_bakdrop(P);
  fx_remount();
  CHECK(fx_holds(P, s_a, N, s_t), "%s B501 x3 %s: the save's NAME x.sav is gone (heal kept the .bak, not the base)", fx_name[fi], sc_sfx);
  CHECK(!fx_exists(sc), "%s B501 x3 %s: the cross-linked scratch name survived", fx_name[fi], sc_sfx);
  r = fx_xcheck("x3");
  CHECK(r.errors == 0 || r.errors == r.crosslinks, "%s B501 x3 %s: volume bad (%s)", fx_name[fi], sc_sfx, r.first);
  printf("  %s B501 x3 %s: done\n", fx_name[fi], sc_sfx);
}

/* B502: the sweep works in windows of 8; names a round judged and kept are skipped by the next, so they never starve the rest. */
static void mk_twin(const char* sfx, unsigned i, int keep) {   /* /d/fNN.sav + /d/fNN.sav<sfx>; keep != 0: the twin differs */
  char b[40], t[48];
  snprintf(b, sizeof b, "/d/f%02u.sav", i);
  snprintf(t, sizeof t, "%s%s", b, sfx);
  fx_wr(b, s_a, 512);
  fx_wr(t, keep ? s_b : s_a, 512);
}

static void t_sweep_window(int fi) {
  unsigned i, k = 0;
  int g;
  char t[48];
  static const char order[] = "SSSSKKKKSSSSK";           /* S1-S4, K1-K4, S5-S8, K5 */
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 13; i++) mk_twin(".baktmp", i, order[i] == 'K');
  fx_remount(); sf_alias_heal_session_reset();
  g = sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  for (i = 0; i < 13; i++) { snprintf(t, sizeof t, "/d/f%02u.sav.baktmp", i); if (fx_exists(t)) k++; CHECK(fx_exists(t) == (order[i] == 'K'), "%s B502 (a): twin %u %s", fx_name[fi], i, fx_exists(t) ? "kept" : "gone"); }
  CHECK(g == 8 && k == 5, "%s B502 (a): swept %d (want 8), %u kept (want 5)", fx_name[fi], g, k);
  printf("  %s B502 (a): swept %d kept %u\n", fx_name[fi], g, k);

  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");           /* (b) 9 differing .baktmp, then a stray .wip */
  for (i = 0; i < 9; i++) mk_twin(".baktmp", i, 1);
  mk_twin(".wip", 9, 0);
  fx_remount(); sf_alias_heal_session_reset();
  g = sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  for (i = 0, k = 0; i < 9; i++) { snprintf(t, sizeof t, "/d/f%02u.sav.baktmp", i); if (fx_exists(t)) k++; }
  CHECK(g == 1 && k == 9 && !fx_exists("/d/f09.sav.wip"), "%s B502 (b): swept %d (want 1), %u kept (want 9), wip %s", fx_name[fi], g, k, fx_exists("/d/f09.sav.wip") ? "stays" : "gone");
  printf("  %s B502 (b): swept %d kept %u\n", fx_name[fi], g, k);

  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");           /* (c) 10 only-copy .wip (a non-empty .tmp beside each, no base), then a stray */
  for (i = 0; i < 10; i++) {
    snprintf(t, sizeof t, "/d/g%02u.sav.tmp", i); fx_wr(t, s_a, 512);
    snprintf(t, sizeof t, "/d/g%02u.sav.wip", i); fx_wr(t, s_b, 512);
  }
  mk_twin(".wip", 20, 0);
  fx_remount(); sf_alias_heal_session_reset();
  g = sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  for (i = 0, k = 0; i < 10; i++) { snprintf(t, sizeof t, "/d/g%02u.sav.wip", i); if (fx_exists(t)) k++; }
  CHECK(g == 1 && k == 10 && !fx_exists("/d/f20.sav.wip"), "%s B502 (c): swept %d (want 1), %u kept (want 10)", fx_name[fi], g, k);
  printf("  %s B502 (c): swept %d kept %u\n", fx_name[fi], g, k);
}

static void t_sweep_lie(int fi) {
  unsigned i;
  int g;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 13; i++) mk_twin(".baktmp", i, 0);
  fx_remount(); sf_alias_heal_session_reset();
  rd_lie_writes = 1;
  g = sf_scratch_sweep(k_dirs, 1);
  rd_lie_writes = 0;
  CHECK(g <= 16, "%s B502 lie: a card whose deletes do not happen swept %d (want <= 16)", fx_name[fi], g);
  printf("  %s B502 lie: swept %d\n", fx_name[fi], g);
}

static void t_sweep_heal_cap(int fi) {
  char sc[64];
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");           /* (a) a stray .wip cross-linked onto its base's twin */
  fx_wr(P, s_a, N); fx_wr(T, s_b, N); fx_wr(W, s_a, N);
  poke_name(fi, "/d", "x.sav.wip", fx_sclust(T));
  fx_remount(); sf_alias_heal_session_reset(); sf_alias_heal_runs_set(SF_HEAL_MAX_TEST);
  (void)sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  CHECK(fx_exists(W), "%s B502 heal (a): the cross-linked .wip was healed at the cap", fx_name[fi]);
  CHECK(sf_alias_heal(W, P) == SF_OK, "%s B502 heal (c): a direct heal at the cap returned not OK", fx_name[fi]);

  snprintf(sc, sizeof sc, "%s.baktmp", P);               /* (b) a .baktmp cross-linked onto its base */
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(P, s_a, N); fx_wr(sc, s_b, N);
  CHECK(poke_name(fi, "/d", "x.sav.baktmp", fx_sclust(P)) != 0, "%s B502 heal (b): could not poke", fx_name[fi]);
  fx_remount(); sf_alias_heal_session_reset(); sf_alias_heal_runs_set(SF_HEAL_MAX_TEST);
  (void)sf_scratch_sweep(k_dirs, 1);
  fx_remount();
  CHECK(fx_exists(sc), "%s B502 heal (b): the cross-linked .baktmp was healed at the cap", fx_name[fi]);
  sf_alias_heal_runs_set(0);
  printf("  %s B502 heal cap: kept\n", fx_name[fi]);
}

int main(void) {
  int fi, s;
  fill(s_a, N, 1); fill(s_b, N, 2); fill(s_c, N, 3);
  for (fi = 0; fi < FX_NFMT; fi++) {
    for (s = S1; s <= S4; s++) t_sweep(fi, (Scn)s, 0);
    t_decoys(fi);
    t_where_remount(fi);
    t_alias(fi);
    t_alias_write(fi, 0);
    t_empty_tmp(fi);
    t_empty_tmp_fault(fi);
    t_newdirs(fi);
    t_bak(fi, ".baktmp");
    t_bak(fi, ".bakftmp");
    t_x3(fi, ".baktmp");
    t_x3(fi, ".bakftmp");
    t_x3(fi, ".wip");
    t_sweep_window(fi);
    t_sweep_lie(fi);
    t_sweep_heal_cap(fi);
  }
  for (s = S1; s <= S4; s++) t_sweep(0, (Scn)s, 1);
  t_alias_write(0, 1);
  t_fuse();
  printf("host_wip_test: %s (%d failure(s))\n", fails ? "FAIL" : "ok", fails);
  return fails ? 1 : 0;
}
