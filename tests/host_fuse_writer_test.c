/* P451 lane B: source/fuse_write.c (the on-cart fused-file writer) over the REAL lib/fatfs on a
 * RAM disk, with a flashcart's failures, plus source/fuse_core.c's fuse_rec_find. Every fixture is
 * generated here from a seeded PRNG (title "PDNA SYNTHETIC"); no real ROM byte is read unless
 * PDNA_ROM_CORPUS names a folder (the corpus pass, skipped when it is unset).
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_fuse_writer_test.c source/fuse_write.c source/fuse_core.c source/savefile.c source/rom_map.c source/pdna_romver.c \
 *      source/icon_store.c source/rom_fil_read.c source/art_icons_cache.c source/fastseek.c source/rom_mon.c source/log.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hfw && /tmp/hfw
 *
 * Pins (docs/FUSE-DESIGN.md section 10, lane B):
 *   - identity: the writer's file is cmp-identical to tools/fuse_rom.py's, at full size;
 *   - fault sweeps (failed writes, failed reads, power cuts at every chunk and at every sector
 *     of the swap) leave the old file or nothing, and a retry afterwards works;
 *   - the torn-rename cleanup deletes NEITHER file when the .tmp and the real file share a
 *     chain (also the FAT32 short-name-only leftover), and frees no cluster;
 *   - fuse_rec_find refuses 0 hits, 2 hits, an unaligned hit; accepts a record at any offset;
 *   - no space / fragmentation: clean refusals, nothing written;
 *   - already made / exists-but-differs; a game containing "PDNAFUSE" is refused;
 *   - an icon_store row read still succeeds after the writer ran (its held icons.bin handle survives).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
typedef DIR HDIR;
#define DIR FF_DIR   /* FatFs DIR vs the host dirent DIR */

#include "ff.h"
#include "diskio.h"
#include "ramdisk.h"
#include "fuse_write.h"
#include "log.h"
#include "icon_store.h"
#include "perf.h"
#include "art_icons_cache.h"

/* icon_store.c asks the fused-ROM reader whether the base is a fused image; the writer test never runs one. */
bool fused_rom_present(uint32_t* size);
bool fused_rom_present(uint32_t* size) { (void)size; return false; }

/* icon_store's seams: the GPIO motor freeze, and the PC arena -- which the writer HOLDS for the whole
 * run, so a borrow while it runs must be refused (NULL) and the store must fall back. */
#if PDNA_PERF
PerfSd perf_sd;
PerfIcons perf_icons;
#endif
void rumble_io_suspend(void) {}
void rumble_io_resume(void) {}
uint8_t* app_arena_acquire(uint32_t need) { (void)need; return NULL; }
void app_arena_release(void) {}
bool app_arena_held(void) { return true; }

static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static FATFS s_fs;
static uint8_t s_work[FF_MAX_SS * 4];
static char s_root[512];

/* ---- fixtures -------------------------------------------------------------------- */
static uint32_t s_rng = 1;
static uint32_t rnd(void) { s_rng = s_rng * 1664525u + 1013904223u; return s_rng >> 8; }
static void rfill(uint8_t* p, uint32_t n, uint32_t seed) {
  uint32_t i; s_rng = seed * 2654435761u + 12345u;
  for (i = 0; i < n; i++) p[i] = (uint8_t)rnd();
}

static uint8_t* s_base; static uint32_t s_base_len;
static uint8_t* s_game; static uint32_t s_game_len;

static void make_base(uint32_t len, uint32_t rec_at, uint32_t seed) {
  free(s_base); s_base = malloc(len); s_base_len = len;
  rfill(s_base, len, seed);
  memset(s_base + rec_at, 0, 16);
  memcpy(s_base + rec_at, "PDNAFUSE", 8);
  memcpy(s_base + 0xA0, "PokeDNA", 7);        /* design 5.1: the base title check */
}
static void make_game(uint32_t len, uint32_t seed, const char* code, uint8_t rev) {
  free(s_game); s_game = malloc(len); s_game_len = len;
  rfill(s_game, len, seed);
  memset(s_game, 0, 0xC0);
  memcpy(s_game + 0xA0, "PDNA SYNTHET", 12);
  memcpy(s_game + 0xAC, code, 4);
  s_game[0xB2] = 0x96; s_game[0xBC] = rev;
  s_game[0] = 0x2E; s_game[1] = 0; s_game[2] = 0; s_game[3] = 0xEA;
  /* the host scan for the fuse magic must not trip on PRNG noise: scrub any accidental hit */
  { uint32_t i; for (i = 0; i + 8 <= len; i++) if (memcmp(s_game + i, "PDNAFUSE", 8) == 0) s_game[i] ^= 0x40; }
}

static bool kind_any(RomReadFn r, void* c, uint32_t n) { (void)r; (void)c; (void)n; return true; }

