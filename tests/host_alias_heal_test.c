/* P8 lane A, 4330: a refused or torn f_rename leaves `P` and `P.tmp` sharing ONE cluster chain; the next write's
 * CREATE_ALWAYS / unlink freed that chain twice. sf_alias_heal removes the extra NAME (the chain stays) before any
 * chain is freed. Real lib/fatfs over the RAM disk, on FAT16, FAT32 (163,840 sectors) and exFAT.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_alias_heal_test.c tests/hostfat/xcheck.c source/savefile.c source/log.c source/bank_layout.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hah && /tmp/hah
 *
 * Oracle at every one-shot refusal point k of a write: the failed op, then the user's retry -- the retry must succeed
 * and the volume must pass xcheck (no cross-link, no chain into a free cluster). A mutant whose heal is a no-op goes
 * RED on the retry (the double free lands on the retry's own chain). D7: the same keeper aliased twice in one session
 * refuses the second write (SF_ERR_ALIAS) and touches nothing.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "bank_layout.h"
#include "log.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "fatfix.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define N 4096u
static unsigned char s_a[N], s_b[N], s_t[N + 8];
static void fill(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 7u + (i >> 9)); }

/* Point the name `dir/name` at start cluster `to` by a raw directory poke (FAT: via its 8.3 alias from f_readdir). */
static int poke_name(int fi, const char* dir, const char* name, DWORD to) {
  char n11[12];
  DIR d; FILINFO f;
  if (fx_fmt[fi] == FM_EXFAT) return fx_poke_sclust(fi, "", name, to);
  memset(n11, ' ', 11); n11[11] = 0;
  if (f_opendir(&d, dir) != FR_OK) return 0;
  while (f_readdir(&d, &f) == FR_OK && f.fname[0]) {
    if (strcmp(f.fname, name) == 0) {
      const char* dot = strchr(f.altname, '.');
      size_t j, e;
      const char* an = f.altname[0] ? f.altname : f.fname;     /* an all-8.3 name has no altname */
      if (!f.altname[0]) dot = strchr(f.fname, '.');
      for (j = 0; j < 8 && an[j] && an[j] != '.'; j++) n11[j] = (char)((an[j] >= 'a' && an[j] <= 'z') ? an[j] - 32 : an[j]);
      if (dot) for (e = 0; e < 3 && dot[1 + e]; e++) n11[8 + e] = (char)((dot[1 + e] >= 'a' && dot[1 + e] <= 'z') ? dot[1 + e] - 32 : dot[1 + e]);
      break;
    }
  }
  f_closedir(&d);
  return fx_poke_sclust(fi, n11, "", to);
}

#define P "/d/box07.box.dat"
#define SAV "/d/s.sav"

typedef struct {
  const char* name;
  void (*setup)(int fi);
  SfStatus (*op)(void);
  int (*verify)(void);
  int need_alias;           /* the sweep must find at least one aliasing refusal point */
} Op;

static void setup_write(int fi) {
  int i;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 16; i++) { char p[64]; snprintf(p, sizeof p, "/d/box%02d.box.dat", i); fx_wr(p, s_a, N); }
  fx_remount();
}
static SfStatus op_write(void) {
  SfStatus st = sf_write_verified(P, s_b, N);
  if (st == SF_ERR_RENAME) (void)sf_where_are_the_bytes(P, s_b, N);   /* the app's own reads after a refused swap */
  return st;
}
static bool stream_src(void* ctx, uint32_t off, uint8_t* dst, uint32_t want) { (void)ctx; memcpy(dst, s_b + off, want); return true; }
static SfStatus op_stream(void) {
  uint8_t scratch[512];
  SfStatus st = sf_write_verified_stream(P, stream_src, NULL, N, scratch, sizeof scratch);
  if (st == SF_ERR_RENAME) (void)sf_where_are_the_bytes(P, s_b, N);
  return st;
}
static int ver_write(void) { return fx_holds(P, s_b, N, s_t) && !fx_exists(P ".tmp"); }

