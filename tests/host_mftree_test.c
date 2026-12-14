/* source/mf_tree.c -- the B518-A other-saves tree walk + labels, over the REAL lib/fatfs on a RAM disk.
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unknown-pragmas -DFF_USE_MKFS=1 -I tests/hostfat -I lib/fatfs -I source tests/host_mftree_test.c \
 *      source/mf_tree.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hmftree && /tmp/hmftree
 *
 * WHAT. The Mirage finder lists every other Gen-3 save on the card: the open save's folder (R3, flat), /SAVER (R2,
 * flat), then /torii/saves (R1, recursive to 5 levels). Each case builds a card, runs mft_step to DONE and compares
 * the EXACT list (order, labels, tick). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "diskio.h"
#include "mf_tree.h"
#include "ramdisk.h"

static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static FATFS s_fs;
static BYTE s_work[FF_MAX_SS * 2];
static MftWalk W;
static MftList L;
static int g_calls;
static unsigned char s_buf[131072];

static void card(void) {
  MKFS_PARM opt = { FM_FAT, 1, 1, 0, 0 };
  f_mount(0, "", 0);
  rd_init(16384);                               /* 8 MB */
  CHECK(f_mkfs("", &opt, s_work, sizeof s_work) == FR_OK, "f_mkfs");
  CHECK(f_mount(&s_fs, "", 1) == FR_OK, "f_mount");
}

static void mkdirp(const char* path) {
  char b[256];
  size_t n = strlen(path);
  memcpy(b, path, n + 1);
  for (size_t i = 1; i < n; i++) if (b[i] == '/') { b[i] = 0; f_mkdir(b); b[i] = '/'; }
  f_mkdir(b);
}

/* A save file at path: size bytes, the Gen-3 signature at sector 0 (sig 0), sector 14 (sig 14) or nowhere (-1). */
static void put(const char* path, unsigned size, int sig) {
  char d[256];
  FIL f; UINT bw = 0;
  const char* sl = strrchr(path, '/');
  if (sl && sl != path) { memcpy(d, path, (size_t)(sl - path)); d[sl - path] = 0; mkdirp(d); }
  for (unsigned i = 0; i < sizeof s_buf; i++) s_buf[i] = (unsigned char)(i * 7u + 3u);
  if (sig >= 0) {
    unsigned o = (unsigned)sig * 4096u + 0xFF8u;
    s_buf[o] = 0x25; s_buf[o + 1] = 0x20; s_buf[o + 2] = 0x01; s_buf[o + 3] = 0x08;
  }
  CHECK(f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK, "open %s", path);
  CHECK(f_write(&f, s_buf, size, &bw) == FR_OK && bw == size, "write %s", path);
  CHECK(f_close(&f) == FR_OK, "close %s", path);
}
static void save(const char* path) { put(path, 131072u, 0); }

/* FF_USE_CHMOD is 0 in the shipped config, so edit the directory entry of the 8.3 folder `sfn` (11 bytes, space
 * padded) on the RAM disk the way a card could carry it, then remount. mode 0: set AM_HID; mode 1: a start cluster far
 * past the volume (f_opendir then fails). */
static void patch_dir(const char* sfn, int mode) {
  static BYTE sec[512];
  int hit = 0;
  f_mount(0, "", 0);
  for (DWORD s = 0; s < 16384u; s++) {
    if (disk_read(0, sec, s, 1) != RES_OK) break;
    for (unsigned o = 0; o < 512u; o += 32u) {
      if (memcmp(sec + o, sfn, 11) == 0 && (sec[o + 11] & AM_DIR)) {
        if (mode == 0) sec[o + 11] |= AM_HID;
        else { sec[o + 20] = 0; sec[o + 21] = 0; sec[o + 26] = 0xFF; sec[o + 27] = 0x7F; }
        CHECK(disk_write(0, sec, s, 1) == RES_OK, "patch_dir: write");
        hit++;
      }
    }
  }
  CHECK(hit == 1, "patch_dir: %d entries patched", hit);
  CHECK(f_mount(&s_fs, "", 1) == FR_OK, "patch_dir: remount");
}
static void hide(const char* sfn) { patch_dir(sfn, 0); }

