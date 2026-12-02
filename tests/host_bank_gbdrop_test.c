/* Host test for source/bank_gbdrop.c (P8 4450, D4=b): the Bank copy a failed clear leaves behind after a drop into a Game
 * Boy save is queued, hidden, mirrored in /PokeDNA/bank/gbdrop.pnd and finished silently by the next box_save of that box
 * or the Bank-open sweep. The REAL bank_gbdrop.c, savefile.c, bank_layout.c over the REAL lib/fatfs on a RAM disk.
 * pdna_bank.c itself is not host-linkable (tonc); the m_* functions below are the same sequence its box_save /
 * pdna_bank_gbdrop_clear / gbdrop_sweep run, and tests/host_p8b2_sites_test.py pins that pdna_bank.c really runs it.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_bank_gbdrop_test.c source/bank_gbdrop.c source/bank_layout.c source/savefile.c source/log.c lib/fatfs/ff.c \
 *      lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hbgd_b2
 *   /tmp/hbgd_b2
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "bank_layout.h"
#include "bank_gbdrop.h"
#include "ramdisk.h"

#define DIR1 "/PokeDNA"
#define DIR2 "/PokeDNA/bank"
#define BOXP DIR2 "/box00.box"
#define PND  DIR2 "/gbdrop.pnd"
#define BOXB 2400u

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static FATFS s_fs;
static BYTE s_work[FF_MAX_SS * 2];

/* ---- the RAM side of pdna_bank.c ---- */
static uint8_t g_buf[BOXB];
static int g_loaded = -1, g_dirty = 0;
static BgdQueue g_q;
enum { DONE = 0, PENDING = 1, PANEL = 2 };

static void mon(uint8_t* rec, int tag) { memset(rec, 0, 80); for (int i = 0; i < 8; i++) rec[i] = (uint8_t)(tag * 16 + i + 1); rec[20] = (uint8_t)tag; }
static void fresh_card(void) {
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 0 };
  f_mount(0, "", 0); rd_init(8192);
  CHECK(f_mkfs("", &opt, s_work, sizeof s_work) == FR_OK, "mkfs");
  CHECK(f_mount(&s_fs, "", 1) == FR_OK, "mount");
  f_mkdir(DIR1); f_mkdir(DIR2);
}
static void reboot(void) {            /* power back on: RAM gone, the card kept what it landed */
  rd_cut_sectors = -1; rd_cut_fired = 0; rd_protect = 0; rd_fail_at = -1; rd_lie_writes = 0; rd_lie_after = -1;
  f_mount(0, "", 0); f_mount(&s_fs, "", 1);
  memset(&g_q, 0, sizeof g_q); memset(g_buf, 0, sizeof g_buf); g_loaded = -1; g_dirty = 0;
}
static void put_box(const uint8_t* b) { CHECK(sf_write_verified(BOXP, b, BOXB) == SF_OK, "seed box"); }
static int  box_load(int box) { uint32_t sz = 0; memset(g_buf, 0, sizeof g_buf); BmlBoxSrc s = bml_box_read(BOXP, g_buf, BOXB, &sz); g_loaded = box; g_dirty = 0; return s == BML_BOX_PRIMARY || s == BML_BOX_TMP || s == BML_BOX_BAK; }
static void card_box(uint8_t* out) { uint32_t sz = 0; memset(out, 0xEE, BOXB); (void)bml_box_read(BOXP, out, BOXB, &sz); }
static int  file_present(const char* p) { FILINFO fi; return f_stat(p, &fi) == FR_OK; }

/* pdna_bank.c box_save_ex(quiet) + gbdel_box_saved. B473: a quiet save logs TMP_AND_OLD / UNKNOWN; every other rename outcome
 * (and every non-quiet save) runs box_save_rename_triage, which shows a panel (counted in g_panels). */
