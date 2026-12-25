#ifndef SAVEFILE_H
#define SAVEFILE_H

#include <stdint.h>
#include <stdbool.h>

/* review #84a P1: the byte-compare buffer is 1024 B, so every chunked stream write is capped here;
 * savefile.c asserts sizeof(s_cmp) >= this and the icon extractor asserts its row size <= this. */
#define SF_STREAM_CHUNK_MAX 1024u

/* Safe save-file I/O primitives (the never-corrupt-user-data layer).
 *
 * Trimmed from the record-mixer's savefile.* to the generic, reusable core:
 * full reads, immutable backups, and the verified-write pattern. The
 * record-mix-specific paths (sf_mix_bidir / sf_self_test and their SecretBase
 * scratch) were dropped; the edit-mode round-trip self-test (M5) will be a new
 * pk_self_test built over gen3_edit.* instead. */

/* Max save path length. Sibling-file scratch (.tmp/.bak) adds a short suffix,
 * so internal buffers are sized SF_PATH_MAX. */
#define SF_PATH_MAX 272

/* The on-screen words for SF_ERR_ALIAS (D7); tests/host_textfit_test.c pins their width. */
#define SF_ALIAS_STR "Card may be failing; restart"

typedef enum {
  SF_OK = 0,
  SF_ERR_OPEN,     /* could not open a file                          */
  SF_ERR_READ,     /* read error / short read                        */
  SF_ERR_WRITE,    /* write error / short write                      */
  SF_ERR_SIZE,     /* file too small / wrong size                    */
  SF_ERR_VERIFY,   /* written bytes != intended bytes (round-trip)   */
  SF_ERR_BACKUP,   /* backup copy failed or mismatched               */
  SF_ERR_PARSE,    /* save did not validate                          */
  SF_ERR_RENAME,   /* final rename failed (temp left for recovery)   */
  SF_ERR_LAYOUT,   /* internal: bad offsets / sector math            */
  /* ---- appended for the streamed-ex writer (P451); the values above never move ---- */
  SF_ERR_CANCEL,   /* the progress callback asked to stop (nothing replaced) */
  SF_ERR_SPACE,    /* the volume cannot hold the pre-allocation              */
  SF_ERR_FRAG,     /* the pre-allocated file is in more runs than allowed    */
  SF_ERR_UNVERIFIED, /* the swap landed but the post-swap re-read could not vouch */
  /* ---- appended for P8 4330 (D7) ---- */
  SF_ERR_ALIAS,   /* a second name for one file was found AGAIN this session: write refused, "Card may be failing; restart" */
  SF_ERR_TORN     /* B559: an in-place write was cut short: the .sav is broken on the card, the second copy is whole */
} SfStatus;

const char* sf_status_str(SfStatus s);

/* P8 4330: two directory entries that own ONE cluster chain (a refused or torn f_rename leaves the new name
 * AND the old one) turn the next free of either name into a double free. Call this BEFORE any operation that frees
 * `victim`'s chain (an FA_CREATE_ALWAYS open, an f_unlink, an f_rename onto it). One pass over victim's folder
 * collects every entry whose non-zero start cluster equals victim's (orphan 8.3 entries included). No twin: SF_OK.
 * Twins: every name in the group except ONE keeper is removed with f_unlink_keep_chain (the chain stays with the
 * keeper); keeper = `keeper` if it is in the group, else the first twin that is not victim. Logged, SF_OK (D2).
 * D7: a SECOND heal of the same keeper in one session removes nothing and returns SF_ERR_ALIAS ("Card may be
 * failing"). A directory read error: SF_ERR_OPEN, nothing removed. Only start clusters are compared (a mid-chain
 * cross-link from an older build is not found). */
SfStatus sf_alias_heal(const char* victim, const char* keeper);
/* Look only, remove nothing: SF_ERR_ALIAS when another name in path's folder owns path's chain, SF_OK when none does
 * (or path is absent or empty), SF_ERR_OPEN on a directory read error. */
SfStatus sf_alias_twin(const char* path);
/* Forget the D7 "already healed this keeper" memory (a test seam; the cartridge never calls it). */
void sf_alias_heal_session_reset(void);
/* Set the session's completed-heal count (a test seam; the cartridge never calls it). */
void sf_alias_heal_runs_set(uint32_t n);

/* Read an entire file into buf (<= cap). Reports byte count via *out_size. */
SfStatus sf_read_full(const char* path, uint8_t* buf, uint32_t cap,
                      uint32_t* out_size);

