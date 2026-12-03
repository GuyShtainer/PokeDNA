/* Host test for savefile.c's sf_save_rolling() AND sf_save_rolling_ok(), the two
 * functions box_save() (pdna_bank.c) calls for its backup + write + verdict (BACKLOG
 * #150 S150-0 review F3; BACKLOG #158). pdna_bank.c itself is not host-linkable (it
 * includes <tonc.h> and "ui.h"), but both savefile.c primitives have no such
 * dependency, so this links and calls the REAL functions over the REAL lib/fatfs on a
 * RAM disk (tests/hostfat).
 *
 * BACKLOG #158: earlier revisions of this test re-typed box_save's decision table by
 * hand (a local `save_ok()`), which passed even with the whole fix reverted (F3's
 * finding: zero mutations bitten) -- and, separately, drifted from box_save's own copy
 * once (the exact failure mode a re-typed copy invites). The verdict (SF_OK is a yes;
 * SF_ERR_RENAME is a yes only at SF_WHERE_TARGET; everything else is a no) now lives in
 * ONE place, sf_save_rolling_ok (savefile.c), and box_save calls that same function --
 * so this file calls it too, never a re-typed copy.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_bankbackup_test.c source/savefile.c source/log.c lib/fatfs/ff.c \
 *      lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hbb
 *   /tmp/hbb
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "ramdisk.h"

#define DIR_ "/PokeDNA"
#define BOX  DIR_ "/box00.box"
#define TMP  BOX ".tmp"
#define BAK  BOX ".bak"
#define BAKTMP BOX ".baktmp"
#define BOX_BYTES 256u   /* size is irrelevant to this test; a real box is 2400 B */

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static FATFS s_fs;
static BYTE  s_work[FF_MAX_SS * 2];
static unsigned char s_old[BOX_BYTES], s_new[BOX_BYTES], s_rd[BOX_BYTES];

static void fill(unsigned char* p, unsigned n, unsigned seed) {
  unsigned i;
  for (i = 0; i < n; i++) p[i] = (unsigned char)((i * 31u + seed * 7u + (i >> 5)) & 0xFF);
}

static void fresh_card(unsigned sectors) {
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 0 };
  f_mount(0, "", 0);
  rd_init(sectors);
  CHECK(f_mkfs("", &opt, s_work, sizeof s_work) == FR_OK, "f_mkfs failed");
  CHECK(f_mount(&s_fs, "", 1) == FR_OK, "f_mount failed");
  CHECK(f_mkdir(DIR_) == FR_OK, "f_mkdir " DIR_ " failed");
}

static void remount(void) {
  f_mount(0, "", 0);
  CHECK(f_mount(&s_fs, "", 1) == FR_OK, "remount failed");
}

static int write_raw(const char* path, const unsigned char* buf, unsigned n) {
  FIL f; UINT bw = 0;
  if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (f_write(&f, buf, n, &bw) != FR_OK || bw != n) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}

static long slurp(const char* path, unsigned char* out, unsigned cap) {
  FIL f; UINT br = 0;
  if (f_open(&f, path, FA_READ) != FR_OK) return -1;
  if (f_read(&f, out, cap, &br) != FR_OK) { f_close(&f); return -1; }
  f_close(&f);
  return (long)br;
}

static int holds(const char* path, const unsigned char* want, unsigned n) {
  long got = slurp(path, s_rd, BOX_BYTES);
  return got == (long)n && memcmp(s_rd, want, n) == 0;
}

static int exists(const char* path) { FILINFO fi; return f_stat(path, &fi) == FR_OK; }

/* ---- tests ---- */

/* Absent source (a box file exists only after its first save): the backup step must be
 * a no-op, and the FIRST write into a never-used box must still succeed. */
static void t_virgin_box_first_write(void) {
  bool backed_up = true;   /* deliberately wrong default -- sf_save_rolling must clear it */
  fresh_card(4096);
  fill(s_new, BOX_BYTES, 1);
  CHECK(!exists(BOX), "virgin: setup left a box file behind");
  CHECK(sf_save_rolling(BOX, s_new, BOX_BYTES, &backed_up) == SF_OK,
        "virgin: first write into a never-used box refused");
  remount();
  CHECK(holds(BOX, s_new, BOX_BYTES), "virgin: the card does not hold the new box");
  CHECK(!exists(BAK), "virgin: a .bak appeared for a box that never existed");
  CHECK(!backed_up,
        "virgin: sf_save_rolling reported a backup for a box that never existed (review G2)");
}

/* Present source: backup is made, box.bak holds the OLD bytes, box holds the NEW ones. */
static void t_present_box_backs_up(void) {
  bool backed_up = false;
  fresh_card(4096);
  fill(s_old, BOX_BYTES, 2);
  fill(s_new, BOX_BYTES, 3);
  CHECK(write_raw(BOX, s_old, BOX_BYTES), "present: could not create the original box");
  CHECK(sf_save_rolling(BOX, s_new, BOX_BYTES, &backed_up) == SF_OK,
        "present: save refused on a healthy card");
  remount();
  CHECK(holds(BOX, s_new, BOX_BYTES), "present: the card does not hold the new box");
  CHECK(holds(BAK, s_old, BOX_BYTES), "present: box.bak does not hold the pre-save bytes");
  CHECK(backed_up, "present: sf_save_rolling did not report the backup it made (review G2)");

  /* review F4: sf_save_rolling_ok's contract (savefile.h) is *out_where left UNTOUCHED
   * unless sf_save_rolling actually returned SF_ERR_RENAME -- box_save's own sentinel
   * trick (pdna_bank.c, `SfWhere w = (SfWhere)-1;` before the call) depends on that
   * holding on a plain SF_OK. A mutation that writes *out_where on every call (even
   * SF_OK) would still pass every other check in this file (the return value is right,
   * only the untouched-ness is wrong) and survived until this was added. */
  SfWhere w = (SfWhere)-1;
  CHECK(sf_save_rolling_ok(BOX, s_new, BOX_BYTES, &w) && w == (SfWhere)-1,
        "present: out_where was written on a plain SF_OK success");
}

