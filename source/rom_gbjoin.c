/* B568: one pass for a whole Game Boy map screen; see rom_gbjoin.h. Pure C. */
#include "rom_gbjoin.h"
#include "rom_gbjoin_known.h"

#include <string.h>

/* The town jobs come first: theirs are entered most often. */
#define GBJ1_JOBS (RGT_JOBS + RGM1X_JOBS + RGM1_JOBS)
#define GBJ2_JOBS (RGT_JOBS + RGM2C_JOBS + RGM2_JOBS)
_Static_assert(GBJ1_JOBS <= GB_SHAPE_JOBS, "one Gen-1 pass holds every job");
_Static_assert(GBJ2_JOBS <= GB_SHAPE_JOBS, "one Gen-2 pass holds every job");

/* ---- what follows the hits, shared by the scan and the built-in places ------ */
/* The decides over a filled Gen-1 job table, read through `q`. The outputs' size is set by the caller; they leave with
 * q's own reader. A failed read refuses all three. noinline: one copy, and its frame is not the opens'. */
static bool __attribute__((noinline)) gbj1_decide_all(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, const GbShapeJob* jobs,
                                                      GbReadGuard* q) {
  const GbShapeJob* const xj = jobs + RGT_JOBS;
  const GbShapeJob* const mj = xj + RGM1X_JOBS;
  g->read = gb_readguard_read; g->ctx = q;
  const bool ok = rgm1_decide(g, mj);
  if (ok) {
    (void)rgm1x_decide(x, g, xj);
    x->read = q->read; x->ctx = q->ctx;
  }
  t->read = gb_readguard_read; t->ctx = q;
  (void)rgt_decide(t, 1, jobs);
  g->read = q->read; g->ctx = q->ctx;
  t->read = q->read; t->ctx = q->ctx;
  if (!q->failed) return ok;
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  return false;
}

static bool __attribute__((noinline)) gbj2_decide_all(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, const GbShapeJob* jobs,
                                                      GbReadGuard* q) {
  const GbShapeJob* const cj = jobs + RGT_JOBS;
  const GbShapeJob* const mj = cj + RGM2C_JOBS;
  g->read = gb_readguard_read; g->ctx = q;
  const bool ok = rgm2_decide(g, mj);
  (void)rgm2c_decide(c, gb_readguard_read, q, g->size, cj);
  t->read = gb_readguard_read; t->ctx = q;
  (void)rgt_decide(t, 2, jobs);
  g->read = q->read; g->ctx = q->ctx;
  t->read = q->read; t->ctx = q->ctx;
  if (!q->failed) return ok;
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  return false;
}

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

  return gbj1_decide_all(g, x, t, jobs, &q);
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

  return gbj2_decide_all(g, c, t, jobs, &q);
}

/* ---- known ROMs ----------------------------------------------------------- */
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

/* A row's result may reach a save, so the whole file is held against it (rom_gbjoin.h says what each total is). The sum
 * alone misses edits that cancel out; the ordered total is there to catch them (32 bits, not a proof), and tables are always
 * read from the ROM in hand. Its rotate matters: without it, bytes swapped a multiple of 1,024 bytes apart cancel. For the
 * sum, words are added as two 16-bit lanes and folded every SUM_WORDS, before a lane can overflow (128 words * 2 * 255 =
 * 65,280). The opens give `len` >= 2048; a `len` with no whole sector in it is
 * refused. The words are read as they lie: little-endian hosts and the GBA.
 * Known limit: a changed file with an unchanged header is read once here and once more by the search that follows.
 * Accepted; to be timed on a cartridge. */
#define SUM_WORDS 128u
typedef uint32_t __attribute__((may_alias)) SumWord;

bool __attribute__((noinline)) gbj_file_sum_ok(GbReadGuard* q, uint32_t size, uint8_t* scratch, uint32_t len,
                                               uint32_t* mix) {
  const uint32_t skew = (4u - ((uint32_t)(uintptr_t)scratch & 3u)) & 3u;
  uint8_t* const buf = scratch + skew;
  const uint32_t chunk = (len - skew) & ~511u;
  uint32_t total = 0u, want = 0u, a = 0u, b = 0u;
  *mix = 0u;
  if (len <= skew || chunk == 0u) return false;   /* no whole sector fits: the loop would never advance */
  for (uint32_t at = 0u; at < size; at += chunk) {
    uint32_t n = (size - at < chunk) ? size - at : chunk;
    if (!gb_readguard_read(q, at, buf, n)) return false;
    if (at == 0u) {
      want = ((uint32_t)buf[0x14E] << 8) | buf[0x14F];
      total -= (uint32_t)buf[0x14E] + buf[0x14F];
    }
    while (n & 3u) buf[n++] = 0u;
    const SumWord* w = (const SumWord*)(const void*)buf;
    for (uint32_t left = n / 4u; left != 0u;) {
      uint32_t run = (left < SUM_WORDS) ? left : SUM_WORDS, lanes = 0u;
      left -= run;
      while (run-- != 0u) {
        const uint32_t v = *w++;
        a += v;
        b = ((b << 5) | (b >> 27)) + a;   /* rotate first: see above */
        lanes += (v & 0x00FF00FFu) + ((v >> 8) & 0x00FF00FFu);
      }
      total += (lanes & 0xFFFFu) + (lanes >> 16);
    }
  }
  *mix = b;
  return (total & 0xFFFFu) == want;
}