/* ---- volume + file helpers --------------------------------------------------------- */
static void vol_new(BYTE fmt, unsigned sectors, unsigned au) {
  MKFS_PARM opt = { (BYTE)(fmt | FM_SFD), 1, 1, 0, au };
  f_mount(0, "", 0);
  rd_init(sectors);
  if (f_mkfs("", &opt, s_work, sizeof s_work) != FR_OK) { printf("FAIL: f_mkfs\n"); exit(2); }
  if (f_mount(&s_fs, "", 1) != FR_OK) { printf("FAIL: f_mount\n"); exit(2); }
}
static void remount(void) {
  rd_cut_sectors = -1; rd_cut_fired = 0; rd_fail_at = -1; rd_fail_read_at = -1;
  f_mount(0, "", 0);
  CHECK(f_mount(&s_fs, "", 1) == FR_OK, "remount failed");
}
static bool put(const char* path, const uint8_t* d, uint32_t n) {
  static FIL f; UINT bw; uint32_t o = 0;
  if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
  while (o < n) {
    uint32_t c = n - o > 65536u ? 65536u : n - o;
    if (f_write(&f, d + o, c, &bw) != FR_OK || bw != c) { f_close(&f); return false; }
    o += c;
  }
  return f_close(&f) == FR_OK;
}
/* whole-file CRC through FatFs; false when the file is absent */
static bool fcrc(const char* path, uint32_t* crc, uint32_t* len) {
  static FIL f; static uint8_t b[4096]; UINT br; FuseCrc c; uint32_t n = 0;
  if (f_open(&f, path, FA_READ) != FR_OK) return false;
  fuse_crc_begin(&c);
  for (;;) {
    if (f_read(&f, b, sizeof b, &br) != FR_OK) { f_close(&f); return false; }
    if (!br) break;
    fuse_crc_feed(&c, b, br); n += br;
  }
  f_close(&f);
  *crc = fuse_crc_end(&c); if (len) *len = n;
  return true;
}
static bool slurp(const char* path, uint8_t* out, uint32_t cap, uint32_t* n) {
  static FIL f; UINT br; uint32_t o = 0;
  if (f_open(&f, path, FA_READ) != FR_OK) return false;
  while (o < cap) {
    uint32_t c = cap - o > 65536u ? 65536u : cap - o;
    if (f_read(&f, out + o, c, &br) != FR_OK) { f_close(&f); return false; }
    if (!br) break;
    o += br;
  }
  f_close(&f); *n = o; return true;
}

static uint32_t s_arena[(FW_ARENA_BYTES + 3) / 4 + 8];

typedef struct { FwStatus clean, make; FuseJob* j; } Run;

/* one whole session exactly as the screen drives it */
static FwStatus session(bool replace, FuseJob** jout) {
  FuseJob* j = fw_job_init(s_arena, sizeof s_arena, s_game_len, kind_any);
  FwStatus st;
  *jout = j;
  if (!j) return FW_ERR_IO;
  st = fw_cleanup(j);
  if (st != FW_OK) return st;
  st = fw_prepare(j, "/base.gba", "/game.gba");
  if (st != FW_OK) { fw_close(j); return st; }
  st = fw_make(j, replace, NULL, NULL);
  fw_close(j);
  return st;
}

static void put_inputs(void) {
  CHECK(put("/base.gba", s_base, s_base_len), "put base");
  CHECK(put("/game.gba", s_game, s_game_len), "put game");
}

/* the file name a clean run would produce (computed from a throw-away job) */
static void expected_path(char* out) {
  FuseJob* j = fw_job_init(s_arena, sizeof s_arena, s_game_len, kind_any);
  FwStatus st = fw_cleanup(j);
  if (st == FW_OK) st = fw_prepare(j, "/base.gba", "/game.gba");
  CHECK(st == FW_OK, "expected_path prepare (%s)", fw_status_str(st));
  strcpy(out, j->path);
  fw_close(j);
}

/* ---- 1. identity vs tools/fuse_rom.py (full size) ----------------------------------- */
static int cmp_files(const char* a, const char* b) {
  FILE* fa = fopen(a, "rb"); FILE* fb = fopen(b, "rb"); int ra = 0;
  if (!fa || !fb) { if (fa) fclose(fa); if (fb) fclose(fb); return -1; }
  for (;;) {
    unsigned char x[65536], y[65536];
    size_t na = fread(x, 1, sizeof x, fa), nb = fread(y, 1, sizeof y, fb);
    if (na != nb || memcmp(x, y, na)) { ra = 1; break; }
    if (!na) break;
  }
  fclose(fa); fclose(fb); return ra;
}
static void dump_host(const char* path, const uint8_t* d, uint32_t n) {
  FILE* f = fopen(path, "wb"); if (f) { fwrite(d, 1, n, f); fclose(f); }
}

/* Build with the writer, build with python on the same inputs, cmp. `kind` is the C kind
 * hook (NULL = real rom_open, used by the corpus pass). */
