/* B568: one pass for a whole Game Boy map screen; see rom_gbjoin.h. Pure C. */
#include "rom_gbjoin.h"
#include "rom_gbjoin_known.h"
#include "rom_gbplaces.h"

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

/* ---- the found places as a row --------------------------------------------- */
/* Into the zeroed `made`; left all zero when a job's hits were not all kept or they do not fit. */
static void __attribute__((noinline)) row_take(GbjKnownRow* made, const GbShapeJob* jobs, uint32_t njobs) {
  uint32_t at = 0;
  for (uint32_t j = 0; j < njobs; j++) {
    const uint32_t n = jobs[j].n;
    if (n > jobs[j].cap || n > GBJ_KNOWN_OFFS - at) { memset(made, 0, sizeof *made); return; }
    made->n[j] = (uint8_t)n;
    memcpy(&made->off[at], jobs[j].off, n * sizeof made->off[0]);
    at += n;
  }
}

bool __attribute__((noinline)) gbj2_pick(GbShapeJob* jobs, GbReadFn read, void* ctx) {
  GbShapeJob* const e1 = &jobs[RGT_JOBS + 1u];
  GbShapeJob* const e2 = &jobs[RGT_JOBS + 2u];
  GbShapeJob* const a1 = &jobs[RGT_JOBS + RGM2C_JOBS];
  GbShapeJob* const a2 = &jobs[RGT_JOBS + RGM2C_JOBS + 1u];
  uint32_t pa = 0, pb = 0, pairs = 0, good = 0, kept = 0;
  GbReadGuard q = { read, ctx, 0 };   /* the guard: no indirect call of this function's own to declare */
  if (e1->n > e1->cap || e2->n > e2->cap || a2->n > a2->cap || a1->n != 1u) return false;
  for (uint32_t i = 0; i < e1->n; i++)
    for (uint32_t k = 0; k < e2->n; k++)
      if (e2->off[k] >= e1->off[i] && e2->off[k] - e1->off[i] <= 60u) { pa = e1->off[i]; pb = e2->off[k]; pairs++; }
  for (uint32_t i = 0; i < a2->n; i++) {
    uint8_t w[9];
    if (!gb_readguard_read(&q, a2->off[i], w, sizeof w)) return false;
    if (((uint32_t)w[7] | ((uint32_t)w[8] << 8)) == a1->off[0]) { good = a2->off[i]; kept++; }
  }
  if (pairs != 1u || kept != 1u) return false;
  e1->off[0] = pa; e1->n = 1u;
  e2->off[0] = pb; e2->n = 1u;
  a2->off[0] = good; a2->n = 1u;
  return true;
}

bool gbj1_open(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len, GbjKnownRow* made) {
  if (made) memset(made, 0, sizeof *made);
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

  if (!gbj1_decide_all(g, x, t, jobs, &q)) return false;
  if (made) row_take(made, jobs, GBJ1_JOBS);
  return true;
}

