/* P471 B1: item parcel codec (see item_parcel.h). Pure C. */
#include "item_parcel.h"
#include "gen3_to_gb.h"   /* ITEMDST_* */
#include <stddef.h>
#include <string.h>

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint16_t crc16(const uint8_t* d, uint32_t n) {
  uint16_t c = 0xFFFFu;
  for (uint32_t i = 0; i < n; i++) {
    c = (uint16_t)(c ^ ((uint16_t)d[i] << 8));
    for (int b = 0; b < 8; b++) c = (uint16_t)((c & 0x8000u) ? (c << 1) ^ 0x1021u : (c << 1));
  }
  return c;
}

bool ip_parse(const uint8_t* buf, uint32_t len, ItemParcel* out) {
  if (buf == NULL || out == NULL || len < IP_HEADER_BYTES) return false;
  if (rd32(buf) != IP_MAGIC || buf[4] != IP_VERSION) return false;
  uint32_t count = buf[5];
  if (count > IP_MAX || len != IP_HEADER_BYTES + count * IP_ENTRY_BYTES) return false;
  if (rd16(buf + 6) != crc16(buf + IP_HEADER_BYTES, count * IP_ENTRY_BYTES)) return false;
  ItemParcel t;
  memset(&t, 0, sizeof t);
  t.count = (uint8_t)count;
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t* q = buf + IP_HEADER_BYTES + i * IP_ENTRY_BYTES;
    t.e[i].item = rd16(q);
    t.e[i].dest = q[2];
    t.e[i].game = q[3];
    t.e[i].epoch = rd32(q + 4);
  }
  *out = t;
  return true;
}

bool ip_append(ItemParcel* p, const IpEntry* e) {
  if (p == NULL || e == NULL || p->count >= IP_MAX) return false;
  p->e[p->count++] = *e;
  return true;
}

bool ip_remove(ItemParcel* p, int idx) {
  if (p == NULL || idx < 0 || idx >= (int)p->count) return false;
  for (int i = idx; i + 1 < (int)p->count; i++) p->e[i] = p->e[i + 1];
  p->count--;
  memset(&p->e[p->count], 0, sizeof p->e[0]);
  return true;
}

uint32_t ip_serialize(const ItemParcel* p, uint8_t out[IP_FILE_MAX]) {
  if (p == NULL || out == NULL || p->count > IP_MAX) return 0;
  wr32(out, IP_MAGIC);
  out[4] = IP_VERSION;
  out[5] = p->count;
  for (uint32_t i = 0; i < p->count; i++) {
    uint8_t* q = out + IP_HEADER_BYTES + i * IP_ENTRY_BYTES;
    wr16(q, p->e[i].item);
    q[2] = p->e[i].dest;
    q[3] = p->e[i].game;
    wr32(q + 4, p->e[i].epoch);
  }
  uint32_t n = IP_HEADER_BYTES + (uint32_t)p->count * IP_ENTRY_BYTES;
  wr16(out + 6, crc16(out + IP_HEADER_BYTES, n - IP_HEADER_BYTES));
  return n;
}

bool ip_entry_ok(const IpEntry* e) {
  if (e == NULL || e->item == 0) return false;
  uint8_t d = e->dest;
  if (d == 0 || (d & (uint8_t)(d - 1u)) != 0) return false;   /* exactly one bit */
  return (d & (ITEMDST_G3BAG | ITEMDST_G3PC | ITEMDST_G3PCMON)) != 0;
}
