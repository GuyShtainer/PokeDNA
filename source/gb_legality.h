#ifndef GB_LEGALITY_H
#define GB_LEGALITY_H

#include "gb_edit.h"
#include "gen3_legality2.h"

/* Legitimacy check for ONE native Game Boy record, Red to Crystal (B562 S2).
 * Rules R1-R14 and T of docs/B562-lanes/plan.md section 3, facts from gb_legal_tbl.h.
 *
 * PURE C: no tonc, no FatFs, no allocation. Never writes `e`; zeroes and fills `R`
 * (rows, categories, origin, grade). Without the generated tables (gbl_have() false)
 * it runs R1-R6, R10, R12, R14 only, origin NONE and hooks_absent MOVES|ENCOUNTER, so
 * the grade is CANNOT TELL and never LEGAL. `e->has_caught` must be true for a Crystal
 * record (R12, R13 and HATCHED read the caught bytes only then). */
void gb_legality_check(const GbEditMon* e, Pk2Report* R);

#endif
