#include "gb_shapescan.h"

#include "gb_scanwin.h"

static int in_range(uint8_t v, const GbShapeRange* t) {
  return (uint8_t)(v - t->lo) <= (uint8_t)(t->hi - t->lo);
}

/* noinline: the 512-byte gate table lives in this frame and nowhere else (tools/stack_edges.txt names the matchers). */
__attribute__((noinline)) int gb_shapescan(GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch,
                                           uint32_t scratch_len, GbShapeJob* jobs, uint32_t njobs) {
  if (!read || !scratch || !jobs || njobs == 0u || njobs > GB_SHAPE_JOBS) return 0;

  uint16_t gate[256];   /* bit j: job j may start on this byte */
  memset(gate, 0, sizeof gate);
  uint32_t look = 0, minlook = 0xFFFFFFFFu;
  for (uint32_t j = 0; j < njobs; j++) {
    const GbShapeRule* rule = jobs[j].rule;
    jobs[j].n = 0;
    if (rule->look > look) look = rule->look;
    if (rule->look < minlook) minlook = rule->look;
    for (uint32_t p = rule->p0_lo; p <= rule->p0_hi; p++) gate[p] |= (uint16_t)(1u << j);
  }

  GbScanWin sw;
  if (!gb_scanwin_init(&sw, size, scratch_len, look)) return 0;
  while (gb_scanwin_plan(&sw, scratch)) {
    if (!read(ctx, sw.rd_off, scratch + sw.rd_dst, sw.rd_len)) return 0;
    uint32_t end = sw.first + gb_scanwin_filled(&sw);
    const uint32_t have = sw.have;
    /* The window is bounded by the LONGEST pattern; on the last one the shorter patterns sweep the tail too. */
    if (gb_scanwin_is_last(&sw)) end = have - minlook + 1u;
    for (uint32_t i = sw.first; i < end; i++) {
      const uint8_t* p = scratch + i;
      uint32_t m = gate[p[0]];
      for (uint32_t j = 0; m != 0u; j++, m >>= 1) {
        if (!(m & 1u)) continue;
        GbShapeJob* job = &jobs[j];
        const GbShapeRule* rule = job->rule;
        if (i + rule->look > have) continue;   /* before any byte of the pattern is read */
        if (!in_range(p[rule->r[0].off], &rule->r[0]) || !in_range(p[rule->r[1].off], &rule->r[1])) continue;
        if (!rule->cb(p)) continue;
        if (job->n < job->cap) job->off[job->n] = sw.base + i;
        job->n++;
      }
    }
  }
  return 1;
}
