/* P471 BFIX-A F2/F9: the REAL pdna_parcel.c on the REAL FatFs over the RAM disk.
 *   F2: a read error on items.pdp is -1 (fail), never "no parcel"; pcl_append then leaves the file alone.
 *   F9: a second set-aside keeps the first items.pdp.bad (numbered names); all ten taken = refuse, file left.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostparcel -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_parcel_fs_test.c source/pdna_parcel.c source/pdna_scratch.c source/item_parcel.c source/savefile.c source/log.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hparcelfs && /tmp/hparcelfs
 */
#include <stdio.h>
#include <string.h>
#include "ff.h"
#include "savefile.h"
#include "log.h"
#include "ramdisk.h"
#include "fatfix.h"
#include "item_parcel.h"
#include "pdna_parcel.h"

void rmbl_pause(void) {}
void rmbl_resume(void) {}
void app_xv_cache_invalidate(void) {}

static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define PCL "/PokeDNA/xfer/items.pdp"
static unsigned char s_img[IP_FILE_MAX + 8], s_t[IP_FILE_MAX + 8];
static IpEntry mk(int i) { IpEntry e = { (uint16_t)(13 + i), 1u << 5, 0, 0x60000000u + (uint32_t)i }; return e; }

static unsigned two_entry_image(void) {
  ItemParcel p; memset(&p, 0, sizeof p);
  IpEntry a = mk(0), b = mk(1);
  ip_append(&p, &a); ip_append(&p, &b);
  return ip_serialize(&p, s_img);
}
static void fresh(int fi) {
  fx_knobs_off(); fx_fresh(fi);
  f_mkdir("/PokeDNA"); f_mkdir("/PokeDNA/xfer");
}

static void test_f2(int fi) {
  ItemParcel p; bool bad; unsigned n;
  fresh(fi);
  CHECK(pcl_read(&p, &bad) == 1 && p.count == 0, "%s: an absent file is an empty parcel", fx_name[fi]);
  CHECK(pcl_append(&(IpEntry){ 13, 1u << 5, 0, 7 }) && pcl_read(&p, &bad) == 1 && p.count == 1, "%s: append to an absent file works", fx_name[fi]);
  fresh(fi); n = two_entry_image(); CHECK(fx_wr(PCL, s_img, n), "seed the 2-entry parcel"); fx_remount();
  CHECK(pcl_read(&p, &bad) == 1 && p.count == 2, "%s: a good parcel reads", fx_name[fi]);
  /* the card fails every read from now on: the open itself fails (FR_DISK_ERR) */
  fx_remount();
  rd_fail_reads_after = 0;
  CHECK(pcl_read(&p, &bad) == -1, "%s: a read error is -1, not an empty parcel", fx_name[fi]);
  IpEntry e = mk(5);
  CHECK(!pcl_append(&e), "%s: an append during a read error fails", fx_name[fi]);
  CHECK(!pcl_room(), "%s: room is no while unreadable", fx_name[fi]);
  rd_fail_reads_after = -1;
  fx_remount();
  CHECK(fx_holds(PCL, s_img, n, s_t), "%s: items.pdp is byte-identical after the failed append (2 entries kept)", fx_name[fi]);
  /* a one-shot failure on the file's own data read (after the stat) is also -1 and keeps the file */
  fx_remount();
  rd_fail_read_at = 1;
  int rc = pcl_read(&p, &bad);
  rd_fail_read_at = -1; rd_fail_reads_after = -1;
  CHECK(rc == -1 || (rc == 1 && p.count == 2), "%s: a one-shot read glitch never reads as an empty parcel (rc %d)", fx_name[fi], rc);
}

static void test_f9(int fi) {
  fresh(fi);
  unsigned char a[16], b[16], c[16];
  memset(a, 0xA1, sizeof a); memset(b, 0xB2, sizeof b); memset(c, 0xC3, sizeof c);
  ItemParcel p; memset(&p, 0, sizeof p);
  IpEntry e = mk(2); ip_append(&p, &e);
  /* round 1: a garbage items.pdp is set aside as .bad */
  CHECK(fx_wr(PCL, a, 16), "seed bad 1"); fx_remount();
  CHECK(pcl_write(&p, true), "%s: set-aside 1 + write", fx_name[fi]);
  CHECK(fx_holds(PCL ".bad", a, 16, s_t), "%s: items.pdp.bad holds the first bad file", fx_name[fi]);
  /* round 2: a second garbage file must NOT replace .bad */
  CHECK(fx_wr(PCL, b, 16), "seed bad 2"); fx_remount();
  CHECK(pcl_write(&p, true), "%s: set-aside 2 + write", fx_name[fi]);
  CHECK(fx_holds(PCL ".bad", a, 16, s_t), "%s: the OLD items.pdp.bad survives the second set-aside", fx_name[fi]);
  CHECK(fx_holds(PCL ".bad1", b, 16, s_t), "%s: the second bad file is kept as items.pdp.bad1", fx_name[fi]);
  /* fill .bad2 .. .bad9, then the tenth set-aside must refuse and leave the bad file where it is */
  char nm[64]; int k;
  for (k = 2; k <= 9; k++) { snprintf(nm, sizeof nm, PCL ".bad%d", k); fx_wr(nm, c, 16); }
  CHECK(fx_wr(PCL, b, 16), "seed bad 3"); fx_remount();
  CHECK(!pcl_write(&p, true), "%s: all ten names taken: the set-aside refuses", fx_name[fi]);
  CHECK(fx_holds(PCL, b, 16, s_t) && fx_holds(PCL ".bad", a, 16, s_t), "%s: refused: the bad file stays, the old .bad stays", fx_name[fi]);
}

/* B547 L2p PARCEL-H: pcl_room() ends exactly at IP_MAX (16): 15 entries leave room, 16 do not. The item menu's Gen-3 Bag
 * refusal (pdna_gen12.c item_menu_refuse) is this one comparison. */
static void test_room(int fi) {
  ItemParcel p; int k;
  fresh(fi);
  memset(&p, 0, sizeof p);
  CHECK(pcl_room(), "%s: an absent parcel has room", fx_name[fi]);
  for (k = 0; k < IP_MAX - 1; k++) { IpEntry e = mk(k); ip_append(&p, &e); }
  CHECK(p.count == 15, "%s: built 15 entries (%d)", fx_name[fi], p.count);
  CHECK(fx_wr(PCL, s_img, ip_serialize(&p, s_img)), "seed the 15-entry parcel"); fx_remount();
  CHECK(pcl_room(), "%s: 15 entries -> room (PARCEL-H)", fx_name[fi]);
  { IpEntry e = mk(15); ip_append(&p, &e); }
  CHECK(p.count == 16, "%s: built 16 entries (%d)", fx_name[fi], p.count);
  CHECK(fx_wr(PCL, s_img, ip_serialize(&p, s_img)), "seed the 16-entry parcel"); fx_remount();
  CHECK(!pcl_room(), "%s: 16 entries -> no room (PARCEL-H)", fx_name[fi]);
}

int main(void) {
  int fi;
  for (fi = 0; fi < FX_NFMT; fi++) { test_f2(fi); test_f9(fi); test_room(fi); }
  printf("host_parcel_fs_test: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
