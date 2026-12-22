/* B548-C: apply / undo and the dialog lines for the related-flags offer. Pure C. */
#include "gb_rel1.h"
#include "pdna_layout.h"

#include <string.h>

#define REL_COLS 28u

static bool rel_key(const uint16_t* base, unsigned nfs, uint32_t xbits, const GbRel1* e, uint32_t* key) {
  if (e->fs >= nfs) return false;
  uint32_t k = (uint32_t)base[e->fs] + e->bit;
  if (k >= xbits) return false;
  *key = k;
  return true;
}

static void rel_flip(uint8_t* xmask, uint32_t k) { xmask[k >> 3] = (uint8_t)(xmask[k >> 3] ^ (1u << (k & 7u))); }

bool gbrel1_apply(GbSession* s, GbGame g, const GbField* fld, const uint16_t* base, unsigned nfs, uint8_t* xmask,
                  uint32_t xbits, const GbRel1* e, uint8_t n, bool beat) {
  uint8_t changed[GBREL1_CAP];     /* 1 = this call wrote entry i */
  if (!s || !fld || !base || !xmask || !e || n > GBREL1_CAP) return false;
  memset(changed, 0, sizeof changed);
  bool ok = true;
  uint8_t i;
  for (i = 0; i < n && ok; i++) {
    uint32_t k;
    bool want = beat ? (e[i].on != 0u) : (e[i].on == 0u);
    if (!rel_key(base, nfs, xbits, &e[i], &k)) { ok = false; break; }
    if (gbfl_get_in(s, g, fld[e[i].fs], e[i].bit) == want) continue;
    if (gbfl_set_in(s, g, fld[e[i].fs], e[i].bit, want) != GBS_OK) { ok = false; break; }
    rel_flip(xmask, k);
    changed[i] = 1u;
  }
  if (ok) return true;
  for (uint8_t j = n; j > 0u; j--) {              /* undo, in reverse */
    uint8_t q = (uint8_t)(j - 1u);
    uint32_t k;
    if (!changed[q] || !rel_key(base, nfs, xbits, &e[q], &k)) continue;
    bool was = beat ? (e[q].on == 0u) : (e[q].on != 0u);
    (void)gbfl_set_in(s, g, fld[e[q].fs], e[q].bit, was);   /* the bit was readable and writable a moment ago: a failure here cannot be reported further */
    rel_flip(xmask, k);
  }
  return false;
}

uint8_t gbrel1_keep(GbSession* s, GbGame g, const GbField* fld, const uint16_t* base, unsigned nfs, const uint8_t* xmask,
                    uint32_t xbits, GbRel1* e, uint8_t n, bool beat, bool masked_only) {
  uint8_t m = 0;
  if (!s || !fld || !base || !xmask || !e || n > GBREL1_CAP) return 0u;
  for (uint8_t i = 0; i < n; i++) {
    uint32_t k;
    const bool want = beat ? (e[i].on != 0u) : (e[i].on == 0u);
    if (!rel_key(base, nfs, xbits, &e[i], &k)) continue;
    if (gbfl_get_in(s, g, fld[e[i].fs], e[i].bit) == want) continue;      /* already there: nothing to change */
    if (masked_only && !((xmask[k >> 3] >> (k & 7u)) & 1u)) continue;     /* this visit's beat did not touch it */
    e[m++] = e[i];
  }
  return m;
}

static void rel_add(char lines[GBREL1_LINES][GBREL1_LINE_LEN], int* nl, const char* part) {   /* greedy wrap into lines 1..2 */
  int l = *nl;
  size_t cur = l >= 1 ? strlen(lines[l]) : 0u;
  if (l < 1) { l = 1; lines[1][0] = '\0'; cur = 0u; }
  if (cur != 0u && cur + 1u + strlen(part) > REL_COLS) { l++; lines[l][0] = '\0'; cur = 0u; }
  else if (cur != 0u) { lines[l][cur++] = ' '; lines[l][cur] = '\0'; }
  if (l >= 3 || cur + strlen(part) >= GBREL1_LINE_LEN) return;
  strcat(lines[l], part);
  *nl = l;
}

/* The words' two conversions only (%s then %u, either may be absent), written without libc printf: snprintf pulled newlib's full _svfprintf_r
 * (36 KB) into the GBA image once the glue linked this file (B548c-ui). dst is always NUL-terminated and cut at cap - 1. */
