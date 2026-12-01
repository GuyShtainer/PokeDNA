/* P470-FF2 (B463): an exFAT directory entry set (85 + C0 + C1s) that straddles a sector boundary must survive a power cut.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_ff_xdir_tear_test.c tests/hostfat/xcheck.c source/savefile.c source/log.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hp470-ff2-tear && /tmp/hp470-ff2-tear
 *
 * Layout: exFAT, cluster 512 B and 2048 B (a sector boundary inside a cluster AND on a cluster boundary), the folder
 * contiguous (empty dummy files: no data clusters between its clusters) or fragmented (every dummy owns a data cluster,
 * so the folder's stretches interleave with data). Dummy files push the target set to start at slot B-j, so it
 * straddles the boundary B (slot 16 or 64) for every j in 1 .. entries-1 (sets of 3, 4 and 5 entries; names of 11, 20, 35
 * characters). Ops: create, close-update (append), rename, unlink, and the full sf_write_verified sequence.
 * The power is cut at EVERY sector write k of the op, torn at 0 bytes and at 256 bytes, then the volume is re-mounted and:
 *   - xcheck is clean (a cross-link is allowed only in the rename / sf windows, and then the leftover name's
 *     f_unlink_keep_chain must leave the survivor reading its bytes);
 *   - every pre-existing live file opens and reads its own bytes, readdir lists every live name once and no stranger;
 *   - the op's own object is in one of its legal states (a set that is read gives one generation's size + cluster);
 *   - the allocation bitmap covers every live chain;
 *   - 40 later creates in the same folder succeed, read back, and are listed.
 * The sweep counts the cut points whose after-state holds an orphan secondary (primary not in use) and a SetSum mismatch,
 * so a green run cannot be a sweep that never reached the window. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "savefile.h"

enum { OP_CREATE, OP_UPDATE, OP_RENAME, OP_UNLINK, OP_SF, NOP };
static const char* const op_name[NOP] = { "create", "update", "rename", "unlink", "sf_write_verified" };

static int fails = 0;
static unsigned long n_runs = 0, n_orphan = 0, n_mismatch = 0, n_crosslink = 0, n_cut_fired = 0;
static unsigned long op_orphan[NOP], op_mismatch[NOP], op_runs[NOP];
static char g_cat[24][40]; static unsigned g_catn[24];
static unsigned tally(const char* fmt) { unsigned i; for (i = 0; i < 24 && g_cat[i][0]; i++) if (!strncmp(g_cat[i], fmt, 30)) return ++g_catn[i]; if (i < 24) { strncpy(g_cat[i], fmt, 30); g_catn[i] = 1; } return 1; }
#define CHECK(c, ...) do { if (!(c)) { if (tally(#__VA_ARGS__) <= 2) { printf("FAIL: " __VA_ARGS__); printf("\n"); } fails++; } } while (0)

static FATFS g_fs;
static BYTE  g_work[FF_MAX_SS * 2];

#define NDMAX 40
#define DIRP  "/d"
#define SAVE_BYTES 131072u
static unsigned char s_old[SAVE_BYTES], s_new[SAVE_BYTES], s_rd[SAVE_BYTES + 8];
static unsigned char s_pat[1024];

static void pat(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 17u + (i >> 9) + 1u); }

typedef struct {
  unsigned cs, frag, B, j, L, op;      /* config */
  unsigned p;                          /* slot where the target set starts */
  char tgt[64], tgt2[64];              /* target / rename destination */
} Cfg;

static void tname(char* o, unsigned L, char c) { unsigned i; for (i = 0; i < L; i++) o[i] = (char)('A' + ((i + (unsigned)(c - 'A')) % 26)); o[L] = 0; }

/* entries a name of L chars needs */
static unsigned nents(unsigned L) { return 2 + (L + 14) / 15; }

static int mkvol(unsigned cs) {
  MKFS_PARM o; o.fmt = FM_EXFAT | FM_SFD; o.n_fat = 1; o.align = 0; o.n_root = 0; o.au_size = cs;
  f_mount(0, "", 0);
  rd_init(8192);
  if (f_mkfs("", &o, g_work, sizeof g_work) != FR_OK) return 0;
  return f_mount(&g_fs, "", 1) == FR_OK && g_fs.fs_type == FS_EXFAT && g_fs.csize * 512u == cs;
}
static void knobs_off(void) {
  rd_fail_at = -1; rd_cut_sectors = -1; rd_cut_fired = 0; rd_cut_torn = 0; rd_cut_garbage = 0;
  rd_fail_reads_after = -1; rd_fail_read_at = -1; rd_fail_all_writes = 0; rd_lie_writes = 0; rd_lie_after = -1; rd_protect = 0;
}
static int remount(void) { f_mount(0, "", 0); return f_mount(&g_fs, "", 1) == FR_OK; }

