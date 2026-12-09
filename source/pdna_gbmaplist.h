#ifndef PDNA_GBMAPLIST_H
#define PDNA_GBMAPLIST_H
#include <stdbool.h>
#include <stdint.h>
#include "gb_session.h"
#include "rom_gbmap2.h"
#include "pdna_maplist.h"      /* MlPanelEnv (P472-PN1) */
/*
 * P472-M1 part B: the Gen-2 (Gold/Silver/Crystal) map lists screen -- Gen 3's lists menu (pdna_maplist.c) run over
 * the Gen-2 rows gb_maplist2.c scans from the user's own ROM. The A switch flips the row's save flag through gbfl_set
 * on the live session; ONE gbs_finish + gb_hold_commit("map flags") when the lists close (gb_rollback + an error screen
 * when the finish refuses). Runs in Mode 3: the caller has closed the GB-screen shell and released the arena tail.
 */
typedef struct {
  bool    set;            /* a jump was taken: open the view on this map, view-only */
  uint8_t group, num;     /* the target map                                         */
  uint8_t x, y;           /* the row's own cell, in steps                           */
} GbMlAim;

/* `g` is the opened ROM (the caller keeps its file open until this returns). (cur_group, cur_num) is the map the
 * player is looking at (for "Where: this map"). fresh = a new visit: the filters and cursors start over.
 * Returns true when a row's jump was taken (*aim filled), false on a plain exit or when there was nothing to show. */
bool gbmaplist_run(GbSession* s, bool can_edit, const RomGbMap2* g, uint8_t cur_group, uint8_t cur_num,
                   bool fresh, GbMlAim* aim);

/* P472-PN1: the see-through panel (pdna_gbmap2.c's view runs it; see pdna_gbmaplist.c). Returns MLP_*. */
int gbmaplist_panel(GbSession* s, bool can_edit, const RomGbMap2* g, uint8_t cur_group, uint8_t cur_num, bool fresh,
                    uint8_t* mem, uint32_t memlen, void* host, const MlPanelEnv* env,
                    uint16_t* flags, int cap, int* nflags, bool* warned);
/* The hooks' view of the ops context: the host pointer, and the k-th row's map and own cell (one ROM read). */
void* gbmaplist_host(void* vc);
bool  gbmaplist_target(void* vc, int list, int k, GbMlAim* out);
bool  gbmaplist_take_flipped(void* vc);   /* true once after each flip: the host rebuilds its markers */
#endif /* PDNA_GBMAPLIST_H */
