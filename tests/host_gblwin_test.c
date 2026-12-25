/* B571: gbl_win_read (source/rom_gblearn.c, included for its static) against a plain reader: random reads of files whose
 * size is no multiple of 512, straddles, reads past the end, failed fills.
 *
 *   cc -std=c11 -I source tests/host_gblwin_test.c source/gb_edit.c source/data_tables.c source/gb_session.c source/gen1_save.c \
 *      source/gen1_write.c source/gen2_save.c source/gen2_write.c -o /tmp/hgblwin && /tmp/hgblwin
 */
#include "../source/rom_gblearn.c"
#include <stdio.h>

static uint8_t g_d[5000];
static uint32_t g_size, g_out;       /* g_out: fills asked beyond the file */
static int g_fail_in = -1, g_fired;
static bool plain(void* ctx, uint32_t off, void* buf, uint32_t len) {
  (void)ctx;
  if (off > g_size || len > g_size - off) { g_out++; return false; }
  if (g_fail_in >= 0 && g_fail_in-- == 0) { g_fired++; memset(buf, 0xEE, len); return false; }
  memcpy(buf, g_d + off, len);
  return true;
}
static uint32_t g_x = 2463534242u;
static uint32_t rnd(uint32_t n) { g_x ^= g_x << 13; g_x ^= g_x >> 17; g_x ^= g_x << 5; return g_x % n; }

int main(void) {
  static const uint32_t sizes[] = { 1u, 511u, 512u, 513u, 1300u, 4096u, 4999u };
  static uint8_t mem[2u * GBL_WIN];
  int bad = 0, past = 0;
  for (uint32_t i = 0; i < sizeof g_d; i++) g_d[i] = (uint8_t)(rnd(251u) + 1u);
  for (uint32_t s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
    g_size = sizes[s];
    GblWin w = { plain, NULL, mem, g_size, { GBL_NO_WIN, GBL_NO_WIN }, 0, false };
    for (int t = 0; t < 60000; t++) {
      uint8_t got[600];
      const uint32_t off = rnd(g_size + 40u), len = rnd(8u) ? 1u + rnd(4u) : rnd(600u);
      const int fired = g_fired;
      g_fail_in = rnd(50u) ? -1 : 0;
      w.failed = false;
      const bool fits = off <= g_size && len <= g_size - off;
      const bool ok = gbl_win_read(&w, off, got, len);
      if (!fits) past++;
      if (g_fired != fired) { if (ok || !w.failed) bad++; }
      else if (ok != fits || w.failed || (ok && memcmp(got, g_d + off, len))) bad++;
    }
  }
  const bool good = bad == 0 && g_out == 0 && g_fired > 1000 && past > 1000;
  printf("host_gblwin: 420000 reads, %d failed fills, %d past the end, %u fills beyond the file, %d wrong\n", g_fired, past, (unsigned)g_out, bad);
  return good ? 0 : 1;
}