static int wr(const char* p, const unsigned char* b, unsigned n) {
  FIL f; UINT bw = 0;
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (n) f_write(&f, b, n, &bw);
  return f_close(&f) == FR_OK && bw == n;
}
/* -1 absent/unreadable, else bytes read */
static long slurp(const char* p, unsigned char* out, unsigned cap) {
  FIL f; UINT br = 0;
  if (f_open(&f, p, FA_READ) != FR_OK) return -1;
  if (f_read(&f, out, cap, &br) != FR_OK) { f_close(&f); return -1; }
  f_close(&f);
  return (long)br;
}
static int holds(const char* p, const unsigned char* w, unsigned n) { long g = slurp(p, s_rd, SAVE_BYTES + 4); return g == (long)n && (n == 0 || !memcmp(s_rd, w, n)); }

static void dpath(char* o, const char* nm) { snprintf(o, 96, DIRP "/%s", nm); }

/* ---- build the starting state ---- */
/* dummy names are kept in a flat table (names may be up to 35 chars) */
static char g_dname[NDMAX][48];
static unsigned g_dsz[NDMAX], g_nd;

static int add_dummies(unsigned frag, unsigned upto, unsigned* slot) {
  while (*slot < upto) {
    unsigned r = upto - *slot, ne, L, i; char pth[96]; char nm[48]; unsigned sz;
    if (r == 1 || r == 2) return 0;
    ne = (r == 3 || r == 4 || r == 5) ? r : 3;
    L = (ne - 2) * 15;                       /* fills the last C1 completely: entries == ne */
    if (g_nd >= NDMAX) return 0;
    for (i = 0; i < L; i++) nm[i] = (char)('a' + ((i + g_nd) % 20));
    nm[L] = 0; nm[0] = 'm'; nm[1] = (char)('A' + (g_nd % 26)); nm[2] = (char)('A' + (g_nd / 26));
    strcpy(g_dname[g_nd], nm);
    sz = frag ? 40u + g_nd : 0u;
    g_dsz[g_nd] = sz;
    pat(s_pat, sz, 100u + g_nd);
    dpath(pth, nm);
    if (!wr(pth, s_pat, sz)) return 0;
    g_nd++; *slot += ne;
  }
  return 1;
}

static int build(Cfg* c) {
  unsigned slot = 0, ne_t = nents(c->L); char pth[96];
  g_nd = 0;
  if (!mkvol(c->cs)) return 0;
  if (f_mkdir(DIRP) != FR_OK) return 0;
  c->p = c->B - c->j;
  tname(c->tgt, c->L, 'T');
  tname(c->tgt2, c->op == OP_RENAME ? c->L : 0, 'R'); if (c->op == OP_RENAME) c->tgt2[0] = 'q';
  if (c->op == OP_SF) { strcpy(c->tgt, "emerald.sav"); pat(s_pat, 50, 7); }
  if (c->op == OP_RENAME) {
    /* the original sits at slot 0; the new set is placed at p by the dummies after it */
    dpath(pth, c->tgt); pat(s_pat, 60, 7);
    if (strlen(c->tgt) != c->L) return 0;
    if (!wr(pth, s_pat, 60)) return 0;
    slot = ne_t;
    if (c->p < slot) return 0;
    if (!add_dummies(c->frag, c->p, &slot)) return 0;
  } else {
    if (!add_dummies(c->frag, c->p, &slot)) return 0;
    if (c->op == OP_UPDATE || c->op == OP_UNLINK) {
      dpath(pth, c->tgt); pat(s_pat, 50, 7);
      if (!wr(pth, s_pat, 50)) return 0;
      if (!wr(DIRP "/zz_nbr", s_pat, 30)) return 0;
    }
    if (c->op == OP_SF) {
      pat(s_old, SAVE_BYTES, 3); pat(s_new, SAVE_BYTES, 4);
      dpath(pth, c->tgt);
      if (!wr(pth, s_old, SAVE_BYTES)) return 0;
      pat(s_pat, 30, 7);
      if (!wr(DIRP "/zz_nbr", s_pat, 30)) return 0;
    }
  }
  knobs_off(); return remount();
}

/* ---- the op under test ---- */
static void do_op(Cfg* c) {
  char a[96], b[96]; FIL f; UINT bw;
  dpath(a, c->tgt);
  switch (c->op) {
  case OP_CREATE: pat(s_pat, 30, 9); (void)wr(a, s_pat, 30); break;
  case OP_UPDATE:
    if (f_open(&f, a, FA_WRITE | FA_OPEN_EXISTING) == FR_OK) {
      if (f_lseek(&f, 50) == FR_OK) { pat(s_new, 700, 11); memcpy(s_new, s_pat, 0); (void)f_write(&f, s_new + 50, 650, &bw); }
      (void)f_close(&f);
    }
    break;
  case OP_RENAME: dpath(b, c->tgt2); (void)f_rename(a, b); break;
  case OP_UNLINK: (void)f_unlink(a); break;
  case OP_SF: (void)sf_write_verified(a, s_new, SAVE_BYTES); break;
  default: break;
  }
}

