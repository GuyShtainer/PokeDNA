/* xcheck.c -- see xcheck.h. Host-only (stdio, malloc); never linked into the cartridge. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "ramdisk.h"
#include "xcheck.h"

#define XC_SYS  0xFFFFFFFEu   /* owner id of exFAT bitmap / up-case clusters */
#define XC_ROOT 0xFFFFFFFDu   /* owner id of the root directory chain          */
#define XC_MAXDIRS 128
#define XC_PATH 300

typedef struct {
  FATFS* fs;
  uint32_t* owner;          /* per cluster: 0 free-of-owner, else entry id (1-based) */
  uint32_t nent;            /* fs->n_fatent */
  uint32_t cbytes;          /* bytes per cluster */
  uint32_t next_id;
  XcheckReport* r;
  FILE* say;
} Xc;

static uint32_t rd32(const unsigned char* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static void xc_err(Xc* x, int cross, const char* path, const char* what, uint32_t clust) {
  x->r->errors++;
  if (cross) x->r->crosslinks++;
  if (!x->r->first[0]) snprintf(x->r->first, sizeof x->r->first, "%s: %s (cluster %lu)", path, what, (unsigned long)clust);
  if (x->say) fprintf(x->say, "xcheck: %s: %s (cluster %lu)\n", path, what, (unsigned long)clust);
}

/* FAT entry of cluster c, read raw. Returns 0xFFFFFFFF for an unreadable position. */
static uint32_t fat_get(const Xc* x, uint32_t c) {
  const FATFS* fs = x->fs;
  unsigned lba, off;
  const unsigned char* s;
  switch (fs->fs_type) {
    case FS_FAT12: {
      uint32_t bc = c + c / 2; lba = (unsigned)fs->fatbase + bc / 512; off = bc % 512;
      s = rd_sector(lba); if (!s) return 0xFFFFFFFFu;
      uint32_t v = s[off];
      if (off == 511) { const unsigned char* s2 = rd_sector(lba + 1); if (!s2) return 0xFFFFFFFFu; v |= (uint32_t)s2[0] << 8; }
      else v |= (uint32_t)s[off + 1] << 8;
      return (c & 1) ? (v >> 4) : (v & 0xFFF);
    }
    case FS_FAT16: lba = (unsigned)fs->fatbase + (c * 2) / 512; off = (c * 2) % 512;
      s = rd_sector(lba); return s ? (uint32_t)(s[off] | (s[off + 1] << 8)) : 0xFFFFFFFFu;
    default:       lba = (unsigned)fs->fatbase + (c * 4) / 512; off = (c * 4) % 512;
      s = rd_sector(lba); return s ? (rd32(s + off) & (fs->fs_type == FS_EXFAT ? 0xFFFFFFFFu : 0x0FFFFFFFu)) : 0xFFFFFFFFu;
  }
}

static int is_eoc(const Xc* x, uint32_t v) {
  switch (x->fs->fs_type) {
    case FS_FAT12: return v >= 0xFF8;
    case FS_FAT16: return v >= 0xFFF8;
    case FS_FAT32: return v >= 0x0FFFFFF8u;
    default:       return v >= 0xFFFFFFF8u;
  }
}
static int is_bad(const Xc* x, uint32_t v) {
  switch (x->fs->fs_type) {
    case FS_FAT12: return v == 0xFF7;
    case FS_FAT16: return v == 0xFFF7;
    case FS_FAT32: return v == 0x0FFFFFF7u;
    default:       return v == 0xFFFFFFF7u;
  }
}

static void claim(Xc* x, uint32_t c, uint32_t id, const char* path) {
  if (x->owner[c] && x->owner[c] != id) { xc_err(x, 1, path, "cluster owned by two entries", c); return; }
  if (!x->owner[c]) x->r->owned++;
  x->owner[c] = id;
}

/* Claim a whole object. nofat: exFAT NoFatChain (by size). need = clusters the size requires (0 = dir/unknown). */
static void claim_chain(Xc* x, uint32_t sclust, int nofat, uint64_t size, int is_dir, const char* path, uint32_t forced_id) {
  uint32_t id = forced_id ? forced_id : x->next_id++;
  uint32_t need = (uint32_t)((size + x->cbytes - 1) / x->cbytes);
  if (sclust == 0) return;
  if (sclust < 2 || sclust >= x->nent) { xc_err(x, 0, path, "start cluster outside the volume", sclust); return; }
  if (nofat) {
    uint32_t i;
    if (need == 0) need = 1;
    if ((uint64_t)sclust + need > x->nent) { xc_err(x, 0, path, "contiguous run leaves the volume", sclust); return; }
    for (i = 0; i < need; i++) claim(x, sclust + i, id, path);
    return;
  }
  uint32_t c = sclust, n = 0;
  for (;;) {
    if (c < 2 || c >= x->nent) { xc_err(x, 0, path, "chain leaves the volume", c); return; }
    if (x->owner[c] == id) { xc_err(x, 0, path, "chain loops", c); return; }
    claim(x, c, id, path);
    n++;
    uint32_t v = fat_get(x, c);
    if (is_eoc(x, v)) break;
    if (v == 0) { xc_err(x, 0, path, "chain runs into a free cluster", c); return; }
    if (is_bad(x, v)) { xc_err(x, 0, path, "chain runs into a bad cluster", c); return; }
    if (n > x->nent) { xc_err(x, 0, path, "chain longer than the volume", c); return; }
    c = v;
  }
  if (!is_dir && n < need) xc_err(x, 0, path, "chain shorter than the size needs", sclust);
}

/* exFAT: the bitmap and up-case table are named by 0x81 / 0x82 entries in the root directory. */
static void claim_exfat_sys(Xc* x) {
  const FATFS* fs = x->fs;
  uint32_t c = (uint32_t)fs->dirbase, hops = 0;
  while (c >= 2 && c < x->nent && hops++ < 64) {
    unsigned lba = (unsigned)fs->database + (c - 2) * fs->csize, s, e;
    for (s = 0; s < fs->csize; s++) {
      const unsigned char* sec = rd_sector(lba + s);
      if (!sec) return;
      for (e = 0; e < 512; e += 32)
        if (sec[e] == 0x81 || sec[e] == 0x82) {
          uint64_t sz = (uint64_t)rd32(sec + e + 24) | ((uint64_t)rd32(sec + e + 28) << 32);
          claim_chain(x, rd32(sec + e + 20), 1, sz, 0, "<exfat system>", XC_SYS);
        }
    }
    uint32_t v = fat_get(x, c);
    if (is_eoc(x, v) || v == 0) break;
    c = v;
  }
}

static void count_lost(Xc* x) {
  const FATFS* fs = x->fs;
  uint32_t c;
  for (c = 2; c < x->nent; c++) {
    int used;
    if (fs->fs_type == FS_EXFAT) {
      uint32_t bit = c - 2;
      const unsigned char* s = rd_sector((unsigned)fs->bitbase + bit / 4096);
      used = s ? ((s[(bit / 8) % 512] >> (bit & 7)) & 1) : 0;
    } else used = fat_get(x, c) != 0;
    if (used && !x->owner[c]) x->r->lost++;
    if (!used && x->owner[c] && fs->fs_type == FS_EXFAT) xc_err(x, 0, "<bitmap>", "owned cluster is FREE in the exFAT bitmap", c);
  }
}

/* One directory: claim every entry's chain; queue sub-directories. */
static void scan_dir(Xc* x, const char* dirpath, char (*queue)[XC_PATH], int* nq) {
  DIR d; FILINFO fi;
  if (f_opendir(&d, dirpath) != FR_OK) { xc_err(x, 0, dirpath, "cannot open directory", 0); return; }
  while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
    char p[XC_PATH];
    snprintf(p, sizeof p, "%s%s%s", dirpath, dirpath[strlen(dirpath) - 1] == '/' ? "" : "/", fi.fname);
    if (fi.fattrib & AM_DIR) {
      DIR sd;
      x->r->dirs++;
      if (f_opendir(&sd, p) != FR_OK) { xc_err(x, 0, p, "cannot open subdirectory", 0); continue; }
      claim_chain(x, sd.obj.sclust, x->fs->fs_type == FS_EXFAT && (sd.obj.stat & 2), (uint64_t)sd.obj.objsize, 1, p, 0);
      f_closedir(&sd);
      if (*nq < XC_MAXDIRS) { snprintf(queue[*nq], XC_PATH, "%s", p); (*nq)++; }
    } else {
      FIL f;
      x->r->files++;
      if (f_open(&f, p, FA_READ) != FR_OK) { xc_err(x, 0, p, "cannot open file", 0); continue; }
      claim_chain(x, f.obj.sclust, x->fs->fs_type == FS_EXFAT && (f.obj.stat & 2), (uint64_t)f_size(&f), 0, p, 0);
      f_close(&f);
    }
  }
  f_closedir(&d);
}