/* Make an IMMUTABLE backup of src_path. Copies to "<src>.bak", or .bak1/.bak2…
 * if earlier ones exist (never overwrites an existing backup), then verifies
 * the copy byte-for-byte. The chosen path is written to out_bak. */
SfStatus sf_backup(const char* src_path, char* out_bak, unsigned out_bak_cap);

/* Single ROLLING backup: overwrite "<src>.bak" each time (so backups don't pile up). */
SfStatus sf_backup_rolling(const char* src_path, char* out_bak, unsigned out_bak_cap);

/* Delete every "<src>.bak" / ".bakN" file for a save; returns the count removed. */
int sf_clear_backups(const char* src_path);

/* Verified copy: copy src -> dst (4 KiB chunks) then byte-compare the two. dst is
 * overwritten if it exists, so callers that must not clobber choose a free name. */
SfStatus sf_copy(const char* src_path, const char* dst_path);

/* B233: the folders whose leftover `<x>.wip` (unverified scratch of the two verified writers) the rest point sweeps. */
#define SF_SCRATCH_NDIRS 8u
extern const char* const SF_SCRATCH_DIRS[];
int  sf_scratch_sweep(const char* const* dirs, unsigned n);   /* returns how many files it removed (.wip, and old EMPTY .tmp) */
void sf_scratch_bakdrop(const char* path);                    /* B495: <path>.baktmp / .bakftmp, removed only when byte-equal to <path> */
void sf_scratch_drop(const char* path);                       /* the same keep rule + heal + removal for <path>.wip alone */

/* Write buf(len) to path safely:
 *   write "<path>.tmp" -> re-read & byte-compare to buf -> unlink(path)
 *   -> rename(tmp -> path) -> READ THE CARD BACK to confirm the swap landed.
 * The original is untouched unless verification passed, so a failure never
 * corrupts it. SF_ERR_RENAME means the swap could not be confirmed: nothing was
 * deleted, and sf_where_are_the_bytes() says what the user is left holding. */
SfStatus sf_write_verified(const char* path, const uint8_t* buf, uint32_t len);

/* A source of bytes for a STREAMED verified write: fill dst(want) with the bytes that
 * belong at logical offset `off` (0-based) of the content being written. Must be able
 * to reproduce the SAME bytes for the SAME offset on a second call (this function
 * calls it once per chunk in the write pass and again in the verify pass) — the
 * generator's own re-readable source (e.g. a ROM) is what makes that possible without
 * holding the whole content in RAM. Returns false to abort the whole write (a read
 * failure, or a caller-driven cancel — either way sf_write_verified_stream discards
 * the .tmp and reports failure, exactly as if the write itself had failed). */
typedef bool (*SfStreamFn)(void* ctx, uint32_t off, uint8_t* dst, uint32_t want);

/* Same contract and the SAME four-step invariant as sf_write_verified (".tmp" -> byte-
 * compare re-read -> unlink -> rename -> read-the-card-back-to-confirm), for content
 * that is produced by `src` a chunk at a time instead of held in RAM as one buffer.
 * This exists because a kind file can be hundreds of KB (icons.bin is ~450 KB) while
 * the artless build's EWRAM headroom is a few KB — sf_write_verified's signature
 * requires the WHOLE content already in RAM, which such a file cannot fit.
 *
 * Every byte is fetched from `src` TWICE — once while writing, once while verifying —
 * which is the same "read twice, trust only agreement" discipline sf_write_verified
 * gets for free from comparing the written bytes back against its RAM buffer. When
 * `src` reads from a re-readable ROM, this doubles as read-twice-and-compare
 * verification on the SOURCE side too, for zero extra plumbing.
 *
 * `chunk` bytes at a time, must be > 0 and <= SF_STREAM_CHUNK_MAX (the internal compare buffer's
 * size, matching s_cmp elsewhere in this file); `scratch` must hold at least `chunk`
 * bytes and is the ONLY RAM this function asks the caller for — no buffer here scales
 * with `len`. `src` is called with off = 0, chunk, 2*chunk, ... twice over (once per
 * pass); a caller-side generator MAY use "off == 0" to detect the start of a new pass
 * (see source/art_icons_extract.c). */
SfStatus sf_write_verified_stream(const char* path, SfStreamFn src, void* ctx,
                                  uint32_t len, uint8_t* scratch, uint32_t chunk);