/* Backup fails on a present box: box_save must refuse and the ORIGINAL box must be
 * untouched -- never a half-write on a failed backup. rd_fail_all_writes would be
 * VACUOUS here (review F2): with the backup and the main write both inside
 * sf_save_rolling now, a permanently-dead card fails BOTH of them, so the test cannot
 * tell "the backup gate refused" from "the write itself just couldn't happen either
 * way" -- it would still pass with the gate deleted. rd_fail_at fails exactly ONE
 * write (landing inside copy_file's write into box.baktmp, the very first write this
 * call makes) and then HEALS, so the subsequent main write would succeed if nothing
 * stopped it -- the only thing that CAN stop it is sf_save_rolling noticing the backup
 * failed and returning before ever opening box00.box.tmp. That makes the mutation
 * bite: delete the "backup failed -> return" check and this test starts seeing the
 * NEW bytes in box00.box instead of the old ones. */
static void t_backup_failure_refuses(void) {
  fresh_card(4096);
  fill(s_old, BOX_BYTES, 4);
  fill(s_new, BOX_BYTES, 5);
  CHECK(write_raw(BOX, s_old, BOX_BYTES), "backupfail: could not create the original box");
  rd_fail_at = 0;                         /* fail exactly the first write, then heal */
  bool ok = sf_save_rolling_ok(BOX, s_new, BOX_BYTES, NULL);
  rd_fail_at = -1;
  CHECK(!ok, "backupfail: box_save reported success while the backup failed");
  remount();
  CHECK(holds(BOX, s_old, BOX_BYTES), "backupfail: the original box was touched despite the refusal");
  CHECK(!holds(BOX, s_new, BOX_BYTES),
        "backupfail: the NEW bytes landed in box00.box -- the backup-failed gate did not stop the write");
  CHECK(!exists(BAK), "backupfail: a .bak appeared despite the backup failing");
  CHECK(!exists(BAKTMP),
        "backupfail: a stray .baktmp was left behind -- sf_backup_rolling's own cleanup did not run");
}

/* THE review F1 scenario, reproduced directly: f_stat itself fails transiently (not
 * absent -- a card that would not even answer) on a PRESENT box. Before F1's fix this
 * read as "never written", skipped the backup, and overwrote the box unbacked; a fresh
 * remount (drops FatFs' cached directory window, as a reboot would) plus one injected
 * read fault at the very next read reliably lands inside f_stat's own directory lookup
 * (probed by hand: rd_fail_read_at = 0 right after a remount makes f_stat report
 * FR_DISK_ERR on a file that unquestionably exists). The card heals immediately after,
 * so nothing here is "unluckily still broken" -- this is exactly the one-bad-read,
 * then-fine card the guard exists for. */
static void t_stat_fault_refuses_unbacked_write(void) {
  fresh_card(4096);
  fill(s_old, BOX_BYTES, 8);
  fill(s_new, BOX_BYTES, 9);
  CHECK(write_raw(BOX, s_old, BOX_BYTES), "statfault: could not create the original box");
  remount();
  rd_fail_read_at = 0;                    /* lands inside f_stat's own lookup; heals after */
  bool ok = sf_save_rolling_ok(BOX, s_new, BOX_BYTES, NULL);
  rd_fail_read_at = -1;
  CHECK(!ok, "statfault: box_save reported success on a card that would not even answer f_stat");
  remount();
  CHECK(holds(BOX, s_old, BOX_BYTES),
        "statfault: the original box was overwritten despite the refusal");
  CHECK(!holds(BOX, s_new, BOX_BYTES),
        "statfault: the NEW bytes landed in box00.box UNBACKED -- the f_stat fault was "
        "mistaken for \"never written\" (review F1's exact bug)");
}

/* A forced rename failure whose bytes actually landed at TARGET must read as success --
 * the box_save triage, not a raw SF_ERR_RENAME refusal. Sweep a single transient read
 * error (the read-side twin of the write sweep in host_savefat_test.c) across the write
 * that follows a healthy backup, and require the sweep to actually reach that exact
 * interleaving at least once. */
static void t_rename_target_counts_as_success(void) {
  long k;
  int saw_rename_target = 0;
  fill(s_old, BOX_BYTES, 6);
  fill(s_new, BOX_BYTES, 7);
  for (k = 0; k < 80; k++) {
    fresh_card(4096);
    CHECK(write_raw(BOX, s_old, BOX_BYTES), "renametarget k=%ld: setup", k);
    remount();
    rd_fail_read_at = k;               /* one transient read error, then a healthy card */
    SfStatus st = sf_write_verified(BOX, s_new, BOX_BYTES);
    rd_fail_read_at = -1;
    remount();
    if (st == SF_ERR_RENAME) {
      SfWhere w = sf_where_are_the_bytes(BOX, s_new, BOX_BYTES);
      if (w == SF_WHERE_TARGET) {
        saw_rename_target = 1;
        /* box_save's own triage, applied to this exact outcome: TARGET => success. */
        CHECK(holds(BOX, s_new, BOX_BYTES),
              "renametarget k=%ld: SF_WHERE_TARGET but the card disagrees", k);
      }
    }
  }
  CHECK(saw_rename_target,
        "renametarget: the sweep never reached SF_ERR_RENAME + SF_WHERE_TARGET -- "
        "the triage's main branch is untested");
}

/* BACKLOG #158: sf_save_rolling_ok's verdict, checked against independent ground truth
 * (what the card actually holds after a remount, not a re-derivation of the same
 * where-logic), swept across every read-fault position a confirmed rename can land at
 * during a backup-then-write cycle. This is the test that must go red on:
 *   - inverting the SF_WHERE_TARGET check (a sweep position that landed the swap would
 *     flip from a true verdict to a false refusal on a save that DID land);
 *   - the function always returning true (a sweep position where the swap did NOT
 *     land -- old box intact, edit lost -- would flip from a false refusal to a false
 *     claim of success, which is exactly what used to let box_save clear g_dirty on a
 *     save that never happened);
 *   - returning true specifically on SF_WHERE_TMP_ONLY (subsumed by the point above:
 *     TMP_ONLY is one of the not-landed states this sweep is required to reach). */