static void identity_case(const char* label, bool exfat, FuseKindFn kind) {
  char dir[] = "/tmp/hfw_idXXXXXX", cmd[1200], pyname[300], pypath[600], hostout[600];
  struct dirent* de; HDIR* d; static uint8_t* big; uint32_t n = 0;
  uint32_t total; FuseJob* j; FwStatus st;
  if (!mkdtemp(dir)) { printf("FAIL: mkdtemp\n"); exit(2); }
  snprintf(pyname, sizeof pyname, "%s/base.gba", dir); dump_host(pyname, s_base, s_base_len);
  snprintf(pyname, sizeof pyname, "%s/game.gba", dir); dump_host(pyname, s_game, s_game_len);
  snprintf(cmd, sizeof cmd, "cd %s && python3 %s/tools/fuse_rom.py base.gba game.gba --yes >/dev/null 2>&1", dir, s_root);
  CHECK(system(cmd) == 0, "%s: fuse_rom.py failed", label);

  vol_new(exfat ? FM_EXFAT : FM_FAT32, 2u * 48u * 2048u, 512);
  put_inputs();
  j = fw_job_init(s_arena, sizeof s_arena, s_game_len, kind);
  st = fw_cleanup(j);
  if (st == FW_OK) st = fw_prepare(j, "/base.gba", "/game.gba");
  CHECK(st == FW_OK, "%s: prepare (%s)", label, fw_status_str(st));
  if (st == FW_OK) {
    total = j->lay.total;
    st = fw_make(j, false, NULL, NULL);
    CHECK(st == FW_OK, "%s: make (%s)", label, fw_status_str(st));
    snprintf(pyname, sizeof pyname, "%s", "");
    d = opendir(dir);
    while ((de = readdir(d))) if (!strncmp(de->d_name, "PokeDNA-", 8)) snprintf(pyname, sizeof pyname, "%s", de->d_name);
    closedir(d);
    CHECK(pyname[0] && strcmp(j->name, pyname) == 0, "%s: name differs (C=%s py=%s)", label, j->name, pyname);
    big = malloc(total + 4096);
    CHECK(slurp(j->path, big, total + 4096, &n) && n == total, "%s: readback length", label);
    snprintf(hostout, sizeof hostout, "%s/c_out.gba", dir); dump_host(hostout, big, n);
    snprintf(pypath, sizeof pypath, "%s/%s", dir, pyname);
    CHECK(cmp_files(hostout, pypath) == 0, "%s: writer output != fuse_rom.py output", label);
    free(big);
  }
  fw_close(j);
  snprintf(cmd, sizeof cmd, "rm -rf %s", dir); (void)!system(cmd);
}

/* ---- 2. fuse_rec_find pins ------------------------------------------------------------ */
typedef struct { const uint8_t* p; uint32_t n; } MemCtx;
static bool mem_read(void* c, uint32_t off, void* dst, uint32_t len) {
  MemCtx* m = (MemCtx*)c;
  if ((uint64_t)off + len > m->n) return false;
  memcpy(dst, m->p + off, len); return true;
}
static uint8_t s_scr[4096];
static FuseFind find(const uint8_t* b, uint32_t n, uint32_t* ro, FuseRec* rec, uint32_t* bl) {
  MemCtx m = { b, n };
  return fuse_rec_find(mem_read, &m, n, s_scr, sizeof s_scr, ro, rec, bl);
}
static void t_rec_find(void) {
  uint32_t ro, bl; FuseRec rec; uint8_t* b = malloc(0x10000); FuseFind f;
  rfill(b, 0x10000, 77);
  memset(b + 0x2000, 0, 16); memcpy(b + 0x2000, "PDNAFUSE", 8);
  f = find(b, 0x10000, &ro, &rec, &bl);
  CHECK(f == FUSE_FIND_OK && ro == 0x2000 && bl == 0x10000, "rec_find: one hit");
  /* the same record at a different offset is found where it is (never at a fixed one) */
  memset(b + 0x2000, 0x55, 16); memset(b + 0x4F00, 0, 16); memcpy(b + 0x4F00, "PDNAFUSE", 8);
  f = find(b, 0x10000, &ro, &rec, &bl);
  CHECK(f == FUSE_FIND_OK && ro == 0x4F00, "rec_find: record at another offset");
  /* a hit straddling the 4096-byte scratch window seam */
  memset(b + 0x4F00, 0x55, 16); memset(b + 0x2FFC, 0, 16); memcpy(b + 0x2FFC, "PDNAFUSE", 8);
  f = find(b, 0x10000, &ro, &rec, &bl);
  CHECK(f == FUSE_FIND_OK && ro == 0x2FFC, "rec_find: hit across the window seam (got %d)", (int)f);
  memset(b + 0x2FFC, 0x55, 16);
  f = find(b, 0x10000, &ro, &rec, &bl);
  CHECK(f == FUSE_FIND_NONE, "rec_find: 0 hits must refuse (got %d)", (int)f);
  memcpy(b + 0x1000, "PDNAFUSE", 8); memset(b + 0x1008, 0, 8);
  memcpy(b + 0x3000, "PDNAFUSE", 8); memset(b + 0x3008, 0, 8);
  f = find(b, 0x10000, &ro, &rec, &bl);
  CHECK(f == FUSE_FIND_MULTI, "rec_find: 2 hits must refuse (got %d)", (int)f);
  memset(b + 0x1000, 0x55, 16); memset(b + 0x3000, 0x55, 16);
  memcpy(b + 0x1001, "PDNAFUSE", 8); memset(b + 0x1009, 0, 8);
  f = find(b, 0x10000, &ro, &rec, &bl);
  CHECK(f == FUSE_FIND_UNALIGNED, "rec_find: unaligned hit must refuse (got %d)", (int)f);
  free(b);
}

/* ---- 3. the invariant checker ----------------------------------------------------------- */
static uint32_t s_dummies;
static int s_torn_seen;