long xcheck_fs(FATFS* fs, XcheckReport* r, FILE* say) {
  static char queue[XC_MAXDIRS][XC_PATH];
  Xc x;
  int nq = 1, qi = 0;
  memset(r, 0, sizeof *r);
  memset(&x, 0, sizeof x);
  if (!fs || !fs->fs_type) { snprintf(r->first, sizeof r->first, "volume not mounted"); r->errors = 1; return 1; }
  x.fs = fs; x.nent = fs->n_fatent; x.cbytes = (uint32_t)fs->csize * 512u; x.next_id = 1; x.r = r; x.say = say;
  x.owner = (uint32_t*)calloc(x.nent, sizeof(uint32_t));
  if (!x.owner) { snprintf(r->first, sizeof r->first, "out of memory"); r->errors = 1; return 1; }
  if (fs->fs_type == FS_FAT32 || fs->fs_type == FS_EXFAT)
    claim_chain(&x, (uint32_t)fs->dirbase, 0, 0, 1, "/", XC_ROOT);
  if (fs->fs_type == FS_EXFAT) claim_exfat_sys(&x);
  snprintf(queue[0], XC_PATH, "/");
  while (qi < nq) { char cur[XC_PATH]; snprintf(cur, sizeof cur, "%s", queue[qi++]); scan_dir(&x, cur, queue, &nq); }
  count_lost(&x);
  if (say) fprintf(say, "xcheck: %ld files, %ld dirs, %ld clusters owned, %ld errors (%ld cross-links), %ld lost\n",
                   r->files, r->dirs, r->owned, r->errors, r->crosslinks, r->lost);
  free(x.owner);
  return r->errors;
}