static void t_verdict_matches_the_card(void) {
  long k;
  int saw_target_true = 0, saw_false_at_all = 0;
  fill(s_old, BOX_BYTES, 12);
  fill(s_new, BOX_BYTES, 13);
  for (k = 0; k < 100; k++) {
    fresh_card(4096);
    CHECK(write_raw(BOX, s_old, BOX_BYTES), "verdict k=%ld: setup", k);
    remount();
    rd_fail_read_at = k;                 /* one transient read error, then a healthy card */
    SfWhere w = (SfWhere)-1;
    bool ok = sf_save_rolling_ok(BOX, s_new, BOX_BYTES, &w);
    rd_fail_read_at = -1;
    remount();
    int card_has_new = holds(BOX, s_new, BOX_BYTES);
    CHECK(ok == (card_has_new != 0),
          "verdict k=%ld: sf_save_rolling_ok said %s but the card %s hold the new box",
          k, ok ? "ok" : "refused", card_has_new ? "DOES" : "does NOT");
    if (ok && w == SF_WHERE_TARGET) saw_target_true = 1;
    if (!ok) saw_false_at_all = 1;
  }
  CHECK(saw_target_true,
        "verdict: the sweep never reached a true SF_WHERE_TARGET verdict -- the pass "
        "branch is untested");
  CHECK(saw_false_at_all,
        "verdict: the sweep never reached a false verdict -- the refusal branches are "
        "untested");
}

/* ---- BACKLOG #163 (+ #181): structural check -- all FOUR dirty-flush callers in
 * pdna_bank.c (banksrc_records, pdna_bank_flush_deletions, pdna_bank_clear_slots, and
 * bank_backup_v1) must CONSUME the flush's verdict at their page-out site, not fire it
 * and move on. pdna_bank_clear_slots and bank_backup_v1 were the two BACKLOG #163 left
 * behind with the exact pre-fix `if (g_dirty) box_save();` shape -- #181 closes both
 * the same way. pdna_bank.c is not host-linkable (it includes <tonc.h> and "ui.h"), so
 * this is a text-level check over its own source, comment-stripped so a call sitting
 * only in a comment cannot satisfy (or hide from) it -- the same "comment-strip + text
 * search" discipline tests/host_escape_gate_sites_test.py documents and uses on
 * pdna_box.c. A self-mutation per site (the exact PRE-FIX shape this ticket exists
 * for, `if (g_dirty) box_save();` with the return silently discarded) proves each
 * check has teeth. The clear_slots site additionally gets an ORDERED check
 * (clear_slots_site_checked below): a plain substring check is fooled by a mutant that
 * keeps the right substrings but reorders them (box_load before the flush) or moves
 * the flush's result out of the tail return -- review C2 caught both. ---- */

/* Comment-stripped copy of `text` into `out` (blanks block and line comment spans,
 * keeps every other byte and all newlines, so a later strstr never matches inside dead
 * prose). */
static void strip_c_comments(const char* text, size_t n, char* out, size_t outcap) {
  size_t bi = 0, i = 0;
  bool in_block = false, in_line = false;
  while (i < n && bi + 1 < outcap) {
    if (in_block) {
      if (text[i] == '*' && i + 1 < n && text[i + 1] == '/') { in_block = false; i += 2; out[bi++] = ' '; continue; }
      out[bi++] = (text[i] == '\n') ? '\n' : ' ';
      i++;
      continue;
    }
    if (in_line) {
      if (text[i] == '\n') { in_line = false; out[bi++] = '\n'; i++; continue; }
      i++;
      continue;
    }
    if (text[i] == '/' && i + 1 < n && text[i + 1] == '*') { in_block = true; i += 2; out[bi++] = ' '; continue; }
    if (text[i] == '/' && i + 1 < n && text[i + 1] == '/') { in_line = true; i += 2; continue; }
    out[bi++] = text[i++];
  }
  out[bi] = 0;
}

/* Slice [sig, next_sig) out of `stripped` -- the same "next signature marks this one's
 * end" idiom host_xfergate_test.c's own mutation demo uses on gb_session.c. */
static const char* slice_function(const char* stripped, const char* sig, const char* next_sig,
                                   char* out, size_t outcap) {
  const char* fn = strstr(stripped, sig);
  if (!fn) return NULL;
  const char* end = next_sig ? strstr(fn, next_sig) : fn + strlen(fn);
  if (!end) return NULL;
  size_t len = (size_t)(end - fn);
  if (len >= outcap) len = outcap - 1;
  memcpy(out, fn, len);
  out[len] = 0;
  return out;
}

/* The real fix's shape: box_save_or_keep_dirty()'s return is consumed (never a bare
 * `box_save();` statement whose result is thrown away) AND the exact pre-fix bug shape
 * -- `if (g_dirty) box_save();`, BACKLOG #163's whole reason for existing -- is gone. */
static bool flush_site_checked(const char* body) {
  return strstr(body, "!box_save_or_keep_dirty()") != NULL &&
         strstr(body, "if (g_dirty) box_save();") == NULL;
}

/* review C2: flush_site_checked() above only pins substrings, so it is fooled by a
 * mutant that keeps every required substring but breaks the SHAPE they compose --
 * `box_save(); return true;` at the tail still contains "box_save()" and no
 * "if (g_dirty) box_save();", so it slips past flush_site_checked() while silently
 * discarding box_save()'s verdict (M4); box_load(box) moved BEFORE the flush check
 * still contains every required substring too, but now pages away from the box before
 * it has even tried to save it (M5). clear_slots_site_checked() is the ordered,
 * tail-shaped version pdna_bank_clear_slots's site needs: the flush line must appear
 * strictly before box_load(box) is called, the body's only bare `box_save();` call must
 * be the one inside `return box_save();` (nothing else may fire-and-discard it), and
 * the pre-fix `if (g_dirty) box_save();` shape must still be absent. */
