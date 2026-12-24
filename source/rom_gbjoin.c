/* B568: one pass for a whole Game Boy map screen; see rom_gbjoin.h. Pure C. */
#include "rom_gbjoin.h"

#include <string.h>

/* The town jobs come first: theirs are entered most often. */
_Static_assert(RGT_JOBS + RGM1X_JOBS + RGM1_JOBS <= GB_SHAPE_JOBS, "one Gen-1 pass holds every job");
_Static_assert(RGT_JOBS + RGM2C_JOBS + RGM2_JOBS <= GB_SHAPE_JOBS, "one Gen-2 pass holds every job");

bool gbj1_open(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  g->read = read; g->ctx = ctx; g->size = size;
  t->read = read; t->ctx = ctx; t->size = size;
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP_SCRATCH_MIN) return false;

  RgtHits th; Rgm1xHits xh; Rgm1Hits mh;
  GbShapeJob jobs[RGT_JOBS + RGM1X_JOBS + RGM1_JOBS];
  GbShapeJob* const xj = jobs + RGT_JOBS;
  GbShapeJob* const mj = xj + RGM1X_JOBS;
  rgt_jobs(1, jobs, &th);
  rgm1x_jobs(xj, &xh);
  rgm1_jobs(mj, &mh);
  GbReadGuard q = { read, ctx, 0 };
  if (!gb_shapescan(gb_readguard_read, &q, size, scratch, scratch_len, jobs, RGT_JOBS + RGM1X_JOBS + RGM1_JOBS)) return false;

  g->read = gb_readguard_read; g->ctx = &q;
  const bool ok = rgm1_decide(g, mj);
  if (ok) {
    (void)rgm1x_decide(x, g, xj);
    x->read = read; x->ctx = ctx;
  }
  t->read = gb_readguard_read; t->ctx = &q;
  (void)rgt_decide(t, 1, jobs);
  g->read = read; g->ctx = ctx;
  t->read = read; t->ctx = ctx;
  if (!q.failed) return ok;
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  return false;
}

bool gbj2_open(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  g->read = read; g->ctx = ctx; g->size = size;
  t->read = read; t->ctx = ctx; t->size = size;
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP2_SCRATCH_MIN) return false;

  RgtHits th; Rgm2cHits ch; Rgm2Hits mh;
  GbShapeJob jobs[RGT_JOBS + RGM2C_JOBS + RGM2_JOBS];
  GbShapeJob* const cj = jobs + RGT_JOBS;
  GbShapeJob* const mj = cj + RGM2C_JOBS;
  rgt_jobs(2, jobs, &th);
  rgm2c_jobs(cj, &ch);
  rgm2_jobs(mj, &mh);
  GbReadGuard q = { read, ctx, 0 };
  if (!gb_shapescan(gb_readguard_read, &q, size, scratch, scratch_len, jobs, RGT_JOBS + RGM2C_JOBS + RGM2_JOBS)) return false;

  g->read = gb_readguard_read; g->ctx = &q;
  const bool ok = rgm2_decide(g, mj);
  (void)rgm2c_decide(c, gb_readguard_read, &q, size, cj);
  t->read = gb_readguard_read; t->ctx = &q;
  (void)rgt_decide(t, 2, jobs);
  g->read = read; g->ctx = ctx;
  t->read = read; t->ctx = ctx;
  if (!q.failed) return ok;
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  return false;
}
