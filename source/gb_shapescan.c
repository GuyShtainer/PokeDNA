#include "gb_shapescan.h"

#include "gb_scanwin.h"

typedef uint32_t __attribute__((may_alias)) ScanWord;

/* Everything the per-byte loop needs, fixed for one window. */
typedef struct {
  const uint8_t*  w;
  const uint16_t* gate;      /* bit j: job j is entered on this key byte */
  uint32_t        rel_end;   /* q below this: the relation is tried (0 = no relation rule) */
  uint32_t        skip_end;  /* aligned q below this: eight zero bytes may be skipped (0 = never) */
  uint16_t        rel_bit;
  uint8_t         rel;
} Window;

bool gb_readguard_read(void* guard, uint32_t off, void* dst, uint32_t len) {
  GbReadGuard* g = (GbReadGuard*)guard;
  if (!g->failed && !g->read(g->ctx, off, dst, len)) g->failed = 1u;
  return !g->failed;
}

static int in_range(uint8_t v, const GbShapeRange* t) {
  return (uint8_t)(v - t->lo) <= (uint8_t)(t->hi - t->lo);
}

static int rule_ok(const GbShapeRule* r) {
  if (!r || !r->cb || r->key >= r->look) return 0;
  for (uint32_t t = 0; t < 2u; t++)
    if (r->r[t].off >= r->look || r->r[t].lo > r->r[t].hi) return 0;
  return r->rel == 0u || (r->key == 0u && r->look >= 3u);
}

/* 1 when no start with w[key .. key+3] all zero can pass this rule's gate, so the zero skip cannot lose its hit. */
static int refuses_zeros(const GbShapeRule* r) {
  if (r->rel != 0u || r->k_lo != 0u) return 1;   /* (relation: w[2] - w[0] would be 0) */
  for (uint32_t t = 0; t < 2u; t++)
    if (r->r[t].off >= r->key && r->r[t].off <= r->key + 3u && r->r[t].lo != 0u) return 1;
  return 0;
}

/* The next q in [q, end) that some job must look at (*m: which), or end. The only code that runs for every byte: kept
 * apart so that its few variables stay in registers. */
static __attribute__((noinline)) uint32_t next_entry(const Window* h, uint32_t q, uint32_t end, uint32_t* m) {
  const uint8_t* const w = h->w;
  const uint16_t* const gate = h->gate;
  const uint32_t rel_end = h->rel_end, skip_end = h->skip_end, rel_bit = h->rel_bit;
  const uint8_t rel = h->rel;
  for (; q < end; q++) {
    const uint8_t* p = w + q;
    const uint32_t c = p[0];
    if (c == 0u && (q & 3u) == 0u && q < skip_end &&
        (((const ScanWord*)p)[0] | ((const ScanWord*)p)[1]) == 0u) {
      q += 3u;
      continue;
    }
    uint32_t hit = gate[c];
    if (q < rel_end && (uint8_t)(p[2] - c) == rel) hit |= rel_bit;
    if (hit != 0u) { *m = hit; break; }
  }
  return q;
}

/* noinline: the 512-byte gate table lives in this frame and nowhere else (tools/stack_edges.txt names the matchers). */
__attribute__((noinline)) int gb_shapescan(GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                                           uint32_t scratch_len, GbShapeJob* jobs, uint32_t njobs) {
  if (!read || !scratch || !jobs || njobs == 0u || njobs > GB_SHAPE_JOBS) return 0;

  uint16_t gate[256];
  memset(gate, 0, sizeof gate);
  Window h = { scratch, gate, 0, 0, 0, 0 };
  uint32_t maxkey = 0, maxtail = 0, mintail = 0xFFFFFFFFu, maxlook = 0, rel_look = 0;
  int skip = ((uintptr_t)scratch & 3u) == 0u;
  for (uint32_t j = 0; j < njobs; j++) {
    const GbShapeRule* rule = jobs[j].rule;
    if (!rule_ok(rule) || (rule->rel != 0u && h.rel_bit != 0u)) return 0;
    jobs[j].n = 0;
    const uint32_t tail = (uint32_t)rule->look - rule->key;   /* bytes from q on */
    if (rule->key > maxkey) maxkey = rule->key;
    if (tail > maxtail) maxtail = tail;
    if (tail < mintail) mintail = tail;
    if (rule->look > maxlook) maxlook = rule->look;
    if (!refuses_zeros(rule)) skip = 0;
    if (rule->rel != 0u) {
      h.rel = rule->rel;
      h.rel_bit = (uint16_t)(1u << j);
      rel_look = rule->look;
    } else {
      for (uint32_t p = rule->k_lo; p <= rule->k_hi; p++) gate[p] |= (uint16_t)(1u << j);
    }
  }
  if (size < maxlook) return 0;

  /* The window covers, for every q, the longest start behind it and the longest tail from it. A file shorter than that
   * (but no shorter than any pattern) is read whole by the first window. */
  const uint32_t look = maxkey + maxtail;
  GbScanWin sw;
  if (!gb_scanwin_init(&sw, size, scratch_len, size < look ? size : look)) return 0;
  uint32_t q = 0;
  while (gb_scanwin_plan(&sw, scratch)) {
    if (!read(ctx, sw.rd_off, scratch + sw.rd_dst, sw.rd_len)) return 0;
    (void)gb_scanwin_filled(&sw);
    const uint32_t have = sw.have;
    /* Every q is visited once: the first window starts at 0, the last one sweeps the shortest tail. */
    if (sw.reads > 1u) q = sw.first + maxkey;
    const uint32_t end = have - (gb_scanwin_is_last(&sw) ? mintail : maxtail) + 1u;
    h.rel_end = rel_look ? have - rel_look + 1u : 0u;
    h.skip_end = (skip && have >= 8u) ? have - 7u : 0u;
    uint32_t m = 0;
    for (q = next_entry(&h, q, end, &m); q < end; q = next_entry(&h, q + 1u, end, &m)) {
      for (uint32_t j = 0; m != 0u; j++, m >>= 1) {
        if (!(m & 1u)) continue;
        GbShapeJob* job = &jobs[j];
        const GbShapeRule* rule = job->rule;
        if (q < rule->key) continue;                   /* would start before the file */
        const uint32_t i = q - rule->key;
        if (i + rule->look > have) continue;           /* before any byte of the pattern is read */
        const uint8_t* p = scratch + i;
        if (!in_range(p[rule->r[0].off], &rule->r[0]) || !in_range(p[rule->r[1].off], &rule->r[1])) continue;
        if (!rule->cb(p)) continue;
        if (job->n < job->cap) job->off[job->n] = sw.base + i;
        job->n++;
      }
    }
  }
  return 1;
}
