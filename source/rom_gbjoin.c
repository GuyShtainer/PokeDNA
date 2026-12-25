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

/* A row's result may reach a save, so the whole file is held against it (rom_gbjoin.h says what each total is). The sum
 * alone misses edits that cancel out; the ordered total is there to catch them (32 bits, not a proof), and tables are always
 * read from the ROM in hand. Its rotate and its factor both matter: without
 * the rotate, bytes swapped a multiple of 1,024 bytes apart cancel; without the odd factor the rotate comes round after 32 words, and
 * one byte swap in about 300 at 128 bytes apart cancels. For the
 * sum, words are added as two 16-bit lanes and folded every SUM_WORDS, before a lane can overflow (128 words * 2 * 255 =
 * 65,280). The opens give `len` >= 2048; a `len` with no whole sector in it is
 * refused. The words are read as they lie: little-endian hosts and the GBA.
 * Known limit: a changed file with an unchanged header is read once here and once more by the search that follows.
 * Accepted; to be timed on a cartridge. */
#define SUM_WORDS 128u
typedef uint32_t __attribute__((may_alias)) SumWord;

/* A reader that adds up what it reads while the reads go through the file once, forward; `q` comes first (see gbj1_open). */
typedef struct {
  GbReadGuard q;
  uint32_t at, total, want, a, b;   /* at: the bytes added so far */
} SumRead;

static void __attribute__((noinline)) sum_add(SumRead* r, uint8_t* buf, uint32_t n) {
  if (r->at == 0u) {
    r->want = ((uint32_t)buf[0x14E] << 8) | buf[0x14F];
    r->total -= (uint32_t)buf[0x14E] + buf[0x14F];
  }
  r->at += n;
  while (n & 3u) buf[n++] = 0u;
  const SumWord* w = (const SumWord*)(const void*)buf;
  uint32_t a = r->a, b = r->b;
  for (uint32_t left = n / 4u; left != 0u;) {
    uint32_t run = (left < SUM_WORDS) ? left : SUM_WORDS, lanes = 0u;
    left -= run;
    while (run-- != 0u) {
      const uint32_t v = *w++;
      a += v;
      b = (((b << 5) | (b >> 27)) + a) * 5u;   /* see above */
      lanes += (v & 0x00FF00FFu) + ((v >> 8) & 0x00FF00FFu);
    }
    r->total += (lanes & 0xFFFFu) + (lanes >> 16);
  }
  r->a = a; r->b = b;
}

/* Only the next bytes in order are added, from a word boundary on, the first piece with the header in it and every piece but
 * the file's last a whole number of words; anything else leaves the totals unfinished (`at` never reaches the size). */
static bool sum_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  SumRead* const r = (SumRead*)ctx;
  if (!gb_readguard_read(&r->q, off, dst, len)) return false;
  if (off == r->at && ((off | (uint32_t)(uintptr_t)dst) & 3u) == 0u && len >= (off ? 1u : 0x150u)) sum_add(r, (uint8_t*)dst, len);
  return true;
}

static void sum_end(const SumRead* r, uint32_t size, GbjFileSum* out) {
  out->a = r->a; out->b = r->b; out->done = r->at == size;
  out->sum_ok = out->done && (r->total & 0xFFFFu) == r->want;
}

bool __attribute__((noinline)) gbj_file_sum_ok(GbReadGuard* q, uint32_t size, uint8_t* scratch, uint32_t len,
                                               GbjFileSum* out) {
  const uint32_t skew = (4u - ((uint32_t)(uintptr_t)scratch & 3u)) & 3u;
  const uint32_t chunk = (len - skew) & ~511u;
  SumRead r = { *q, 0u, 0u, 0u, 0u, 0u };
  memset(out, 0, sizeof *out);
  if (len <= skew || chunk == 0u) return false;   /* no whole sector fits: the loop would never advance */
  for (uint32_t at = 0u; at < size; at += chunk)
    if (!sum_read(&r, at, scratch + skew, (size - at < chunk) ? size - at : chunk)) { q->failed = r.q.failed; return false; }
  sum_end(&r, size, out);
  return out->sum_ok;
}