/* ---- sf_write_verified_stream_ex: the big-file variant (P451 fuse writer) ----------
 *
 * Same invariant as sf_write_verified_stream (".tmp" -> byte-compare -> unlink -> rename ->
 * card read-back), plus what a 17 MiB output needs:
 *   - `chunk` up to the caller's own compare buffer (`cmp`), not SF_STREAM_CHUNK_MAX
 *   - the tmp has a FIXED name (`tmp`) chosen by the caller
 *   - optional pre-allocation (f_expand, then f_sync at once) and a run count: when the
 *     card will not give one contiguous run the file is pre-extended, its runs counted with
 *     a link map, and the call REFUSES (SF_ERR_FRAG) above `max_runs` before any byte is written
 *   - progress + cancel per chunk, `seen` hook with every byte of each pass (for CRCs)
 *   - a FINAL pass after the swap: the FatFs window is dropped through a FRESH open (never
 *     f_mount here: that would invalidate every open FIL; only sf_remount, inside sf_where_are_the_bytes), the final file is re-opened and re-read
 *     in full against the generator. Anything short of that returns SF_ERR_UNVERIFIED.
 * Passes reported to `progress`/`seen`: 0 = write, 1 = compare of the tmp, 2 = final check. */
typedef bool (*SfProgressFn)(void* uctx, int pass, uint32_t done, uint32_t total);
typedef void (*SfSeenFn)(void* uctx, int pass, uint32_t off, const uint8_t* buf, uint32_t n);
typedef struct {
  const char*  tmp;          /* required: the fixed tmp path                         */
  uint8_t*     cmp;          /* required: compare buffer >= chunk, 4-aligned          */
  bool         prealloc;     /* f_expand(len) first (contiguity) + run count          */
  uint32_t*    clmt;         /* link-map table for the run count (needed if prealloc) */
  uint32_t     clmt_items;   /* its capacity in DWORDs                                */
  uint32_t     max_runs;     /* refuse above this many runs (0 = no limit)            */
  SfProgressFn progress;     /* may be NULL; returns false to cancel                  */
  SfSeenFn     seen;         /* may be NULL                                           */
  void*        uctx;
  /* outputs */
  uint32_t     runs;         /* runs counted (1 when f_expand gave a contiguous file) */
  bool         contiguous;   /* f_expand succeeded                                    */
} SfStreamEx;
SfStatus sf_write_verified_stream_ex(const char* path, SfStreamFn src, void* ctx,
                                     uint32_t len, uint8_t* scratch, uint32_t chunk,
                                     SfStreamEx* ex);
/* Read-only: does `path` hold exactly the `len` bytes `src` produces? SF_OK or
 * SF_ERR_VERIFY (differs / wrong size) / SF_ERR_OPEN / SF_ERR_READ / SF_ERR_CANCEL.
 * Uses ex->cmp/progress/seen (pass number 1); ex->tmp is unused. */
SfStatus sf_verify_stream(const char* path, SfStreamFn src, void* ctx, uint32_t len,
                          uint8_t* scratch, uint32_t chunk, SfStreamEx* ex);

/* After SF_ERR_RENAME: which file on the CARD actually holds buf(len)?
 *
 * A caller that guesses will lie to the user in at least one interleaving, so this
 * asks the card instead -- byte-for-byte, both candidate names. It exists because
 * "the write returned an error" and "your save is gone" are very different pieces
 * of news and only one of them is true at a time. */
typedef enum {
  SF_WHERE_NEITHER = 0,  /* neither name holds it — fall back to the backup       */
  SF_WHERE_TMP_ONLY,     /* "<path>.tmp" holds it and `path` is GONE (the bad one) */
  SF_WHERE_TMP_AND_OLD,  /* "<path>.tmp" holds it, `path` still holds the OLD save */
  SF_WHERE_TARGET,       /* `path` holds it after all — the swap did land          */
  /* P8 4460: the card could not be read (twice: a first failed pass is followed by ONE bounded re-mount and a
   * second pass). NOT "neither": the caller keeps RAM, stays dirty, never rolls back, never says LOST. */
  SF_WHERE_UNKNOWN
} SfWhere;

/* P8 4460 / D3: register the ONE FATFS main mounted, after BOTH mount sites. sf_where_are_the_bytes re-mounts that
 * same object (f_mount(fs, "", 1)) at most SF_REMOUNT_MAX (3) times per session, and only after a first UNKNOWN
 * pass; never flashcartio_activate. Without a registered volume it never re-mounts. `fatfs` is a FATFS*. */