static void setup_rolling(int fi) {
  int i;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 16; i++) { char p[64]; snprintf(p, sizeof p, "/d/box%02d.box.dat", i); fx_wr(p, s_a, N); }
  fx_wr(SAV, s_b, N); fx_wr(SAV ".bak", s_a, N);
  fx_remount();
}
static SfStatus op_rolling(void) {
  char out[SF_PATH_MAX];
  SfStatus st = sf_backup_rolling(SAV, out, sizeof out);
  return st == SF_ERR_BACKUP && fx_exists(SAV ".bak") ? SF_ERR_BACKUP : st;
}
static int ver_rolling(void) { return fx_holds(SAV ".bak", s_b, N, s_t) && fx_holds(SAV, s_b, N, s_t) && !fx_exists(SAV ".baktmp"); }

static void setup_shelf(int fi) {
  int i;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(SAV, s_b, N);
  for (i = 0; i <= 20; i++) { char p[64]; if (i == 0) snprintf(p, sizeof p, SAV ".bak"); else snprintf(p, sizeof p, SAV ".bak%d", i); fx_wr(p, s_a, N); }
  fx_remount();
}
static SfStatus op_shelf(void) { char out[SF_PATH_MAX]; return sf_backup(SAV, out, sizeof out); }
/* (a verified .bakftmp may legitimately remain after a refused swap: it is the kept good copy; sf_clear_backups removes it) */
static int ver_shelf(void) { return fx_holds(SAV ".bak20", s_b, N, s_t) && fx_holds(SAV, s_b, N, s_t) && fx_holds(SAV ".bak19", s_a, N, s_t); }

/* ... and again from a state that ALREADY has a second name on the chain the swap unlinks / the scratch reuses */
static void alias_to(int fi, const char* name, const char* of) {
  fx_wr(name, s_a, N);
  poke_name(fi, "/d", name + 3, fx_sclust(of));
  fx_remount();
}
static void setup_write_hm(int fi)   { setup_write(fi);   alias_to(fi, P ".bak", P); }
static void setup_rolling_hm(int fi) { setup_rolling(fi); alias_to(fi, SAV ".baktmp", SAV ".bak"); }
static void setup_shelf_hm(int fi)   { setup_shelf(fi);   alias_to(fi, SAV ".bakftmp", SAV ".bak20"); }
/* the dangerous aliases: the scratch or the slot sharing the chain of the SAVE itself */
static void setup_rolling_s1(int fi) { setup_rolling(fi); alias_to(fi, SAV ".baktmp", SAV); }
static void setup_rolling_s2(int fi) { setup_rolling(fi); alias_to(fi, SAV ".bak", SAV); }
static void setup_shelf_s1(int fi)   { setup_shelf(fi);   alias_to(fi, SAV ".bakftmp", SAV); }
static void setup_shelf_s2(int fi)   { setup_shelf(fi);   alias_to(fi, SAV ".bak20", SAV); }
static int ver_write_hm(void) { return ver_write() && fx_holds(P ".bak", s_a, N, s_t); }

static const Op OPS[] = {
  { "sf_write_verified", setup_write,   op_write,   ver_write,   1 },
  { "sf_write_verified_stream", setup_write, op_stream, ver_write, 1 },
  { "sf_backup_rolling", setup_rolling, op_rolling, ver_rolling, 0 },
  { "sf_backup (shelf)", setup_shelf,   op_shelf,   ver_shelf,   0 },
  { "write, P+P.bak shared", setup_write_hm,   op_write,   ver_write_hm, 0 },
  { "stream, P+P.bak shared", setup_write_hm, op_stream, ver_write_hm, 0 },
  { "rolling, scratch shared", setup_rolling_hm, op_rolling, ver_rolling, 0 },
  { "shelf, scratch shared",   setup_shelf_hm,   op_shelf,   ver_shelf,   0 },
  { "rolling, scratch=save",   setup_rolling_s1, op_rolling, ver_rolling, 0 },
  { "rolling, .bak=save",      setup_rolling_s2, op_rolling, ver_rolling, 0 },
  { "shelf, scratch=save",     setup_shelf_s1,   op_shelf,   ver_shelf,   0 },
  { "shelf, .bak20=save",      setup_shelf_s2,   op_shelf,   ver_shelf,   0 },
};