static void run(const char* open_path) {
  unsigned long w0 = rd_writes, c0 = rd_write_calls;
  mft_begin(&W, &L, open_path);
  g_calls = 0;
  while (g_calls < 20000 && mft_step(&W, &L) == MFT_MORE) g_calls++;
  CHECK(g_calls < 20000, "walk did not end");
  CHECK(L.listed == 1, "listed");
  CHECK(rd_writes == w0 && rd_write_calls == c0, "the walk wrote to the card (%lu sectors, %lu calls)", rd_writes - w0, rd_write_calls - c0);
}

static void expect(const char* name, const char* const* p, int n) {
  CHECK(L.n == n, "%s: n = %d, want %d", name, L.n, n);
  for (int i = 0; i < n && i < (int)L.n; i++) {
    const char* g = mft_path(&L, i);
    CHECK(g && strcmp(g, p[i]) == 0, "%s: [%d] = '%s', want '%s'", name, i, g ? g : "(null)", p[i]);
  }
  CHECK(mft_path(&L, (int)L.n) == NULL && mft_path(&L, -1) == NULL, "%s: out-of-range path not NULL", name);
}

static void expect_label(int i, const char* want) {
  char o[40];
  mft_label(&L, i, 14, o);
  CHECK(strcmp(o, want) == 0, "label[%d] = '%s', want '%s'", i, o, want);
}

static void t_torii(void) {
  card();
  save("/torii/saves/GBA/Pokemon/Pokemon - Emerald Version (USA).gba/Main.sav");
  save("/torii/saves/GBA/Pokemon/Pokemon - Emerald Version (USA).gba/Slot2.sav");
  put("/torii/saves/GBA/Pokemon/Pokemon - FireRed Version (USA).gba/Main.sav", 131072u, 14);   /* sector 14 */
  save("/torii/saves/torii/nor/x/Main.sav");
  put("/torii/saves/GBA/Pokemon/Pokemon - Emerald Version (USA).gba/game.ini", 600u, -1);
  save("/torii/backups/GBA/Emerald.gba/Main.sav");
  save("/torii/trash/GBA/Emerald.gba/Main.sav");
  run("/GBA/Pokemon/Emerald.sav");
  static const char* const want[] = {
    "/torii/saves/GBA/Pokemon/Pokemon - Emerald Version (USA).gba/Main.sav",
    "/torii/saves/GBA/Pokemon/Pokemon - Emerald Version (USA).gba/Slot2.sav",
    "/torii/saves/GBA/Pokemon/Pokemon - FireRed Version (USA).gba/Main.sav",
    "/torii/saves/torii/nor/x/Main.sav" };
  expect("torii", want, 4);
  CHECK(L.tick == 0xFu && !L.full && L.too_long == 0, "torii: tick %08x full %d too_long %d", (unsigned)L.tick, L.full, L.too_long);
  expect_label(0, "Emerald Main"); expect_label(1, "Emerald Slot2"); expect_label(2, "FireRed Main"); expect_label(3, "x Main");
}

static void t_skips(void) {
  card();
  save("/torii/saves/ok/Main.sav");
  put("/torii/saves/small/Main.sav", 0x10000u, 0);        /* 64 KB: a Game Boy sized file */
  put("/torii/saves/nosig/Main.sav", 131072u, -1);        /* 128 KB without the signature */
  save("/torii/saves/dot/._Main.sav");
  save("/torii/saves/hid/Main.sav");
  hide("HID        ");
  save("/torii/saves/.dotdir/Main.sav");
  save("/torii/saves/a/b/c/d/e/lvl5.sav");                /* the folder e is level 5: listed */
  save("/torii/saves/a/b/c/d/e/f/lvl6.sav");              /* level 6: never descended */
  save("/torii/saves/game.gbc/Main.sav");
  save("/torii/saves/game.GB/Main.sav");
  run("");
  static const char* const want[] = {
    "/torii/saves/a/b/c/d/e/lvl5.sav", "/torii/saves/ok/Main.sav" };
  expect("skips", want, 2);
  CHECK(L.tick == 3u, "skips tick %u", (unsigned)L.tick);
}

static void many(int n) {
  char p[64];
  card();
  for (int i = 0; i < n; i++) { snprintf(p, sizeof p, "/torii/saves/g%02d/Main.sav", i); put(p, 0x1C000u, 0); }
}