static bool clear_slots_site_checked(const char* body) {
  const char* flush = strstr(body, "if (g_dirty && !box_save_or_keep_dirty()) return CLR_REFUSED;");
  const char* load = strstr(body, "box_load(box)");
  if (!flush || !load || flush > load) return false;           /* flush must precede page-in */
  if (strstr(body, "if (g_dirty) box_save();") != NULL) return false;
  if (strstr(body, "return box_save_ex(quiet) ? CLR_OK : CLR_SAVEFAIL;") == NULL) return false; /* tail must consume the verdict */
  int bare = 0;
  const char* p = body;
  while ((p = strstr(p, "box_save();")) != NULL) { bare++; p += 1; }
  return bare == 0;                                             /* only the tail's box_save(); may remain */
}

static void t_flush_callers_check_the_return(void) {
  FILE* f = fopen("source/pdna_bank.c", "rb");
  CHECK(f != NULL, "structural: could not open source/pdna_bank.c (run from the repo root)");
  if (!f) return;
  char raw[131072];
  size_t n = fread(raw, 1, sizeof raw - 1, f);
  fclose(f);
  raw[n] = 0;
  static char stripped[131072];
  strip_c_comments(raw, n, stripped, sizeof stripped);

  char records_body[4096], flush_body[4096], clear_slots_body[4096], bank_backup_body[4096];
  CHECK(slice_function(stripped, "static uint8_t* banksrc_records(int box) {",
                        "static void banksrc_get_name(int box, char out[12]) {",
                        records_body, sizeof records_body) != NULL,
        "structural: banksrc_records( not found in source/pdna_bank.c");
  CHECK(slice_function(stripped, "int pdna_bank_flush_deletions(void) {", "static bool has_pk_ext(const char* n) {",
                        flush_body, sizeof flush_body) != NULL,
        "structural: pdna_bank_flush_deletions( not found in source/pdna_bank.c");
  CHECK(slice_function(stripped,
                        "static ClrResult clear_slots_ex(int box, const uint8_t* slots, "
                        "const uint8_t (*recs80)[80], int n, bool quiet) {",
                        "bool pdna_bank_clear_slots(int box, const uint8_t* slots, "
                        "const uint8_t (*recs80)[80], int n) {",
                        clear_slots_body, sizeof clear_slots_body) != NULL,
        "structural: pdna_bank_clear_slots( not found in source/pdna_bank.c");
  CHECK(slice_function(stripped,
                        "static bool __attribute__((noinline)) bank_backup_v1(void) {",
                        "bool pdna_bank_prepare_native(void)",
                        bank_backup_body, sizeof bank_backup_body) != NULL,
        "structural: bank_backup_v1( not found in source/pdna_bank.c");

  CHECK(flush_site_checked(records_body),
        "structural: banksrc_records() does not consume box_save_or_keep_dirty()'s "
        "return before paging out (BACKLOG #163's own refusal-goes-silent bug)");
  CHECK(flush_site_checked(flush_body),
        "structural: pdna_bank_flush_deletions() does not consume "
        "box_save_or_keep_dirty()'s return before paging out (BACKLOG #163's own "
        "refusal-goes-silent bug)");
  CHECK(clear_slots_site_checked(clear_slots_body),
        "structural: pdna_bank_clear_slots() does not consume "
        "box_save_or_keep_dirty()'s return, in the right order, before paging out "
        "(BACKLOG #181, review C2)");
  CHECK(flush_site_checked(bank_backup_body),
        "structural: bank_backup_v1() does not consume box_save_or_keep_dirty()'s "
        "return before its per-box backup loop (BACKLOG #181, review C1, the fourth "
        "site BACKLOG #163 left behind)");

  /* self-mutation: revert banksrc_records's real, checked site back to the exact
   * pre-fix bug shape and prove flush_site_checked() catches it -- every run, not just
   * when someone remembers to demonstrate it by hand. */
  {
    const char* real_line = "if (g_dirty && !box_save_or_keep_dirty()) return box_recs();";
    CHECK(strstr(records_body, real_line) != NULL,
          "MUT (BACKLOG #163): the real banksrc_records() line has drifted -- update this "
          "test's expected shape before trusting the mutation demonstration");
    char mutated[4096];
    const char* hit = strstr(records_body, real_line);
    if (hit) {
      size_t pre = (size_t)(hit - records_body);
      snprintf(mutated, sizeof mutated, "%.*s%s%s", (int)pre, records_body,
               "if (g_dirty) box_save();", hit + strlen(real_line));
      CHECK(!flush_site_checked(mutated),
            "MUT (BACKLOG #163): reverting banksrc_records to the pre-fix "
            "`if (g_dirty) box_save();` shape should have been caught but was not");
      printf("  MUT (BACKLOG #163) demonstration -- banksrc_records reverted to the "
             "pre-fix unchecked flush: correctly caught\n");
    }
  }

  /* self-mutation, THIRD site (BACKLOG #181 M1): revert pdna_bank_clear_slots's real,
   * checked line back to the exact pre-fix bug shape and prove clear_slots_site_checked()
   * catches it too -- this is the one BACKLOG #163 left unchecked, so its own
   * mutation demonstration is the whole point of this ticket, not an afterthought. */
  {
    const char* real_line = "if (g_dirty && !box_save_or_keep_dirty()) return CLR_REFUSED;";
    CHECK(strstr(clear_slots_body, real_line) != NULL,
          "MUT (BACKLOG #181 M1): the real pdna_bank_clear_slots() line has drifted -- "
          "update this test's expected shape before trusting the mutation demonstration");
    char mutated[4096];
    const char* hit = strstr(clear_slots_body, real_line);
    if (hit) {
      size_t pre = (size_t)(hit - clear_slots_body);
      snprintf(mutated, sizeof mutated, "%.*s%s%s", (int)pre, clear_slots_body,
               "if (g_dirty) box_save();", hit + strlen(real_line));
      CHECK(!clear_slots_site_checked(mutated),
            "MUT (BACKLOG #181 M1): reverting pdna_bank_clear_slots to the pre-fix "
            "`if (g_dirty) box_save();` shape should have been caught but was not");
      printf("  MUT (BACKLOG #181 M1) demonstration -- pdna_bank_clear_slots reverted to "
             "the pre-fix unchecked flush: correctly caught\n");
    }
  }

  /* self-mutation, M4 (review C2): keep every substring flush_site_checked() looked
   * for (box_save_or_keep_dirty(), no bare `if (g_dirty) box_save();`) but move the
   * tail's verdict out of the return -- `box_save(); return true;` discards box_save()'s
   * own result unconditionally, exactly the silent-discard bug BACKLOG #163/#181 exist
   * to kill, yet the old substring-only check let it through. */
  {
    const char* tail = "return box_save_ex(quiet) ? CLR_OK : CLR_SAVEFAIL;";
    CHECK(strstr(clear_slots_body, tail) != NULL,
          "MUT (BACKLOG #181 M4): the real pdna_bank_clear_slots() tail has drifted -- "
          "update this test's expected shape before trusting the mutation demonstration");
    char mutated[4096];
    const char* hit = strstr(clear_slots_body, tail);
    if (hit) {
      size_t pre = (size_t)(hit - clear_slots_body);
      snprintf(mutated, sizeof mutated, "%.*s%s%s", (int)pre, clear_slots_body,
               "box_save(); return true;", hit + strlen(tail));
      CHECK(!clear_slots_site_checked(mutated),
            "MUT (BACKLOG #181 M4): replacing the tail `return box_save();` with "
            "`box_save(); return true;` (verdict fired and discarded) should have been "
            "caught but was not");
      printf("  MUT (BACKLOG #181 M4) demonstration -- pdna_bank_clear_slots tail "
             "verdict discarded (`box_save(); return true;`): correctly caught\n");
    }
  }

  /* self-mutation, M5 (review C2): reorder so box_load(box) runs BEFORE the dirty-flush
   * check -- every required substring is still present (nothing was deleted, only
   * moved), so the old substring-only check let this through too, even though it pages
   * away from the box before ever trying to save it. */
  {
    const char* flush_line = "if (g_dirty && !box_save_or_keep_dirty()) return CLR_REFUSED;";
    const char* load_line = "if (!box_load(box)) return CLR_REFUSED;";
    const char* fpos = strstr(clear_slots_body, flush_line);
    const char* lpos = fpos ? strstr(fpos, load_line) : NULL;
    CHECK(fpos != NULL && lpos != NULL && fpos < lpos,
          "MUT (BACKLOG #181 M5): the real pdna_bank_clear_slots() flush/page-in lines "
          "have drifted -- update this test's expected shape before trusting the "
          "mutation demonstration");
    if (fpos && lpos && fpos < lpos) {
      char mutated[4096];
      size_t pre = (size_t)(fpos - clear_slots_body);
      size_t between_off = pre + strlen(flush_line);
      size_t between_len = (size_t)(lpos - (clear_slots_body + between_off));
      size_t after_off = (size_t)(lpos - clear_slots_body) + strlen(load_line);
      snprintf(mutated, sizeof mutated, "%.*s%s%.*s%s%s",
               (int)pre, clear_slots_body,
               load_line,
               (int)between_len, clear_slots_body + between_off,
               flush_line,
               clear_slots_body + after_off);
      CHECK(!clear_slots_site_checked(mutated),
            "MUT (BACKLOG #181 M5): reordering pdna_bank_clear_slots so box_load(box) "
            "runs BEFORE the dirty-flush check should have been caught but was not");
      printf("  MUT (BACKLOG #181 M5) demonstration -- pdna_bank_clear_slots reordered "
             "(box_load before the flush check): correctly caught\n");
    }
  }

  /* self-mutation, FOURTH site (BACKLOG #181 review C1): revert bank_backup_v1's real,
   * checked line back to the exact pre-fix bug shape and prove flush_site_checked()
   * catches it too. */
  {
    const char* real_line =
        "if (g_dirty && !box_save_or_keep_dirty()) return false;";
    CHECK(strstr(bank_backup_body, real_line) != NULL,
          "MUT (BACKLOG #181 C1): the real bank_backup_v1() line has drifted -- update "
          "this test's expected shape before trusting the mutation demonstration");
    char mutated[4096];
    const char* hit = strstr(bank_backup_body, real_line);
    if (hit) {
      size_t pre = (size_t)(hit - bank_backup_body);
      snprintf(mutated, sizeof mutated, "%.*s%s%s", (int)pre, bank_backup_body,
               "if (g_dirty) box_save();", hit + strlen(real_line));
      CHECK(!flush_site_checked(mutated),
            "MUT (BACKLOG #181 C1): reverting bank_backup_v1 to the pre-fix "
            "`if (g_dirty) box_save();` shape should have been caught but was not");
      printf("  MUT (BACKLOG #181 C1) demonstration -- bank_backup_v1 reverted to the "
             "pre-fix unchecked flush: correctly caught\n");
    }
  }
}

