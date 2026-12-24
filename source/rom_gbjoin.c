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

/* ---- the visit cache ------------------------------------------------------- */
#define KEY_AT    0x100u
#define KEY_BYTES 0x50u   /* title, type, size codes and both checksums */

/* The key of the ROM open now. False when its header cannot be read. noinline: its buffer is gone before the scan. */
static bool __attribute__((noinline)) visit_key(GbVisitKey* k, bool fused, GbReadFn read, void* ctx, uint32_t size) {
  uint8_t h[KEY_BYTES];
  memset(k, 0, sizeof *k);
  if (!read || size < KEY_AT + KEY_BYTES || !read(ctx, KEY_AT, h, KEY_BYTES)) return false;
  uint32_t x = 0x811C9DC5u;   /* FNV-1a */
  for (uint32_t i = 0; i < KEY_BYTES; i++) x = (x ^ h[i]) * 0x01000193u;
  k->size = size; k->hash = x; k->fused = fused ? 1u : 0u; k->ok = 1u;
  return true;
}

static bool visit_same(const GbVisitKey* kept, const GbVisitKey* now) {
  return kept->ok && kept->size == now->size && kept->hash == now->hash && kept->fused == now->fused;
}

bool gbj1_visit_open(Gbj1Visit* v, bool fused, RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  if (g) memset(g, 0, sizeof *g);
  if (x) memset(x, 0, sizeof *x);
  if (t) memset(t, 0, sizeof *t);
  GbVisitKey now;
  if (!v || !g || !visit_key(&now, fused, read, ctx, size)) return false;
  if (!visit_same(&v->key, &now)) {
    memset(v, 0, sizeof *v);
    if (!gbj1_open(&v->g, &v->x, &v->t, read, ctx, size, scratch, scratch_len)) { memset(v, 0, sizeof *v); return false; }
    v->g.read = 0; v->g.ctx = 0; v->x.read = 0; v->x.ctx = 0; v->t.read = 0; v->t.ctx = 0;
    v->key = now;
  }
  *g = v->g; g->read = read; g->ctx = ctx;
  if (x) { *x = v->x; x->read = read; x->ctx = ctx; }
  if (t) { *t = v->t; t->read = read; t->ctx = ctx; }
  return true;
}

bool gbj2_visit_open(Gbj2Visit* v, bool fused, RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  if (g) memset(g, 0, sizeof *g);
  if (c) memset(c, 0, sizeof *c);
  if (t) memset(t, 0, sizeof *t);
  GbVisitKey now;
  if (!v || !g || !visit_key(&now, fused, read, ctx, size)) return false;
  if (!visit_same(&v->key, &now)) {
    memset(v, 0, sizeof *v);
    if (!gbj2_open(&v->g, &v->c, &v->t, read, ctx, size, scratch, scratch_len)) { memset(v, 0, sizeof *v); return false; }
    v->g.read = 0; v->g.ctx = 0; v->t.read = 0; v->t.ctx = 0;
    v->key = now;
  }
  *g = v->g; g->read = read; g->ctx = ctx;
  if (c) *c = v->c;   /* the colour tables hold no reader */
  if (t) { *t = v->t; t->read = read; t->ctx = ctx; }
  return true;
}
