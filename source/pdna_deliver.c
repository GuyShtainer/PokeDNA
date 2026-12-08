/* P471 H2: the ITEM WAITING panel and delivery (see pdna_deliver.h). Plain UI, both builds. */
#include <stdio.h>
#include <string.h>
#include <tonc.h>
#include "ui.h"
#include "snd.h"
#include "log.h"
#include "pdna_app.h"
#include "pdna_layout.h"
#include "pdna_box.h"
#include "pdna_parcel.h"
#include "pdna_deliver.h"
#include "item_parcel.h"
#include "gen3_items.h"
#include "gen3_to_gb.h"     /* ITEMDST_* */
#include "gen3_clip.h"      /* g3_item_is_mail */
#include "data_tables.h"    /* pk_item_name */

enum { ROW_BAG = 0, ROW_PC, ROW_MON, ROW_LATER, ROW_N };
#define DLV_MAX_PASSES 64      /* panel re-shows (B in the box) are bounded */

/* Valid in the opened game: the same table edge pk_pc_set uses. */
static bool item_in_game(PkGame g, uint16_t id) { return id != 0 && id <= ((g == PK_RS) ? 346 : 376); }

/* P471 BFIX-A F4: Ruby/Sapphire/Emerald cap every Bag pocket but Berries at 99 (MAX_BAG_ITEM_CAPACITY); FireRed/LeafGreen
 * allow 999. A delivery never builds a stack the game itself would not (the Item PC's 999 is pk_pc_qty's own rule). */
static uint16_t slot_cap(PkGame g, int pocket) {
  if (pocket == POCKET_KEY) return 1;
  if (pocket == POCKET_TMHM) return 99;
  return (g == PK_FRLG || pocket == POCKET_BERRIES) ? 999 : 99;
}

/* Bag slot for one more of `id`: a same-id stack below the cap, else the first empty slot; -1 = none. */
static int bag_target(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int pocket, uint16_t id) {
  int cap = pk_pocket_cap(g, pocket), empty = -1;
  for (int s = 0; s < cap; s++) {
    uint16_t it = pk_bag_item(sb1, g, pocket, s);
    if (it == id && pk_bag_qty(sb1, sb2, g, pocket, s) < slot_cap(g, pocket)) return s;
    if (it == 0 && empty < 0) empty = s;
  }
  return empty;
}

/* Item PC slot for one more of `id` (a key item never goes there); -1 = none. */
static int pc_target(const uint8_t* sb1, PkGame g, uint16_t id) {
  int cap = pk_pc_cap(g), empty = -1;
  if (pk_item_pocket(id) == POCKET_KEY) return -1;
  for (int s = 0; s < cap; s++) {
    uint16_t it = pk_pc_item(sb1, g, s);
    if (it == id && pk_pc_qty(sb1, g, s) < PK_PC_MAX_QTY) return s;
    if (it == 0) { empty = s; break; }
  }
  return empty;
}

static bool __attribute__((noinline)) put_bag(uint8_t* sb1, const uint8_t* sb2, PkGame g, int pocket, int slot, uint16_t id) {
  uint16_t oi = pk_bag_item(sb1, g, pocket, slot), oq = pk_bag_qty(sb1, sb2, g, pocket, slot);
  app_journal_cross();                       /* the parcel drop that follows depends on this write: an undo floor */
  pk_bag_set(sb1, sb2, g, pocket, slot, id, (uint16_t)(oi == id ? oq + 1 : 1));
  app_step_name(PDNA_P471_PCL_STEP);
  if (app_commit_sb1()) return true;
  pk_bag_set(sb1, sb2, g, pocket, slot, oi, oq);   /* restore the one slot; the parcel is untouched */
  return false;
}

static bool __attribute__((noinline)) put_pc(uint8_t* sb1, PkGame g, int slot, uint16_t id) {
  uint16_t oi = pk_pc_item(sb1, g, slot), oq = pk_pc_qty(sb1, g, slot);
  app_journal_cross();
  if (!pk_pc_set(sb1, g, slot, id, (uint16_t)(oi == id ? oq + 1 : 1))) return false;
  app_step_name(PDNA_P471_PCL_STEP);
  if (app_commit_sb1()) return true;
  if (oi == 0) (void)pk_pc_set(sb1, g, slot, 0, 0);          /* it was an append: remove it again */
  else (void)pk_pc_set(sb1, g, slot, oi, oq);
  return false;
}

static u16 dlv_wait(u16 mask) {
  u16 k;
  do { VBlankIntrWait(); snd_vblank(); key_poll(); k = key_hit(mask); } while (!k);
  if (k & (KEY_UP | KEY_DOWN)) snd_move(); else if (k & KEY_A) snd_ok(); else snd_back();
  return k;
}