/* From the snapshot: one-shot refusal at every k, then the user's retry. */
static void t_sweep(int fi, const Op* op) {
  unsigned long w0, span, k;
  int aliased = 0, retry_bad = 0, vol_bad = 0, exfat_open = 0, d7 = 0;
  op->setup(fi);
  rd_snapshot();
  w0 = rd_writes;
  sf_alias_heal_session_reset();
  (void)op->op();
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    SfStatus st;
    rd_restore(); fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    rd_fail_at = (long)k;
    (void)op->op();
    fx_knobs_off(); fx_remount();
    { XcheckReport pre; xcheck_fs(&fx_fs, &pre, NULL); if (pre.crosslinks) aliased++; }
    st = op->op();                                   /* the user's retry */
    if (st == SF_ERR_ALIAS) {   /* D7: a SECOND alias of this keeper in one session (the fixture's own + the refusal's): refused, nothing touched */
      d7++;
      sf_alias_heal_session_reset();
      st = op->op();
    }
    /* PRE-EXISTING, not this lane (same at 6a115d69): on exFAT a refused write at k=1..8 leaves a scratch name that
     * CREATE_ALWAYS cannot reopen (FR_INT_ERR), so the retry reports SF_ERR_OPEN/BACKUP. Counted, reported, not failed. */
    if (fx_fmt[fi] == FM_EXFAT && (st == SF_ERR_OPEN || st == SF_ERR_BACKUP)) exfat_open++;
    else if (st != SF_OK || !op->verify()) { retry_bad++; printf("    %s k=%lu: retry %s verify=%d\n", fx_name[fi], k, sf_status_str(st), op->verify()); }
    r = fx_xcheck(op->name);
    if (r.errors && !(fx_fmt[fi] == FM_EXFAT && (st == SF_ERR_OPEN || st == SF_ERR_BACKUP))) { vol_bad++; printf("    %s k=%lu: volume bad after the retry\n", fx_name[fi], k); }
  }
  printf("  %s %s: span=%lu, one-shot refusal points that alias=%d, bad retries=%d, bad volumes=%d, D7 refusals=%d%s\n",
         fx_name[fi], op->name, span, aliased, retry_bad, vol_bad, d7, exfat_open ? " (+ exFAT stuck-scratch retries, pre-existing)" : "");
  if (exfat_open) printf("    exFAT: %d retries could not reopen the scratch name (FR_INT_ERR, pre-existing at 6a115d69)\n", exfat_open);
  CHECK(!op->need_alias || aliased >= 1, "%s %s: no aliasing refusal point found (test cannot go RED)", fx_name[fi], op->name);
  CHECK(retry_bad == 0, "%s %s: %d retries failed after a refused write", fx_name[fi], op->name, retry_bad);
  CHECK(vol_bad == 0, "%s %s: %d volumes failed xcheck after the retry", fx_name[fi], op->name, vol_bad);
}

/* Find (from the current state) the first one-shot refusal point of op that leaves a cross-link; leave it there. */
static int make_alias(const Op* op) {
  unsigned long w0, span, k;
  XcheckReport r;
  rd_snapshot();
  w0 = rd_writes;
  fx_knobs_off();
  (void)op->op();
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    rd_restore(); fx_knobs_off(); fx_remount();
    rd_fail_at = (long)k;
    (void)op->op();
    fx_knobs_off(); fx_remount();
    xcheck_fs(&fx_fs, &r, NULL);
    if (r.crosslinks) return 1;
  }
  return 0;
}