bool gbj2_open(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len, GbjKnownRow* made) {
  if (made) memset(made, 0, sizeof *made);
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

  if (!gbj2_decide_all(g, c, t, jobs, &q)) return false;
  if (made && gbj2_pick(jobs, read, ctx)) row_take(made, jobs, GBJ2_JOBS);
  return true;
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
                                               GbjFileSum* out) {
  const uint32_t skew = (4u - ((uint32_t)(uintptr_t)scratch & 3u)) & 3u;
  uint8_t* const buf = scratch + skew;
  const uint32_t chunk = (len - skew) & ~511u;
  uint32_t total = 0u, want = 0u, a = 0u, b = 0u;
  memset(out, 0, sizeof *out);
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
  out->a = a; out->b = b; out->done = true;
  out->sum_ok = (total & 0xFFFFu) == want;
  return out->sum_ok;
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

bool __attribute__((noinline)) gbj1_open_row(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, const GbjKnownRow* row,
                                             GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                                             uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  if (!row || !read || size == 0 || !scratch || scratch_len < ROM_GBMAP_SCRATCH_MIN) return false;

  GbShapeJob jobs[GBJ1_JOBS];
  uint32_t off[GBJ_KNOWN_OFFS];
  GbReadGuard q = { read, ctx, 0 };
  known_rules(jobs, rgt1_rules, RGT_JOBS);
  known_rules(jobs + RGT_JOBS, rgm1x_rules, RGM1X_JOBS);
  known_rules(jobs + RGT_JOBS + RGM1X_JOBS, rgm1_rules, RGM1_JOBS);
  if (!known_hits(row, off, jobs, GBJ1_JOBS, &q, size, scratch, scratch_len)) return false;
  g->size = size; t->size = size;
  if (gbj1_decide_all(g, x, t, jobs, &q) && x->ok && x->hid_ok && t->gen) return true;
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  return false;
}

bool __attribute__((noinline)) gbj2_open_row(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, const GbjKnownRow* row,
                                             GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                                             uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  if (!row || !read || size == 0 || !scratch || scratch_len < ROM_GBMAP2_SCRATCH_MIN) return false;

  GbShapeJob jobs[GBJ2_JOBS];
  uint32_t off[GBJ_KNOWN_OFFS];
  GbReadGuard q = { read, ctx, 0 };
  known_rules(jobs, rgt2_rules, RGT_JOBS);
  known_rules(jobs + RGT_JOBS, rgm2c_rules, RGM2C_JOBS);
  known_rules(jobs + RGT_JOBS + RGM2C_JOBS, rgm2_rules, RGM2_JOBS);
  if (!known_hits(row, off, jobs, GBJ2_JOBS, &q, size, scratch, scratch_len)) return false;
  g->size = size; t->size = size;
  if (gbj2_decide_all(g, c, t, jobs, &q) && c->ok && t->gen && g->scenes_off && g->sprmove_off) return true;
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  return false;
}

/* The whole-file pass of a fill: made at the first need, then reused. True when the file was read through. */
static bool file_pass(GbjFileSum* s, GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  if (!s->done) {
    GbReadGuard q = { read, ctx, 0 };
    (void)gbj_file_sum_ok(&q, size, scratch, scratch_len, s);
  }
  return s->done;
}

/* The built-in row: the header's sum and the order-dependent total, beside what the row's places are held to. */
static bool __attribute__((noinline)) known1(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx,
                                             uint32_t size, uint8_t* scratch, uint32_t scratch_len, GbjFileSum* s) {
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP_SCRATCH_MIN) return false;
  const GbjKnownRow* row = known_row(rom_gbjoin_known1, ROM_GBJOIN_KNOWN_PER_GEN, read, ctx, size);
  if (!row || !gbj1_open_row(g, x, t, row, read, ctx, size, scratch, scratch_len)) return false;
  if (file_pass(s, read, ctx, size, scratch, scratch_len) && s->sum_ok && s->b == row->mix) return true;
  memset(g, 0, sizeof *g);
  memset(x, 0, sizeof *x);
  memset(t, 0, sizeof *t);
  return false;
}

static bool __attribute__((noinline)) known2(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx,
                                             uint32_t size, uint8_t* scratch, uint32_t scratch_len, GbjFileSum* s) {
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP2_SCRATCH_MIN) return false;
  const GbjKnownRow* row = known_row(rom_gbjoin_known2, ROM_GBJOIN_KNOWN_PER_GEN, read, ctx, size);
  if (!row || !gbj2_open_row(g, c, t, row, read, ctx, size, scratch, scratch_len)) return false;
  if (file_pass(s, read, ctx, size, scratch, scratch_len) && s->sum_ok && s->b == row->mix) return true;
  memset(g, 0, sizeof *g);
  memset(c, 0, sizeof *c);
  memset(t, 0, sizeof *t);
  return false;
}

bool gbj1_open_known(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
                     uint8_t* scratch, uint32_t scratch_len) {
  GbjFileSum s = { 0u, 0u, false, false };
  return known1(g, x, t, read, ctx, size, scratch, scratch_len, &s);
}

