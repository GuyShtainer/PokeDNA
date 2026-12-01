/* P8 4450 (D4=b): see bank_gbdrop.h. */
#include "bank_gbdrop.h"

#include <string.h>

#include "ff.h"
#include "savefile.h"

static uint32_t bgd_crc32(const uint8_t* p, uint32_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < n; i++) {                 /* n <= BGD_FILE_MAX */
    c ^= p[i];
    for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

static int bgd_find(const BgdQueue* q, int box, int slot) {
  for (int i = 0; i < q->n && i < BGD_MAX; i++)
    if (q->e[i].box == box && q->e[i].slot == slot) return i;
  return -1;
}

bool bgd_add(BgdQueue* q, int box, int slot, const uint8_t id[BGD_IDLEN]) {
  if (!q || !id || box < 0 || box >= BGD_BOXES || slot < 0 || slot >= BGD_SLOTS) return false;
  int i = bgd_find(q, box, slot);                    /* a second entry for the same slot replaces the first */
  if (i < 0) {
    if (q->n >= BGD_MAX) return false;
    i = q->n++;
    q->e[i].box = (uint8_t)box; q->e[i].slot = (uint8_t)slot;
  }
  memcpy(q->e[i].id, id, BGD_IDLEN);
  return true;
}

bool bgd_pending(const BgdQueue* q, int box, int slot) { return q && bgd_find(q, box, slot) >= 0; }

int bgd_reclear(const BgdQueue* q, int box, uint8_t* recs) {
  int c = 0;
  if (!q || !recs) return 0;
  for (int i = 0; i < q->n && i < BGD_MAX; i++) {
    if (q->e[i].box != box || q->e[i].slot >= BGD_SLOTS) continue;
    uint8_t* p = recs + (uint32_t)q->e[i].slot * BGD_REC_BYTES;
    if (memcmp(p, q->e[i].id, BGD_IDLEN) != 0) continue;        /* not our mon any more -> leave it alone */
    memset(p, 0, BGD_REC_BYTES);
    c++;
  }
  return c;
}

int bgd_drop_box(BgdQueue* q, int box) {
  int kept = 0, gone = 0;
  if (!q) return 0;
  for (int i = 0; i < q->n && i < BGD_MAX; i++) {
    if (q->e[i].box == box) { gone++; continue; }
    if (kept != i) q->e[kept] = q->e[i];
    kept++;
  }
  q->n = (uint8_t)kept;
  return gone;
}

/* The entries are packed (10 B of uint8_t each), so the file body is the queue's own bytes. */
uint32_t bgd_encode(const BgdQueue* q, uint8_t out[BGD_FILE_MAX]) {
  uint32_t n = q->n > BGD_MAX ? BGD_MAX : q->n, o = 8u + n * 10u;
  memset(out, 0, BGD_FILE_MAX);
  memcpy(out, "PGBD", 4);
  out[4] = (uint8_t)n;
  memcpy(out + 8, q->e, n * 10u);
  uint32_t c = bgd_crc32(out, o);
  for (uint32_t i = 0; i < 4u; i++) out[o + i] = (uint8_t)(c >> (8u * i));
  return o + 4u;
}

int bgd_decode(BgdQueue* q, const uint8_t* buf, uint32_t len) {
  if (!q || !buf || len < 12u || memcmp(buf, "PGBD", 4) != 0) return 0;
  uint32_t n = buf[4], o = 8u + n * 10u, want = 0;
  if (n > BGD_MAX || len != o + 4u) return 0;
  for (uint32_t i = 0; i < 4u; i++) want |= (uint32_t)buf[o + i] << (8u * i);
  if (bgd_crc32(buf, o) != want) return 0;
  int added = 0;
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t* e = buf + 8u + i * 10u;
    if (bgd_find(q, e[0], e[1]) < 0 && bgd_add(q, e[0], e[1], e + 2)) added++;   /* RAM already holds a repeat */
  }
  return added;
}

bool bgd_persist(const BgdQueue* q, const char* path) {
  if (!q || !path) return false;
  if (q->n == 0) {
    FRESULT fr = f_unlink(path);
    return fr == FR_OK || fr == FR_NO_FILE;
  }
  uint8_t buf[BGD_FILE_MAX];
  uint32_t len = bgd_encode(q, buf);
  return sf_write_verified(path, buf, len) == SF_OK;
}

int bgd_load(BgdQueue* q, const char* path) {
  uint8_t buf[BGD_FILE_MAX];
  uint32_t sz = 0;
  if (!q || !path) return 0;
  if (sf_read_full(path, buf, sizeof buf, &sz) != SF_OK) return 0;
  return bgd_decode(q, buf, sz);
}
