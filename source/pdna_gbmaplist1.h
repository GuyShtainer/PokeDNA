#ifndef PDNA_GBMAPLIST1_H
#define PDNA_GBMAPLIST1_H
#include <stdbool.h>
#include <stdint.h>
#include "gb_session.h"
#include "rom_gbmap.h"
#include "pdna_gbmaplist.h"   /* GbMlAim */
/*
 * P472-M2-B: the Gen-1 (Red / Blue / Yellow) map lists screen, the twin of pdna_gbmaplist.c (Gen 2). Gen 3's lists menu
 * (pdna_maplist.c) runs over the rows gb_maplist1.c scans from the user's own ROM. The A switch flips the row's save
 * flag through gbfl_set_in on the live session, in the row's own region (event / toggle / hidden item / hidden coin).
 * ONE gbs_finish + gb_hold_commit("map flags") when the lists close (gb_rollback + an error screen when the finish
 * refuses). Runs in Mode 3: the caller has closed the GB-screen shell and released the arena tail.
 */

/* `g` and `x` are the opened ROM and its located tables (the caller keeps its file open until this returns).
 * cur_map is the map id the player is looking at (for "Where: this map"). fresh = a new visit: the filters and cursors
 * start over. Returns true when a row's jump was taken (*aim filled), false on a plain exit or when there was nothing
 * to show. The Gen-1 view has no aim input yet (B1-B), so the jump op refuses and this returns false for now. */
bool gbmaplist1_run(GbSession* s, bool can_edit, const RomGbMap1* g, const RomGbMap1X* x, uint8_t cur_map,
                    bool fresh, GbMlAim* aim);

/* P472-PN1: the see-through panel (pdna_gbmap.c's view runs it; see pdna_gbmaplist1.c). Returns MLP_*. */
int gbmaplist1_panel(GbSession* s, bool can_edit, const RomGbMap1* g, const RomGbMap1X* x, uint8_t cur_map, bool fresh,
                     uint8_t* mem, uint32_t memlen, void* host, const MlPanelEnv* env,
                     uint16_t* keys, int cap, int* nkeys, bool* warned);
/* The hooks' view of the ops context: the host pointer, the k-th row's map and own cell (one ROM read), the flip flag, and a
 * touched-mask key split back into the region and flag. */
void* gbmaplist1_host(void* vc);
bool  gbmaplist1_target(void* vc, int list, int k, GbMlAim* out);
bool  gbmaplist1_take_flipped(void* vc);
bool  gbmaplist1_key_decode(uint16_t key, uint8_t* fs, uint16_t* flag);
#endif /* PDNA_GBMAPLIST1_H */