bool gbj1_open(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len, GbjKnownRow* made, GbjFileSum* sum) {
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
  SumRead q = { { read, ctx, 0 }, 0u, 0u, 0u, 0u, 0u };
  if (!gb_shapescan(sum ? sum_read : gb_readguard_read, &q, size, scratch, scratch_len, jobs, RGT_JOBS + RGM1X_JOBS + RGM1_JOBS)) return false;
  if (sum) sum_end(&q, size, sum);

  if (!gbj1_decide_all(g, x, t, jobs, &q.q)) return false;
  if (made) row_take(made, jobs, GBJ1_JOBS);
  return true;
}

bool gbj2_open(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len, GbjKnownRow* made, GbjFileSum* sum) {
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
  SumRead q = { { read, ctx, 0 }, 0u, 0u, 0u, 0u, 0u };
  if (!gb_shapescan(sum ? sum_read : gb_readguard_read, &q, size, scratch, scratch_len, jobs, RGT_JOBS + RGM2C_JOBS + RGM2_JOBS)) return false;
  if (sum) sum_end(&q, size, sum);

  if (!gbj2_decide_all(g, c, t, jobs, &q.q)) return false;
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

/* What the opens below need of the ROM in hand, and the results of either generation as one block. */
typedef struct { GbReadFn read; void* ctx; uint32_t size; uint8_t* scratch; uint32_t scratch_len; } GbjRom;
typedef union { Gbj1Found one; Gbj2Found two; } GbjFound;

static uint32_t found_bytes(uint8_t gen) { return gen == 1u ? sizeof(Gbj1Found) : sizeof(Gbj2Found); }

static bool __attribute__((noinline)) any_row(uint8_t gen, GbjFound* f, const GbjKnownRow* row, const GbjRom* r) {
  return gen == 1u ? gbj1_open_row(&f->one.g, &f->one.x, &f->one.t, row, r->read, r->ctx, r->size, r->scratch, r->scratch_len)
                   : gbj2_open_row(&f->two.g, &f->two.c, &f->two.t, row, r->read, r->ctx, r->size, r->scratch, r->scratch_len);
}

/* The whole-file pass of a fill: made at the first need, then reused. True when the file was read through. */
static bool file_pass(GbjFileSum* s, const GbjRom* r) {
  if (!s->done) {
    GbReadGuard q = { r->read, r->ctx, 0 };
    (void)gbj_file_sum_ok(&q, r->size, r->scratch, r->scratch_len, s);
  }
  return s->done;
}

/* The built-in row: the header's sum and the order-dependent total, beside what the row's places are held to. False leaves
 * `f` for the caller to clear. */
static bool __attribute__((noinline)) built_in(uint8_t gen, GbjFound* f, const GbVisitKey* now, const GbjRom* r, GbjFileSum* s) {
  const GbjKnownRow* row = gen == 1u ? rom_gbjoin_known1 : rom_gbjoin_known2;
  for (uint32_t i = 0; i < ROM_GBJOIN_KNOWN_PER_GEN; i++, row++)
    if (row->hash == now->hash && row->size == now->size)
      return any_row(gen, f, row, r) && file_pass(s, r) && s->sum_ok && s->b == row->mix;
  return false;
}

#ifdef GBJ_OPEN_KNOWN   /* the built-in row alone: the host test asks for it, no screen does */
bool gbj1_open_known(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
                     uint8_t* scratch, uint32_t scratch_len) {
  GbjFileSum s = { 0u, 0u, false, false };
  const GbjRom r = { read, ctx, size, scratch, scratch_len };
  GbVisitKey now;
  GbjFound f;
  memset(&f, 0, sizeof f);
  const bool ok = visit_key(&now, false, read, ctx, size) && built_in(1u, &f, &now, &r, &s);
  if (!ok) memset(&f, 0, sizeof f);
  *g = f.one.g; *x = f.one.x; *t = f.one.t;
  return ok;
}

bool gbj2_open_known(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
                     uint8_t* scratch, uint32_t scratch_len) {
  GbjFileSum s = { 0u, 0u, false, false };
  const GbjRom r = { read, ctx, size, scratch, scratch_len };
  GbVisitKey now;
  GbjFound f;
  memset(&f, 0, sizeof f);
  const bool ok = visit_key(&now, false, read, ctx, size) && built_in(2u, &f, &now, &r, &s);
  if (!ok) memset(&f, 0, sizeof f);
  *g = f.two.g; *c = f.two.c; *t = f.two.t;
  return ok;
}
#endif

/* ---- the visit fill, with the saved file when one is given (B571) ----------- */
/* The proof buffer: the row the scan made, then the outputs of opening it again. */
typedef struct {
  GbPlacesRec rec;
  GbjFound again;
} GbjProof;
_Static_assert(sizeof(GbjProof) <= GBJ_PROOF_BYTES, "the proof fits what the screens lend for it");

static bool visit_same(const GbVisitKey* kept, const GbVisitKey* now) {
  return kept->ok && kept->size == now->size && kept->hash == now->hash && kept->fused == now->fused;
}

/* No reader or context is kept with a result (and none may differ between two of them). The colour tables hold none. */
static void unbind(uint8_t gen, GbjFound* f) {
  RomGbTown* const t = gen == 1u ? &f->one.t : &f->two.t;
  if (gen == 1u) { f->one.g.read = 0; f->one.g.ctx = 0; f->one.x.read = 0; f->one.x.ctx = 0; }
  else { f->two.g.read = 0; f->two.g.ctx = 0; }
  t->read = 0; t->ctx = 0;
}

/* A saved record of this ROM that passes on it: its places into `f`, its file totals against the file's. */
static bool __attribute__((noinline)) saved(uint8_t gen, GbjFound* f, const GbVisitKey* now, const GbPlaces* file,
                                            const GbjRom* r, GbjFileSum* s) {
  uint32_t from = 0;
  const GbPlacesRec* k;
  while ((k = gbpl_find(file, now->hash, now->size, &from)) != NULL)
    if (gbpl_has_row(k) && any_row(gen, f, &k->row, r) && file_pass(s, r) && s->a == k->a && s->b == k->row.mix) return true;
  return false;
}

/* Does the made row give the scan's result, byte for byte? `f` is unbound. */
static bool proves(uint8_t gen, const GbjKnownRow* made, const GbjFound* f, GbjFound* again, const GbjRom* r) {
  memset(again, 0, found_bytes(gen));   /* no stray bytes between the parts */
  if (!any_row(gen, again, made, r)) return false;
  unbind(gen, again);
  return memcmp(again, f, found_bytes(gen)) == 0;
}

/* The scan. After it, when the row it made opens again to the same result byte for byte, that row with the ROM's key and
 * the file's totals goes to the front of `file`. */
static bool __attribute__((noinline)) search(uint8_t gen, GbjFound* f, const GbVisitKey* now, GbPlaces* file, GbjProof* p,
                                           const GbjRom* r, GbjFileSum* s, GbplHow* how) {
  GbjKnownRow* const made = p ? &p->rec.row : NULL;
  GbjFileSum* const sum = p && !s->done && (r->size & 3u) == 0u ? s : NULL;   /* the totals from the scan's own reads */
  if (!(gen == 1u ? gbj1_open(&f->one.g, &f->one.x, &f->one.t, r->read, r->ctx, r->size, r->scratch, r->scratch_len, made, sum)
                  : gbj2_open(&f->two.g, &f->two.c, &f->two.t, r->read, r->ctx, r->size, r->scratch, r->scratch_len, made, sum)))
    return false;
  unbind(gen, f);
  *how = GBPL_NOT_KEPT;
  if (!p || !proves(gen, made, f, &p->again, r) || !file_pass(s, r)) return true;
  made->hash = now->hash;
  made->size = now->size;
  made->mix = s->b;
  p->rec.a = s->a;
  memset(p->rec.learn, 0, sizeof p->rec.learn);
  gbpl_put(file, gen, &p->rec);
  *how = GBPL_PUT;
  return true;
}

/* A visit's results, located if they are not yet. `file` NULL: no saved places. `p` NULL: nothing is kept. */
static bool __attribute__((noinline)) fill(uint8_t gen, GbVisitKey* key, GbjFound* f, bool fused, const GbjRom* r,
                                           GbPlaces* file, GbjProof* p, GbplHow* how) {
  GbVisitKey now;
  *how = GBPL_NONE;
  if (!visit_key(&now, fused, r->read, r->ctx, r->size)) return false;
  if (visit_same(key, &now)) return true;
  memset(key, 0, sizeof *key);
  memset(f, 0, found_bytes(gen));
  if (file && !gbpl_ok(file, gen)) memset(file, 0, sizeof *file);
  GbjFileSum s = { 0u, 0u, false, false };
  if (!built_in(gen, f, &now, r, &s)) {
    if (file && saved(gen, f, &now, file, r, &s)) {
      *how = GBPL_USED;
    } else if (!search(gen, f, &now, file, p, r, &s, how)) {
      memset(f, 0, found_bytes(gen));
      return false;
    }
  }
  unbind(gen, f);
  *key = now;
  return true;
}

bool gbj1_visit_fill(Gbj1Visit* v, bool fused, GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                     uint32_t scratch_len, GbPlaces* file, void* proof, bool may_keep, GbplHow* how) {
  const GbjRom r = { read, ctx, size, scratch, scratch_len };
  *how = GBPL_NONE;
  return v && file && proof && fill(1u, &v->key, (GbjFound*)(void*)&v->f, fused, &r, file, may_keep ? (GbjProof*)proof : NULL, how);
}

bool gbj2_visit_fill(Gbj2Visit* v, bool fused, GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                     uint32_t scratch_len, GbPlaces* file, void* proof, bool may_keep, GbplHow* how) {
  const GbjRom r = { read, ctx, size, scratch, scratch_len };
  *how = GBPL_NONE;
  return v && file && proof && fill(2u, &v->key, (GbjFound*)(void*)&v->f, fused, &r, file, may_keep ? (GbjProof*)proof : NULL, how);
}

bool gbj1_visit_open(Gbj1Visit* v, bool fused, RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  const GbjRom r = { read, ctx, size, scratch, scratch_len };
  GbplHow how;
  if (g) memset(g, 0, sizeof *g);
  if (x) memset(x, 0, sizeof *x);
  if (t) memset(t, 0, sizeof *t);
  if (!v || !g || !fill(1u, &v->key, (GbjFound*)(void*)&v->f, fused, &r, NULL, NULL, &how)) return false;
  *g = v->f.g; g->read = read; g->ctx = ctx;
  if (x) { *x = v->f.x; x->read = read; x->ctx = ctx; }
  if (t) { *t = v->f.t; t->read = read; t->ctx = ctx; }
  return true;
}

bool gbj2_visit_open(Gbj2Visit* v, bool fused, RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  const GbjRom r = { read, ctx, size, scratch, scratch_len };
  GbplHow how;
  if (g) memset(g, 0, sizeof *g);
  if (c) memset(c, 0, sizeof *c);
  if (t) memset(t, 0, sizeof *t);
  if (!v || !g || !fill(2u, &v->key, (GbjFound*)(void*)&v->f, fused, &r, NULL, NULL, &how)) return false;
  *g = v->f.g; g->read = read; g->ctx = ctx;
  if (c) *c = v->f.c;   /* the colour tables hold no reader */
  if (t) { *t = v->f.t; t->read = read; t->ctx = ctx; }
  return true;
}