static void rel_fmt(char* dst, unsigned cap, const char* fmt, const char* str, unsigned num) {
  unsigned o = 0;
  if (cap == 0u) return;
  for (; *fmt && o + 1u < cap; fmt++) {
    if (*fmt != '%' || !fmt[1]) { dst[o++] = *fmt; continue; }
    fmt++;
    if (*fmt == 's' && str) { for (const char* q = str; *q && o + 1u < cap; q++) dst[o++] = *q; }
    else if (*fmt == 'u') {
      char t[4]; unsigned n = 0, v = num;
      do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < sizeof t);
      while (n && o + 1u < cap) dst[o++] = t[--n];
    } else dst[o++] = *fmt;
  }
  dst[o] = '\0';
}

int gbrel1_lines(const GbRel1Sum* m, bool beat, char lines[GBREL1_LINES][GBREL1_LINE_LEN]) {
  char part[GBREL1_LINE_LEN];
  int nl = 0;
  if (!m || !lines || m->n == 0u) return 0;
  for (unsigned i = 0; i < GBREL1_LINES; i++) lines[i][0] = '\0';
  /* B548f2-F4: entries a win sets (on = 1) and entries it clears (on = 0) in one list: neither "set" nor "clear" is true, say "change" */
  const unsigned on1 = (unsigned)m->badge + m->gym + m->trainers + m->other + m->tog_on, on0 = (unsigned)m->res + m->tog_off;
  if (on1 != 0u && on0 != 0u) rel_fmt(lines[0], GBREL1_LINE_LEN, PDNA_ML_REL_HEAD_CHANGE, 0, (unsigned)m->n);
  else rel_fmt(lines[0], GBREL1_LINE_LEN, PDNA_ML_REL_HEAD, beat ? PDNA_ML_REL_SET : PDNA_ML_REL_CLEAR, (unsigned)m->n);
  nl = 1;
  /* the kinds, each part followed by a comma unless last: collect first */
  const char* kinds[7]; char kb[5][GBREL1_LINE_LEN]; unsigned nk = 0;
  if (m->badge) kinds[nk++] = PDNA_ML_REL_BADGE;
  if (m->gym) kinds[nk++] = PDNA_ML_REL_GYM;
  if (m->trainers) { rel_fmt(kb[0], sizeof kb[0], m->trainers == 1u ? PDNA_ML_REL_TRAINER_1 : PDNA_ML_REL_TRAINER_N, 0, (unsigned)m->trainers); kinds[nk++] = kb[0]; }
  if (m->other) { rel_fmt(kb[1], sizeof kb[1], m->other == 1u ? PDNA_ML_REL_OTHER_1 : PDNA_ML_REL_OTHER_N, 0, (unsigned)m->other); kinds[nk++] = kb[1]; }
  if (m->res) { rel_fmt(kb[2], sizeof kb[2], beat ? PDNA_ML_REL_RES_BEAT : PDNA_ML_REL_RES_UNDO, 0, (unsigned)m->res); kinds[nk++] = kb[2]; }
  if (m->tog_on) { rel_fmt(kb[3], sizeof kb[3], m->gift ? (beat ? PDNA_ML_REL_TOG_UOFF : PDNA_ML_REL_TOG_OFF)   /* B548f4: the TM line leaves two lines: the short words */
                                                      : beat ? (m->tog_on == 1u ? PDNA_ML_REL_TOG_ON_1 : PDNA_ML_REL_TOG_ON_N) : (m->tog_on == 1u ? PDNA_ML_REL_TOG_UON_1 : PDNA_ML_REL_TOG_UON_N), 0, (unsigned)m->tog_on); kinds[nk++] = kb[3]; }
  if (m->tog_off) { rel_fmt(kb[4], sizeof kb[4], beat ? PDNA_ML_REL_TOG_OFF : PDNA_ML_REL_TOG_UOFF, 0, (unsigned)m->tog_off); kinds[nk++] = kb[4]; }
  int kl = 0;
  for (unsigned i = 0; i < nk; i++) {
    rel_fmt(part, sizeof part, i + 1u < nk ? "%s," : "%s", kinds[i], 0u);
    rel_add(lines, &kl, part);
  }
  if (kl > 0) nl = kl + 1;
  if (m->gift) {
    const char* w = m->item >= 0xC9u ? (beat ? PDNA_ML_REL_TM_SET : PDNA_ML_REL_TM_CLEAR) : (beat ? PDNA_ML_REL_ITEM_SET : PDNA_ML_REL_ITEM_CLEAR);
    rel_fmt(lines[3], GBREL1_LINE_LEN, "%s", w, 0u);
    nl = 4;
  }
  return nl;
}