/* ---- raw look at the volume: coverage counters ---- */
static unsigned short xsum(const unsigned char* d, unsigned nbytes) {
  unsigned i; unsigned short s = 0;
  for (i = 0; i < nbytes; i++) { if (i == 2) { i++; continue; } s = (unsigned short)(((s & 1) ? 0x8000 : 0) + (s >> 1) + d[i]); }
  return s;
}
static void raw_scan(unsigned op) {
  unsigned ch[256], n = rd_changed(ch, 256), i, e;
  if (n > 256) n = 256;
  for (i = 0; i < n; i++) {
    unsigned char* sec = rd_sector(ch[i]);
    for (e = 0; e < 16; e++) {
      unsigned t = sec[e * 32];
      unsigned pt = (e > 0) ? sec[(e - 1) * 32] : (ch[i] > 0 ? rd_sector(ch[i] - 1)[15 * 32] : 0);
      if (t == 0xC0 && pt == 0x05) { n_orphan++; op_orphan[op]++; break; }
    }
    for (e = 0; e < 16; e++) {
      if (sec[e * 32] == 0x85) {
        unsigned char set[20 * 32]; unsigned sz = (sec[e * 32 + 1] + 1u) * 32u, take = 512 - e * 32;
        if (sz < 96 || sz > 19 * 32) continue;
        if (take > sz) take = sz;
        memcpy(set, sec + e * 32, take);
        if (take < sz) { if (ch[i] + 1 >= rd_sector_count()) continue; memcpy(set + take, rd_sector(ch[i] + 1), sz - take); }
        if (xsum(set, sz) != (unsigned short)(set[2] | (set[3] << 8)) && set[32] == 0xC0) { n_mismatch++; op_mismatch[op]++; break; }
      }
    }
  }
}

/* ---- the folder's sectors in chain order, and a raw check of every in-use primary in them ---- */
static unsigned g_dsec[512], g_ndsec;
static int dir_sectors(void) {
  DIR dd; DWORD c, nclu, k; unsigned q;
  g_ndsec = 0;
  if (f_opendir(&dd, DIRP) != FR_OK) return 0;
  c = dd.obj.sclust; nclu = (DWORD)(dd.obj.objsize / (g_fs.csize * 512u));
  { BYTE st = dd.obj.stat; f_closedir(&dd);
    for (k = 0; k < nclu && c >= 2 && c < g_fs.n_fatent; k++) {
      for (q = 0; q < g_fs.csize && g_ndsec < 512; q++) g_dsec[g_ndsec++] = (unsigned)(g_fs.database + (LBA_t)(c - 2) * g_fs.csize) + q;
      if (st == 2) c++;
      else { unsigned char* f_ = rd_sector((unsigned)g_fs.fatbase + (unsigned)(c * 4 / 512)); c = f_[(c * 4) % 512] | (f_[(c * 4) % 512 + 1] << 8) | (f_[(c * 4) % 512 + 2] << 16) | ((DWORD)f_[(c * 4) % 512 + 3] << 24); }
    } }
  return g_ndsec > 0;
}
static const unsigned char* dir_entry(unsigned slot) { unsigned si = slot / 16; return si < g_ndsec ? rd_sector(g_dsec[si]) + (slot % 16) * 32 : 0; }
/* every in-use primary: types + counts valid (strict, the WRITER's property); with want_sum also SetSum right. Returns the number of in-use primaries, -1 on a violation */
static int raw_sets(int want_sum, char* why, unsigned wn) {
  unsigned slot, nslot = g_ndsec * 16, n = 0, i; unsigned char set[20 * 32];
  for (slot = 0; slot < nslot; slot++) {
    const unsigned char* e = dir_entry(slot); unsigned ns, nn;
    if (!e || e[0] == 0) break;
    if (e[0] != 0x85) continue;
    n++; ns = e[1];
    if (ns < 2 || ns > 18 || slot + ns >= nslot + 0u) { snprintf(why, wn, "primary at slot %u has %u secondaries", slot, ns); return -1; }
    for (i = 0; i <= ns; i++) memcpy(set + i * 32, dir_entry(slot + i), 32);
    if (set[32] != 0xC0) { snprintf(why, wn, "primary at slot %u: stream type %02x", slot, set[32]); return -1; }
    nn = set[32 + 3];
    if (ns - 1 != (nn + 14) / 15) { snprintf(why, wn, "primary at slot %u: %u names vs %u C1", slot, nn, ns - 1); return -1; }
    for (i = 2; i <= ns; i++) if (set[i * 32] != 0xC1) { snprintf(why, wn, "primary at slot %u: entry %u type %02x", slot, i, set[i * 32]); return -1; }
    if (want_sum && xsum(set, (ns + 1) * 32) != (unsigned short)(set[2] | (set[3] << 8))) { snprintf(why, wn, "primary at slot %u: SetSum mismatch on a settled set", slot); return -1; }
  }
  return (int)n;
}

