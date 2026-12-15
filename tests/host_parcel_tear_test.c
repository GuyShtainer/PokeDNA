/* B529: the item parcel (items.pdp) and the save commit that precedes its drop, torn / failed / lied at EVERY sector write.
 * The REAL pdna_parcel.c + savefile.c on the REAL FatFs over the RAM disk (FAT16, FAT32, exFAT).
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostparcel -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_parcel_tear_test.c source/pdna_parcel.c source/pdna_scratch.c source/item_parcel.c source/savefile.c source/log.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hparceltear && /tmp/hparceltear
 *
 * Ops (each starts from a good 2-entry parcel, or an absent one for the append):
 *   APPEND   pcl_append of a third entry (the Game Boy move's home write; the GB save is written AFTER it)
 *   REMLAST  pcl_remove_last (the revert of that append)
 *   DELIVER  the delivery order of pdna_deliver.c: a verified save commit (sf_write_verified of a stand-in save), THEN
 *            drop_entry's pcl_write of the parcel without the delivered entry
 * Fault modes: a power cut at sector k torn at 0 and 256 bytes (every k until the op completes), one honest write error
 * at k, and a card that goes lying from k on (swallows the later rename / post-swap writes).
 * After each: remount, run the boot sweep (sf_scratch_sweep, what jrn_app.c runs), then
 *   VISIBLE  pcl_read gives rc 1, not bad, and the entries are exactly the OLD list or exactly the NEW list
 *   NOLOSS   (DELIVER) the delivered item is in the new save or still in the parcel; every other entry is still in the parcel
 *   NEXT     a later pcl_append succeeds and keeps every visible entry
 * Exit 0 only if no violation. */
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

#define PCL "/PokeDNA/xfer/items.pdp"
#define SAVE "/PokeDNA/save.sav"
enum { OP_APPEND, OP_APPEND_ABSENT, OP_REMLAST, OP_DELIVER, NOP };
static const char* const op_name[NOP] = { "append(2->3)", "append(absent->1)", "remove_last(3->2)", "deliver(commit+drop)" };
enum { M_CUT0, M_CUT256, M_FAIL1, M_LIE, NM };
static const char* const mode_name[NM] = { "cut torn 0", "cut torn 256", "one write error", "lying card" };

static int viol = 0, runs = 0, fired_runs = 0;
static unsigned long seen_absent = 0, seen_tmp_only = 0;   /* sweep reached the unlink..rename window */
static unsigned char s_save_old[600], s_save_new[600], s_t[700];

static IpEntry mk(int i) { IpEntry e = { (uint16_t)(13 + i), 1u << 5, 0, 0x60000000u + (uint32_t)i }; return e; }
static int same(const IpEntry* a, const IpEntry* b) { return a->item == b->item && a->dest == b->dest && a->epoch == b->epoch; }
static int list_is(const ItemParcel* p, int n, const IpEntry* l) {
  if ((int)p->count != n) return 0;
  for (int i = 0; i < n; i++) if (!same(&p->e[i], &l[i])) return 0;
  return 1;
}
static void seed(int fi, int n_entries) {
  ItemParcel p; memset(&p, 0, sizeof p);
  fx_knobs_off(); fx_fresh(fi);
  sf_alias_heal_session_reset();   /* each fault point is its own boot session (D7 counts heals per session) */
  f_mkdir("/PokeDNA"); f_mkdir("/PokeDNA/xfer");
  for (int i = 0; i < n_entries; i++) { IpEntry e = mk(i); ip_append(&p, &e); }
  if (n_entries > 0) (void)pcl_write(&p, false);
  memset(s_save_old, 0x11, sizeof s_save_old); memset(s_save_new, 0x22, sizeof s_save_new);
  (void)sf_write_verified(SAVE, s_save_old, sizeof s_save_old);
  fx_remount();
  rd_snapshot();
}

/* the op under test; returns nothing: the fault decides what landed */
static void run_op(int op) {
  ItemParcel p; bool bad;
  IpEntry e2 = mk(2);
  switch (op) {
    case OP_APPEND: case OP_APPEND_ABSENT: (void)pcl_append(&e2); break;
    case OP_REMLAST: (void)pcl_remove_last(e2.item, e2.dest); break;
    case OP_DELIVER:
#ifdef TEAR_MUTANT_DROP_FIRST      /* mutant: the parcel drop BEFORE the save commit (the order pdna_deliver.c must never take) */
      if (pcl_read(&p, &bad) == 1 && ip_remove(&p, 0)) (void)pcl_write(&p, false);
      (void)sf_write_verified(SAVE, s_save_new, sizeof s_save_new);
#else
      if (sf_write_verified(SAVE, s_save_new, sizeof s_save_new) == SF_OK) {   /* put_bag's verified commit */
        if (pcl_read(&p, &bad) == 1 && ip_remove(&p, 0)) (void)pcl_write(&p, false);   /* drop_entry(entry 0) */
      }
#endif
      break;
  }
}

static void report(const char* what, int fi, int op, int mode, int k, const char* why) {
  viol++;
  if (viol <= 40) printf("VIOLATION %s %s [%s] k=%d: %s -- %s\n", fx_name[fi], op_name[op], mode_name[mode], k, what, why);
}