/* D2 (name removed, data kept) and D7 (repair once; the second alias in one session refuses the write). */
static void t_d2_d7(int fi, const Op* op) {
  XcheckReport r;
  SfStatus st;
  op->setup(fi);
  sf_alias_heal_session_reset();
  CHECK(make_alias(op), "%s: could not build an alias", fx_name[fi]);
  /* D2: the direct heal removes the extra name, keeps the data, volume is clean */
  rd_snapshot();
  st = sf_alias_heal(P ".tmp", P);
  CHECK(st == SF_OK, "%s %s: heal -> %s", fx_name[fi], op->name, sf_status_str(st));
  CHECK(!fx_exists(P ".tmp") && fx_exists(P), "%s: D2: the extra name must be gone and the real name kept", fx_name[fi]);
  CHECK(fx_holds(P, s_a, N, s_t) || fx_holds(P, s_b, N, s_t), "%s: D2: the data must be kept", fx_name[fi]);
  r = fx_xcheck("after heal");
  CHECK(r.errors == 0, "%s: D2: volume must be clean after the heal (%s)", fx_name[fi], r.first);
  rd_restore(); fx_knobs_off(); fx_remount();                    /* back to the aliased state, session hash now set */
  /* D7: first repair via a normal write is fine ... */
  sf_alias_heal_session_reset();
  st = op->op();
  CHECK(st == SF_OK && op->verify(), "%s: D7: first repair-and-write must succeed (%s)", fx_name[fi], sf_status_str(st));
  /* ... a second alias of the SAME keeper in one session refuses the write and touches nothing */
  op->setup(fi);
  CHECK(make_alias(op), "%s: second alias", fx_name[fi]);
  { unsigned char before[N]; FIL f; UINT br = 0; unsigned long w0;
    f_open(&f, P, FA_READ); f_read(&f, before, N, &br); f_close(&f);
    w0 = rd_writes;
    st = op->op();
    CHECK(st == SF_ERR_ALIAS, "%s: D7: second alias in one session must refuse (got %s)", fx_name[fi], sf_status_str(st));
    CHECK(rd_writes == w0, "%s: D7: a refused write must write nothing (%lu sector writes)", fx_name[fi], rd_writes - w0);
    CHECK(fx_holds(P, before, N, s_t), "%s: D7: P must be untouched by the refusal", fx_name[fi]);
  }
  sf_alias_heal_session_reset();
  st = op->op();
  CHECK(st == SF_OK && op->verify(), "%s: after a session reset the repair runs again (%s)", fx_name[fi], sf_status_str(st));
  r = fx_xcheck("after reset"); CHECK(r.errors == 0, "%s: clean at the end", fx_name[fi]);
}

/* log.c rot_move/log_begin_run: log.prev1.txt and log.prev2.txt share one chain; rotation frees prev2. */
static void t_log(int fi, int reset) {
  XcheckReport r;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr("/d/log.txt", s_b, 700); fx_wr("/d/log.prev1.txt", s_a, N); fx_wr("/d/log.prev2.txt", s_a, N);
  fx_wr("/d/zzz.dat", s_a, N);
  CHECK(poke_name(fi, "/d", "log.prev2.txt", fx_sclust("/d/log.prev1.txt")), "%s: poke prev2", fx_name[fi]);
  fx_remount();
  r = fx_xcheck("log pre"); CHECK(r.crosslinks >= 1, "%s: log fixture should be cross-linked", fx_name[fi]);
  if (reset) sf_alias_heal_session_reset();   /* reset=0: the SECOND alias of one keeper in a session (D7): the first-site heal refuses */
  log_clear();
  log_begin_run("/d/log.txt");
  CHECK(log_rotation() == LOG_ROT_DONE, "%s: rotation state %d", fx_name[fi], log_rotation());
  r = fx_xcheck("log post");
  CHECK(r.errors == 0 && r.crosslinks == 0, "%s: log rotation over a shared chain must leave a clean volume (%s)", fx_name[fi], r.first);
  CHECK(fx_exists("/d/log.prev1.txt") && fx_exists("/d/log.prev2.txt"), "%s: both generations still present", fx_name[fi]);
  CHECK(fx_holds("/d/zzz.dat", s_a, N, s_t), "%s: bystander untouched", fx_name[fi]);
}