/* ---- BACKLOG #163 review F1: g_box_unsaved_box outlives g_dirty. The marker's whole
 * meaning is "the box g_dirty is currently about" -- SWITCH_BOX (pdna_box.c) refuses to
 * page away from it while banksrc_records's own page-out check runs on g_dirty, so if
 * the two ever come apart (marker set, g_dirty already false) the NEXT box_load of that
 * index shows BOX NOT SAVED on a box nobody has touched, and every L/R from there loads
 * a DIFFERENT box's file into g_bankbuf under the OLD box's still-displayed frame. Text
 * checks (comment-stripped, same discipline as t_flush_callers_check_the_return above)
 * pin the four sites review F1 named: box_load's page-in clear, box_save's
 * native-invariant refusal, box_save's main verdict, and pdna_bank_show's entry AND
 * exit (the exit is the box's last chance -- the screen has already returned). ---- */

static bool box_load_clears_marker(const char* body) {
  return strstr(body, "g_box_unsaved_box = -1;") != NULL;
}

static int count_occurrences(const char* haystack, const char* needle) {
  int n = 0;
  const char* p = haystack;
  size_t nl = strlen(needle);
  while ((p = strstr(p, needle)) != NULL) { n++; p += nl; }
  return n;
}

static void t_marker_never_outlives_g_dirty(void) {
  FILE* f = fopen("source/pdna_bank.c", "rb");
  CHECK(f != NULL, "invariant: could not open source/pdna_bank.c (run from the repo root)");
  if (!f) return;
  char raw[131072];
  size_t n = fread(raw, 1, sizeof raw - 1, f);
  fclose(f);
  raw[n] = 0;
  static char stripped[131072];
  strip_c_comments(raw, n, stripped, sizeof stripped);

  char load_body[4096], save_body[4096], show_body[8192];
  CHECK(slice_function(stripped, "static bool box_load(int box) {",
                        "static bool __attribute__((noinline)) native_invariant_ok(void) {",
                        load_body, sizeof load_body) != NULL,
        "invariant: box_load( not found in source/pdna_bank.c");
  CHECK(slice_function(stripped, "static bool box_save_ex(bool quiet) {",
                        "bool pdna_bank_defer_full(void)",
                        save_body, sizeof save_body) != NULL,
        "invariant: box_save( not found in source/pdna_bank.c");
  CHECK(slice_function(stripped, "int pdna_bank_show(void) {", NULL,
                        show_body, sizeof show_body) != NULL,
        "invariant: pdna_bank_show( not found in source/pdna_bank.c");

  CHECK(box_load_clears_marker(load_body),
        "invariant: box_load() does not clear g_box_unsaved_box -- BACKLOG #163 review "
        "F1's split-brain bug (marker outlives g_dirty across a fresh page-in)");

  CHECK(strstr(save_body, "g_box_unsaved_box = g_loaded; g_dirty = true;") != NULL,
        "invariant: box_save()'s native-invariant refusal does not set g_dirty alongside "
        "the marker -- BACKLOG #163 review F1's marker/g_dirty split");
  CHECK(strstr(save_body, "g_box_unsaved_box = ok ? -1 : g_loaded;") != NULL &&
        strstr(save_body, "g_dirty = !ok;") != NULL,
        "invariant: box_save()'s main verdict does not set g_box_unsaved_box and g_dirty "
        "from the same `ok` -- BACKLOG #163 review F1's marker/g_dirty split");

  CHECK(strstr(show_body, "g_loaded = -1; g_dirty = false; g_box_unsaved_box = -1;") != NULL,
        "invariant: pdna_bank_show()'s entry does not clear g_box_unsaved_box alongside "
        "g_dirty -- a marker from a PRIOR session could survive onto an untouched box");
  /* the entry line above is ONE occurrence of each; the exit prompt's own clear (the
   * box's last chance -- box_save_or_keep_dirty()'s retry loop has already given up by
   * the time this runs) must be a SECOND. */
  CHECK(count_occurrences(show_body, "g_dirty = false;") >= 2 &&
        count_occurrences(show_body, "g_box_unsaved_box = -1;") >= 2,
        "invariant: pdna_bank_show()'s exit prompt does not clear g_box_unsaved_box "
        "alongside its own g_dirty = false -- a failed-then-abandoned save would leave "
        "the marker standing to wrongly flag whatever box this index next holds");

  /* self-mutation (review F1's own request: "a self-mutation that drops the :175
   * clear"): revert box_load's real clear back to the pre-fix shape and prove
   * box_load_clears_marker() -- the SAME function the real check above calls -- catches
   * it, every run. */
  {
    const char* needle = "g_box_unsaved_box = -1;";
    const char* hit = strstr(load_body, needle);
    CHECK(hit != NULL, "MUT (review F1): the real box_load() clear has drifted -- update "
                        "this test's expected shape before trusting the mutation");
    if (hit) {
      char mutated[4096];
      size_t pre = (size_t)(hit - load_body);
      snprintf(mutated, sizeof mutated, "%.*s%s", (int)pre, load_body, hit + strlen(needle));
      CHECK(!box_load_clears_marker(mutated),
            "MUT (review F1): dropping box_load's g_box_unsaved_box clear should have "
            "been caught but was not");
      printf("  MUT (review F1) demonstration -- box_load's g_box_unsaved_box clear "
             "removed: correctly caught\n");
    }
  }
}


