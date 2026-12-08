/* P471 BFIX-B (F3): the shared call-local scratch; see pdna_scratch.h for who may use it and why they never overlap. */
#include <tonc.h>
#include "sys.h"            /* EWRAM_BSS (after tonc.h) */
#include "pdna_scratch.h"

uint8_t EWRAM_BSS __attribute__((aligned(4))) g_pdna_scratch[PDNA_SCRATCH_SZ];
