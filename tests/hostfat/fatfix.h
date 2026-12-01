/* fatfix.h -- shared host-test fixtures for the P8 lane-A cross-link tests (FAT16 / FAT32 / exFAT volumes on
 * the RAM disk, a remount, raw-directory pokes, an xcheck assertion). Header-only, `static`, host-only. */
#ifndef HOSTFAT_FATFIX_H
#define HOSTFAT_FATFIX_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "ramdisk.h"
#include "xcheck.h"

#define FX_NFMT 3
static const BYTE  fx_fmt[FX_NFMT]  = { FM_FAT, FM_FAT32, FM_EXFAT };
static const char* fx_name[FX_NFMT] = { "FAT16", "FAT32", "exFAT" };
static const unsigned fx_sectors[FX_NFMT] = { 8192u, 163840u, 8192u };   /* FAT32: 163,840 sectors, as host_fuse_writer_test */

static FATFS fx_fs;
static BYTE  fx_work[FF_MAX_SS * 2];

static int fx_fresh(int fi) {
  MKFS_PARM o = { (BYTE)(fx_fmt[fi] | FM_SFD), 1, 0, 0, 0 };
  f_mount(0, "", 0);
  rd_init(fx_sectors[fi]);
  if (f_mkfs("", &o, fx_work, sizeof fx_work) != FR_OK) return 0;
  return f_mount(&fx_fs, "", 1) == FR_OK;
}
static int fx_remount(void) { f_mount(0, "", 0); return f_mount(&fx_fs, "", 1) == FR_OK; }

/* every knob off, as the oracle needs (a cut stays "fired" until cleared). */
static void fx_knobs_off(void) {
  rd_fail_at = -1; rd_cut_sectors = -1; rd_cut_fired = 0; rd_cut_torn = 0;
  rd_fail_reads_after = -1; rd_fail_read_at = -1; rd_fail_all_writes = 0; rd_lie_writes = 0; rd_lie_after = -1; rd_protect = 0;
}

static int fx_wr(const char* p, const unsigned char* b, unsigned n) {
  FIL f; UINT bw = 0;
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  f_write(&f, b, n, &bw);
  return f_close(&f) == FR_OK && bw == n;
}
/* does `p` hold exactly w(n)? `tmp` is caller scratch of at least n bytes. */
static int fx_holds(const char* p, const unsigned char* w, unsigned n, unsigned char* tmp) {
  FIL f; UINT br = 0;
  if (f_open(&f, p, FA_READ) != FR_OK) return 0;
  f_read(&f, tmp, n + 1, &br);
  f_close(&f);
  return br == n && memcmp(tmp, w, n) == 0;
}
static int fx_exists(const char* p) { return f_stat(p, 0) == FR_OK; }
static DWORD fx_sclust(const char* p) { FIL f; DWORD c = 0; if (f_open(&f, p, FA_READ) == FR_OK) { c = f.obj.sclust; f_close(&f); } return c; }

/* Remount (knobs must be off), run xcheck, print its lines on a finding. Returns the report. */
static XcheckReport fx_xcheck(const char* label) {
  XcheckReport r;
  fx_knobs_off();
  fx_remount();
  xcheck_fs(&fx_fs, &r, NULL);
  if (r.errors) { printf("  [xcheck %s] %s\n", label, r.first); }
  return r;
}

/* ---- raw directory pokes (the hand-made cross-link) ---- */
static unsigned fx_u32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }
/* exFAT: does the entry set at `set` (0x85, 0xC0, 0xC1...) carry exactly the ASCII name `nm`? (sets that fit one sector) */
static int fx_exfat_name_is(const unsigned char* set, const char* nm) {
  unsigned n = (unsigned)strlen(nm), i, secs = set[1];
  if (set[32 + 3] != n || n > 15u * (secs >= 2 ? secs - 1 : 0)) return 0;
  for (i = 0; i < n; i++) {
    const unsigned char* c = set + 64 + (i / 15) * 32 + 2 + (i % 15) * 2;
    if (c[0] != (unsigned char)nm[i] || c[1] != 0) return 0;
  }
  return 1;
}
/* Point the 8.3 entry `name11` (e.g. "BBB     TXT") / exFAT entry set named `nm` at start cluster `to`. Returns 1 on success. */
static int fx_poke_sclust(int fi, const char* name11, const char* nm, DWORD to) {
  unsigned s, e, n = rd_sector_count();
  for (s = 0; s < n; s++) {
    unsigned char* sec = rd_sector(s);
    for (e = 0; e + 32 <= 512; e += 32) {
      if (fx_fmt[fi] != FM_EXFAT) {
        if (memcmp(sec + e, name11, 11) == 0 && sec[e + 11] != 0x0F) {
          sec[e + 20] = (unsigned char)(to >> 16); sec[e + 21] = (unsigned char)(to >> 24);
          sec[e + 26] = (unsigned char)to;         sec[e + 27] = (unsigned char)(to >> 8);
          return 1;
        }
      } else if (sec[e] == 0x85 && e + 96 <= 512 && sec[e + 32] == 0xC0 && sec[e + 64] == 0xC1 &&
                 fx_exfat_name_is(sec + e, nm)) {
        unsigned char* st = sec + e + 32;
        unsigned i, cnt = (sec[e + 1] + 1u) * 32u, sum = 0;
        st[20] = (unsigned char)to; st[21] = (unsigned char)(to >> 8); st[22] = (unsigned char)(to >> 16); st[23] = (unsigned char)(to >> 24);
        for (i = 0; i < cnt; i++) { if (i == 2 || i == 3) continue; sum = ((sum & 1) ? 0x8000u : 0u) + (sum >> 1) + sec[e + i]; sum &= 0xFFFF; }
        sec[e + 2] = (unsigned char)sum; sec[e + 3] = (unsigned char)(sum >> 8);
        return 1;
      }
    }
  }
  return 0;
}
#endif
