/* Host test P470-WORDING: B472 (read-only box-title legend) + B476 (load screen after a refused card write).
 * Pure: pdna_layout.h's real selector functions, plus source-shape pins that the shipped call sites USE them.
 * Run from the project root.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_p470_wording_test.c -o /tmp/hp470w && /tmp/hp470w
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pdna_layout.h"

static int fails = 0, checks = 0;
static void ck(int ok, const char* what) { checks++; if (!ok) { fails++; printf("  FAIL %s\n", what); } }

static char* slurp(const char* path) {
  FILE* f = fopen(path, "rb"); if (!f) return NULL;
  char* b = malloc(2u << 20); size_t n = fread(b, 1, (2u << 20) - 1, f); fclose(f); b[n] = 0; return b;
}

int main(void) {
  /* B472: the legend names exactly the working keys. */
  ck(strcmp(pdna_title_legend(1, 1), "L/R box  A name  SELECT menu") == 0, "editable: full legend");
  ck(!strstr(pdna_title_legend(0, 0), "A name") && !strstr(pdna_title_legend(0, 0), "SELECT"), "read-only: no A, no SEL");
  ck(!strstr(pdna_title_legend(0, 1), "A name") && strstr(pdna_title_legend(0, 1), "SELECT menu"), "menu only: SEL, no A name");
  ck(strstr(pdna_title_legend(1, 0), "A name") && !strstr(pdna_title_legend(1, 0), "SELECT"), "rename only: A, no SEL");
  /* B476: only a failed READ after a latched write failure is a write problem. */
  ck(pdna_loadfail_is_write(1, 1) == 1, "read failed after a write failure -> write wording");
  ck(pdna_loadfail_is_write(1, 0) == 0, "genuine read error keeps the read wording");
  ck(pdna_loadfail_is_write(0, 1) == 0, "a parse verdict never becomes a write problem");
  ck(strcmp(PDNA_LOADFAIL_READ_L1, "Cannot read this save.") == 0, "read wording unchanged");
  /* source shape: the call sites use the shared pieces. */
  char* box = slurp("source/pdna_box.c"); char* mn = slurp("source/pdna_main.c");
  ck(box && mn, "sources readable (run from the project root)");
  if (box && mn) {
    ck(strstr(box, "f = pdna_title_legend(title_a_ok(src, box), title_sel_ok(src, box));") != NULL, "draw_footer uses the selector with the key predicates");
    ck(strstr(box, "if (title_a_ok(src, box)) {") != NULL && strstr(box, "if (title_sel_ok(src, box)) {") != NULL, "the key handlers use the SAME predicates");
    ck(strstr(box, "\"L/R box  A name  SELECT menu\"") == NULL, "no literal full legend left in pdna_box.c");
    ck(strstr(mn, "s_card_write_failed = true;") != NULL && strstr(mn, "s_card_write_failed = false;") != NULL, "backup-failure arm latches, a verified write clears");
    ck(strstr(mn, "{ err = sf_status_str(st); rd_failed = true; }") != NULL, "a failed read sets rd_failed");
    ck(strstr(mn, "else s_card_write_failed = false;               /* a read that works") != NULL, "a successful read clears the latch (F1)");
    ck(strstr(mn, "s_card_write_failed = false;                   /* shown once") != NULL, "the load-failure screen consumes the latch");
    ck(strstr(mn, "s_card_write_failed = false;                     /* P470 B476: a verified write") != NULL, "a verified write clears the latch");
    ck(strstr(mn, "pdna_loadfail_is_write(rd_failed, s_card_write_failed)") != NULL, "load failure screen classifies through the shared function");
    ck(strstr(mn, "wfail ? PDNA_LOADFAIL_WRITE_L1 : PDNA_LOADFAIL_READ_L1") != NULL, "load failure screen draws the write title only when classified");
  }
  free(box); free(mn);
  printf("p470 wording: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
