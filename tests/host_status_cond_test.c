/* source/status_cond.c under test (B525 tests 1 + 2).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_status_cond_test.c \
 *      source/status_cond.c -o /tmp/hstcond && /tmp/hstcond
 *
 * Expectations are a HAND-WRITTEN table (format facts: sleep bits 0-2, PSN 3, BRN 4, FRZ 5,
 * PAR 6, Gen-3 TOX 7; retail priority Gen 1/2 FNT PSN BRN FRZ PAR SLP, Gen 3 FNT PSN/TOX
 * PAR SLP FRZ BRN). A second, independent priority-list oracle sweeps all 256 bytes x 3
 * generations; it shares no code with status_cond.c. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "status_cond.h"

static int g_fail, g_n;
static void chk(int ok, const char* what, int gen, int st) {
  g_n++;
  if (!ok) { g_fail++; printf("FAIL gen%d st=0x%02x: %s\n", gen, st, what); }
}
static const char* tag(int gen, int st, int hp) {
  static char b[SC_TAG_MAX + 4];
  sc_tag(gen, (uint8_t)st, (uint16_t)hp, b, (int)sizeof b);
  return b;
}

/* literal rows: {gen, byte, hp, expected} */
static const struct { int gen, st, hp; const char* want; } T[] = {
  {1, 0x00, 5, "OK"}, {2, 0x00, 5, "OK"}, {3, 0x00, 5, "OK"},
  {1, 0x00, 0, "FNT"}, {2, 0x40, 0, "FNT"}, {3, 0x80, 0, "FNT"},
  {1, 0x01, 5, "SLP1"}, {1, 0x07, 5, "SLP7"}, {3, 0x03, 5, "SLP3"},
  {1, 0x08, 5, "PSN"}, {2, 0x08, 5, "PSN"}, {3, 0x08, 5, "PSN"},
  {3, 0x80, 5, "TOX"}, {3, 0x88, 5, "TOX"},
  {1, 0x10, 5, "BRN"}, {3, 0x10, 5, "BRN"},
  {1, 0x20, 5, "FRZ"}, {3, 0x20, 5, "FRZ"},
  {1, 0x40, 5, "PAR"}, {3, 0x40, 5, "PAR"},
  /* priority: Gen 1/2 PSN > BRN > FRZ > PAR > SLP; Gen 3 PSN > PAR > SLP > FRZ > BRN */
  {1, 0x48, 5, "PSN"}, {1, 0x50, 5, "BRN"}, {1, 0x60, 5, "FRZ"}, {1, 0x41, 5, "PAR"},
  {3, 0x48, 5, "PSN"}, {3, 0x41, 5, "PAR"}, {3, 0x21, 5, "SLP1"}, {3, 0x30, 5, "FRZ"},
  {3, 0x50, 5, "PAR"}, {3, 0x11, 5, "SLP1"},
};

static const char* oracle(int gen, int st, int hp) {
  static const char* const SLP[8] = { "", "SLP1", "SLP2", "SLP3", "SLP4", "SLP5", "SLP6", "SLP7" };
  if (hp == 0) return "FNT";
  if (gen == 3) {
    if (st & 0x80) return "TOX";
    if (st & 0x08) return "PSN";
    if (st & 0x40) return "PAR";
    if (st & 0x07) return SLP[st & 7];
    if (st & 0x20) return "FRZ";
    if (st & 0x10) return "BRN";
    return "OK";
  }
  if (st & 0x08) return "PSN";
  if (st & 0x10) return "BRN";
  if (st & 0x20) return "FRZ";
  if (st & 0x40) return "PAR";
  if (st & 0x07) return SLP[st & 7];
  return "OK";
}

/* canonical cycles written out by hand */
static const int C12[12] = { 0x00, 1, 2, 3, 4, 5, 6, 7, 0x08, 0x10, 0x20, 0x40 };
static const int C13[13] = { 0x00, 1, 2, 3, 4, 5, 6, 7, 0x08, 0x80, 0x10, 0x20, 0x40 };

int main(void) {
  for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++)
    chk(strcmp(tag(T[i].gen, T[i].st, T[i].hp), T[i].want) == 0, "literal row", T[i].gen, T[i].st);
  for (int gen = 1; gen <= 3; gen++)
    for (int st = 0; st < 256; st++) {
      chk(strcmp(tag(gen, st, 7), oracle(gen, st, 7)) == 0, "oracle sweep", gen, st);
      chk(strcmp(tag(gen, st, 0), "FNT") == 0, "hp0 is FNT", gen, st);
    }
  { char b[3]; int n = sc_tag(3, 0x03, 5, b, 3);               /* truncation is safe, never overruns */
    chk(n == 2 && b[2] == 0, "short buffer", 3, 3);
    chk(sc_tag(3, 0, 5, 0, 8) == 0, "null out", 3, 0);
    chk(sc_tag(4, 0, 5, b, 3) == 0, "bad gen", 4, 0); }
  /* Test 2: cycle, wrap, snap */
  for (int gen = 1; gen <= 3; gen++) {
    const int* c = (gen == 3) ? C13 : C12;
    int n = (gen == 3) ? 13 : 12;
    for (int i = 0; i < n; i++) {
      chk(sc_step(gen, (uint8_t)c[i], 1) == c[(i + 1) % n], "step +1", gen, c[i]);
      chk(sc_step(gen, (uint8_t)c[i], -1) == c[(i + n - 1) % n], "step -1", gen, c[i]);
    }
    int st = 0;
    for (int k = 0; k < n; k++) st = sc_step(gen, (uint8_t)st, 1);
    chk(st == 0, "full cycle returns to OK", gen, st);
    chk(sc_step(gen, 0x48, 1) == 0 && sc_step(gen, 0x48, -1) == 0, "multi-bit snaps to OK", gen, 0x48);
    chk(sc_step(gen, 0x0B, 1) == 0, "SLP+PSN snaps to OK", gen, 0x0B);
  }
  chk(sc_step(1, 0x80, 1) == 0 && sc_step(2, 0x80, -1) == 0, "TOX outside gen 3 snaps", 1, 0x80);
  chk(sc_press(0) == 0x08 && sc_press(0x08) == 0 && sc_press(0x80) == 0 && sc_press(0x03) == 0 &&
      sc_press(0x48) == 0, "press toggles OK/PSN", 3, 0);
  printf("%d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