static void t_full(void) {
  many(40);
  run("");
  CHECK(L.n == 32 && L.full == 1 && L.tick == 0xFFFFFFFFu, "40: n %d full %d tick %08x", L.n, L.full, (unsigned)L.tick);
  for (int i = 0; i < 32; i++) for (int j = i + 1; j < 32; j++) CHECK(strcmp(mft_path(&L, i), mft_path(&L, j)) != 0, "40: dup path");
  many(32);
  run("");
  CHECK(L.n == 32 && !L.full && L.tick == 0xFFFFFFFFu, "32: n %d full %d tick %08x", L.n, L.full, (unsigned)L.tick);
  many(33);
  run("");
  CHECK(L.n == 32 && L.full == 1 && L.tick == 0xFFFFFFFFu, "33: n %d full %d (the refused 33rd sets full)", L.n, L.full);
  many(31);
  run("");
  CHECK(L.n == 31 && L.full == 0 && L.tick == 0x7FFFFFFFu, "31: n %d full %d tick %08x", L.n, L.full, (unsigned)L.tick);
}

static void t_toolong(void) {
  char a[64], p[400];
  card();
  memset(a, 'q', 60); a[60] = 0;
  snprintf(p, sizeof p, "/torii/saves/%s/%s/%s/x.sav", a, a, a);
  save(p);
  save("/torii/saves/ok/Main.sav");
  run("");
  CHECK(L.too_long == 1 && L.n == 1, "too long: too_long %d n %d", L.too_long, L.n);
}

static void t_open_save(void) {
  card();
  save("/SAVER/Emerald.sav"); save("/SAVER/Ruby.sav");
  run("/SAVER/EMERALD.SAV");
  static const char* const w1[] = { "/SAVER/Ruby.sav" };
  expect("open ci", w1, 1);
  card();
  save("/torii/saves/g1/Main.sav"); save("/torii/saves/g1/Slot2.sav"); save("/torii/saves/g2/Main.sav");
  run("/torii/saves/g1/Main.sav");
  static const char* const w2[] = { "/torii/saves/g1/Slot2.sav", "/torii/saves/g2/Main.sav" };
  expect("open in torii", w2, 2);
}

/* F2: the open save's own folder is never walked when it sits under /torii/backups or /torii/trash. */
static void t_no_backups(void) {
  card();
  save("/torii/backups/GBA/Emerald.gba/Main.sav"); save("/torii/backups/GBA/Emerald.gba/Main.1.sav");
  run("/torii/backups/GBA/Emerald.gba/Main.sav");
  CHECK(L.n == 0, "open in backups: n %d (a sibling backup copy was listed)", L.n);
  card();
  save("/torii/trash/GBA/Emerald.gba/Main.sav"); save("/torii/trash/GBA/Emerald.gba/Main.1.sav");
  run("/TORII/Trash/GBA/Emerald.gba/Main.sav");
  CHECK(L.n == 0, "open in trash: n %d", L.n);
  card();                                                /* /torii/backupsX is a different folder: still walked */
  save("/torii/backupsX/Main.sav"); save("/torii/backupsX/Slot2.sav");
  run("/torii/backupsX/Main.sav");
  CHECK(L.n == 1, "open in backupsX: n %d, want 1 (the prefix must end at a '/')", L.n);
  card();                                                /* a save under /torii/saves still lists its siblings */
  save("/torii/saves/g1/Main.sav"); save("/torii/saves/g1/Slot2.sav");
  save("/torii/backups/g1/Main.sav");
  run("/torii/saves/g1/Main.sav");
  CHECK(L.n == 1 && strcmp(mft_path(&L, 0), "/torii/saves/g1/Slot2.sav") == 0, "saves open: n %d", L.n);
}

static void t_starvation(void) {
  many(40);
  save("/SAVER/A.sav"); save("/SAVER/B.sav");
  run("");
  int a = 0, b = 0;
  for (int i = 0; i < (int)L.n; i++) { if (!strcmp(mft_path(&L, i), "/SAVER/A.sav")) a++; if (!strcmp(mft_path(&L, i), "/SAVER/B.sav")) b++; }
  CHECK(L.n == 32 && L.full && a == 1 && b == 1, "starvation: n %d a %d b %d", L.n, a, b);
}