static int g_heal_after_save = 0;
static int g_panels = 0, g_quiet_logs = 0, g_last_w = -1;
static int m_box_save_ex(int quiet) {
  if (g_q.n && bgd_reclear(&g_q, g_loaded, g_buf) > 0) g_dirty = 1;
  SfWhere w = (SfWhere)-1;
  int ok = sf_save_rolling_ok(BOXP, g_buf, BOXB, &w);
  g_last_w = (int)w;
  if (w != (SfWhere)-1) {
    if (quiet && !ok && (w == SF_WHERE_TMP_AND_OLD || w == SF_WHERE_UNKNOWN)) g_quiet_logs++;
    else g_panels++;
  }
  g_dirty = !ok;
  if (ok && g_q.n && bgd_drop_box(&g_q, g_loaded)) (void)bgd_persist(&g_q, PND);
  return ok;
}
static int m_box_save(void) { return m_box_save_ex(0); }
/* pdna_bank_gbdrop_clear (clear_slots_ex(..., quiet=true) + queue) */
static int m_gbdrop_clear(int box, int slot, const uint8_t* rec80) {
  if (g_loaded != box && !box_load(box)) goto pending;
  if (memcmp(g_buf + slot * 80, rec80, 8) != 0) return DONE;              /* NOMATCH */
  memset(g_buf + slot * 80, 0, 80); g_dirty = 1;
  if (m_box_save_ex(1)) return DONE;
  if (g_heal_after_save) { rd_lie_writes = 0; rd_lie_after = -1; }     /* the card answers again for the queue file */
pending:
  if (!bgd_add(&g_q, box, slot, rec80)) return PANEL;
  if (bgd_persist(&g_q, PND)) return PENDING;
  if (g_q.flags & BGD_F_PANELED) return PENDING;
  g_q.flags |= BGD_F_PANELED;
  return PANEL;
}
/* gbdrop_sweep (the Bank open) */
static void m_sweep(void) {
  if (g_q.flags & BGD_F_BUSY) return;
  g_q.flags |= BGD_F_BUSY;
  if (!(g_q.flags & BGD_F_LOADED)) { g_q.flags |= BGD_F_LOADED; (void)bgd_load(&g_q, PND); }
  unsigned seen = 0;
  for (int k = 0; k < BGD_MAX && !g_dirty; k++) {
    int i = 0;
    while (i < g_q.n && ((seen >> g_q.e[i].box) & 1u)) i++;
    if (i >= g_q.n) break;
    int box = g_q.e[i].box; seen |= 1u << box;
    if (g_loaded != box) (void)box_load(box);
    if (bgd_reclear(&g_q, box, g_buf) == 0) { (void)bgd_drop_box(&g_q, box); (void)bgd_persist(&g_q, PND); continue; }
    g_dirty = 1; (void)m_box_save_ex(1);
  }
  g_q.flags &= (uint8_t)~BGD_F_BUSY;
}

static uint8_t X[80], Y[80], Z[80], seed[BOXB], got[BOXB];
static void seed_card(void) {
  memset(seed, 0, sizeof seed); mon(X, 1); mon(Y, 2); mon(Z, 3);
  memcpy(seed + 3 * 80, X, 80); memcpy(seed + 5 * 80, Y, 80);
  put_box(seed);
}

static void t_codec(void) {
  BgdQueue q; memset(&q, 0, sizeof q); uint8_t f[BGD_FILE_MAX], id[8] = {1,2,3,4,5,6,7,8};
  CHECK(sizeof(BgdQueue) == 84, "queue is 84 B");
  for (int i = 0; i < BGD_MAX; i++) CHECK(bgd_add(&q, i, i, id), "add %d", i);
  CHECK(!bgd_add(&q, 9, 9, id), "a 9th entry is refused (queue full)");
  CHECK(bgd_add(&q, 3, 3, id) && q.n == BGD_MAX, "the same slot replaces, not appends");
  CHECK(!bgd_add(&q, 16, 0, id) && !bgd_add(&q, 0, 30, id), "out-of-range refused");
  uint32_t len = bgd_encode(&q, f);
  BgdQueue r; memset(&r, 0, sizeof r);
  CHECK(bgd_decode(&r, f, len) == BGD_MAX && r.n == BGD_MAX && bgd_pending(&r, 7, 7), "round trip");
  f[10] ^= 1; memset(&r, 0, sizeof r);
  CHECK(bgd_decode(&r, f, len) == 0 && r.n == 0, "a flipped byte reads as empty (crc)");
  f[10] ^= 1;
  CHECK(bgd_decode(&r, f, len - 1) == 0, "a truncated file reads as empty");
  f[0] = 'X';
  CHECK(bgd_decode(&r, f, len) == 0, "wrong magic reads as empty");
}

/* RED 1: the clear is refused/cut; the slot is hidden and the file holds it; an unrelated edit + box_save of the SAME
 * box finishes it, keeps the edit, and removes the entry and the file. Swept over every cut point. */