/* ---- BACKLOG #245 (P470-TOOL): the per-stage SECTOR TABLE of bank_backup_v1 ------------------
 * pdna_bank.c is not host-linkable, so this test cuts the REAL bank_backup_v1 out of the source file
 * (path in $PDNA_BANK_SRC, default source/pdna_bank.c -- a scratch copy is how the mutants run),
 * wraps it in a generated harness (the real #define lines and box_path/meta_path, a stub box_load that
 * reads the real file, app_can_edit/log stubs), compiles it against the REAL savefile.c + lib/fatfs on
 * the RAM disk, and runs it. The harness counts sectors with the ramdisk write counter (rd_writes):
 *   - a clean run: the cumulative sectors landed when each box_load fires, and the total;
 *   - a sweep rd_fail_at = 0..total: after each run, which backup-v1 artefacts exist (bank.meta copy,
 *     each box copy, DONE). FIRST_K[a] = the smallest failure budget at which artefact a exists.
 * Pinned: the artefact ORDER (meta, box00, box03, box07, DONE), the exact FIRST_K row and the total,
 * and that the artefact sets only ever grow with the budget (monotonic). rd_fail_at counts SECTORS but
 * fails a whole multi-sector disk_write call when its budget is smaller than the call, so a budget
 * lands on a call boundary: that granularity, not the function, is why #245's probe saw "jumps".
 * A reordering of the stages (the meta copy after the box loop, say) changes ORDER and FIRST_K. */
