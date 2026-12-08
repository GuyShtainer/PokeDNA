/* Host test: P471 B1 -- item parcel codec (item_parcel.c) and the give-target rule (item_home.c).
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_parcel_test.c source/item_parcel.c \
 *      source/item_home.c source/gen3_clip.c source/gen3_to_gb.c source/item_map_g2g3.c \
 *      source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gb_fields.c \
 *      source/gb_session.c source/gen1_save.c source/gen1_write.c source/gen2_save.c \
 *      source/gen2_write.c source/gb_edit.c source/gb_sidecar.c source/bank_cell.c \
 *      source/gen3_save.c source/gen3_mon.c source/gen3_box.c source/gen3_edit.c \
 *      source/gen3_daycare.c source/data_tables.c source/evolutions.c source/gb_moves_legal.c \
 *      -o /tmp/hparcel && /tmp/hparcel
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "item_parcel.h"
#include "item_home.h"
#include "gen3_to_gb.h"   /* ITEMDST_* */

static int g_check = 0, g_fail = 0;
#define CHECK(c, ...) do { \
    g_check++; \
    if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } \
  } while (0)

static IpEntry mk(int i) { IpEntry e = { (uint16_t)(13 + i), (uint8_t)(i % 7), (uint8_t)(i % 5), 0x60000000u + (uint32_t)i * 977u }; return e; }
static int eq(const IpEntry* a, const IpEntry* b) { return a->item == b->item && a->dest == b->dest && a->game == b->game && a->epoch == b->epoch; }

static void test_codec(void) {
  printf("-- parcel codec --\n");
  ItemParcel p; memset(&p, 0, sizeof p);
  uint8_t buf[IP_FILE_MAX];
  CHECK(IP_FILE_MAX == 136, "max file is 136 bytes");
  CHECK(ip_serialize(&p, buf) == 8, "empty parcel is the 8-byte header");
  ItemParcel q;
  CHECK(ip_parse(buf, 8, &q) && q.count == 0, "empty parcel round-trips");
  for (int i = 0; i < IP_MAX; i++) { IpEntry e = mk(i); CHECK(ip_append(&p, &e), "append %d", i); }
  IpEntry x = mk(99);
  CHECK(!ip_append(&p, &x) && p.count == IP_MAX, "the 17th is refused");
  uint32_t n = ip_serialize(&p, buf);
  CHECK(n == 136 && memcmp(buf, "PDIP", 4) == 0 && buf[4] == 1 && buf[5] == 16, "full image: PDIP, v1, count 16");
  CHECK(ip_parse(buf, n, &q) && q.count == 16, "full round trip parses");
  int same = 1; for (int i = 0; i < 16; i++) if (!eq(&p.e[i], &q.e[i])) same = 0;
  CHECK(same, "round trip keeps every entry");
  CHECK(buf[8] == 13 && buf[9] == 0 && buf[12] == (uint8_t)(0x60000000u) && buf[15] == 0x60, "entry 0 is little-endian");

  /* corruptions */
  uint8_t c[IP_FILE_MAX];
  memcpy(c, buf, n); c[0] ^= 1;  CHECK(!ip_parse(c, n, &q), "bad magic refused");
  memcpy(c, buf, n); c[4] = 2;   CHECK(!ip_parse(c, n, &q), "bad version refused");
  memcpy(c, buf, n); c[5] = 17;  CHECK(!ip_parse(c, n, &q), "count 17 refused");
  memcpy(c, buf, n); c[5] = 15;  CHECK(!ip_parse(c, n, &q), "count/length mismatch refused");
  memcpy(c, buf, n); c[20] ^= 0x10; CHECK(!ip_parse(c, n, &q), "entry byte flip refused by crc");
  memcpy(c, buf, n); c[6] ^= 1;  CHECK(!ip_parse(c, n, &q), "crc byte flip refused");
  CHECK(!ip_parse(buf, n - 1, &q), "short length refused");
  CHECK(!ip_parse(buf, n + 1, &q), "long length refused");
  CHECK(!ip_parse(buf, 7, &q), "shorter than the header refused");
  CHECK(!ip_parse(buf, 0, &q), "zero length refused");

  /* remove first / middle / last keeps order */
  ItemParcel r = p;
  CHECK(ip_remove(&r, 0) && r.count == 15 && eq(&r.e[0], &p.e[1]) && eq(&r.e[14], &p.e[15]), "remove first");
  r = p;
  CHECK(ip_remove(&r, 7) && r.count == 15 && eq(&r.e[6], &p.e[6]) && eq(&r.e[7], &p.e[8]) && eq(&r.e[14], &p.e[15]), "remove middle");
  r = p;
  CHECK(ip_remove(&r, 15) && r.count == 15 && eq(&r.e[14], &p.e[14]), "remove last");
  CHECK(!ip_remove(&r, 15) && !ip_remove(&r, -1), "out-of-range remove refused");
  CHECK(ip_remove(&r, 0) && ip_append(&r, &x) && eq(&r.e[r.count - 1], &x), "append after remove");
  n = ip_serialize(&r, buf);
  CHECK(ip_parse(buf, n, &q) && q.count == r.count, "edited parcel round-trips");
}