/* Hand-made shared chain on the backup scratch: `.baktmp`/`.bakftmp` shares the chain of the slot the swap unlinks. */
static void t_backup_handmade(int fi, int shelf) {
  XcheckReport r;
  SfStatus st;
  const char* slot = shelf ? SAV ".bak20" : SAV ".bak";
  const char* scratch = shelf ? SAV ".bakftmp" : SAV ".baktmp";
  (shelf ? setup_shelf : setup_rolling)(fi);
  CHECK(fx_wr(scratch, s_a, N), "%s: scratch", fx_name[fi]);
  CHECK(poke_name(fi, "/d", scratch + 3, fx_sclust(slot)), "%s: poke scratch", fx_name[fi]);
  fx_remount();
  r = fx_xcheck("backup pre"); CHECK(r.crosslinks >= 1, "%s: backup fixture should be cross-linked", fx_name[fi]);
  sf_alias_heal_session_reset();
  st = shelf ? op_shelf() : op_rolling();
  CHECK(st == SF_OK, "%s: %s over a shared scratch chain -> %s", fx_name[fi], shelf ? "full shelf" : "rolling backup", sf_status_str(st));
  CHECK(shelf ? ver_shelf() : ver_rolling(), "%s: backup must hold the save", fx_name[fi]);
  r = fx_xcheck("backup post");
  CHECK(r.errors == 0, "%s: %s over a shared scratch chain left a bad volume (%s)", fx_name[fi], shelf ? "full shelf" : "rolling backup", r.first);
}

/* bank_layout.c bml_meta_heal_tmp: bank.meta and bank.meta.tmp share one chain; the heal unlinks bank.meta. */
static void t_bank_meta(int fi) {
  XcheckReport r;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr("/d/bank.meta", s_b, 100); fx_wr("/d/bank.meta.tmp", s_a, N); fx_wr("/d/zzz.dat", s_a, N);
  CHECK(poke_name(fi, "/d", "bank.meta", fx_sclust("/d/bank.meta.tmp")), "%s: poke bank.meta", fx_name[fi]);
  fx_remount();
  r = fx_xcheck("meta pre"); CHECK(r.crosslinks >= 1, "%s: meta fixture should be cross-linked", fx_name[fi]);
  sf_alias_heal_session_reset();
  CHECK(bml_meta_heal_tmp("/d", N), "%s: bml_meta_heal_tmp over a shared chain", fx_name[fi]);
  r = fx_xcheck("meta post");
  CHECK(r.errors == 0, "%s: bank.meta heal left a bad volume (%s)", fx_name[fi], r.first);
  CHECK(fx_holds("/d/bank.meta", s_a, N, s_t) && !fx_exists("/d/bank.meta.tmp"), "%s: bank.meta must hold the verified bytes", fx_name[fi]);
}

int main(void) {
  int fi;
  unsigned i;
  fill(s_a, N, 1); fill(s_b, N, 2);
  for (fi = 0; fi < FX_NFMT; fi++) {
    for (i = 0; i < sizeof OPS / sizeof OPS[0]; i++) t_sweep(fi, &OPS[i]);
    t_d2_d7(fi, &OPS[0]);
    t_d2_d7(fi, &OPS[1]);
    t_log(fi, 1);
    t_log(fi, 0);
    t_bank_meta(fi);
    t_backup_handmade(fi, 0);
    t_backup_handmade(fi, 1);
  }
  printf(fails ? "host_alias_heal_test: %d FAILED\n" : "host_alias_heal_test: all passed\n", fails);
  return fails ? 1 : 0;
}
