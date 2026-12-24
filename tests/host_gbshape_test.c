/* Host test for source/gb_shapescan.c (B568), synthetic buffers only: no ROM, no game bytes.
 *   - several patterns of different lengths, one pass: the hit lists equal a plain byte loop that calls the matcher with
 *     NO gate, for several scratch sizes and file sizes, with patterns planted across every chunk edge and in the last bytes;
 *   - the scratch is malloc'd at its exact size (run under -fsanitize=address: nothing is read past the window);
 *   - hits past cap are counted and not stored;
 *   - a read failing at the first, a middle or the last read refuses, and no further read is made;
 *   - too small a scratch, too short a file, 0 or 17 jobs refuse with no read.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbshape_test.c source/gb_shapescan.c -o /tmp/hgbshape && /tmp/hgbshape */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gb_shapescan.h"

static int g_fail = 0, g_run = 0;
#define CHECK(c, ...) do { g_run++; if (!(c)) { g_fail++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { const uint8_t* d; uint32_t n; uint32_t reads, fail_at; } Mem;   /* fail_at: 1-based read that fails, 0 = none */
static bool rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Mem* m = ctx;
  m->reads++;
  if (m->reads == m->fail_at) return false;
  if (off > m->n || len > m->n - off) { printf("  FAIL: read past the file\n"); g_fail++; return false; }
  memcpy(dst, m->d + off, len);
  return true;
}

/* Made-up patterns. Each has a first byte (or none), a byte in a range, and a last byte. */
#define LOOK_A 3u
#define LOOK_B 18u
#define LOOK_C 33u
#define LOOK_D 432u
#define LOOK_E 722u
static int cb_a(const uint8_t* w) { return w[0] == 0xA5 && w[1] == 0x5A && w[2] == 0x11; }
static int cb_b(const uint8_t* w) { return w[0] == 0xA5 && w[1] >= 0x40 && w[1] <= 0x7F && w[LOOK_B - 1] == 0x5A; }
static int cb_c(const uint8_t* w) { return w[1] >= 0x40 && w[1] <= 0x7F && w[3] == 0xC3 && w[LOOK_C - 1] == 0x3C; }   /* any first byte */
static int cb_d(const uint8_t* w) { return w[0] <= 0x7F && w[33] == 0x00 && w[LOOK_D - 1] == 0x77; }                  /* a first-byte range */
static int cb_e(const uint8_t* w) { return w[360] == 0xFF && w[LOOK_E - 1] == 0xFF; }

static const GbShapeRule RULES[] = {
  { cb_a, LOOK_A, 0xA5, 0xA5, { { 1, 0x5A, 0x5A }, GB_SHAPE_NOTEST } },
  { cb_b, LOOK_B, 0xA5, 0xA5, { { 1, 0x40, 0x7F }, { LOOK_B - 1, 0x5A, 0x5A } } },
  { cb_c, LOOK_C, 0x00, 0xFF, { { 1, 0x40, 0x7F }, { 3, 0xC3, 0xC3 } } },
  { cb_d, LOOK_D, 0x00, 0x7F, { { 33, 0x00, 0x00 }, GB_SHAPE_NOTEST } },
  { cb_e, LOOK_E, 0x00, 0xFF, { { 360, 0xFF, 0xFF }, { LOOK_E - 1, 0xFF, 0xFF } } },
};
#define NR (sizeof RULES / sizeof RULES[0])

static void plant(uint8_t* d, uint32_t n, uint32_t at, unsigned which) {
  if (at > n || n - at < RULES[which].look) return;   /* (an edge below the look wraps: skipped) */
  uint8_t* w = d + at;
  switch (which) {
    case 0: w[0] = 0xA5; w[1] = 0x5A; w[2] = 0x11; break;
    case 1: w[0] = 0xA5; w[1] = 0x40 + (at % 0x40); w[LOOK_B - 1] = 0x5A; break;
    case 2: w[1] = 0x7F; w[3] = 0xC3; w[LOOK_C - 1] = 0x3C; break;
    case 3: w[0] = (uint8_t)(at % 0x80); w[33] = 0; w[LOOK_D - 1] = 0x77; break;
    default: w[360] = 0xFF; w[LOOK_E - 1] = 0xFF; break;
  }
}

static uint32_t rng = 0x12345678u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

#define CAP 4096u
static uint32_t got_off[NR][CAP], want_off[NR][CAP];

/* one buffer, one scratch size: scan vs a plain loop with no gate */
static void compare(const uint8_t* d, uint32_t n, uint32_t scratch_len, const char* what) {
  GbShapeJob job[NR];
  for (unsigned j = 0; j < NR; j++) job[j] = (GbShapeJob){ &RULES[j], got_off[j], CAP, 99u };
  uint8_t* scratch = malloc(scratch_len);
  Mem m = { d, n, 0, 0 };
  int ok = gb_shapescan(rd, &m, n, scratch, scratch_len, job, NR);
  free(scratch);
  CHECK(ok, "%s: n=%u scratch=%u refused", what, n, scratch_len);
  if (!ok) return;
  for (unsigned j = 0; j < NR; j++) {
    uint32_t want = 0;
    for (uint32_t i = 0; i + RULES[j].look <= n; i++)
      if (RULES[j].cb(d + i)) { if (want < CAP) want_off[j][want] = i; want++; }
    CHECK(job[j].n == want, "%s: n=%u scratch=%u job %u: %u hits, want %u", what, n, scratch_len, j, job[j].n, want);
    uint32_t stored = want < CAP ? want : CAP;
    CHECK(job[j].n != want || memcmp(got_off[j], want_off[j], stored * 4u) == 0,
          "%s: n=%u scratch=%u job %u: offsets differ", what, n, scratch_len, j);
  }
}

