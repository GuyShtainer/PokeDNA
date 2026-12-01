/* rom_fil_read.h -- one random-access read on a long-lived read-only FatFs handle that
 * survives (a) one transient FR_DISK_ERR latch and (b) a card re-mount. Pure C (FatFs
 * only), host-compilable. P8 4350 + D3.
 *
 * WHY. FatFs latches a disk error in fp->err (ff.c ABORT) and every later f_read on that
 * handle returns it, so one read error blanked ROM art for the session. And a re-mount
 * (sf_remount, D3) bumps fs->id, so every held FIL answers FR_INVALID_OBJECT. */
#ifndef ROM_FIL_READ_H
#define ROM_FIL_READ_H

#include <stdbool.h>
#include <stdint.h>
#include "ff.h"

#define ROMFIL_DISKERR_MAX 3   /* FR_DISK_ERR clear-and-retry per session (the reopen is not counted) */

/* Reopens `fp` (f_open + fastseek re-arm) after a re-mount; returns true when it is usable. */
typedef bool (*RomFilReopenFn)(void* rctx);

/* true when FatFs's own validate() would refuse the handle: no fs, unmounted (fs_type 0),
 * or the mount id moved on (obj.id != fs->id). */
bool romfil_stale(const FIL* fp);

/* Event bits OR-ed into *ev. This file never logs (the reopen callback may: its depth is counted via stack_edges.txt
 * `rom_fil_read argsites=1 -> iconrom_reopen`). It sits under the party-strip gated stack
 * subtree (PDNA_PARTY_STRIP_NEED) and a varargs log_line there costs ~1.4 KB of newlib printf
 * on the chain (standing rule 5; measured: gated subtree 7,880 > 7,536). The caller drains
 * the bits to the log from a shallow frame. */
#define ROMFIL_EV_REOPEN 1u   /* a stale handle (card re-mount) was reopened */
#define ROMFIL_EV_RETRY  2u   /* a latched FR_DISK_ERR was cleared and the read retried */

/* Read len bytes at off. `retries` is the caller's per-session FR_DISK_ERR counter (reset
 * by the caller at every open). `reopen` may be NULL (a stale handle then fails). */
bool rom_fil_read(FIL* fp, uint32_t off, void* dst, uint32_t len,
                  uint8_t* retries, uint8_t* ev, RomFilReopenFn reopen, void* rctx);

#endif