static void junk(const char* dir, int n) {
  char p[64];
  FIL f;
  mkdirp(dir);
  for (int i = 0; i < n; i++) {
    snprintf(p, sizeof p, "%s/F%04d.TXT", dir, i);
    if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { CHECK(0, "junk %s", p); return; }
    f_close(&f);
  }
}

static void t_bounded(void) {
  card();
  junk("/SAVER", 5000);
  save("/SAVER/zz.sav");
  junk("/torii/saves", 5000);
  save("/torii/saves/zz.sav");
  save("/torii/saves/aa/Main.sav");
  run("");
  CHECK(L.n == 0, "bounded: n %d (the saves sit past the read caps)", L.n);
  CHECK(L.full == 1, "bounded: a cap hit must set full (the screen says the search stopped early)");
  CHECK(g_calls < 1000, "bounded: %d calls", g_calls);
}

/* F1: the folder cap and the depth cap are shown, never silent. */
static void t_caps_flag(void) {
  char p[64];
  card();
  for (int i = 0; i < 70; i++) { snprintf(p, sizeof p, "/torii/saves/d%02d", i); mkdirp(p); }
  save("/torii/saves/zEmerald/Main.sav");
  run("");
  CHECK(L.n == 0 && L.full == 1, "70 folders: n %d full %d (the 64-folder cap must set full)", L.n, L.full);
  card();
  save("/torii/saves/a/b/c/d/e/f/lvl6.sav");
  run("");
  CHECK(L.n == 0 && L.full == 1, "depth 6: n %d full %d (the depth cap must set full)", L.n, L.full);
  card();
  save("/torii/saves/a/b/c/d/e/lvl5.sav");              /* the cap is not hit: no flag */
  run("");
  CHECK(L.n == 1 && L.full == 0, "depth 5: n %d full %d", L.n, L.full);
  card();
  junk("/SAVER", 600);                                   /* a flat root past 512 reads */
  run("");
  CHECK(L.full == 1, "flat budget: full %d (512 reads then stop)", L.full);
}

/* F7: the per-root flat budget is 512 readdir calls: a save listed after 600 entries of junk is not reached. */
static void t_flat_budget(void) {
  card();
  junk("/SAVER", 600);
  save("/SAVER/late.sav");
  run("");
  CHECK(L.n == 0 && L.full == 1, "flat 600: n %d full %d (the save sits past 512 reads)", L.n, L.full);
  card();
  junk("/SAVER", 400);
  save("/SAVER/early.sav");
  run("");
  CHECK(L.n == 1 && L.full == 0, "flat 400: n %d full %d (the save sits inside 512 reads)", L.n, L.full);
}

/* F7: the path-length gate. "/SAVER/" is 7 bytes; MFT_PATH is 200, so a name of 192 fits (path 199) and 193 does not. */
static void t_fit_boundary(void) {
  char nm[260], p[300];
  card();
  memset(nm, 'n', 188); nm[188] = 0;                     /* + ".sav" = 192 */
  snprintf(p, sizeof p, "/SAVER/%s.sav", nm);
  save(p);
  run("");
  CHECK(L.n == 1 && L.too_long == 0 && strlen(mft_path(&L, 0)) == 199, "fit 199: n %d too_long %d", L.n, L.too_long);
  card();
  memset(nm, 'n', 189); nm[189] = 0;                     /* + ".sav" = 193 */
  snprintf(p, sizeof p, "/SAVER/%s.sav", nm);
  save(p);
  run("");
  CHECK(L.n == 0 && L.too_long == 1, "fit 200: n %d too_long %d (a 200 byte path must be refused)", L.n, L.too_long);
  CHECK(W.dir[MFT_PATH - 1u] == 0, "fit 200: the dir buffer end is intact");
}