static void t_cut_then_good_save(void) {
  int pend = 0, done = 0;
  for (long k = 0; k < 80; k++) {
    fresh_card(); seed_card(); reboot(); box_load(0);
    rd_cut_sectors = k;
    int r = m_gbdrop_clear(0, 3, X);
    if (r == DONE) { done++; reboot(); card_box(got); CHECK(got[3 * 80] == 0 && memcmp(got + 5 * 80, Y, 80) == 0, "k=%ld: done but wrong box", k); continue; }
    pend++;
    CHECK(bgd_pending(&g_q, 0, 3), "k=%ld: slot not hidden after a failed clear", k);
    CHECK(r == PENDING || r == PANEL, "k=%ld: result %d", k, r);
    /* the card comes back; the user makes an unrelated edit in the still-dirty box and the next save goes through */
    rd_cut_sectors = -1; rd_cut_fired = 0; rd_protect = 0;
    f_mount(0, "", 0); f_mount(&s_fs, "", 1);
    mon(Z, 3); memcpy(g_buf + 9 * 80, Z, 80); g_dirty = 1;       /* the earlier edit */
    CHECK(m_box_save(), "k=%ld: the good save failed", k);
    card_box(got);
    CHECK(memcmp(got + 3 * 80, "\0\0\0\0\0\0\0\0", 8) == 0, "k=%ld: slot 3 not empty", k);
    CHECK(memcmp(got + 5 * 80, Y, 80) == 0, "k=%ld: bystander Y lost", k);
    CHECK(memcmp(got + 9 * 80, Z, 80) == 0, "k=%ld: the earlier edit was lost", k);
    CHECK(g_q.n == 0 && !file_present(PND), "k=%ld: entry/file still there (n=%d)", k, g_q.n);
  }
  CHECK(pend > 5 && done > 0, "the sweep never produced both outcomes (pend %d done %d)", pend, done);
}

/* RED 2: power-off variant: one refused write, then reboot and open the Bank; the sweep deletes the slot. Only a PENDING
 * result (the file is on the card). */
static void t_power_off_sweep(void) {
  int pend = 0;
  for (long k = 0; k < 80; k++) {
    fresh_card(); seed_card(); reboot(); box_load(0);
    rd_fail_at = k;                                              /* one refused write (a transient card error), then healthy */
    int r = m_gbdrop_clear(0, 3, X);
    reboot();
    if (r == DONE) continue;
    if (r == PANEL) continue;                                    /* the card refused the file too: the DUP panel owns it */
    pend++;
    CHECK(file_present(PND), "k=%ld: PENDING but no gbdrop.pnd on the card", k);
    m_sweep();
    card_box(got);
    CHECK(memcmp(got + 3 * 80, "\0\0\0\0\0\0\0\0", 8) == 0, "k=%ld: sweep left the Bank copy", k);
    CHECK(memcmp(got + 5 * 80, Y, 80) == 0, "k=%ld: sweep hurt a bystander", k);
    CHECK(g_q.n == 0 && !file_present(PND) && !g_dirty, "k=%ld: sweep left the entry/file", k);
  }
  CHECK(pend > 3, "no PENDING case reached the power-off check (%d)", pend);
}

/* B473: a clear whose save hits a rename refusal with the old file intact (TMP_AND_OLD) is queued SILENTLY: PENDING, no panel;
 * the next healthy save finishes it and leaves exactly one copy (the Bank slot empty). The same cut under a NON-quiet save is
 * the control: it does show the panel, so the quiet path is what keeps it silent. */