bool gbj2_open_known(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
                     uint8_t* scratch, uint32_t scratch_len) {
  GbjFileSum s = { 0u, 0u, false, false };
  return known2(g, c, t, read, ctx, size, scratch, scratch_len, &s);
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
        !gbj1_open(&v->g, &v->x, &v->t, read, ctx, size, scratch, scratch_len, NULL)) { memset(v, 0, sizeof *v); return false; }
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
        !gbj2_open(&v->g, &v->c, &v->t, read, ctx, size, scratch, scratch_len, NULL)) { memset(v, 0, sizeof *v); return false; }
    v->g.read = 0; v->g.ctx = 0; v->t.read = 0; v->t.ctx = 0;
    v->key = now;
  }
  *g = v->g; g->read = read; g->ctx = ctx;
  if (c) *c = v->c;   /* the colour tables hold no reader */
  if (t) { *t = v->t; t->read = read; t->ctx = ctx; }
  return true;
}

/* ---- the visit fill with the saved file (B571) ----------------------------- */
/* The proof buffer: the row the scan made, then the outputs of opening it again. */
typedef struct { RomGbMap1 g; RomGbMap1X x; RomGbTown t; } Gbj1Found;
typedef struct { RomGbMap2 g; RomGbMap2Colour c; RomGbTown t; } Gbj2Found;
typedef struct {
  GbPlacesRec rec;
  union { Gbj1Found one; Gbj2Found two; } again;
} GbjProof;
_Static_assert(sizeof(GbjProof) <= GBJ_PROOF_BYTES, "the proof fits what the screens lend for it");

/* No reader or context is kept with a result (and none may differ between two of them). */
static void unbind1(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t) {
  g->read = 0; g->ctx = 0; x->read = 0; x->ctx = 0; t->read = 0; t->ctx = 0;
}
static void unbind2(RomGbMap2* g, RomGbTown* t) {   /* the colour tables hold no reader */
  g->read = 0; g->ctx = 0; t->read = 0; t->ctx = 0;
}

/* Does the made row give the scan's result, byte for byte? `v` is unbound. */
static bool __attribute__((noinline)) proves1(const GbjKnownRow* made, const Gbj1Visit* v, Gbj1Found* f, GbReadFn read,
                                              void* ctx, uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  if (!gbj1_open_row(&f->g, &f->x, &f->t, made, read, ctx, size, scratch, scratch_len)) return false;
  unbind1(&f->g, &f->x, &f->t);
  return memcmp(&f->g, &v->g, sizeof f->g) == 0 && memcmp(&f->x, &v->x, sizeof f->x) == 0 &&
         memcmp(&f->t, &v->t, sizeof f->t) == 0;
}

static bool __attribute__((noinline)) proves2(const GbjKnownRow* made, const Gbj2Visit* v, Gbj2Found* f, GbReadFn read,
                                              void* ctx, uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  if (!gbj2_open_row(&f->g, &f->c, &f->t, made, read, ctx, size, scratch, scratch_len)) return false;
  unbind2(&f->g, &f->t);
  return memcmp(&f->g, &v->g, sizeof f->g) == 0 && memcmp(&f->c, &v->c, sizeof f->c) == 0 &&
         memcmp(&f->t, &v->t, sizeof f->t) == 0;
}

/* A saved record of this ROM that passes on it: its places into `v`, its file totals against the file's. */
static bool __attribute__((noinline)) saved1(Gbj1Visit* v, const GbVisitKey* now, const GbPlaces* file, GbReadFn read,
                                             void* ctx, uint8_t* scratch, uint32_t scratch_len, GbjFileSum* s) {
  uint32_t from = 0;
  const GbPlacesRec* r;
  while ((r = gbpl_find(file, now->hash, now->size, &from)) != NULL) {
    if (gbj1_open_row(&v->g, &v->x, &v->t, &r->row, read, ctx, now->size, scratch, scratch_len) &&
        file_pass(s, read, ctx, now->size, scratch, scratch_len) && s->a == r->a && s->b == r->row.mix)
      return true;
  }
  return false;
}