/* After a (possibly broken) run + remount + cleanup: every file in the folder must be one of
 * the known whole images (or a dummy), a leftover .tmp only after a FW_TORN verdict. */
static void check_state(const char* label, bool had_old, uint32_t crc_old, uint32_t crc_new, const char* xname) {
  DIR dir; FILINFO fi; FuseJob* j; FwStatus st; DWORD fc0 = 0, fc1 = 0; FATFS* fs;
  (void)xname;
  remount();
  j = fw_job_init(s_arena, sizeof s_arena, s_game_len, kind_any);
  f_getfree("", &fc0, &fs);
  st = fw_cleanup(j);
  CHECK(st == FW_OK || st == FW_TORN, "%s: cleanup status %s", label, fw_status_str(st));
  f_getfree("", &fc1, &fs);
  if (st == FW_TORN) {
    s_torn_seen++;
    CHECK(fc0 == fc1, "%s: TORN cleanup changed the free clusters (%lu -> %lu)", label, (unsigned long)fc0, (unsigned long)fc1);
  }
  if (f_opendir(&dir, FW_DIR) == FR_OK) {
    uint32_t seen = 0;
    while (f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
      char p[160]; uint32_t c, n;
      if (!strncmp(fi.fname, "dummy", 5)) { seen++; continue; }
      snprintf(p, sizeof p, "%s/%s", FW_DIR, fi.fname);
      if (!strcmp(fi.fname, "fusing.tmp")) {
        CHECK(st == FW_TORN, "%s: a .tmp survived a non-TORN cleanup", label);
        continue;
      }
      CHECK(fcrc(p, &c, &n), "%s: cannot read %s", label, fi.fname);
      CHECK((had_old && c == crc_old) || c == crc_new, "%s: %s is neither the old nor the new image (crc %08lX)", label, fi.fname, (unsigned long)c);
      seen++;
    }
    f_closedir(&dir);
    CHECK(seen >= s_dummies, "%s: a dummy file vanished", label);
  }
  /* a retry after the damage must work and end in the new image */
  if (st == FW_OK) {
    FuseJob* j2; uint32_t c, n; FwStatus s2 = session(true, &j2);
    CHECK(s2 == FW_OK, "%s: retry make failed (%s)", label, fw_status_str(s2));
    if (s2 == FW_OK) CHECK(fcrc(j2->path, &c, &n) && c == crc_new, "%s: retry result differs", label);
  }
}

static void seed_dummies(uint32_t k) {
  uint32_t i; char p[96]; uint8_t b[600]; memset(b, 0xA5, sizeof b);
  f_mkdir("/PokeDNA"); f_mkdir(FW_DIR);
  for (i = 0; i < k; i++) { snprintf(p, sizeof p, FW_DIR "/dummy%02lu.bin", (unsigned long)i); put(p, b, (uint32_t)sizeof b); }
  s_dummies = k;
}

/* ---- 4. the sweeps ------------------------------------------------------------------------ */
typedef enum { SW_CUT, SW_WFAIL, SW_RFAIL } Sweep;

static void sweep(const char* label, BYTE fmt, uint32_t ndummy, bool with_old, Sweep kind, uint32_t step, bool tail) {
  uint32_t crc_new, crc_old = 0, ln, W, R, k; char xp[160], tag[160]; FuseJob* j; FwStatus st;
  uint8_t* game2 = NULL;
  vol_new(fmt, 2u * 40u * 2048u, 512);
  seed_dummies(ndummy);
  put_inputs();
  expected_path(xp);
  if (with_old) {
    /* an OLD valid image under the final name: same header, other game bytes */
    uint8_t* keep = s_game; uint32_t keepn = s_game_len;
    game2 = malloc(keepn); memcpy(game2, keep, keepn); game2[0x20000 / 2] ^= 0xFF;
    s_game = game2;
    CHECK(put("/game.gba", s_game, s_game_len), "put game2");
    CHECK(session(false, &j) == FW_OK, "%s: old image make", label);
    CHECK(fcrc(xp, &crc_old, &ln), "%s: old image crc", label);
    s_game = keep; CHECK(put("/game.gba", s_game, s_game_len), "put game");
  }
  rd_snapshot();
  rd_writes = 0; rd_reads = 0;
  st = session(with_old, &j);
  CHECK(st == FW_OK, "%s: clean run (%s)", label, fw_status_str(st));
  W = (uint32_t)rd_writes; R = (uint32_t)rd_reads;
  CHECK(fcrc(xp, &crc_new, &ln), "%s: new image crc", label);
  CHECK(!with_old || crc_new != crc_old, "%s: old == new image, test cannot tell them apart", label);
  rd_restore();
  for (k = (tail && W > 48u ? W - 48u : 0u); k < (kind == SW_RFAIL ? R : W + 2); k += step) {
    FuseJob* jj; FwStatus s2;
    rd_restore(); remount();
    if (kind == SW_CUT) { rd_cut_sectors = (long)k; rd_cut_torn = (int)(k % 3) * 96;   /* a tear lands between 32-byte directory entries (mid-entry tears are not recoverable by anyone) */ }
    else if (kind == SW_WFAIL) rd_fail_at = (long)k;
    else rd_fail_read_at = (long)k;
    s2 = session(with_old, &jj);
    snprintf(tag, sizeof tag, "%s k=%lu st=%s", label, (unsigned long)k, fw_status_str(s2));
    if (s2 == FW_OK) { uint32_t c, n; CHECK(fcrc(xp, &c, &n) && c == crc_new, "%s: OK but file != new", tag); }
    check_state(tag, with_old, crc_old, crc_new, xp);
  }
  rd_cut_sectors = -1; rd_fail_at = -1; rd_fail_read_at = -1;
  free(game2);
}