/* The built-in row of the ROM in hand (header hash and size), or NULL: no row, or the header cannot be read. */
static const GbjKnownRow* known_row(const GbjKnownRow* rows, uint32_t count, GbReadFn read, void* ctx, uint32_t size) {
  GbVisitKey k;
  if (!visit_key(&k, false, read, ctx, size)) return NULL;
  for (uint32_t i = 0; i < count; i++)
    if (rows[i].hash == k.hash && rows[i].size == size) return &rows[i];
  return NULL;
}

static void known_rules(GbShapeJob* jobs, const GbShapeRule* rules, uint32_t n) {
  for (uint32_t k = 0; k < n; k++) jobs[k].rule = &rules[k];
}

/* Fill the job table from a row: each stored place is read and accepted by its own rule's matcher, or the row is not used.
 * `off` (GBJ_KNOWN_OFFS entries) receives the places; the jobs point into it. No read follows a failed one. */
static bool known_hits(const GbjKnownRow* row, uint32_t* off, GbShapeJob* jobs, uint32_t njobs, GbReadGuard* q,
                       uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  uint32_t at = 0;
  memcpy(off, row->off, sizeof row->off);
  for (uint32_t j = 0; j < njobs; j++) {
    const uint32_t n = row->n[j], look = jobs[j].rule->look;
    if (n > GBJ_KNOWN_OFFS - at || look > scratch_len || look > size) return false;
    jobs[j].off = off + at; jobs[j].cap = n; jobs[j].n = n;
    for (uint32_t i = 0; i < n; i++, at++)
      if (off[at] > size - look || !gb_readguard_read(q, off[at], scratch, look) || !jobs[j].rule->cb(scratch)) return false;
  }
  return true;
}

bool __attribute__((noinline)) gbj1_open_known(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx,
                                               uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP_SCRATCH_MIN) return false;
  const GbjKnownRow* row = known_row(rom_gbjoin_known1, ROM_GBJOIN_KNOWN_PER_GEN, read, ctx, size);
  if (!row) return false;

  GbShapeJob jobs[GBJ1_JOBS];
  uint32_t off[GBJ_KNOWN_OFFS];
  GbReadGuard q = { read, ctx, 0 };
  known_rules(jobs, rgt1_rules, RGT_JOBS);
  known_rules(jobs + RGT_JOBS, rgm1x_rules, RGM1X_JOBS);
  known_rules(jobs + RGT_JOBS + RGM1X_JOBS, rgm1_rules, RGM1_JOBS);
  if (!known_hits(row, off, jobs, GBJ1_JOBS, &q, size, scratch, scratch_len)) return false;
  g->size = size; t->size = size;
  uint32_t mix = 0u;
  if (gbj1_decide_all(g, x, t, jobs, &q) && x->ok && x->hid_ok && t->gen &&
      gbj_file_sum_ok(&q, size, scratch, scratch_len, &mix) && mix == row->mix) return true;
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  return false;
}

bool __attribute__((noinline)) gbj2_open_known(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx,
                                               uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP2_SCRATCH_MIN) return false;
  const GbjKnownRow* row = known_row(rom_gbjoin_known2, ROM_GBJOIN_KNOWN_PER_GEN, read, ctx, size);
  if (!row) return false;

  GbShapeJob jobs[GBJ2_JOBS];
  uint32_t off[GBJ_KNOWN_OFFS];
  GbReadGuard q = { read, ctx, 0 };
  known_rules(jobs, rgt2_rules, RGT_JOBS);
  known_rules(jobs + RGT_JOBS, rgm2c_rules, RGM2C_JOBS);
  known_rules(jobs + RGT_JOBS + RGM2C_JOBS, rgm2_rules, RGM2_JOBS);
  if (!known_hits(row, off, jobs, GBJ2_JOBS, &q, size, scratch, scratch_len)) return false;
  g->size = size; t->size = size;
  uint32_t mix = 0u;
  if (gbj2_decide_all(g, c, t, jobs, &q) && c->ok && t->gen && g->scenes_off && g->sprmove_off &&
      gbj_file_sum_ok(&q, size, scratch, scratch_len, &mix) && mix == row->mix) return true;
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  return false;
}

/* ---- the visit cache ------------------------------------------------------- */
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
    /* the built-in places first, on every fill; it has returned before the scan is entered */
    if (!gbj1_open_known(&v->g, &v->x, &v->t, read, ctx, size, scratch, scratch_len) &&
        !gbj1_open(&v->g, &v->x, &v->t, read, ctx, size, scratch, scratch_len)) { memset(v, 0, sizeof *v); return false; }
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
    /* the built-in places first, on every fill; it has returned before the scan is entered */
    if (!gbj2_open_known(&v->g, &v->c, &v->t, read, ctx, size, scratch, scratch_len) &&
        !gbj2_open(&v->g, &v->c, &v->t, read, ctx, size, scratch, scratch_len)) { memset(v, 0, sizeof *v); return false; }
    v->g.read = 0; v->g.ctx = 0; v->t.read = 0; v->t.ctx = 0;
    v->key = now;
  }
  *g = v->g; g->read = read; g->ctx = ctx;
  if (c) *c = v->c;   /* the colour tables hold no reader */
  if (t) { *t = v->t; t->read = read; t->ctx = ctx; }
  return true;
}
