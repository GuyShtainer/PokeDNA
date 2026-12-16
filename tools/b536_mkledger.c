/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Guy Shtainer */
/* b536_mkledger.c -- B536 lane b536-sd test fixture (host only, never in a ROM build).
 *
 *   b536_mkledger <template.pds> <new-key-hex16> <out.pds> [native]
 *
 * Re-keys a real ledger file (one the app itself wrote on a virtual card): the same entries, a new 64-bit key in the
 * header, every crc16 recomputed by the product's own gb_sidecar.c (gbsc_init / gbsc_get / gbsc_add), so the output
 * passes gbsc_header_ok + gbsc_count exactly like a file the app wrote. Used to plant an orphan "<key>.pds.tmp" under the
 * key of a real Emerald PC mon (ZD-1 d).
 * `native` also rewrites every entry as a CLAIMED NATIVE_HOME / ABROAD_G3 record (what a mon that left for another game
 * looks like to TRANSFERS: xfer_plant_entry's shape), the kind whose absence reads LOST or UNREAD (ZD-1 b).
 *
 *   cc -std=c11 -Wall -Wextra -I source tools/b536_mkledger.c source/gb_sidecar.c source/gb_edit.c ... -o b536_mkledger
 * (tools/b536_sd_vsd.py builds it with the exact line it needs.) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gb_sidecar.h"
#include "xfer_rec.h"   /* XR_KIND_* / XR_STATE_* / XR_DIR_* */

int main(int argc, char** argv) {
  if (argc != 4 && argc != 5) { fprintf(stderr, "usage: %s template.pds key-hex16 out.pds [native]\n", argv[0]); return 2; }
  static uint8_t in[GBSC_FILE_MAX], out[GBSC_FILE_MAX];
  FILE* f = fopen(argv[1], "rb");
  if (!f) { perror(argv[1]); return 1; }
  uint32_t n = (uint32_t)fread(in, 1, sizeof in, f);
  fclose(f);
  int cnt = gbsc_count(in, n);
  if (cnt < 0) { fprintf(stderr, "template is not a valid ledger file\n"); return 1; }
  if (strlen(argv[2]) != 16) { fprintf(stderr, "key must be 16 hex digits\n"); return 2; }
  uint64_t key = strtoull(argv[2], NULL, 16);
  uint32_t len = (uint32_t)gbsc_init(out, key);
  for (int i = 0; i < cnt; i++) {
    GbscEntry e;
    int ok = gbsc_get(in, n, i, &e);
    if (ok && argc == 5 && strcmp(argv[4], "native") == 0) {
      e.kind = XR_KIND_NATIVE_HOME; e.state = XR_STATE_CLAIMED; e.direction = XR_DIR_ABROAD_G3; e.claimed = 1;
    }
    if (!ok || gbsc_add(out, &len, sizeof out, &e) < 0) { fprintf(stderr, "entry %d failed\n", i); return 1; }
  }
  if (gbsc_count(out, len) != cnt) { fprintf(stderr, "self-check failed\n"); return 1; }
  f = fopen(argv[3], "wb");
  if (!f || fwrite(out, 1, len, f) != len) { perror(argv[3]); return 1; }
  fclose(f);
  return 0;
}
