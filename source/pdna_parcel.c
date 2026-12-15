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
_Static_assert(sizeof g_pdna_scratch >= IP_FILE_MAX + 1, "parcel file image must fit the shared scratch");

int __attribute__((noinline)) pcl_read(ItemParcel* p, bool* bad) {
  uint32_t len = 0;
  *bad = false;
  memset(p, 0, sizeof *p);
  /* P471 BFIX-A F2: only a file that is truly absent is an empty parcel. Any other error (a busy or failing card) is
   * -1: the callers fail the append/delivery and never overwrite items.pdp with an empty image. */
  const char* rp = ITEM_PARCEL_PATH;
  bool from_tmp = false;
  FRESULT fs = f_stat(rp, NULL);
  /* B529: a power cut between sf_write_verified's unlink(items.pdp) and rename(.tmp -> items.pdp) leaves items.pdp ABSENT and
   * items.pdp.tmp holding the whole verified new parcel (a .tmp only ever comes from a byte-compared .wip). Absent is an empty
   * parcel only when no such .tmp waits: else the waiting items vanish from view and the next write drops the .tmp for good. */
  if (fs == FR_NO_FILE) {
    FRESULT ft = f_stat(ITEM_PARCEL_PATH ".tmp", NULL);
    if (ft == FR_OK) { rp = ITEM_PARCEL_PATH ".tmp"; from_tmp = true; fs = FR_OK; }
    else if (ft != FR_NO_FILE && ft != FR_NO_PATH) return -1;
  }
  if (fs == FR_NO_FILE || fs == FR_NO_PATH) return 1;
  if (fs != FR_OK) return -1;
  SfStatus st = sf_read_full(rp, g_pdna_scratch, IP_FILE_MAX + 1, &len);
  if (st != SF_OK) return -1;
  ItemParcel t;
  bool ok = ip_parse(g_pdna_scratch, len, &t);
  for (int i = 0; ok && i < (int)t.count && i < IP_MAX; i++) {
    IpEntry e = t.e[i];
    if (!ip_entry_ok(&e)) ok = false;
  }
  if (!ok && from_tmp) return 1;           /* B529: an unreadable scratch is not a parcel; items.pdp is absent, so nothing to set aside */
  if (!ok) { *bad = true; return 0; }
  *p = t;
  return 1;
}

/* P471 BFIX-A F9: the name a bad file is set aside under: items.pdp.bad, else .bad1 .. .bad9 (the first free one). An older
 * set-aside file is never replaced. False = all ten are taken: the caller refuses and leaves the bad file where it is. */
static bool pcl_aside_name(char out[sizeof ITEM_PARCEL_PATH ".bad9"]) {
  for (int n = 0; n < 10; n++) {
    if (n == 0) strcpy(out, ITEM_PARCEL_PATH ".bad");
    else { strcpy(out, ITEM_PARCEL_PATH ".bad"); out[sizeof ITEM_PARCEL_PATH ".bad" - 1] = (char)('0' + n); out[sizeof ITEM_PARCEL_PATH ".bad"] = 0; }
    FRESULT fs = f_stat(out, NULL);
    if (fs == FR_NO_FILE) return true;
    if (fs != FR_OK) return false;
  }
  return false;
}

/* B529: the reader takes an orphan items.pdp.tmp, so a write refused AFTER its .tmp was verified may already be what every
 * reader sees. Own frame: q is never live during sf_write_verified. */
static bool __attribute__((noinline)) pcl_visible(const ItemParcel* p) {
  ItemParcel q; bool b;
  if (pcl_read(&q, &b) != 1 || b || q.count != p->count) return false;
  for (int i = 0; i < (int)q.count && i < IP_MAX; i++)
    if (q.e[i].item != p->e[i].item || q.e[i].dest != p->e[i].dest || q.e[i].epoch != p->e[i].epoch) return false;
  return true;
}

bool __attribute__((noinline)) pcl_write(const ItemParcel* p, bool bad_aside) {
  FRESULT mk = f_mkdir(PDNA_XFER_DIR);
  if (mk != FR_OK && mk != FR_EXIST) return false;
  if (bad_aside) {
    char aside[sizeof ITEM_PARCEL_PATH ".bad9"];
    FRESULT rr = FR_DENIED;
    if (pcl_aside_name(aside) && sf_alias_heal(aside, aside) == SF_OK) rr = f_rename(ITEM_PARCEL_PATH, aside);
    log_line("parcel: bad file set aside (%d)", (int)rr);
    if (rr != FR_OK) return false;
  }
  uint32_t n = ip_serialize(p, g_pdna_scratch);
  if (n == 0) return false;
  rmbl_pause();
  SfStatus st = sf_write_verified(ITEM_PARCEL_PATH, g_pdna_scratch, n);
  rmbl_resume();
  if (st != SF_OK && st != SF_ERR_ALIAS && pcl_visible(p)) st = SF_OK;   /* what the reader now shows is what we wrote (RENAME on a swap; WRITE when the first .wip -> .tmp rename landed but was reported refused) */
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
