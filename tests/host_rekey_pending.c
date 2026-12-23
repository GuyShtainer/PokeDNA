// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Guy Shtainer
/* B567 L3: the re-key moves this session's pending transfer with the chain. The real app_xfer_pid_rekey and
 * app_xfer_promote (cut out of source/pdna_main.c by host_rekey_pending_test.py) over the real chain on a RAM disk;
 * fixtures and helpers are the re-key resume test's. */
#include "host_xfer_rekey_resume_test.c"   /* its own main is not run: the constructor below exits first */
typedef struct { bool needs_rekey, from_transfers; char old_path[GBSC_PATH_MAX]; char new_path[GBSC_PATH_MAX]; } XferRekeyPlan;
static uint64_t g_xd_key; static int16_t g_xd_idx = -1; static uint8_t g_xd_chunk; static bool g_xd_g3home; static int told;
#define UI_WARN 0
#define PDNA_XFER_REKEY_FAILED_TITLE "T"
#define PDNA_XFER_REKEY_FAILED_XL1 "X"
#define PDNA_XFER_REKEY_FAILED_L1 "L"
static void msg_wait(const char* a, int c, const char* b, const char* d) { (void)a; (void)c; (void)b; (void)d; told++; }
static void rmbl_pause(void) {} static void rmbl_resume(void) {} static void app_journal_cross(void) {}
#include "log.h"
#include "cut.inc"

static int bad, checks;
#define OK(c, ...) do { checks++; if (!(c)) { bad++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

/* a card with one pending entry for KEY, the RAM key set as the transfer leaves it */
static int seed_pending(uint64_t ram_key) {
  fresh_card(); mk_sidecar(); mark_migrated(); (void)f_mkdir(MD);
  GbscEntry e; mk_entry(&e, 1); uint32_t len = 0; char p[GBSC_PATH_MAX]; unsigned n = 0;
  write_file(P0, 7, 0, false);
  int idx = xr_chain_append(KEY, &e, g_buf, GBSC_FILE_MAX, &len, p, &n);
  g_xd_key = ram_key; g_xd_idx = (int16_t)idx; g_xd_chunk = (uint8_t)n; told = 0;
  return idx;
}
static XferRekeyPlan the_plan(void) {
  XferRekeyPlan pl; memset(&pl, 0, sizeof pl); pl.needs_rekey = true;
  (void)xr_path_for_key(pl.old_path, KEY); (void)xr_path_for_key(pl.new_path, KEY2);
  return pl;
}

__attribute__((constructor)) static void rekey_pending(void) {
  XferRekeyPlan pl;
  seed_pending(KEY); pl = the_plan(); app_xfer_pid_rekey(&pl);
  OK(!told && !exists(P0), "the re-key itself failed (told %d)", told);
  OK(g_xd_key == KEY2, "the pending key stayed on the old Pokemon");
  OK(app_xfer_promote() && !app_xfer_pending(), "the pending transfer could not be promoted after the re-key");

  seed_pending(KEY ^ 0x100); pl = the_plan(); app_xfer_pid_rekey(&pl);
  OK(g_xd_key == (KEY ^ 0x100), "another Pokemon's pending key moved");

  seed_pending(KEY); pl = the_plan();
  write_file(K2P0, 3, 0, false);                        /* someone else's record stands under the new key: refused */
  app_xfer_pid_rekey(&pl);
  OK(told == 1 && exists(P0), "the re-key was not refused (told %d)", told);
  OK(g_xd_key == KEY, "the pending key moved although the file did not");
  printf("rekey pending: %d checks, %d failed\n", checks, bad);
  fflush(stdout); _Exit(bad ? 1 : 0);
}