/* ---- 5. torn rename, hand-built (FAT32 short-name-only leftover) -------------------------- */
static void t_torn_handmade(void) {
  FILINFO fi; uint32_t crc, n, k, base_sec = 0, sec; FuseJob* j; FwStatus st; char xp[160];
  unsigned char* s; char sfn[12]; DWORD fc0, fc1; FATFS* fs; int placed = 0; const char* a;
  vol_new(FM_FAT32, 2u * 40u * 2048u, 512);
  seed_dummies(0); put_inputs();
  CHECK(session(false, &j) == FW_OK, "torn: make");
  expected_path(xp);
  CHECK(fcrc(xp, &crc, &n), "torn: X readable");
  CHECK(f_stat(xp, &fi) == FR_OK, "torn: stat X");
  a = fi.altname;
  memset(sfn, ' ', 11); sfn[11] = 0;
  for (k = 0; k < 8 && a[k] && a[k] != '.'; k++) sfn[k] = a[k];
  { const char* e = strchr(a, '.'); if (e) for (k = 0; k < 3 && e[1 + k]; k++) sfn[8 + k] = e[1 + k]; }
  for (sec = 0; sec < rd_sector_count() && !placed; sec++) {
    s = rd_sector(sec);
    for (k = 0; k < 512; k += 32) {
      if (!memcmp(s + k, sfn, 11) && (s[k + 11] & 0x0F) != 0x0F) {
        unsigned q;
        for (q = 0; q < 512; q += 32) if (s[q] == 0x00 || s[q] == 0xE5) {
          memcpy(s + q, s + k, 32); memcpy(s + q, "FUSING  TMP", 11); s[q + 12] = 0x18;   /* NT: lowercase name+ext */
          placed = 1; base_sec = sec; break;
        }
        break;
      }
    }
  }
  CHECK(placed, "torn: could not place the twin SFN entry"); (void)base_sec;
  remount();
  CHECK(f_stat(FW_TMP, &fi) == FR_OK, "torn: the twin fusing.tmp is visible");
  f_getfree("", &fc0, &fs);
  j = fw_job_init(s_arena, sizeof s_arena, s_game_len, kind_any);
  st = fw_cleanup(j);
  CHECK(st == FW_TORN, "torn: cleanup must report FW_TORN (got %s)", fw_status_str(st));
  f_getfree("", &fc1, &fs);
  CHECK(fc0 == fc1, "torn: a cluster was freed (%lu -> %lu)", (unsigned long)fc0, (unsigned long)fc1);
  CHECK(f_stat(FW_TMP, &fi) == FR_OK, "torn: the .tmp must still exist (nothing deleted)");
  { uint32_t c2; CHECK(fcrc(xp, &c2, &n) && c2 == crc, "torn: X no longer CRC-matches"); }
  /* and a make must refuse to run over a torn card */
  CHECK(session(false, &j) == FW_TORN, "torn: session must stop at FW_TORN");
}

/* ---- 6. no space, fragmentation, already made / differs, magic ---------------------------- */
static void t_space_frag(void) {
  FuseJob* j; FwStatus st; FILINFO fi; uint32_t i; char p[64]; uint8_t b[2048]; uint32_t sec_used;
  /* a volume with room for the inputs but not for the output */
  make_base(0x3000, 0x1000, 11); make_game(0x40000, 12, "BPEE", 0);
  vol_new(FM_FAT, 1200u, 512);       /* 550 KB: the inputs (270 KB) fit, the output (350 KB + slack) does not */
  put_inputs();
  st = session(false, &j);
  CHECK(st == FW_ERR_SPACE, "space: expected FW_ERR_SPACE, got %s", fw_status_str(st));
  CHECK(f_stat(FW_TMP, &fi) == FR_NO_FILE, "space: no fusing.tmp may be created");
  CHECK(f_stat(j->path, &fi) == FR_NO_FILE, "space: no final file");

  /* a fragmented volume: free space is plenty but only in 2 KiB pieces */
  make_game(0x20000, 13, "BPEE", 0);
  vol_new(FM_FAT, 5000u, 512);
  f_mkdir("/fill"); memset(b, 0x77, sizeof b);
  sec_used = 0;
  for (i = 0; i < 3000; i++) { snprintf(p, sizeof p, "/fill/f%04lu", (unsigned long)i); if (!put(p, b, sizeof b)) break; sec_used++; }
  for (i = 0; i < sec_used; i += 2) { snprintf(p, sizeof p, "/fill/f%04lu", (unsigned long)i); f_unlink(p); }
  /* inputs must live in the surviving small files' neighbours: write them into the holes would
   * defragment, so store them first (they are small) */
  put_inputs();
  st = session(false, &j);
  CHECK(st == FW_ERR_FRAG || st == FW_ERR_SPACE, "frag: expected a clean refusal, got %s", fw_status_str(st));
  CHECK(f_stat(FW_TMP, &fi) == FR_NO_FILE, "frag: no fusing.tmp left");
  CHECK(f_stat(j->path, &fi) == FR_NO_FILE, "frag: no final file");
  printf("  (frag volume: %s)\n", fw_status_str(st));
}