static void test_target(void) {
  printf("-- item_give_target_ok --\n");
  CHECK(item_give_target_ok(true, false, false, 0, false, false, 13), "a plain Gen-3 mon is a target");
  CHECK(!item_give_target_ok(false, false, false, 0, false, false, 13), "not a Gen-3 mon");
  CHECK(!item_give_target_ok(true, true, false, 0, false, false, 13), "native cell");
  CHECK(!item_give_target_ok(true, false, true, 0, false, false, 13), "egg");
  CHECK(!item_give_target_ok(true, false, false, 14, false, false, 13), "already holds an item");
  CHECK(!item_give_target_ok(true, false, false, 0, true, false, 13), "pending delete");
  CHECK(!item_give_target_ok(true, false, false, 0, false, true, 13), "the source cell");
  CHECK(!item_give_target_ok(true, false, false, 0, false, false, 121), "Mail (low edge)");
  CHECK(!item_give_target_ok(true, false, false, 0, false, false, 132), "Mail (high edge)");
  CHECK(item_give_target_ok(true, false, false, 0, false, false, 120), "item 120 is not Mail");
  CHECK(item_give_target_ok(true, false, false, 0, false, false, 133), "item 133 is not Mail");
  CHECK(sizeof(ItemHomeReq) == 8, "ItemHomeReq is 8 bytes");
}

static void test_entry_ok(void) {
  printf("-- ip_entry_ok --\n");
  IpEntry e = { 13, ITEMDST_G3BAG, 3, 0 };
  CHECK(ip_entry_ok(&e), "item + Bag bit is sane");
  e.dest = ITEMDST_G3PC;    CHECK(ip_entry_ok(&e), "item + Item PC bit is sane");
  e.dest = ITEMDST_G3PCMON; CHECK(ip_entry_ok(&e), "item + PC Pokemon bit is sane");
  e.dest = ITEMDST_G3BAG; e.item = 0; CHECK(!ip_entry_ok(&e), "item 0 refused");
  e.item = 13; e.dest = 0;  CHECK(!ip_entry_ok(&e), "dest 0 refused");
  e.dest = ITEMDST_G3BAG | ITEMDST_G3PC; CHECK(!ip_entry_ok(&e), "two bits refused");
  e.dest = ITEMDST_G3BAG | ITEMDST_G3PCMON; CHECK(!ip_entry_ok(&e), "two bits (Bag + PC mon) refused");
  e.dest = ITEMDST_G3PC | ITEMDST_G3PCMON; CHECK(!ip_entry_ok(&e), "two bits (PC + PC mon) refused");
  for (unsigned b = 0; b < 8; b++) {
    uint8_t d = (uint8_t)(1u << b);
    e.dest = d;
    bool want = d == ITEMDST_G3BAG || d == ITEMDST_G3PC || d == ITEMDST_G3PCMON;
    CHECK(ip_entry_ok(&e) == want, "single bit 0x%02x: only the three Gen-3 parcel bits pass", d);
  }
  CHECK(!ip_entry_ok(NULL), "NULL refused");
}

int main(void) {
  test_codec();
  test_entry_ok();
  test_target();
  printf(g_fail ? "FAIL: %d check(s), %d failure(s)\n" : "PASS: %d check(s), %d failure(s)\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}
