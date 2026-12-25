/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Where the Game Boy corpus is, for the tests that must not pass quietly without it: PDNA_ROMS at run time, else the
 * compile-time folder. No corpus is a SKIP (the runner counts it); a PDNA_ROMS the caller named that lacks it is a
 * failure. PDNA_ROMS_DEFAULTED says the runner filled the variable in itself (tests/run_host_tests.py). */
#ifndef GBCORPUS_H
#define GBCORPUS_H
#include <stdio.h>
#include <stdlib.h>
#include "pdna_paths.h"

static const char* gb_corpus(void) {
  static char dir[1024];
  const char* env = getenv("PDNA_ROMS");
  snprintf(dir, sizeof dir, "%s/gb", env ? env : PDNA_ROMS);
  return dir;
}

/* main()'s return value when `name` cannot be loaded. */
static int gb_corpus_missing(const char* name) {
  if (getenv("PDNA_ROMS") && !getenv("PDNA_ROMS_DEFAULTED")) {
    printf("FAIL: PDNA_ROMS is set but %s/%s is not there\n", gb_corpus(), name);
    return 1;
  }
  printf("SKIP (no %s/%s)\n", gb_corpus(), name);
  return 0;
}

#endif