static void t_already_differs(void) {
  FuseJob* j; FwStatus st; char xp[160]; uint32_t crc, n; static FIL f; UINT bw; uint8_t x = 0x5A;
  unsigned long w0;
  make_base(0x3000, 0x1000, 21); make_game(0x40000, 22, "BPEE", 1);
  vol_new(FM_FAT32, 2u * 40u * 2048u, 512);
  seed_dummies(2); put_inputs();
  expected_path(xp);
  CHECK(session(false, &j) == FW_OK, "already: first make");
  CHECK(fcrc(xp, &crc, &n), "already: crc");
  w0 = rd_writes;
  st = session(false, &j);
  CHECK(st == FW_ALREADY, "already: expected FW_ALREADY, got %s", fw_status_str(st));
  CHECK(rd_writes == w0, "already: the verify pass wrote %lu sectors", (unsigned long)(rd_writes - w0));
  /* flip one byte in the game region */
  CHECK(f_open(&f, xp, FA_WRITE | FA_OPEN_EXISTING) == FR_OK, "already: open to damage");
  f_lseek(&f, 0x12345); f_write(&f, &x, 1, &bw); f_close(&f);
  { uint32_t c2; fcrc(xp, &c2, &n); CHECK(c2 != crc, "already: damage did not take"); }
  st = session(false, &j);
  CHECK(st == FW_DIFFERS, "differs: expected FW_DIFFERS, got %s", fw_status_str(st));
  { uint32_t c2; fcrc(xp, &c2, &n); CHECK(c2 != crc, "differs: the file was touched without Replace"); }
  st = session(true, &j);
  CHECK(st == FW_OK, "replace: expected FW_OK, got %s", fw_status_str(st));
  { uint32_t c2; CHECK(fcrc(xp, &c2, &n) && c2 == crc, "replace: image not restored"); }
}

static void t_magic_in_game(void) {
  FuseJob* j; FwStatus st; FILINFO fi; uint32_t at, k;
  uint32_t spots[3] = { 0x1001u, FW_CHUNK - 3u, 3u * FW_CHUNK + 5u };
  make_base(0x3000, 0x1000, 31);
  for (k = 0; k < 3; k++) {
    make_game(0x40000, 32, "BPEE", 0);
    at = 0xC0 + spots[k];
    memcpy(s_game + at, "PDNAFUSE", 8);
    vol_new(FM_FAT32, 2u * 40u * 2048u, 512);
    seed_dummies(0); put_inputs();
    st = session(false, &j);
    CHECK(st == FW_ERR_MAGIC, "magic@%lu: expected FW_ERR_MAGIC, got %s", (unsigned long)at, fw_status_str(st));
    CHECK(f_stat(j->path, &fi) == FR_NO_FILE, "magic@%lu: a final file exists", (unsigned long)at);
  }
}


/* P451 review F2: DIFFERS then Replace on ONE job (the screen's loop). The compare pass uses game_pass 1; the
 * Replace write pass must still run the in-game magic check, so it needs game_pass reset by fw_make. */
static void t_replace_same_job_magic(void) {
  FuseJob* j; FwStatus st; FILINFO fi; char xp[160]; static FIL f; UINT bw; uint8_t x = 0x5A;
  make_base(0x3000, 0x1000, 51); make_game(0x40000, 52, "BPEE", 0);
  vol_new(FM_FAT32, 2u * 40u * 2048u, 512);
  seed_dummies(0); put_inputs();
  expected_path(xp);
  CHECK(session(false, &j) == FW_OK, "F2: first make");
  CHECK(f_open(&f, xp, FA_WRITE | FA_OPEN_EXISTING) == FR_OK, "F2: open to damage");
  f_write(&f, &x, 1, &bw); f_close(&f);                /* byte 0 flipped: full size, differs */
  memcpy(s_game + 0x2001, "PDNAFUSE", 8);              /* the game now holds the record magic */
  put_inputs();
  j = fw_job_init(s_arena, sizeof s_arena, s_game_len, kind_any);
  CHECK(fw_cleanup(j) == FW_OK, "F2: cleanup");
  CHECK(fw_prepare(j, "/base.gba", "/game.gba") == FW_OK, "F2: prepare");
  st = fw_make(j, false, NULL, NULL);
  CHECK(st == FW_DIFFERS, "F2: first make expected FW_DIFFERS, got %s", fw_status_str(st));
  st = fw_make(j, true, NULL, NULL);                   /* the SAME job, as the screen's Replace does */
  CHECK(st == FW_ERR_MAGIC, "F2: replace on the same job expected FW_ERR_MAGIC, got %s", fw_status_str(st));
  CHECK(f_stat(FW_TMP, &fi) == FR_NO_FILE, "F2: a tmp file is left");
  fw_close(j);
}