static void check(int fi, int op, int mode, int k) {
  ItemParcel p; bool bad = false;
  IpEntry old3[3] = { mk(0), mk(1), mk(2) }, ol[3];
  int n_old = (op == OP_APPEND_ABSENT) ? 0 : (op == OP_REMLAST ? 3 : 2), n_new;
  IpEntry nw[3];
  for (int i = 0; i < 3; i++) ol[i] = old3[i];
  if (op == OP_APPEND) { n_new = 3; memcpy(nw, old3, sizeof nw); }
  else if (op == OP_APPEND_ABSENT) { n_new = 1; nw[0] = mk(2); }
  else if (op == OP_REMLAST) { n_new = 2; memcpy(nw, old3, sizeof nw); }
  else { n_new = 1; nw[0] = mk(1); }
  fx_knobs_off();
  fx_remount();
  if (f_stat(PCL, NULL) != FR_OK) seen_absent++;
  if (f_stat(PCL ".tmp", NULL) == FR_OK) seen_tmp_only++;
  (void)sf_scratch_sweep(SF_SCRATCH_DIRS, SF_SCRATCH_NDIRS);
  int rc = pcl_read(&p, &bad);
  if (rc != 1 || bad) { report("VISIBLE", fi, op, mode, k, "parcel unreadable or bad after the cut"); return; }
  int is_old = list_is(&p, n_old, ol), is_new = list_is(&p, n_new, nw);
  if (!is_old && !is_new) {
    char w[96]; snprintf(w, sizeof w, "parcel holds %d entries, neither the old (%d) nor the new (%d) list; .tmp %s",
                         (int)p.count, n_old, n_new, f_stat(PCL ".tmp", NULL) == FR_OK ? "still holds data" : "absent");
    report("VISIBLE", fi, op, mode, k, w); return;
  }
  if (op == OP_DELIVER) {
    /* The save's own swap has its own recovery (the "Edit is in <save>.tmp" panel, P8): a save absent with a verified .tmp
     * of the new bytes counts as delivered (the bytes exist on the card), as an old save counts as not delivered. */
    int in_new_save = fx_holds(SAVE, s_save_new, sizeof s_save_new, s_t) ||
                      (!fx_exists(SAVE) && fx_holds(SAVE ".tmp", s_save_new, sizeof s_save_new, s_t));
    int in_old_save = fx_holds(SAVE, s_save_old, sizeof s_save_old, s_t);
    int x_in_parcel = p.count >= 1 && p.e[0].item == mk(0).item;
    int y_in_parcel = 0;
    for (int i = 0; i < (int)p.count; i++) if (p.e[i].item == mk(1).item) y_in_parcel = 1;
    if (!(in_new_save || in_old_save)) report("NOLOSS", fi, op, mode, k, "the save is neither the old nor the new bytes");
    if (!in_new_save && !x_in_parcel) report("NOLOSS", fi, op, mode, k, "delivered item in neither save nor parcel");
    if (!y_in_parcel) report("NOLOSS", fi, op, mode, k, "a still-waiting entry vanished from the parcel");
  }
  { IpEntry e9 = mk(7); int before = (int)p.count;
    if (before < IP_MAX) {
      ItemParcel q; bool b2;
      if (!pcl_append(&e9) || pcl_read(&q, &b2) != 1 || b2 || (int)q.count != before + 1)
        report("NEXT", fi, op, mode, k, "a later append failed or lost an entry");
      else for (int i = 0; i < before; i++) if (!same(&q.e[i], &p.e[i])) { report("NEXT", fi, op, mode, k, "a later append changed an entry"); break; }
    } }
}

static void sweep(int fi, int op, int mode) {
  for (int k = 0; k < 400; k++) {
    int ent = (op == OP_APPEND_ABSENT) ? 0 : (op == OP_REMLAST ? 3 : 2);
    seed(fi, ent);               /* a fresh volume + snapshot each point: cheap enough, and rd_restore alone cannot reset the FatFs object */
    fx_knobs_off();
    if (mode == M_CUT0 || mode == M_CUT256) { rd_cut_sectors = k; rd_cut_torn = (mode == M_CUT256) ? 256 : 0; }
    else if (mode == M_FAIL1) rd_fail_at = k;
    else rd_lie_after = k;
    run_op(op);
    int fired = (mode == M_CUT0 || mode == M_CUT256) ? rd_cut_fired : (mode == M_FAIL1 ? (rd_fail_at < 0) : (rd_lied > 0));
    runs++;
    if (fired) fired_runs++;
    check(fi, op, mode, k);
    if (!fired) break;          /* the op completed before the fault point: the sweep is done */
  }
}

/* An unparsable items.pdp.tmp beside an ABSENT items.pdp is not a parcel and not a "bad file": read = empty, append works. */
static void garbage_tmp(int fi) {
  ItemParcel p; bool bad = true; IpEntry e = mk(4);
  unsigned char g[20]; memset(g, 0xA7, sizeof g);
  seed(fi, 0);
  (void)fx_wr(PCL ".tmp", g, sizeof g); fx_remount();
  runs++;
  if (pcl_read(&p, &bad) != 1 || bad || p.count != 0) report("GARBAGE-TMP", fi, OP_APPEND_ABSENT, 0, 0, "garbage .tmp not read as empty");
  else if (!pcl_append(&e) || pcl_read(&p, &bad) != 1 || bad || p.count != 1) report("GARBAGE-TMP", fi, OP_APPEND_ABSENT, 0, 0, "append over a garbage .tmp failed");
}

int main(void) {
  for (int fi = 0; fi < FX_NFMT; fi++) garbage_tmp(fi);
  for (int fi = 0; fi < FX_NFMT; fi++)
    for (int op = 0; op < NOP; op++)
      for (int mode = 0; mode < NM; mode++) sweep(fi, op, mode);
  printf("host_parcel_tear_test: %d fault points (%d fired), %d violations; window reached: items.pdp absent %lu times, .tmp present %lu times\n",
         runs, fired_runs, viol, seen_absent, seen_tmp_only);
  return viol ? 1 : 0;
}