/* ---- oracle ---- */
static char g_names[96][48]; static unsigned g_nn; static DWORD g_fsz[96];
static int list_dir(void) {
  DIR d; FILINFO fi; unsigned guard;
  g_nn = 0;
  if (f_opendir(&d, DIRP) != FR_OK) return 0;
  for (guard = 0; guard < 200; guard++) {
    if (f_readdir(&d, &fi) != FR_OK) { f_closedir(&d); return 0; }
    if (!fi.fname[0]) break;
    if (g_nn < 96) { strncpy(g_names[g_nn], fi.fname, 47); g_names[g_nn][47] = 0; g_fsz[g_nn] = (DWORD)fi.fsize; g_nn++; }
  }
  f_closedir(&d);
  return guard < 200;
}
static int count_name(const char* n) { unsigned i; int c = 0; for (i = 0; i < g_nn; i++) if (!strcmp(g_names[i], n)) c++; return c; }

/* the bitmap bit of every cluster of every file listed */
static int bitmap_covers(void) {
  unsigned s, e, i; DWORD bm = 0; unsigned bsec;
  for (s = 0; s < 8 && !bm; s++) {
    unsigned char* sec = rd_sector((unsigned)(g_fs.database + (LBA_t)(g_fs.dirbase - 2) * g_fs.csize) + s);
    for (e = 0; e < 16; e++) if (sec[e * 32] == 0x81) { bm = sec[e * 32 + 20] | (sec[e * 32 + 21] << 8) | (sec[e * 32 + 22] << 16) | ((DWORD)sec[e * 32 + 23] << 24); break; }
  }
  if (!bm) return 0;
  for (i = 0; i < g_nn; i++) {
    FIL f; char pth[96]; DWORD c, cnt, k;
    dpath(pth, g_names[i]);
    if (f_open(&f, pth, FA_READ) != FR_OK) return 0;
    c = f.obj.sclust; cnt = (g_fsz[i] + g_fs.csize * 512u - 1) / (g_fs.csize * 512u);
    { BYTE st = f.obj.stat; f_close(&f);
      for (k = 0; k < cnt && c >= 2 && c < g_fs.n_fatent; k++) {
        DWORD bi = c - 2; unsigned long bs = (unsigned long)g_fs.database + 0; (void)bs;
        { unsigned long off = bi / 8; unsigned sect = (unsigned)(g_fs.database + (LBA_t)(bm - 2) * g_fs.csize) + (unsigned)(off / 512);
          unsigned char* sc = rd_sector(sect);
          if (!sc || !(sc[off % 512] & (1u << (bi % 8)))) return 0; }
        if (st == 2) c++;
        else { unsigned char* fs_ = rd_sector((unsigned)g_fs.fatbase + (unsigned)(c * 4 / 512)); c = fs_[(c * 4) % 512] | (fs_[(c * 4) % 512 + 1] << 8) | (fs_[(c * 4) % 512 + 2] << 16) | ((DWORD)fs_[(c * 4) % 512 + 3] << 24); }
      } }
  }
  (void)bsec;
  return 1;
}