/* P451 review F4: a fused file picked as the base must be refused (it is the output path; Replace would
 * unlink the base the job holds open). Case-insensitive, with or without the "0:" drive prefix. */
static void t_base_is_output(void) {
  FuseJob* j; FwStatus st; char xp[160], up[160]; size_t i;
  make_base(0x3000, 0x1000, 71); make_game(0x40000, 72, "BPEE", 0);
  vol_new(FM_FAT32, 2u * 40u * 2048u, 512);
  seed_dummies(0); put_inputs();
  expected_path(xp);
  CHECK(session(false, &j) == FW_OK, "F4: first make");
  make_game(0x40000, 73, "BPEE", 0);                   /* a different dump, same header */
  CHECK(put("/game.gba", s_game, s_game_len), "F4: put game2");
  for (i = 0; i < 3; i++) {
    if (i == 0) snprintf(up, sizeof up, "%s", xp);
    else if (i == 1) { size_t k; snprintf(up, sizeof up, "%s", xp); for (k = 0; up[k]; k++) if (up[k] >= 'a' && up[k] <= 'z') up[k] = (char)(up[k] - 32); }
    else snprintf(up, sizeof up, "0:%s", xp);
    j = fw_job_init(s_arena, sizeof s_arena, s_game_len, kind_any);
    CHECK(fw_cleanup(j) == FW_OK, "F4: cleanup");
    st = fw_prepare(j, up, "/game.gba");
    CHECK(st == FW_ERR_BASE, "F4: base==output (%s) expected FW_ERR_BASE, got %s", up, fw_status_str(st));
    fw_close(j);
  }
}

/* P451 review F6: the base must carry the header title "PokeDNA" (design 5.1); a game or any other .gba is
 * FW_ERR_BASE, not "no single locator record". */
static void t_base_title(void) {
  FuseJob* j; FwStatus st;
  make_base(0x3000, 0x1000, 81); make_game(0x40000, 82, "BPEE", 0);
  memcpy(s_base + 0xA0, "Emerald", 7);
  vol_new(FM_FAT32, 2u * 40u * 2048u, 512);
  seed_dummies(0); put_inputs();
  st = session(false, &j);
  CHECK(st == FW_ERR_BASE, "F6: a non-PokeDNA base expected FW_ERR_BASE, got %s", fw_status_str(st));
}

/* P451 review F5: the post-swap re-verify must read through a FRESH sector window. The card goes bad right
 * before the rename (every write swallowed from the end of pass 1), so the rename and the directory writes sit in
 * FatFs's window but never reach the medium. With ex_drop_window's winsect line removed, exFAT answers SF_OK
 * while the remounted card has no final file. Root-level path: the leaf directory IS the window. */
static bool gen_lie(void* c, uint32_t off, uint8_t* dst, uint32_t n) {
  uint32_t i; (void)c;
  for (i = 0; i < n; i++) dst[i] = (uint8_t)((off + i) * 7u);
  return true;
}
static bool lie_after_pass1(void* u, int pass, uint32_t done, uint32_t total) {
  (void)u;
  if (pass == 1 && done == total) rd_lie_writes = 1;
  return true;
}
static uint8_t s_lie_sc[8192] __attribute__((aligned(4))), s_lie_cm[8192] __attribute__((aligned(4)));
static uint32_t s_lie_clmt[200];
static void window_lie_case(BYTE fmt, bool pre) {
  SfStreamEx ex; SfStatus st; FILINFO fi; uint32_t n;
  vol_new(fmt, 2u * 40u * 2048u, fmt == FM_EXFAT ? 4096 : 512);
  memset(&ex, 0, sizeof ex);
  if (pre) { ex.prealloc = true; ex.clmt = s_lie_clmt; ex.clmt_items = 200; ex.max_runs = 56; }
  ex.tmp = "/x.tmp"; ex.cmp = s_lie_cm; ex.progress = lie_after_pass1;
  st = sf_write_verified_stream_ex("/x.bin", gen_lie, NULL, 100000u, s_lie_sc, sizeof s_lie_sc, &ex);
  rd_lie_writes = 0;
  CHECK(st != SF_OK, "F5(fmt=%d pre=%d): a write the card swallowed was reported verified", (int)fmt, (int)pre);
  remount();
  if (f_stat("/x.bin", &fi) == FR_OK) {
    uint32_t i; static uint8_t buf[100000];
    CHECK(slurp("/x.bin", buf, sizeof buf, &n) && n == 100000u, "F5: final file present but short");
    for (i = 0; i < n; i++) if (buf[i] != (uint8_t)(i * 7u)) { CHECK(0, "F5: final file corrupt at %lu", (unsigned long)i); break; }
  }
}
static void t_window_lie(void) {
  window_lie_case(FM_FAT32, false); window_lie_case(FM_FAT32, true);
  window_lie_case(FM_EXFAT, false); window_lie_case(FM_EXFAT, true);
}

