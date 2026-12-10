/* SPDX-License-Identifier: GPL-3.0-or-later
 * pdna_mirfind_sav.c -- STUB (B512 L3a). L3b replaces the body; the signature and MfState layout stay. */
#include "pdna_mirfind_sav.h"

int mf_sav_walk(MfState* s, int mode) {
  if (!s || (mode != MF_MODE_COLLECT && mode != MF_MODE_OWNERS)) return 0;
  return 0;   /* no other-save reader yet: "+0 sav" */
}