static bool __attribute__((noinline)) saved2(Gbj2Visit* v, const GbVisitKey* now, const GbPlaces* file, GbReadFn read,
                                             void* ctx, uint8_t* scratch, uint32_t scratch_len, GbjFileSum* s) {
  uint32_t from = 0;
  const GbPlacesRec* r;
  while ((r = gbpl_find(file, now->hash, now->size, &from)) != NULL) {
    if (gbj2_open_row(&v->g, &v->c, &v->t, &r->row, read, ctx, now->size, scratch, scratch_len) &&
        file_pass(s, read, ctx, now->size, scratch, scratch_len) && s->a == r->a && s->b == r->row.mix)
      return true;
  }
  return false;
}

/* The proven row, with the ROM's key and the file's totals, to the front of the file. */
static void keep(GbPlaces* file, uint8_t gen, GbPlacesRec* rec, const GbVisitKey* now, const GbjFileSum* s) {
  rec->row.hash = now->hash;
  rec->row.size = now->size;
  rec->row.mix = s->b;
  rec->a = s->a;
  memset(rec->learn, 0, sizeof rec->learn);
  gbpl_put(file, gen, rec);
}

bool gbj1_visit_fill(Gbj1Visit* v, bool fused, GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                     uint32_t scratch_len, GbPlaces* file, void* proof, bool may_keep, GbplHow* how) {
  *how = GBPL_NONE;
  GbVisitKey now;
  if (!v || !file || !proof || !visit_key(&now, fused, read, ctx, size)) return false;
  if (visit_same(&v->key, &now)) return true;
  memset(v, 0, sizeof *v);
  if (!gbpl_ok(file, 1u)) memset(file, 0, sizeof *file);
  GbjProof* const p = (GbjProof*)proof;
  GbjFileSum s = { 0u, 0u, false, false };
  if (!known1(&v->g, &v->x, &v->t, read, ctx, size, scratch, scratch_len, &s)) {
    if (saved1(v, &now, file, read, ctx, scratch, scratch_len, &s)) {
      *how = GBPL_USED;
    } else {
      if (!gbj1_open(&v->g, &v->x, &v->t, read, ctx, size, scratch, scratch_len, may_keep ? &p->rec.row : NULL)) {
        memset(v, 0, sizeof *v);
        return false;
      }
      unbind1(&v->g, &v->x, &v->t);
      *how = GBPL_NOT_KEPT;
      if (may_keep && proves1(&p->rec.row, v, &p->again.one, read, ctx, size, scratch, scratch_len) &&
          file_pass(&s, read, ctx, size, scratch, scratch_len)) {
        keep(file, 1u, &p->rec, &now, &s);
        *how = GBPL_PUT;
      }
    }
  }
  unbind1(&v->g, &v->x, &v->t);
  v->key = now;
  return true;
}

bool gbj2_visit_fill(Gbj2Visit* v, bool fused, GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                     uint32_t scratch_len, GbPlaces* file, void* proof, bool may_keep, GbplHow* how) {
  *how = GBPL_NONE;
  GbVisitKey now;
  if (!v || !file || !proof || !visit_key(&now, fused, read, ctx, size)) return false;
  if (visit_same(&v->key, &now)) return true;
  memset(v, 0, sizeof *v);
  if (!gbpl_ok(file, 2u)) memset(file, 0, sizeof *file);
  GbjProof* const p = (GbjProof*)proof;
  GbjFileSum s = { 0u, 0u, false, false };
  if (!known2(&v->g, &v->c, &v->t, read, ctx, size, scratch, scratch_len, &s)) {
    if (saved2(v, &now, file, read, ctx, scratch, scratch_len, &s)) {
      *how = GBPL_USED;
    } else {
      if (!gbj2_open(&v->g, &v->c, &v->t, read, ctx, size, scratch, scratch_len, may_keep ? &p->rec.row : NULL)) {
        memset(v, 0, sizeof *v);
        return false;
      }
      unbind2(&v->g, &v->t);
      *how = GBPL_NOT_KEPT;
      if (may_keep && proves2(&p->rec.row, v, &p->again.two, read, ctx, size, scratch, scratch_len) &&
          file_pass(&s, read, ctx, size, scratch, scratch_len)) {
        keep(file, 2u, &p->rec, &now, &s);
        *how = GBPL_PUT;
      }
    }
  }
  unbind2(&v->g, &v->t);
  v->key = now;
  return true;
}