/* ---- 8. icon_store keeps reading across a write --------------------------------------------- */
static uint8_t s_icons[ART_ICONS_TOTAL_BYTES];
static void t_icon_store(void) {
  uint32_t r, b; FuseJob* j; FwStatus st; const uint8_t* p; int i, c;
  for (r = 0; r < ART_ICONS_ROWS; r++)
    for (b = 0; b < ART_ICONS_ROW_BYTES; b++) s_icons[r * ART_ICONS_ROW_BYTES + b] = (uint8_t)((r * 7 + b * 13) & 0xFF);
  for (r = 0; r < ART_ICONS_ROWS; r++) s_icons[ART_ICONS_PAL_IDS_OFF + r] = (uint8_t)(r % 3);
  for (i = 0; i < 3; i++) for (c = 0; c < 16; c++) {
    uint16_t v = (uint16_t)(i * 1000 + c);
    s_icons[ART_ICONS_PALS_OFF + i * 32 + c * 2] = (uint8_t)v; s_icons[ART_ICONS_PALS_OFF + i * 32 + c * 2 + 1] = (uint8_t)(v >> 8);
  }
  make_base(0x3000, 0x1000, 41); make_game(0x40000, 42, "BPEE", 0);
  vol_new(FM_FAT32, 2u * 40u * 2048u, 512);
  seed_dummies(0); put_inputs();
  CHECK(put("/PokeDNA/icons.bin", s_icons, sizeof s_icons), "icons: put");
  icon_store_reset("/PokeDNA/icons.bin", 0);
  p = icon_store_row(25);
  CHECK(p && memcmp(p, s_icons + 25u * ART_ICONS_ROW_BYTES, ART_ICONS_ROW_BYTES) == 0, "icons: row before the write");
  st = session(false, &j);
  CHECK(st == FW_OK, "icons: make (%s)", fw_status_str(st));
  p = icon_store_row(300);
  CHECK(p && memcmp(p, s_icons + 300u * ART_ICONS_ROW_BYTES, ART_ICONS_ROW_BYTES) == 0, "icons: an uncached row after the write");
  icon_store_suspend();
}

/* ---- 7. the corpus pass -------------------------------------------------------------------- */
static void t_corpus(void) {
  const char* dirp = getenv("PDNA_ROM_CORPUS");
  HDIR* d; struct dirent* de; int done = 0;
  if (!dirp || !*dirp) { printf("  corpus: PDNA_ROM_CORPUS unset, skipped\n"); return; }
  d = opendir(dirp);
  if (!d) { printf("  corpus: cannot open the folder, skipped\n"); return; }
  make_base(0x40000, 0x1000, 99);
  while ((de = readdir(d))) {
    size_t nl = strlen(de->d_name); char p[800]; FILE* f; long sz;
    if (nl < 5 || strcmp(de->d_name + nl - 4, ".gba")) continue;
    snprintf(p, sizeof p, "%s/%s", dirp, de->d_name);
    f = fopen(p, "rb"); if (!f) continue;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz != 16 * 1024 * 1024) { fclose(f); continue; }
    free(s_game); s_game = malloc((size_t)sz); s_game_len = (uint32_t)sz;
    if (fread(s_game, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); continue; }
    fclose(f);
    identity_case("corpus", false, NULL);           /* the REAL rom_open kind check */
    done++;
  }
  closedir(d);
  printf("  corpus: %d ROM(s) written identical to fuse_rom.py\n", done);
}

int main(void) {
  if (!getcwd(s_root, sizeof s_root)) return 2;
  t_rec_find();

  /* full-size identity, both filesystems */
  make_base(0x40000, 0x1000, 1); make_game(16u * 1024u * 1024u, 2, "BPEE", 0);
  identity_case("identity FAT32", false, kind_any);
  make_base(0x2A000, 0x2F00, 3); make_game(16u * 1024u * 1024u, 4, "AXVE", 1);
  identity_case("identity exFAT", true, kind_any);
  t_corpus();

  /* the sweeps: a 256 KiB synthetic game */
  make_base(0x3000, 0x1000, 5); make_game(0x40000, 6, "BPEE", 0);
  sweep("cut fresh", FM_FAT32, 0, false, SW_CUT, 16, false);
  sweep("cut replace", FM_FAT32, 0, true, SW_CUT, 16, false);
  { uint32_t k; for (k = 0; k < 17; k++) { char t[40]; snprintf(t, sizeof t, "cut tail d=%lu", (unsigned long)k); sweep(t, FM_FAT32, k, k & 1, SW_CUT, 1, true); } }
  sweep("cut exFAT", FM_EXFAT, 3, true, SW_CUT, 24, false);
  sweep("wfail fresh", FM_FAT32, 1, false, SW_WFAIL, 7, false);
  sweep("wfail replace", FM_FAT32, 1, true, SW_WFAIL, 7, false);
  sweep("rfail replace", FM_FAT32, 2, true, SW_RFAIL, 41, false);

  t_torn_handmade();
  make_base(0x3000, 0x1000, 7); make_game(0x40000, 8, "BPEE", 0);
  t_space_frag();
  t_already_differs();
  t_magic_in_game();
  t_replace_same_job_magic();
  t_base_is_output();
  t_base_title();
  t_window_lie();
  t_icon_store();

  printf("torn verdicts seen in the sweeps: %d\n", s_torn_seen);
  CHECK(s_torn_seen > 0, "no sweep point ever produced FW_TORN (the cleanup guard is unproven)");
  printf("%d checks, %s\n", checks, fails ? "FAILED" : "all good");
  return fails ? 1 : 0;
}