static const char* const HARNESS_HEAD[] = {
  "#include <stdio.h>", "#include <stdlib.h>", "#include <string.h>", "#include <stdint.h>",
  "#include <stdbool.h>", "#include \"ff.h\"", "#include \"savefile.h\"", "#include \"ramdisk.h\"",
  "#include \"gen3_box.h\"", "#define PDNA_BANK_DIR \"/PokeDNA/bank\"", "#define EWRAM_BSS", 0 };
static const char* const HARNESS_STUBS[] = {
  "static uint8_t g_buf[BOX_BYTES + 4];",
  "static bool g_dirty = false; static int g_loaded = -1;",
  "static unsigned long g_bl_w[64]; static int g_bl_n; static int g_bl_box[64];",
  "static bool app_can_edit(void) { return true; }",
  "static void app_log_flush(void) {}",
  "void log_line(const char* fmt, ...);",
  "static uint8_t* box_recs(void) { return g_buf; }",
  "static bool box_save_or_keep_dirty(void) { return true; }",
  "static bool box_load(int b) {",
  "  char p[SF_PATH_MAX]; FIL f; UINT br = 0; FILINFO fi; box_path(b, p);",
  "  if (f_stat(p, &fi) != FR_OK) return false;",
  "  if (g_bl_n < 64) { g_bl_w[g_bl_n] = rd_writes; g_bl_box[g_bl_n++] = b; }",
  "  if (f_open(&f, p, FA_READ) != FR_OK) return false;",
  "  f_read(&f, g_buf, BOX_BYTES, &br); f_close(&f); g_loaded = b; return br == BOX_BYTES; }",
  "static FATFS fs; static BYTE work[FF_MAX_SS * 2];",
  "static void put(const char* path, unsigned n) {",
  "  static uint8_t b[BOX_BYTES]; FIL f; UINT bw; unsigned i;",
  "  for (i = 0; i < n; i++) b[i] = (uint8_t)(i * 7u + 3u);",
  "  if (n >= 6) memcpy(b, META_MAGIC, 6);",
  "  if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) exit(3);",
  "  if (f_write(&f, b, n, &bw) != FR_OK || bw != n) exit(3);",
  "  f_close(&f); }",
  "static void setup(void) {",
  "  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 0 };",
  "  f_mount(0, \"\", 0); rd_init(4096);",
  "  if (f_mkfs(\"\", &opt, work, sizeof work) != FR_OK) exit(3);",
  "  if (f_mount(&fs, \"\", 1) != FR_OK) exit(3);",
  "  f_mkdir(\"/PokeDNA\"); f_mkdir(PDNA_BANK_DIR);",
  "  put(PDNA_BANK_DIR \"/bank.meta\", META_BYTES);",
  "  put(PDNA_BANK_DIR \"/box00.box\", BOX_BYTES); put(PDNA_BANK_DIR \"/box03.box\", BOX_BYTES);",
  "  put(PDNA_BANK_DIR \"/box07.box\", BOX_BYTES);",
  "  g_dirty = false; g_loaded = -1; g_bl_n = 0; }",
  0 };
static const char* const HARNESS_MAIN[] = {
  "static const char* const ART[5] = { PDNA_BANK_DIR \"/backup-v1/bank.meta\", PDNA_BANK_DIR \"/backup-v1/box00.box\",",
  "  PDNA_BANK_DIR \"/backup-v1/box03.box\", PDNA_BANK_DIR \"/backup-v1/box07.box\", PDNA_BANK_DIR \"/backup-v1/DONE\" };",
  "static unsigned mask_now(void) { unsigned m = 0; int a; FILINFO fi;",
  "  for (a = 0; a < 5; a++) if (f_stat(ART[a], &fi) == FR_OK) m |= 1u << a; return m; }",
  "int main(void) {",
  "  unsigned long base, total; long k; int a, i, mono = 1; long first[5] = { -1, -1, -1, -1, -1 }; unsigned prev = 0;",
  "  setup(); base = rd_writes; bool ok = bank_backup_v1(); total = rd_writes - base;",
  "  printf(\"CLEAN ok=%d total=%lu mask=%u\\n\", (int)ok, total, mask_now());",
  "  for (i = 0; i < g_bl_n; i++) printf(\"BOXLOAD box=%d at=%lu\\n\", g_bl_box[i], g_bl_w[i] - base);",
  "  for (k = 0; k <= (long)total + 1; k++) {",
  "    setup(); rd_fail_at = k; bool r = bank_backup_v1(); unsigned m = mask_now();",
  "    if ((m & prev) != prev) mono = 0;",
  "    prev = m;",
  "    for (a = 0; a < 5; a++) if (first[a] < 0 && (m & (1u << a))) first[a] = k;",
  "    (void)r; }",
  "  for (a = 0; a < 5; a++) printf(\"FIRST %d %ld\\n\", a, first[a]);",
  "  printf(\"MONO %d\\n\", mono);",
  "  return 0; }",
  0 };

/* Copy the #define line that starts with `prefix` (e.g. "#define BOX_BYTES") from the raw source. */
static bool copy_line(FILE* out, const char* raw, const char* prefix) {
  const char* at = strstr(raw, prefix);
  if (!at) return false;
  const char* nl = strchr(at, '\n');
  fwrite(at, 1, nl ? (size_t)(nl - at) : strlen(at), out);
  fputc('\n', out);
  return true;
}

static void put_lines(FILE* out, const char* const* lines) {
  for (; *lines; lines++) { fputs(*lines, out); fputc('\n', out); }
}

extern char* mkdtemp(char* tmpl);   /* POSIX; not declared under -std=c11 */