/* F7: a read fault on any single sector never lists the no-signature save, never leaves a DIR open and never writes. */
static void t_read_faults(void) {
  static const char* const ok_paths[] = { "/SAVER/a.sav", "/SAVER/c.sav" };
  int base, hurt = 0, tripped = 0;
  card();
  save("/SAVER/a.sav");
  put("/SAVER/b.sav", 131072u, -1);                      /* no signature anywhere: must never be listed */
  put("/SAVER/c.sav", 131072u, 14);
  run("");
  base = L.n;
  CHECK(base == 2, "faults: baseline n %d", base);
  for (long k = 0; k < 120; k++) {
    f_mount(0, "", 0);
    CHECK(f_mount(&s_fs, "", 1) == FR_OK, "faults: remount");
    rd_fail_read_at = k;
    run("");
    if (rd_fail_read_at < 0) tripped++;                  /* the one failure fired */
    rd_fail_read_at = -1;
    if (L.n < base) hurt++;
    for (int i = 0; i < L.n; i++) {
      const char* g = mft_path(&L, i);
      CHECK(g && (strcmp(g, ok_paths[0]) == 0 || strcmp(g, ok_paths[1]) == 0), "faults k=%ld: listed '%s'", k, g ? g : "(null)");
    }
    CHECK(W.depth == 0, "faults k=%ld: %d DIR still open", k, W.depth);
  }
  CHECK(tripped >= 20 && hurt >= 1, "faults: only %d reads failed, %d runs lost an entry (the sweep must bite)", tripped, hurt);
}

static void t_badfolder(void) {
  card();
  mkdirp("/torii/saves/bad");
  save("/torii/saves/ok/Main.sav");
  patch_dir("BAD        ", 1);
  DIR probe;
  CHECK(f_opendir(&probe, "/torii/saves/bad") != FR_OK, "badfolder: the corrupt folder still opens");
  run("");
  static const char* const w[] = { "/torii/saves/ok/Main.sav" };
  expect("bad folder skipped, walk goes on", w, 1);
}

/* 25 saves under ~140 byte paths: the 3,072 B pool fills before the 32nd entry. */
static void t_pool(void) {
  char a[128], p[300];
  card();
  for (int i = 0; i < 25; i++) {
    memset(a, 'a' + (i % 26), 120); a[120] = 0;
    snprintf(p, sizeof p, "/torii/saves/%s/Main.sav", a);
    put(p, 0x1C000u, 0);
  }
  run("");
  CHECK(L.n >= 20 && L.n < 25 && L.full == 1, "pool: n %d full %d", L.n, L.full);
  CHECK(L.tick == ((1u << L.n) - 1u), "pool: tick %08x", (unsigned)L.tick);
  for (int i = 0; i < L.n; i++) CHECK(strlen(mft_path(&L, i)) == 142, "pool: entry %d intact", i);
}

static void t_dirs_and_missing(void) {
  card();
  mkdirp("/SAVER/x.sav");
  save("/SAVER/ok.sav");
  run("");
  static const char* const w[] = { "/SAVER/ok.sav" };
  expect("x.sav folder", w, 1);
  card();
  run(NULL);
  CHECK(L.n == 0 && L.tick == 0 && L.listed == 1 && !L.full, "missing roots: n %d tick %u", L.n, (unsigned)L.tick);
  CHECK(mft_step(&W, &L) == MFT_DONE, "step after DONE");
}

static void t_abort(void) {
  card();
  save("/torii/saves/a/b/c/Main.sav"); save("/torii/saves/a/b/Slot2.sav"); save("/torii/saves/z/Main.sav");
  mft_begin(&W, &L, "");
  int s = 0;
  while (s < 100 && !(W.root == 2 && W.depth >= 3)) { CHECK(mft_step(&W, &L) == MFT_MORE, "abort: ended early"); s++; }
  CHECK(W.depth >= 3, "abort: not deep (depth %d root %d)", W.depth, W.root);
  mft_abort(&W);
  CHECK(L.listed == 0 && W.depth == 0, "abort: listed %d depth %d", L.listed, W.depth);
  for (int i = 0; i < MFT_DEPTH; i++) CHECK(W.d[i].obj.fs == NULL, "abort: DIR %d still open", i);
  CHECK(mft_step(&W, &L) == MFT_DONE && L.listed == 0, "abort: step publishes a list");
  MKFS_PARM opt = { FM_FAT, 1, 1, 0, 0 };
  CHECK(f_mount(0, "", 0) == FR_OK, "abort: unmount");
  CHECK(f_mkfs("", &opt, s_work, sizeof s_work) == FR_OK, "abort: mkfs after abort");
}