static char g_where[160]; static long g_W;
static void oracle(Cfg* c, long k, int tear) {
  char pth[96]; unsigned i; XcheckReport r; int xl_ok = (c->op == OP_RENAME || c->op == OP_SF);
  snprintf(g_where, sizeof g_where, "[%s cs=%u frag=%u B=%u j=%u L=%u k=%ld tear=%d]", op_name[c->op], c->cs, c->frag, c->B, c->j, c->L, k, tear);
  knobs_off();
  if (!remount()) { CHECK(0, "remount %s", g_where); return; }
  xcheck_fs(&g_fs, &r, NULL);
  CHECK(r.errors - r.crosslinks == 0, "xcheck chain error '%s' %s", r.first, g_where);
  if (r.crosslinks) { n_crosslink++; CHECK(xl_ok, "unexpected cross-link '%s' %s", r.first, g_where); }
  if (!list_dir()) { CHECK(0, "readdir failed %s", g_where); return; }
  { char why[100]; int ns_;
    CHECK(dir_sectors(), "cannot walk the folder %s", g_where);
    ns_ = raw_sets(k == g_W, why, sizeof why);
    CHECK(ns_ >= 0, "raw directory: %s %s", why, g_where);
    CHECK(ns_ < 0 || ns_ == (int)g_nn, "%d in-use primaries on the card but %u names listed (a live set is hidden) %s", ns_, g_nn, g_where); }
  for (i = 0; i < g_nd; i++) {
    CHECK(count_name(g_dname[i]) == 1, "dummy '%s' listed %d times %s", g_dname[i], count_name(g_dname[i]), g_where);
    dpath(pth, g_dname[i]); pat(s_pat, g_dsz[i], 100u + i);
    CHECK(holds(pth, s_pat, g_dsz[i]), "dummy '%s' unreadable %s", g_dname[i], g_where);
  }
  pat(s_pat, 30, 7); if (c->op == OP_UPDATE || c->op == OP_UNLINK || c->op == OP_SF) CHECK(count_name("zz_nbr") == 1 && holds(DIRP "/zz_nbr", s_pat, 30) , "neighbour lost %s", g_where);
  /* the op's own object */
  { int have_t = count_name(c->tgt), have_t2 = count_name(c->tgt2); char a[96], b[96]; dpath(a, c->tgt); dpath(b, c->tgt2);
    switch (c->op) {
    case OP_CREATE: pat(s_pat, 30, 9);
      CHECK(have_t <= 1, "created name listed twice %s", g_where);
      if (have_t) { long g = slurp(a, s_rd, 100); CHECK(g == 0 || (g == 30 && !memcmp(s_rd, s_pat, 30)), "created file has %ld bytes %s", g, g_where); }
      break;
    case OP_UPDATE: { long g; pat(s_pat, 50, 7); pat(s_new, 700, 11);
      CHECK(have_t == 1, "update target missing %s", g_where);
      g = slurp(a, s_rd, 1000);
      CHECK((g == 50 && !memcmp(s_rd, s_pat, 50)) || (g == 700 && !memcmp(s_rd + 50, s_new + 50, 650)), "update target is neither generation (%ld bytes) %s", g, g_where); } break;
    case OP_RENAME: pat(s_pat, 60, 7);
      CHECK(have_t + have_t2 >= 1 && have_t <= 1 && have_t2 <= 1, "rename lost the file (old %d new %d) %s", have_t, have_t2, g_where);
      if (have_t) CHECK(holds(a, s_pat, 60), "rename old name unreadable %s", g_where);
      if (have_t2) CHECK(holds(b, s_pat, 60), "rename new name unreadable %s", g_where);
      if (have_t && have_t2) { /* the leftover (old) name must go without freeing the survivor's chain */
        CHECK(f_unlink_keep_chain(a) == FR_OK, "unlink leftover %s", g_where);
        remount(); CHECK(holds(b, s_pat, 60), "leftover unlink freed the survivor %s", g_where);
        xcheck_fs(&g_fs, &r, NULL); CHECK(r.errors == 0, "xcheck after leftover unlink '%s' %s", r.first, g_where);
      } break;
    case OP_UNLINK: pat(s_pat, 50, 7);
      CHECK(have_t <= 1, "unlink target listed twice %s", g_where);
      if (have_t) CHECK(holds(a, s_pat, 50), "unlink target damaged %s", g_where);
      break;
    case OP_SF: { int hs = holds(a, s_old, SAVE_BYTES) || holds(a, s_new, SAVE_BYTES); char t[96]; snprintf(t, sizeof t, "%s.tmp", a);
      if (!hs) { CHECK(holds(t, s_new, SAVE_BYTES), "no save and no complete .tmp (save %ld bytes) %s", slurp(a, s_rd, 10), g_where); }
      if (count_name("emerald.sav") && count_name("emerald.sav.tmp")) {
        /* torn rename: both names own the new chain. sf_alias_heal is the app's cure; the raw leftover unlink is checked here */
        if (holds(t, s_new, SAVE_BYTES) && holds(a, s_new, SAVE_BYTES)) {
          CHECK(f_unlink_keep_chain(t) == FR_OK, "unlink leftover tmp %s", g_where);
          remount(); CHECK(holds(a, s_new, SAVE_BYTES), "tmp unlink freed the save %s", g_where);
        }
      } } break;
    default: break; }
  }
  if (!list_dir()) return;
  CHECK(bitmap_covers(), "allocation bitmap misses a live chain %s", g_where);
  /* 40 later creates */
  for (i = 0; i < 40; i++) {
    char nm[96]; unsigned char b[24];
    snprintf(nm, sizeof nm, DIRP "/late%02u", i); pat(b, 24, 200u + i);
    if (!wr(nm, b, 24)) { CHECK(0, "later create %u failed %s", i, g_where); break; }
  }
  if (!list_dir()) { CHECK(0, "readdir after creates %s", g_where); return; }
  for (i = 0; i < 40; i++) { char nm[48], p2[96]; unsigned char b[24]; snprintf(nm, sizeof nm, "late%02u", i); pat(b, 24, 200u + i); dpath(p2, nm);
    CHECK(count_name(nm) == 1 && holds(p2, b, 24), "later file %u lost %s", i, g_where); }
  for (i = 0; i < g_nd; i++) CHECK(count_name(g_dname[i]) == 1, "dummy hidden after later creates %s", g_where);
}