/* The panel: returns the chosen row (ROW_*); B = Later. en[] = which rows can be chosen. */
static int __attribute__((noinline)) dlv_panel(uint16_t item, int nwait, int sel, const bool en[ROW_N]) {
  char line[44];
  static const char* const k_lab[ROW_N] = { PDNA_P471_IDST_BAG, PDNA_P471_PCL_ITEMPC, PDNA_P471_PCL_PCMON, PDNA_P471_PCL_LATER };
  siprintf(line, PDNA_P471_PCL_FROM_FMT, pk_item_name(item));
  key_poll();   /* prime: a key already held when the panel opens (after the long load) is not a fresh hit */
  for (int guard = 0; guard < 2000; guard++) {
    ui_clear();
    ui_text(4, 3, UI_TITLE, nwait > 1 ? PDNA_P471_PCL_TITLEN : PDNA_P471_PCL_TITLE1);
    ui_hline(0, 13, UI_SCR_W, UI_BORDER);
    ui_ptext_fit(4, 18, UI_SCR_W - 8, UI_TEXT, line);
    ui_ptext_fit(4, 28, UI_SCR_W - 8, UI_DIM, PDNA_P471_PCL_WHERE);
    for (int i = 0; i < ROW_N; i++) {
      int y = 44 + i * PDNA_GBEDIT_PICKBOX_ROW_H;
      const char* lab = k_lab[i];
      if (!en[i] && i == ROW_BAG) lab = PDNA_P471_IDST_BAG_FULL;
      if (!en[i] && i == ROW_PC) lab = PDNA_P471_IDST_PC_FULL;
      if (i == sel) ui_panel(2, y - 1, UI_SCR_W - 4, PDNA_GBEDIT_PICKBOX_ROW_H, UI_SEL, UI_TITLE);
      ui_text(4, y, !en[i] ? UI_DIM : (i == sel ? UI_SELTEXT : UI_TEXT), lab);
    }
    ui_hline(0, 147, UI_SCR_W, UI_BORDER);
    ui_text(4, 150, UI_DIM, PDNA_GBEDIT_PICKBOX_FOOT);
    u16 k = dlv_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B);
    if (k & KEY_B) return ROW_LATER;
    if (k & KEY_UP)   sel = (sel > 0) ? sel - 1 : ROW_N - 1;
    if (k & KEY_DOWN) sel = (sel + 1) % ROW_N;
    if (k & KEY_A) { if (en[sel]) return sel; snd_deny(); }
  }
  return ROW_LATER;
}

static int count_valid(const ItemParcel* p, PkGame g) {
  int n = 0;
  for (int i = 0; i < (int)p->count && i < IP_MAX; i++) if (item_in_game(g, p->e[i].item)) n++;
  return n;
}

/* Remove entry i and write the parcel. A failed write after a verified commit may deliver the item twice later (a
 * duplicate, never a loss): logged. */
static void drop_entry(ItemParcel* p, int i) {
  if (!ip_remove(p, i)) return;
  if (!pcl_write(p, false)) log_line("deliver: parcel write failed after a verified delivery (may deliver twice)");
}

void __attribute__((noinline)) deliver_waiting(BoxSource* pcs, uint8_t* sb1, const uint8_t* sb2, PkGame game, bool have_pc) {
  ItemParcel p; bool bad = false;
  if (pcs == NULL || sb1 == NULL || sb2 == NULL) return;
  const int rrc = pcl_read(&p, &bad);
  if (rrc < 0) {                         /* P471 BFIX-A F2: a read error is not "no parcel": say so, write nothing */
    snd_deny();
    msg_wait(PDNA_P471_PCL_TITLEN, UI_WARN, PDNA_P471_PCL_READ_L1, PDNA_P471_PCL_READ_L2);
    return;
  }
  if (rrc != 1 || bad || p.count == 0) return;
  for (int pass = 0, from = 0; pass < DLV_MAX_PASSES; pass++) {
    while (from < (int)p.count && !item_in_game(game, p.e[from].item)) from++;     /* not valid here: kept */
    if (from >= (int)p.count) return;
    const IpEntry e = p.e[from];
    const int pocket = pk_item_pocket(e.item);
    const int bslot = bag_target(sb1, sb2, game, pocket, e.item), pslot = pc_target(sb1, game, e.item);
    bool en[ROW_N] = { bslot >= 0, pslot >= 0, have_pc && !g3_item_is_mail(e.item), true };
    int sel = (e.dest == ITEMDST_G3PC) ? ROW_PC : (e.dest == ITEMDST_G3PCMON) ? ROW_MON : ROW_BAG;
    for (int i = 0; i < ROW_N - 1 && !en[sel]; i++) sel = (sel + 1) % (ROW_N - 1);
    if (!en[sel]) sel = ROW_LATER;
    int row = dlv_panel(e.item, count_valid(&p, game), sel, en);
    if (row == ROW_LATER) return;
    bool done = false;
    if (row == ROW_BAG) done = put_bag(sb1, sb2, game, pocket, bslot, e.item);
    else if (row == ROW_PC) done = put_pc(sb1, game, pslot, e.item);
    else {
      int idx = -1;
      pdna_box_item_hand_set(e.item, from);
      (void)pdna_box(pcs);
      if (!pdna_box_item_hand_result(&idx) || idx != from) continue;    /* B keeps it waiting: show the panel again */
      done = true;
    }
    if (!done) {
      msg_wait(PDNA_P471_PCL_TITLE1, UI_WARN, PDNA_P471_PCL_FAIL_L1, PDNA_P471_PCL_FAIL_L2);
      return;
    }
    drop_entry(&p, from);                    /* `from` now names the next entry */
    if (p.count == 0) return;
  }
}