static void t_quiet_rename_refusal(void) {
  int quiet_cases = 0, control_panels = 0;
  for (long k = 0; k < 80; k++) {
    fresh_card(); seed_card(); reboot(); box_load(0);
    g_panels = g_quiet_logs = 0; g_last_w = -1;
    rd_lie_after = k; g_heal_after_save = 1;     /* the rename after a passing read-back is swallowed: TMP_AND_OLD */
    int r = m_gbdrop_clear(0, 3, X);
    g_heal_after_save = 0;
    if (r == DONE || g_last_w != (int)SF_WHERE_TMP_AND_OLD) continue;
    quiet_cases++;
    CHECK(r == PENDING, "k=%ld: TMP_AND_OLD refusal must queue (PENDING), got %d", k, r);
    CHECK(g_panels == 0 && g_quiet_logs == 1, "k=%ld: the quiet clear recorded %d panel(s), %d log(s)", k, g_panels, g_quiet_logs);
    CHECK(bgd_pending(&g_q, 0, 3), "k=%ld: slot not hidden", k);
    rd_lie_writes = 0; rd_lie_after = -1;
    f_mount(0, "", 0); f_mount(&s_fs, "", 1);
    CHECK(m_box_save(), "k=%ld: the next healthy save failed", k);
    card_box(got);
    CHECK(memcmp(got + 3 * 80, "\0\0\0\0\0\0\0\0", 8) == 0 && memcmp(got + 5 * 80, Y, 80) == 0 && g_q.n == 0,
          "k=%ld: not exactly one copy after the healthy save (slot 3 must be empty, Y kept)", k);
    /* control: the same cut through a non-quiet save */
    fresh_card(); seed_card(); reboot(); box_load(0);
    memset(g_buf + 3 * 80, 0, 80); g_dirty = 1; g_panels = 0; rd_lie_after = k;
    (void)m_box_save_ex(0);
    if (g_last_w == (int)SF_WHERE_TMP_AND_OLD && g_panels == 1) control_panels++;
    rd_lie_writes = 0; rd_lie_after = -1;
  }
  CHECK(quiet_cases > 0, "no cut point produced a TMP_AND_OLD refusal");
  CHECK(control_panels == quiet_cases, "control: non-quiet save showed the panel in %d of %d cases", control_panels, quiet_cases);
  printf("  quiet TMP_AND_OLD cases: %d (control panels %d)\n", quiet_cases, control_panels);
}

/* A different mon now in the slot: kept, the entry dropped, nothing rewritten. */
static void t_bystander(void) {
  fresh_card(); seed_card(); reboot(); mon(Z, 3);
  g_q.n = 0; bgd_add(&g_q, 0, 3, X); CHECK(bgd_persist(&g_q, PND), "persist");
  memcpy(seed + 3 * 80, Z, 80); put_box(seed); reboot();
  unsigned long w0 = rd_writes;
  m_sweep();
  card_box(got);
  CHECK(memcmp(got + 3 * 80, Z, 80) == 0, "the bystander in the slot was deleted");
  CHECK(g_q.n == 0 && !file_present(PND), "the entry/file stays after a bystander");
  CHECK(rd_writes - w0 < 6, "the box was rewritten for a bystander (%lu sectors)", rd_writes - w0);
}

/* The card refuses everything: still hidden; the one DUP panel; once. */
static void t_file_refused(void) {
  fresh_card(); seed_card(); reboot(); box_load(0);
  rd_protect = 1;
  CHECK(m_gbdrop_clear(0, 3, X) == PANEL, "the first double failure must raise the panel");
  CHECK(bgd_pending(&g_q, 0, 3), "RAM still hides the slot after the panel");
  CHECK(m_gbdrop_clear(0, 5, Y) == PENDING, "the panel is shown once");
  CHECK(!file_present(PND), "no file could have been written");
  rd_protect = 0;                                                    /* the card heals: the next save finishes both */
  CHECK(m_box_save(), "heal save"); card_box(got);
  CHECK(got[3 * 80] == 0 && got[5 * 80] == 0 && g_q.n == 0, "RAM retry did not finish both");
}

/* A torn gbdrop.pnd reads as empty. */
static void t_torn_file(void) {
  fresh_card(); seed_card(); reboot();
  BgdQueue q; memset(&q, 0, sizeof q); bgd_add(&q, 0, 3, X);
  uint8_t f[BGD_FILE_MAX]; uint32_t n = bgd_encode(&q, f); f[9] ^= 0x40;
  FIL fp; UINT bw; f_open(&fp, PND, FA_WRITE | FA_CREATE_ALWAYS); f_write(&fp, f, n, &bw); f_close(&fp);
  m_sweep();
  card_box(got);
  CHECK(memcmp(got + 3 * 80, X, 80) == 0 && g_q.n == 0, "a torn file deleted something or queued an entry");
}

int main(void) {
  t_codec();
  t_cut_then_good_save();
  t_power_off_sweep();
  t_bystander();
  t_quiet_rename_refusal();
  t_file_refused();
  t_torn_file();
  printf(fails ? "host_bank_gbdrop_test: %d FAILED\n" : "host_bank_gbdrop_test: all cases pass\n", fails);
  return fails ? 1 : 0;
}