/* ---- sets torn by an OLDER writer (stock FatFs wrote the 0x85 first): a broken set is skipped, never aborts the scan ---- */
static unsigned long n_legacy = 0;
static void legacy(Cfg* c, unsigned poke) {
  unsigned i; XcheckReport r; char pth[96];
  c->op = OP_UNLINK;
  if (!build(c)) { printf("FAIL: legacy build\n"); fails++; return; }
  if (poke == 3) (void)f_unlink(DIRP "/zz_nbr");
  knobs_off(); remount();
  if (!dir_sectors()) { CHECK(0, "legacy: no dir sectors"); return; }
  { unsigned char* e = (unsigned char*)dir_entry(c->p);
    if (!e || e[0] != 0x85) { CHECK(0, "legacy: target primary not at slot %u", c->p); return; }
    if (poke == 0) ((unsigned char*)dir_entry(c->p + 1))[0] = 0x40;
    if (poke == 1) ((unsigned char*)dir_entry(c->p + 1))[0] = 0x85;
    if (poke == 2) ((unsigned char*)dir_entry(c->p + nents(c->L) - 1))[0] = 0x41;
    if (poke == 3) { unsigned q; for (q = 1; q < nents(c->L); q++) memset((unsigned char*)dir_entry(c->p + q), 0, 32); } }
  remount();
  snprintf(g_where, sizeof g_where, "[legacy poke=%u cs=%u frag=%u B=%u j=%u L=%u]", poke, c->cs, c->frag, c->B, c->j, c->L);
  xcheck_fs(&g_fs, &r, NULL);
  CHECK(r.errors == 0, "legacy: xcheck '%s' %s", r.first, g_where);
  CHECK(list_dir(), "legacy: readdir aborted on a broken set %s", g_where);
  for (i = 0; i < g_nd; i++) { pat(s_pat, g_dsz[i], 100u + i); dpath(pth, g_dname[i]); CHECK(count_name(g_dname[i]) == 1 && holds(pth, s_pat, g_dsz[i]), "legacy: dummy '%s' lost %s", g_dname[i], g_where); }
  if (poke != 3) { pat(s_pat, 30, 7); CHECK(count_name("zz_nbr") == 1 && holds(DIRP "/zz_nbr", s_pat, 30), "legacy: neighbour after the broken set lost %s", g_where); }
  { FILINFO fi; CHECK(f_stat(DIRP "/zz_nbr", &fi) == (poke == 3 ? FR_NO_FILE : FR_OK), "legacy: f_stat of the neighbour %s", g_where); }
  for (i = 0; i < 40; i++) { char nm[96]; unsigned char b[24]; snprintf(nm, sizeof nm, DIRP "/late%02u", i); pat(b, 24, 200u + i); CHECK(wr(nm, b, 24), "legacy: later create %u failed %s", i, g_where); }
  CHECK(list_dir(), "legacy: readdir after creates %s", g_where);
  for (i = 0; i < 40; i++) { char nm[48]; snprintf(nm, sizeof nm, "late%02u", i); CHECK(count_name(nm) == 1, "legacy: later file %u not listed %s", i, g_where); }
  n_legacy++;
}


/* ---- P470-FF2 D1: a FAT-chained folder whose last cluster is the last entry of a FAT sector (cluster 127, 512 B FAT sectors).
 * The create that stretches the folder into 128 writes 127->128 and 128's EOC in two different FAT sectors; the EOC must be on
 * the card first. Cut at every write (torn 0 and 256), then 40 later creates in the folder must succeed. */
