/* xcheck -- an independent FAT/FAT32/exFAT cross-link checker for the host RAM disk (P8 lane A).
 *
 * WHY. A "loses nothing" oracle that only compares file bytes cannot see the 4330 bug: two directory
 * entries owning one cluster chain still read back fine until a later free hands the clusters to a
 * third file. xcheck reads the FAT RAW off the RAM disk (rd_sector, no knobs, no counters) and reports
 *   - a cluster owned by two entries (the cross-link),
 *   - a chain that leaves the volume, ends in a FREE or BAD cluster, loops, or is shorter than the
 *     entry's size needs (so "every chain allocated and EOC-terminated"),
 *   - lost clusters (allocated, owned by nobody): reported in .lost, NOT an error -- a power cut inside a
 *     chain free legitimately leaks, and the fault matrix names the rows where that is allowed.
 * exFAT NoFatChain entries own sclust .. sclust+ceil(size/cluster)-1 by size (they have no FAT chain);
 * the allocation-bitmap and up-case-table clusters (root-directory 0x81/0x82 entries) are owned by "sys".
 *
 * PRECONDITION: the volume is mounted (f_mount) and every knob (rd_cut_sectors, rd_fail_*) is off. The
 * walk uses FatFs only to enumerate names and start clusters; the chains come from the raw FAT. Call it
 * after a remount: it judges what the CARD holds, which is what the next boot sees. */
#ifndef HOSTFAT_XCHECK_H
#define HOSTFAT_XCHECK_H
#include <stdio.h>
#include "ff.h"

typedef struct {
  long files, dirs;      /* entries walked                                    */
  long owned;            /* clusters owned by exactly one entry               */
  long errors;           /* cross-links + broken chains (0 = clean)           */
  long crosslinks;       /* the cross-link subset of errors                   */
  long lost;             /* allocated clusters nobody owns (info, not error)  */
  char first[200];       /* the first error, for the test's FAIL line         */
} XcheckReport;

/* Returns r->errors (0 = clean). `say` (may be NULL) gets one line per error and a summary. */
long xcheck_fs(FATFS* fs, XcheckReport* r, FILE* say);

#endif
