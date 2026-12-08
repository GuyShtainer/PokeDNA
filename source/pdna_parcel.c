/* P471 H1: the item parcel file module (see pdna_parcel.h). Moved out of pdna_gen12.c with the same semantics. */
#include <string.h>
#include <tonc.h>
#include "sys.h"            /* EWRAM_BSS (after tonc.h) */
#include "ff.h"
#include "savefile.h"
#include "log.h"
#include "rmbl.h"
#include "pdna_app.h"       /* PDNA_XFER_DIR, app_xv_cache_invalidate */
#include "pdna_parcel.h"
#include "pdna_scratch.h"  /* the shared call-local buffer (BFIX-B F3) */

#define ITEM_PARCEL_PATH PDNA_XFER_DIR "/items.pdp"

/* One file image (IP_FILE_MAX + 1 = 137 B) lives in the shared 4-aligned scratch (pdna_scratch.h: never live with the
 * map's NPC-line buffer). Only this module's functions touch it, one call at a time. */
#define s_pcl_buf g_pdna_scratch
_Static_assert(sizeof g_pdna_scratch >= IP_FILE_MAX + 1, "parcel file image must fit the shared scratch");

int __attribute__((noinline)) pcl_read(ItemParcel* p, bool* bad) {
  uint32_t len = 0;
  *bad = false;
  memset(p, 0, sizeof *p);
  SfStatus st = sf_read_full(ITEM_PARCEL_PATH, s_pcl_buf, IP_FILE_MAX + 1, &len);
  if (st == SF_ERR_OPEN) return 1;
  if (st != SF_OK) return -1;
  ItemParcel t;
  bool ok = ip_parse(s_pcl_buf, len, &t);
  for (int i = 0; ok && i < (int)t.count && i < IP_MAX; i++) {
    IpEntry e = t.e[i];
    if (!ip_entry_ok(&e)) ok = false;
  }
  if (!ok) { *bad = true; return 0; }
  *p = t;
  return 1;
}

bool __attribute__((noinline)) pcl_write(const ItemParcel* p, bool bad_aside) {
  FRESULT mk = f_mkdir(PDNA_XFER_DIR);
  if (mk != FR_OK && mk != FR_EXIST) return false;
  if (bad_aside) {
    FRESULT rr = sf_alias_heal(ITEM_PARCEL_PATH ".bad", ITEM_PARCEL_PATH ".bad") == SF_OK
                   ? (f_unlink(ITEM_PARCEL_PATH ".bad"), f_rename(ITEM_PARCEL_PATH, ITEM_PARCEL_PATH ".bad")) : FR_DENIED;
    log_line("parcel: bad file set aside (%d)", (int)rr);
    if (rr != FR_OK) return false;
  }
  uint32_t n = ip_serialize(p, s_pcl_buf);
  if (n == 0) return false;
  rmbl_pause();
  SfStatus st = sf_write_verified(ITEM_PARCEL_PATH, s_pcl_buf, n);
  rmbl_resume();
  if (st != SF_OK) log_line("parcel: write %s", sf_status_str(st));
  app_xv_cache_invalidate();
  return st == SF_OK;
}

bool __attribute__((noinline)) pcl_room(void) {
  ItemParcel p; bool bad;
  return pcl_read(&p, &bad) >= 0 && p.count < IP_MAX;
}

bool __attribute__((noinline)) pcl_append(const IpEntry* e) {
  ItemParcel p; bool bad;
  if (e == NULL || !ip_entry_ok(e) || pcl_read(&p, &bad) < 0) return false;
  if (!ip_append(&p, e)) return false;
  return pcl_write(&p, bad);
}

bool __attribute__((noinline)) pcl_remove_last(uint16_t item, uint8_t dest) {
  ItemParcel p; bool bad;
  IpEntry probe = { item, dest, 0, 0 };
  if (!ip_entry_ok(&probe) || pcl_read(&p, &bad) < 0) return false;
  int at = -1;
  for (int i = 0; i < (int)p.count && i < IP_MAX; i++) if (p.e[i].item == item && p.e[i].dest == dest) at = i;
  if (at < 0 || bad) return true;          /* nothing of ours is in the file: the revert is already done */
  if (!ip_remove(&p, at)) return false;
  return pcl_write(&p, bad);
}
