/* SPDX-License-Identifier: GPL-3.0-or-later
 * pdna_mirfind.h -- B512 Mirage Island day finder: the screen state and its entry point.
 *
 * pdna_mirage's R key opens it. It reads the party, the PC and the Bank once (collect: every valid record's
 * personality low half goes into a 65,536-bit bitmap), asks mirage_find for the five soonest days, then reads the
 * same sources once more for the five hit keys only (owners: who holds the Pokemon). Read-only: no write path.
 *
 * The whole state (MfState) lives in the app_box_swap borrow (g_entries): no static storage of its own.
 * pdna_mirfind_sav.{c,h} (L3b) fills the "other saves" walker; its layout needs are pre-reserved here in `work`
 * and `sav_owner`, so L3b changes no layout. */
#ifndef PDNA_MIRFIND_H
#define PDNA_MIRFIND_H

#include <stdbool.h>
#include <stdint.h>
#include "ff.h"
#include "gen3_mirage.h"
#include "gen3_mon.h"
#include "gen3_savscan.h"
#include "mf_tree.h"

enum { MF_OWN_NONE = 0, MF_OWN_PARTY = 1, MF_OWN_PC = 2, MF_OWN_BANK = 3, MF_OWN_SAV = 4 };
enum { MF_MODE_COLLECT = 0, MF_MODE_OWNERS = 1 };   /* walker modes, shared with mf_sav_walk */

#define MF_NAME_BYTES 11u     /* a nickname is at most 10 characters + NUL */
#define MF_SAVNAME_BYTES 24u
#define MF_WORK_BYTES 5120u   /* scratch for the other-save walker (one 4,096 B sector + staging) */

/* L3b: the other-save walker's file-system state (FIL, DIR, FILINFO, footers, PC cursor, paths), kept in the arena so
 * the walker's frames stay small. Only pdna_mirfind_sav.c touches it. */
typedef struct {
  FIL        f;
  SsFoot     ft[2][14];
  SsPcCursor pc;
  char       path[200];
  uint8_t    cur;                                     /* the list index sv_commit labels                       */
  uint8_t    pad[3];
} MfSavCtx;

typedef struct {
  uint8_t   bm[MIRAGE_BM_BYTES];                      /* the key bitmap (collect fills it)                     */
  MirageHit hit[MIRAGE_TOP];                          /* the table, sorted by t                                 */
  uint8_t   own_kind[MIRAGE_TOP];                     /* MF_OWN_*                                               */
  uint8_t   own_a[MIRAGE_TOP];                        /* party slot 1-based / box 1-based                       */
  uint8_t   own_b[MIRAGE_TOP];                        /* slot 1-based (PC, Bank, other save)                    */
  char      name[MIRAGE_TOP][MF_NAME_BYTES];          /* nickname, else the species name                        */
  char      sav_owner[MIRAGE_TOP][MF_SAVNAME_BYTES];  /* other-save file name for MF_OWN_SAV                    */
  int32_t   count;                                    /* valid Pokemon seen (party + PC + Bank + other saves)   */
  int32_t   sav_n;                                    /* other saves read                                       */
  int32_t   n_hit;                                    /* rows in the table                                      */
  int32_t   today;                                    /* the game's 1-based day                                 */
  int32_t   var_days;                                 /* VAR_DAYS                                               */
  uint16_t  hi, lo;                                   /* the island dice now                                    */
  uint8_t   bank_on;                                  /* 1 = the Bank was read, 0 = skipped (unsaved edits)     */
  uint8_t   pad[3];
  union {
    uint8_t work[MF_WORK_BYTES];                      /* other-save walker scratch (L3b)                        */
    MftWalk walk;                                     /* B518: the tree walk's state overlays it (list time)    */
  };
  PkMon     mon;                                      /* decode staging for a nickname (keeps frames small)     */
  uint8_t   sav_skip;                                 /* L3b: other saves that failed a check (torn/unsigned)   */
  uint8_t   sav_pad[3];
  MfSavCtx  sav;                                      /* L3b: appended at the END, nothing else moved           */
  MftList   list;                                     /* B518: the pick list, the LAST member                   */
} MfState;

uint16_t mf_wait(uint16_t mask);                      /* pdna_mirfind.c: the finder's key wait (pick screen reuses it) */

/* Run the finder screen until B. `pc` is the reassembled PC storage (g_pc); sb1/sb2 the live save blocks. */
void pdna_mirfind(const uint8_t* sb1, const uint8_t* sb2, const uint8_t* pc, PkGame game);

#endif /* PDNA_MIRFIND_H */
