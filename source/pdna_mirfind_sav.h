/* SPDX-License-Identifier: GPL-3.0-or-later
 * pdna_mirfind_sav.h -- B512 other-saves walker for the Mirage day finder (L3a ships a STUB; L3b fills it).
 *
 * mf_sav_walk reads the other Gen-3 saves in the open save's folder. mode MF_MODE_COLLECT adds every valid key to
 * s->bm and returns how many saves were read (0 = none); mode MF_MODE_OWNERS fills the owner of any hit in s->hit
 * that has none yet (own_kind MF_OWN_NONE) and returns 0. */
#ifndef PDNA_MIRFIND_SAV_H
#define PDNA_MIRFIND_SAV_H

#include "pdna_mirfind.h"

int mf_sav_walk(MfState* s, int mode);   /* reads only the ticked saves of s->list */
int mf_sav_pick(MfState* s);             /* B518: list + pick screen. 1 = START (search), 0 = back / none */

#endif /* PDNA_MIRFIND_SAV_H */