/* tear offsets: bytes of the torn sector that still land (P470-FF2 D2: not only 0 and 256 -- a 32 B entry can sit on either side of any of them) */
static const int TEARS[5] = { 0, 128, 224, 256, 384 };
#define NTEAR 5
static unsigned long n_fatsec = 0;
static DWORD fat_at(DWORD c) { unsigned char* f = rd_sector((unsigned)g_fs.fatbase + (unsigned)(c * 4 / 512)); unsigned o = (c * 4) % 512; return f[o] | (f[o+1] << 8) | (f[o+2] << 16) | ((DWORD)f[o+3] << 24); }
static int fatsec_build(unsigned fill_to, unsigned detect, int pre) {   /* filler up to cluster fill_to; leaves the volume one create short of the one that allocates cluster `detect` to /d */
  FIL f; UINT bw; unsigned i; unsigned char b[512]; char nm[96];
  if (!mkvol(512)) { return 0; }
  if (f_mkdir(DIRP) != FR_OK) return 0;
  if (!wr(DIRP "/data1", (pat(b, 512, 3), b), 512)) return 0;            /* the folder's next stretch must fragment */
  if (pre) {                                                               /* the folder is ALREADY FAT-chained (its first stretch done) before the filler runs */
    DIR dd; DWORD sc;
    if (f_opendir(&dd, DIRP) != FR_OK) return 0;
    sc = dd.obj.sclust;
    for (i = 0; i < 60 && fat_at(sc) == 0; i++) { snprintf(nm, sizeof nm, DIRP "/p%08u", i); if (!wr(nm, NULL, 0)) return 0; }
    if (fat_at(sc) == 0) return 0;
  }
  if (f_open(&f, "/filler", FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  pat(b, 512, 5);
  for (i = 0; i < 400 && g_fs.last_clst < fill_to; i++) if (f_write(&f, b, 512, &bw) != FR_OK || bw != 512) { f_close(&f); return 0; }
  if (f_close(&f) != FR_OK || g_fs.last_clst != fill_to) { return 0; }
  for (i = 0; i < 400; i++) {                                              /* grow /d until the next create stretches into stretch_to */
    snprintf(nm, sizeof nm, DIRP "/g%08u", i);
    rd_snapshot(); rd_writes = 0;
    if (!wr(nm, NULL, 0)) { return 0; }
    if (fat_at(detect) != 0) { rd_restore(); return 1; }   /* this create reached stretch_to+1 */
    if (i > 390) { return 0; }
  }
  return 0;
}
static void fatsec_probe(unsigned fill_to, unsigned detect, int pre) {
  long W, k; int tear; unsigned i; XcheckReport r; char nm[96];
  if (!fatsec_build(fill_to, detect, pre)) { printf("FAIL: fatsec build\n"); fails++; return; }
  { unsigned long w0; knobs_off(); rd_snapshot(); w0 = rd_writes = 0; (void)w0;
    { char n2[96]; snprintf(n2, sizeof n2, DIRP "/g%08u", 999u); (void)wr(n2, NULL, 0); } W = (long)rd_writes; }
  if (W < 1) { printf("FAIL: fatsec op wrote nothing\n"); fails++; return; }
  for (tear = 0; tear < NTEAR; tear++) for (k = 0; k <= W; k++) {
    rd_restore(); knobs_off(); remount();
    rd_cut_sectors = k; rd_cut_torn = TEARS[tear];
    snprintf(nm, sizeof nm, DIRP "/g%08u", 999u); (void)wr(nm, NULL, 0);
    knobs_off(); snprintf(g_where, sizeof g_where, "[fatsec fill=%u new=%u k=%ld tear=%d]", fill_to, detect, k, TEARS[tear]);
    if (!remount()) { CHECK(0, "remount %s", g_where); continue; }
    xcheck_fs(&g_fs, &r, NULL);
    CHECK(r.errors == 0, "fatsec xcheck '%s' %s", r.first, g_where);
    for (i = 0; i < 40; i++) { unsigned char b[24]; snprintf(nm, sizeof nm, DIRP "/late%02u", i); pat(b, 24, 200u + i);
      if (!wr(nm, b, 24)) { CHECK(0, "fatsec later create %u failed %s", i, g_where); break; } }
    n_fatsec++;
  }
}


/* ---- P470-FF2 D2: a rename whose old and new sets share ONE sector (cs 2048). Before D2 a single-sector new set was written
 * live (0x85) in the same write as the old set's removal, so a sub-sector tear could lose both names. ---- */
static unsigned long n_samesec = 0;
static void samesec_probe(void) {
  long W, k; unsigned t, i; char nm[48], a[96], b[96]; unsigned char d[60];
  if (!mkvol(2048) || f_mkdir(DIRP) != FR_OK) { printf("FAIL: samesec build\n"); fails++; return; }
  tname(nm, 11, 'A'); dpath(a, nm); pat(d, 60, 7);
  if (!wr(a, d, 60)) { printf("FAIL: samesec seed\n"); fails++; return; }
  tname(nm, 35, 'D'); dpath(b, nm); pat(s_pat, 40, 9);
  if (!wr(b, s_pat, 40)) { printf("FAIL: samesec dummy\n"); fails++; return; }
  tname(nm, 11, 'B'); dpath(b, nm);
  knobs_off(); remount(); rd_snapshot(); rd_writes = 0; (void)f_rename(a, b); W = (long)rd_writes;
  if (W < 1) { printf("FAIL: samesec rename wrote nothing\n"); fails++; return; }
  for (t = 0; t < NTEAR; t++) for (k = 0; k <= W; k++) {
    unsigned char dd[60]; int ha, hb;
    rd_restore(); knobs_off(); remount();
    rd_cut_sectors = k; rd_cut_torn = TEARS[t];
    (void)f_rename(a, b);
    knobs_off(); snprintf(g_where, sizeof g_where, "[samesec k=%ld tear=%d]", k, TEARS[t]);
    if (!remount()) { CHECK(0, "remount %s", g_where); continue; }
    pat(dd, 60, 7); ha = holds(a, dd, 60); hb = holds(b, dd, 60);
    CHECK(ha || hb, "samesec BOTH NAMES LOST %s", g_where);
    (void)i; n_samesec++;
  }
}

static unsigned long sweep(Cfg* c) {
  long W, k; int tear; unsigned long runs = 0;
  if (!build(c)) { printf("FAIL: build %s cs=%u frag=%u B=%u j=%u L=%u\n", op_name[c->op], c->cs, c->frag, c->B, c->j, c->L); fails++; return 0; }
  rd_snapshot();
  rd_writes = 0; do_op(c); W = (long)rd_writes; g_W = W;
  if (W < 1) { printf("FAIL: op wrote nothing %s tgt=%s nd=%u p=%u\n", op_name[c->op], c->tgt, g_nd, c->p); fails++; return 0; }
  for (tear = 0; tear < NTEAR; tear++) {
    for (k = 0; k <= W; k++) {
      rd_restore(); knobs_off(); remount();
      if (c->op == OP_SF) { sf_remount_session_reset(); sf_alias_heal_session_reset(); }
      rd_cut_sectors = k; rd_cut_torn = TEARS[tear];
      do_op(c);
      if (rd_cut_fired) n_cut_fired++;
      raw_scan(c->op);
      if (getenv("TEAR_DUMP") && (k == 3 || k == W)) { unsigned q; unsigned char* fb = rd_sector((unsigned)g_fs.fatbase); printf("k=%ld fat(csize %u fatbase %lu db %lu):", k, g_fs.csize, (unsigned long)g_fs.fatbase, (unsigned long)g_fs.database); for (q = 2; q < 46; q++) printf(" %u:%x", q, (unsigned)(fb[q*4]|(fb[q*4+1]<<8)|(fb[q*4+2]<<16)|((unsigned)fb[q*4+3]<<24))); printf("\n"); { DIR dd; f_opendir(&dd, DIRP); printf("dir sclust %u stat %u objsize %lu\n", (unsigned)dd.obj.sclust, dd.obj.stat, (unsigned long)dd.obj.objsize); } }
      if (getenv("TEAR_TRACE")) { unsigned ch2[64], n2 = rd_changed(ch2, 64), q; printf("k=%ld tear=%d changed:", k, tear); for (q = 0; q < n2 && q < 64; q++) printf(" %u", ch2[q]); printf("\n"); }
      oracle(c, k, TEARS[tear]);
      runs++; op_runs[c->op]++;
    }
  }
  n_runs += runs;
  return runs;
}

int main(void) {
  static const unsigned CS[2] = { 512, 2048 };
  static const unsigned LL[3] = { 11, 20, 35 };
  unsigned cs, fr, bi, li, j, op;
  static const unsigned BB[2] = { 16, 64 };
  for (op = 0; op < NOP; op++) {
    for (cs = 0; cs < 2; cs++) for (fr = 0; fr < 2; fr++) for (bi = 0; bi < 2; bi++) {
      unsigned nl = (op == OP_SF) ? 1 : 3;
      for (li = 0; li < nl; li++) {
        unsigned L = (op == OP_SF) ? 11 : LL[li], maxj = (op == OP_SF) ? 5 : nents(L) - 1;
        for (j = 1; j <= maxj; j++) {
          Cfg c; memset(&c, 0, sizeof c);
          if (getenv("TEAR_ONLY")) { unsigned o_, a_, b_, c_, d_, e_; if (sscanf(getenv("TEAR_ONLY"), "%u,%u,%u,%u,%u,%u", &o_, &a_, &b_, &c_, &d_, &e_) == 6 && !(o_ == op && a_ == cs && b_ == fr && c_ == bi && d_ == li && e_ == j)) continue; }
          c.cs = CS[cs]; c.frag = fr; c.B = BB[bi]; c.j = j; c.L = L; c.op = op;
          (void)sweep(&c);
        }
      }
    }
    printf("op %-18s runs %lu orphan-after-cut %lu setsum-mismatch-after-cut %lu\n", op_name[op], op_runs[op], op_orphan[op], op_mismatch[op]);
  }
  { unsigned poke; for (cs = 0; cs < 2; cs++) for (fr = 0; fr < 2; fr++) for (bi = 0; bi < 2; bi++) for (li = 0; li < 3; li++) for (j = 1; j < nents(LL[li]); j++) for (poke = 0; poke < 4; poke++) {
    Cfg c; memset(&c, 0, sizeof c); c.cs = CS[cs]; c.frag = fr; c.B = BB[bi]; c.j = j; c.L = LL[li]; legacy(&c, poke); } }
  samesec_probe(); printf("samesec rename probe: %lu cut cases\n", n_samesec);
  fatsec_probe(126, 128, 0); printf("fatsec probe (FAT-chained folder, 127 -> 128 across a FAT sector end): %lu cut cases so far\n", n_fatsec);
  fatsec_probe(63, 64, 1); printf("fatsec probe (new fragment link in a FAT sector's first 256 B, its EOC in the second): %lu cut cases total\n", n_fatsec);
  printf("legacy torn sets (older writer): %lu cases\n", n_legacy);
  /* coverage: the sweep must have reached the windows it claims to cover */
  CHECK(n_cut_fired > 1000, "cuts fired only %lu times", n_cut_fired);
  CHECK(op_orphan[OP_CREATE] > 0 && op_orphan[OP_RENAME] > 0, "no create/rename cut ever left an orphan secondary");
  CHECK(op_mismatch[OP_UPDATE] > 0, "no close-update cut ever left a SetSum mismatch (the update hole was never reached)");
  CHECK(n_crosslink > 0, "no rename/sf cut ever left a cross-link");
  printf("host_ff_xdir_tear: %lu cut cases, %lu cuts fired, %lu orphan states, %lu mismatch states, %lu cross-link states\n", n_runs, n_cut_fired, n_orphan, n_mismatch, n_crosslink);
  if (fails) { unsigned q; for (q = 0; q < 24 && g_cat[q][0]; q++) printf("  %6u x %s\n", g_catn[q], g_cat[q]); printf("host_ff_xdir_tear: %d FAILED\n", fails); return 1; }
  printf("host_ff_xdir_tear: all passed\n");
  return 0;
}