/* Runs the harness built from `src_path`; fills the parsed table. Returns false on any build/run problem. */
typedef struct { long total, first[5], boxload[8], nbl; int mono, ok; } StageTable;
static bool run_stage_harness(const char* src_path, StageTable* t) {
  static char raw[262144];
  memset(t, 0, sizeof *t);
  FILE* f = fopen(src_path, "rb");
  if (!f) return false;
  size_t n = fread(raw, 1, sizeof raw - 1, f);
  fclose(f);
  raw[n] = 0;
  const char* fn = strstr(raw, "static bool __attribute__((noinline)) bank_backup_v1(void) {");
  const char* end = fn ? strstr(fn, "bool pdna_bank_prepare_native(void)") : NULL;
  if (!fn || !end) return false;
  char dir[] = "/tmp/pdna-bbstage-XXXXXX";
  if (!mkdtemp(dir)) return false;
  char c_path[300], bin_path[300], out_path[300], cmd[2048];
  snprintf(c_path, sizeof c_path, "%s/h.c", dir);
  snprintf(bin_path, sizeof bin_path, "%s/h", dir);
  snprintf(out_path, sizeof out_path, "%s/out.txt", dir);
  FILE* h = fopen(c_path, "wb");
  if (!h) return false;
  put_lines(h, HARNESS_HEAD);
  bool defs = copy_line(h, raw, "#define BANK_BOXES") && copy_line(h, raw, "#define BOX_RECS") &&
              copy_line(h, raw, "#define REC_BYTES") && copy_line(h, raw, "#define BOX_BYTES") &&
              copy_line(h, raw, "#define META_MAGIC") && copy_line(h, raw, "#define META_HDR") &&
              copy_line(h, raw, "#define META_BYTES") &&
              copy_line(h, raw, "static void box_path(int box, char* out)") &&
              copy_line(h, raw, "static const char* meta_path(void)");
  put_lines(h, HARNESS_STUBS);
  fwrite(fn, 1, (size_t)(end - fn), h);                 /* the REAL function, byte for byte */
  put_lines(h, HARNESS_MAIN);
  fclose(h);
  if (!defs) return false;
  snprintf(cmd, sizeof cmd,
           "cc -std=c11 -w -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf "
           "-I tests/hostfat -I lib/fatfs -I source %s source/savefile.c source/log.c lib/fatfs/ff.c "
           "lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o %s 2>%s/cc.err && %s > %s",
           c_path, bin_path, dir, bin_path, out_path);
  if (system(cmd) != 0) { printf("  stage harness build/run failed, see %s\n", dir); return false; }
  FILE* o = fopen(out_path, "rb");
  if (!o) return false;
  char line[200]; int box, a; long v;
  while (fgets(line, sizeof line, o)) {
    int okv; unsigned long tot; unsigned mk;
    if (sscanf(line, "CLEAN ok=%d total=%lu mask=%u", &okv, &tot, &mk) == 3) { t->ok = okv; t->total = (long)tot; }
    else if (sscanf(line, "BOXLOAD box=%d at=%ld", &box, &v) == 2) { if (t->nbl < 8) t->boxload[t->nbl++] = v; }
    else if (sscanf(line, "FIRST %d %ld", &a, &v) == 2) { if (a >= 0 && a < 5) t->first[a] = v; }
    else if (sscanf(line, "MONO %d", &t->mono) == 1) { }
  }
  fclose(o);
  snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
  (void)system(cmd);
  return true;
}

static void print_stage_table(const char* tag, const StageTable* t) {
  printf("  %s: clean ok=%d total=%ld sectors; first-landing budget meta=%ld box00=%ld box03=%ld box07=%ld DONE=%ld; "
         "box_load at %ld,%ld,%ld; monotonic=%d\n", tag, t->ok, t->total, t->first[0], t->first[1], t->first[2],
         t->first[3], t->first[4], t->nbl > 0 ? t->boxload[0] : -1, t->nbl > 1 ? t->boxload[1] : -1,
         t->nbl > 2 ? t->boxload[2] : -1, t->mono);
}

/* The pinned table, measured on the real function (meta copy = 9 sectors after the 1-sector mkdir; every box
 * copy = 11 sectors; DONE marker = 5; total 48 for three boxes). Even steps: no non-monotonic accounting.
 * Re-pinned at the P470 notice/tool merge: ff.c's EOC-first FAT flush (B464, p8-ff f2d3fd0e) adds 2 sector writes
 * per box file growth (was 9 per box, total 42, first {9,18,27,36,41}, box_load {10,19,28} on the old ff.c).
 * Re-pinned at B233 (p470-cardfix): every sf_write_verified now also promotes its .wip to .tmp (one more directory-sector
 * write per save: meta 10, every box copy 12, DONE marker 6; total 53, first {10,22,34,46,52}, box_load {11,23,35}). */
#define PIN_TOTAL   53
#define PIN_FIRST   { 10, 22, 34, 46, 52 }
#define PIN_BL      { 11, 23, 35 }

static bool stage_table_ok(const StageTable* t) {
  static const long first[5] = PIN_FIRST;
  static const long bl[3] = PIN_BL;
  int a;
  if (!t->ok || t->total != PIN_TOTAL || t->mono != 1 || t->nbl != 3) return false;
  for (a = 0; a < 5; a++) if (t->first[a] != first[a]) return false;
  for (a = 0; a < 3; a++) if (t->boxload[a] != bl[a]) return false;
  for (a = 1; a < 5; a++) if (t->first[a] <= t->first[a - 1]) return false;   /* the ORDER: meta, box00, box03, box07, DONE */
  return true;
}

static void t_bank_backup_stage_table(void) {
  const char* src = getenv("PDNA_BANK_SRC");
  StageTable t;
  if (!src || !*src) src = "source/pdna_bank.c";
  CHECK(run_stage_harness(src, &t), "stage table: the harness built from %s did not build/run", src);
  print_stage_table("stage table", &t);
  CHECK(stage_table_ok(&t),
        "stage table: bank_backup_v1's per-stage sector table moved (order, per-stage sectors, total or "
        "monotonicity) -- update the PIN_ constants only for a deliberate change to the function");
}

int main(void) {
  t_virgin_box_first_write();
  t_present_box_backs_up();
  t_backup_failure_refuses();
  t_stat_fault_refuses_unbacked_write();
  t_rename_target_counts_as_success();
  t_verdict_matches_the_card();
  t_flush_callers_check_the_return();
  t_marker_never_outlives_g_dirty();
  t_bank_backup_stage_table();
  printf("\n%s: %d failure(s)\n", fails ? "FAIL" : "OK", fails);
  return fails ? 1 : 0;
}