static void sweep(void) {
  static const uint32_t SCRATCH[] = { 1536u, 2048u, 3000u, 4096u, 5632u, 8192u };
  static const uint32_t SIZES[] = { LOOK_E, 1024u, 1535u, 4096u, 8192u, 16385u, 70001u };
  for (unsigned s = 0; s < sizeof SIZES / sizeof SIZES[0]; s++) {
    uint32_t n = SIZES[s];
    uint8_t* d = malloc(n);
    for (unsigned k = 0; k < sizeof SCRATCH / sizeof SCRATCH[0]; k++) {
      /* noise, then patterns across every multiple of 512 and in the last bytes */
      for (uint32_t i = 0; i < n; i++) d[i] = (uint8_t)rnd();
      for (uint32_t edge = 512u; edge < n; edge += 512u)
        for (unsigned j = 0; j < NR; j++) plant(d, n, edge - 1u - (rnd() % RULES[j].look), j);
      for (unsigned j = 0; j < NR; j++) plant(d, n, n - RULES[j].look, j);
      compare(d, n, SCRATCH[k], "edges");
      /* every start around one edge, one pattern at a time */
      for (unsigned j = 0; j < NR && n > 4096u; j++)
        for (uint32_t back = 0; back <= RULES[j].look; back += (RULES[j].look > 40u ? 37u : 1u)) {
          memset(d, 0x80, n);
          plant(d, n, 4096u - back, j);
          compare(d, n, SCRATCH[k], "slide");
        }
      /* each pattern alone in the very last position */
      for (unsigned j = 0; j < NR; j++) {
        memset(d, 0x80, n);
        plant(d, n, n - RULES[j].look, j);
        compare(d, n, SCRATCH[k], "tail");
        CHECK(want_off[j][0] == n - RULES[j].look, "tail: job %u not planted at the end", j);
      }
    }
    free(d);
  }
}

/* a file that exactly fills the scratch, all 0xFF: every gate that can pass does, so a bound that is one byte too wide
 * reads past the malloc'd block (ASan) */
static void full_window(void) {
  static const uint32_t N[] = { 2048u, 4096u, 8192u };
  for (unsigned k = 0; k < 3; k++) {
    uint8_t* d = malloc(N[k]);
    memset(d, 0xFF, N[k]);
    compare(d, N[k], N[k], "full window");
    free(d);
  }
}

static void past_cap(void) {
  uint32_t n = 8192u;
  uint8_t* d = calloc(n, 1);
  for (uint32_t i = 0; i < 6; i++) plant(d, n, 100u + 700u * i, 0);
  uint32_t off[6] = { 0, 0, 0, 0, 0, 0xDEADBEEFu };
  GbShapeJob job = { &RULES[0], off, 5u, 0 };
  uint8_t scratch[2048];
  Mem m = { d, n, 0, 0 };
  CHECK(gb_shapescan(rd, &m, n, scratch, sizeof scratch, &job, 1), "past cap: refused");
  CHECK(job.n == 6u, "past cap: n=%u, want 6", job.n);
  CHECK(off[4] == 100u + 2800u && off[5] == 0xDEADBEEFu, "past cap: stored %u, sentinel %x", off[4], off[5]);
  free(d);
}

static void failed_reads(void) {
  uint32_t n = 65536u;
  uint8_t* d = calloc(n, 1);
  uint32_t off[4];
  GbShapeJob job = { &RULES[2], off, 4u, 0 };
  uint8_t scratch[4096];
  Mem m = { d, n, 0, 0 };
  CHECK(gb_shapescan(rd, &m, n, scratch, sizeof scratch, &job, 1), "clean run refused");
  const uint32_t total = m.reads;
  CHECK(total > 3u, "only %u reads", total);
  const uint32_t at[3] = { 1u, total / 2u, total };
  for (int k = 0; k < 3; k++) {
    Mem f = { d, n, 0, at[k] };
    CHECK(!gb_shapescan(rd, &f, n, scratch, sizeof scratch, &job, 1), "read %u failing: not refused", at[k]);
    CHECK(f.reads == at[k], "read %u failing: %u reads made", at[k], f.reads);
  }
  free(d);
}

static void refusals(void) {
  uint8_t d[2048] = { 0 }, scratch[2048];
  uint32_t off[2];
  GbShapeJob jobs[GB_SHAPE_JOBS + 1u];
  for (unsigned j = 0; j <= GB_SHAPE_JOBS; j++) jobs[j] = (GbShapeJob){ &RULES[4], off, 2u, 0 };
  Mem m = { d, sizeof d, 0, 0 };
  CHECK(!gb_shapescan(rd, &m, sizeof d, scratch, 1535u, jobs, 1), "a 1535-byte scratch for a 722 look was taken");
  CHECK(!gb_shapescan(rd, &m, LOOK_E - 1u, scratch, sizeof scratch, jobs, 1), "a file shorter than the look was taken");
  CHECK(!gb_shapescan(rd, &m, sizeof d, scratch, sizeof scratch, jobs, 0), "0 jobs");
  CHECK(!gb_shapescan(rd, &m, sizeof d, scratch, sizeof scratch, jobs, GB_SHAPE_JOBS + 1u), "17 jobs");
  CHECK(m.reads == 0u, "a refusal read the file (%u)", m.reads);
  CHECK(gb_shapescan(rd, &m, sizeof d, scratch, sizeof scratch, jobs, GB_SHAPE_JOBS), "16 jobs refused");
}

int main(void) {
  sweep();
  full_window();
  past_cap();
  failed_reads();
  refusals();
  printf("host_gbshape_test: %d checks, %d failed\n", g_run, g_fail);
  return g_fail != 0;
}