static void t_dup(void) {
  card();
  save("/torii/saves/GBA/Pokemon - Emerald Version (USA).gba/Main.sav");
  save("/torii/saves/GBA/Pokemon - Emerald Version (Japan).gba/Main.sav");
  run("");
  CHECK(L.n == 2 && L.dup[0] == 0 && L.dup[1] == 2, "dup: n %d dup %d %d", L.n, L.dup[0], L.dup[1]);
  expect_label(0, "Emerald Main"); expect_label(1, "Emerald Main 2");
  /* equal sort labels keep the discovery order (a stable sort), so " 2" goes to the later-found save */
  static const char* const want[] = {
    "/torii/saves/GBA/Pokemon - Emerald Version (USA).gba/Main.sav",
    "/torii/saves/GBA/Pokemon - Emerald Version (Japan).gba/Main.sav" };
  expect("dup order", want, 2);
}

static void lab(const char* path, unsigned cap, const char* want) {
  char o[64];
  memset(o, 'Z', sizeof o);
  mft_label_path(path, cap, o);
  CHECK(strcmp(o, want) == 0 && strlen(o) <= cap, "label(%s, %u) = '%s', want '%s'", path, cap, o, want);
}

static void t_labels(void) {
  lab("/SAVER/Pokemon - Ruby Version (USA, Europe) (Rev 2).sav", 14, "Ruby");
  lab("/GBA/Pokemon/Pokemon - Emerald Version (USA).Slot2.sav", 14, "Emerald Slot2");
  lab("/GBA/Emerald v1.4.sav", 14, "Emerald v1.4");
  lab("/torii/saves/GBA/Emerald Express v2.gba/Nuzlocke.sav", 14, "Emerald Nuzloc");
  lab("/torii/saves/GBA/Emerald Express v2.gba/Nuzlocke.sav", 24, "Emerald Express v Nuzloc");
  lab("/torii/saves/GBA/Pok\xC3\xA9mon - Sapphire [!].agb/Main.sav", 14, "Sapphire Main");
  lab("/torii/saves/GBA/Emerald.GBA/Main.sav", 14, "Emerald Main");     /* the ROM extension goes (ci) */
  lab("/torii/saves/GBA/Sapphire.agb/Main.sav", 14, "Sapphire Main");
  lab("/torii/saves/GBA/Ruby.bin/Slot2.sav", 14, "Ruby Slot2");
  lab("/torii/saves/Main.sav", 14, "Main");                            /* no folder: the plain rule */
  lab("/SAVER/Caf\xC3\xA9 Red.sav", 14, "Caf? Red");
  lab("/SAVER/Pokemon Leaf Green.sav", 14, "Leaf Green");
  lab("/SAVER/Pokemon - Emerald Version.sav", 14, "Emerald");
  lab("/SAVER/Pokemon - Emerald.Hardcore7.sav", 14, "Emerald Hardco");
  lab("/SAVER/Pokemon - Emerald.Hardcore7.sav", 3, "Har");
  lab("", 14, "");
  char o[8];
  mft_label(&L, 99, 14, o);
  CHECK(o[0] == 0, "label of a missing index");
  char d[8];
  mft_dirname("/a/b/x.sav", d, sizeof d); CHECK(strcmp(d, "/a/b") == 0, "dirname '%s'", d);
  mft_dirname("/x.sav", d, sizeof d); CHECK(strcmp(d, "/") == 0, "dirname root '%s'", d);
  mft_dirname(NULL, d, sizeof d); CHECK(strcmp(d, "/") == 0, "dirname NULL '%s'", d);
}

int main(void) {
  t_torii(); t_skips(); t_full(); t_toolong(); t_open_save(); t_no_backups(); t_starvation(); t_bounded(); t_caps_flag(); t_flat_budget(); t_fit_boundary(); t_read_faults();
  t_badfolder(); t_pool(); t_dirs_and_missing(); t_abort(); t_dup(); t_labels();
  printf("host_mftree: %d checks, %d failed (sizeof MftWalk %zu)\n", checks, fails, sizeof W);
  return fails ? 1 : 0;
}