void sf_set_volume(void* fatfs);
unsigned sf_remount_count(void);          /* re-mounts so far (never above the cap). The settings and cache writes stop at two,
                                           * which leaves the last one to a SAVE: a refused SAVE looks once after every outcome (5740) */
void sf_remount_session_reset(void);      /* test seam */
/* P8 A3 F3: a FIL that stays open across a possible re-mount (the read-only Game Boy session's arena FIL) goes stale
 * when sf_remount runs (FatFs: obj.id != fs->id). sf_fil_revive(FIL*, path): a healthy FIL is left alone (true);
 * a stale one is closed and re-opened FA_READ once (true when it reads again). The caller re-seeks. `fil` is a FIL*. */
bool sf_fil_revive(void* fil, const char* path);
SfWhere sf_where_are_the_bytes(const char* path, const uint8_t* buf, uint32_t len);

/* The one writer of the small self-checked cache files (.loc): plain create/write/close, every result checked. After
 * a failure the card is looked at (sf_where_are_the_bytes) so later reads work, `open_fil` (a FIL* the caller holds
 * open across the call, or NULL) is revived from `open_path`, and no cache is written again until a restart. A caller
 * whose revive failed finds that file's next read failing. Returns true only when the whole file was written. */
bool sf_cache_write(const char* path, const void* buf, uint32_t len, void* open_fil, const char* open_path);
bool sf_cache_refused(void);         /* a cache write failed earlier in this run */
void sf_cache_refuse(void);          /* the verified writer of the found places shares the flag */
void sf_cache_session_reset(void);   /* test seam */

/* A rolling-backup write for callers whose file (unlike a .sav) may not exist yet:
 *   f_stat(path) -- absence (FR_NO_FILE/FR_NO_PATH) is fine, nothing to back up, the
 *     write proceeds; any OTHER stat result is a card fault, not an empty slot, and
 *     REFUSES rather than silently writing a present file with no backup
 *   present -> sf_backup_rolling(path) first; its failure refuses too
 *   -> sf_write_verified(path, buf, len)
 * The return is sf_write_verified's raw status, SF_ERR_RENAME included: this function
 * does not decide "success" on the caller's behalf. A caller that wants the same
 * leniency app_commit/gb_persist give a confirmed-but-unconfirmable rename applies it
 * itself -- sf_where_are_the_bytes(path, buf, len) == SF_WHERE_TARGET means the bytes
 * landed and the write should read as a success despite the SF_ERR_RENAME.
 * `out_backed_up` (may be NULL) is set to false at entry and to true only right after a
 * successful sf_backup_rolling -- a caller whose failure message names a .bak (e.g. "use
 * the backup") must not say that for a box that was NEVER written before this call:
 * a virgin file has no backup to fall back to, and the message would send the user
 * chasing a file that does not exist. */
SfStatus sf_save_rolling(const char* path, const uint8_t* buf, uint32_t len, bool* out_backed_up);

/* The one-place verdict for sf_save_rolling's result (BACKLOG #158): plain SF_OK is a
 * yes; SF_ERR_RENAME is a yes only when sf_where_are_the_bytes(path, buf, len) reports
 * SF_WHERE_TARGET (the swap silently landed after all); every other status, and every
 * other SfWhere, is a no. This used to be re-typed by hand inside box_save() (pdna_bank.c)
 * AND, separately, inside its own host test (a copy the mutation testing in F3 already
 * caught drifting once) -- moved here so both call the SAME code and the host test can
 * link the real thing.
 *
 * `out_where` (may be NULL) is left UNTOUCHED unless sf_save_rolling actually returned
 * SF_ERR_RENAME -- a caller that pre-sets it to a sentinel outside the enum's range (e.g.
 * `(SfWhere)-1`) can tell "no rename ambiguity occurred at all" (plain SF_OK, or a hard
 * failure from the backup/write step -- box_save's own triage stays silent on those, same
 * as before this refactor) apart from "SF_ERR_RENAME happened", which is the ONLY case
 * that needs the caller's own UI triage (box_save's msg_wait switch). This mirrors
 * sf_save_rolling's own out_backed_up contract (savefile.c) instead of inventing a new one. */
bool sf_save_rolling_ok(const char* path, const void* buf, uint32_t len, SfWhere* out_where);

#endif /* SAVEFILE_H */
