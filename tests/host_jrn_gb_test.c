/* Host test for BACKLOG #234 slice 4: a Game Boy image on the SAME journal core (source/jrn_app.c's flat accessor, the
 * img_rec_flat recorder in source/img_stage.c, the key/step names in source/gb_jkey.c) over the real FatFs on a RAM disk.
 * What pdna_gen12.c's gb_hold_commit / gb_persist / the exit confirm do on the console is exactly
 * img_rec_flat(&R, pristine, img, 8, 4096, name) + jrnapp_flush(); this proves the recorder side on the PC:
 *
 *   Covers: key (stable/moved/Gen-1 != Gen-2/0 without image); Everdrive never opens; exact recorded runs, byte-exact
 *   undo/redo; crossed floors + power-cut offer + re-apply; resync hashes the BASELINE (GAP); cap -> ring size; a Gen-3-layout
 *   open over a GB journal is FOREIGN; Clear history (files+dir gone, reopens EMPTY, .sav untouched).
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source -I tests tests/host_jrn_gb_test.c tests/gen12_fixture.c \
 *      source/img_stage.c source/gb_jkey.c source/gb_trainer.c source/gb_fields.c source/gb_session.c source/gb_edit.c \
 *      source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/data_tables.c \
 *      source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gen3_to_gb.c \
 *      source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c \
 *      source/gen3_daycare.c source/journal.c source/journal_undo.c source/journal_fs.c source/jrn_app.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hjgb && /tmp/hjgb
 *
 * tests/host_y19_s4_sites_test.py recompiles this against mutated copies of the real sources and requires each mutant to
 * fail (G1..G7). */
#include "jrn_harness.h"
#include "gen12_fixture.h"
#include "gb_jkey.h"
#include "gb_session.h"
#include "gb_fields.h"
#include "gb_trainer.h"
#include "img_stage.h"
#include "jrn_app.h"

/* jrn_app.c is compiled in (its log/rumble deps stubbed). */
void log_line(const char* fmt, ...) { (void)fmt; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}

#define GB_LEN 0x8000u
static uint8_t img[GB_LEN + GBF_RTC_TAIL_64], orig[GB_LEN + GBF_RTC_TAIL_64], base[GB_LEN + GBF_RTC_TAIL_64];
static uint32_t imglen;
static uint8_t scratch[GBS_SCRATCH_BYTES];
static GbSession S;
static ImgRec R;
static ImgFlags F;

static int build(GbfGame g) {
  memset(img, 0, sizeof img);
  imglen = gbf_build(g, img, 0);
  if (!imglen) return 0;
  memcpy(orig, img, sizeof img); memcpy(base, img, sizeof img);
  return gbs_open(&S, img, imglen, scratch, sizeof scratch) == GBS_OK;
}

/* A fresh card + a GB image + an opened, prepared journal + the recorder (what gb_journal_session_open does). */
static int world(GbfGame g, uint8_t cap) {
  if (!build(g)) return 0;
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  if (jrnapp_open_gb(&R, img, gb_journal_key(&S), cap, true, "/PokeDNA/t.gb") != JA_OK) return 0;
  return jrnapp_prepare_key(&R, gb_journal_key(&S)) == JRN_OK;
}

/* The same commit the app would hold: change `n` bytes at `off`, record img vs the baseline, re-baseline. */
static void edit(uint32_t off, uint32_t n, uint8_t x, const char* name, int crossed) {
  uint32_t i;
  for (i = 0; i < n; i++) img[off + i] = (uint8_t)(img[off + i] ^ x ^ (uint8_t)i);
  if (crossed) img_rec_cross(&R);
  (void)img_rec_flat(&R, base, img, 8, 4096, name);
  memcpy(base, img, sizeof base);
}

/* B486: the directory key of a GB journal is (gb_journal_key, save PATH); the tests save as "/PokeDNA/t.gb" unless they say otherwise. */
#define TP "/PokeDNA/t.gb"
static uint64_t pk_of(const char* path) { return jrn_key_path(gb_journal_key(&S), path); }
static void own_build(const char* path, uint8_t out[36]) {   /* test-side copy of ja_own_build's format: "PDOW", FNV-1a 32 of the folded path, 24-char base, CRC32 */
  uint32_t h = 2166136261u, c, i;
  const char* base = strrchr(path, '/');
  memset(out, 0, 36);
  memcpy(out, "PDOW", 4);
  for (i = 0; path[i] && i < 255u; i++) { uint8_t ch = (uint8_t)path[i]; if (ch >= 'A' && ch <= 'Z') ch = (uint8_t)(ch + 32); h = (h ^ ch) * 16777619u; }
  out[4] = (uint8_t)h; out[5] = (uint8_t)(h >> 8); out[6] = (uint8_t)(h >> 16); out[7] = (uint8_t)(h >> 24);
  base = base ? base + 1 : path;
  for (i = 0; i < 24u && base[i]; i++) out[8 + i] = (uint8_t)base[i];
  c = jrn_crc32_update(0, out, 32);
  out[32] = (uint8_t)c; out[33] = (uint8_t)(c >> 8); out[34] = (uint8_t)(c >> 16); out[35] = (uint8_t)(c >> 24);
}
static int own_plant(uint64_t key, const char* path) {       /* plant <root>/r/<hex key>.pdo naming `path` */
  uint8_t b[36]; char p[96], hex[17]; FIL f; UINT bw = 0;
  own_build(path, b); jrn_key_hex(key, hex);
  snprintf(p, sizeof p, ROOT "/r/%s.pdo", hex);
  (void)f_mkdir(ROOT "/r");
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (f_write(&f, b, 36, &bw) != FR_OK || bw != 36) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}

static int count_slot_files(void) {
  char hex[17], p[96];
  DIR d; FILINFO fi; int n = 0;
  jrn_key_hex(pk_of(TP), hex);
  snprintf(p, sizeof p, ROOT "/%s", hex);
  if (f_opendir(&d, p) != FR_OK) return -1;
  while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) { size_t l = strlen(fi.fname); if (l > 4 && strcmp(fi.fname + l - 4, ".pdj") == 0) n++; }   /* 4250: owner.pdo is not a slot */
  f_closedir(&d);
  return n;
}

static void t_key(void) {
  uint64_t k1, k2;
  uint32_t noff, ioff;
  CHECK(build(GBF_RBY), "Gen-1 fixture");
  k1 = gb_journal_key(&S);
  CHECK(k1 != 0, "a resident Gen-1 session has a key");
  img[0x1000] ^= 0x5A;                                                     /* a mon-area byte is not the identity */
  CHECK(gb_journal_key(&S) == k1, "G1 the key is stable across an edit that is not the identity");
  noff = gbf_off(gbt_game(&S), GBF_PLAYER_NAME); ioff = gbf_off(gbt_game(&S), GBF_TRAINER_ID);
  img[noff] ^= 0x01; k2 = gb_journal_key(&S);
  CHECK(k2 != k1, "G1 a trainer NAME edit moves the key");
  img[noff] ^= 0x01;
  img[ioff + 1] ^= 0x01; k2 = gb_journal_key(&S);
  CHECK(k2 != k1, "G1 a trainer ID edit moves the key");
  img[ioff + 1] ^= 0x01;
  CHECK(gb_journal_key(&S) == k1, "G1 the key comes back with the identity");
  { GbSession st2 = S; st2.img = 0; CHECK(gb_journal_key(&st2) == 0, "a streamed session (no resident image) has no key"); }
  CHECK(gb_journal_key(0) == 0, "NULL session");
  CHECK(build(GBF_GS), "Gen-2 fixture");
  k2 = gb_journal_key(&S);
  CHECK(k2 != 0 && k2 != k1, "G2 a Gen-2 save of the same trainer name + ID never shares a Gen-1 journal");
  CHECK(strcmp(gb_step_name("move"), "Box move") == 0 && strcmp(gb_step_name("nonsense"), "Edit") == 0 &&
        strcmp(gb_step_name(0), "Edit") == 0, "step names map, unknown = Edit");
  /* P472 L1 (AU1-24): display names follow Gen 3's step names (pdna_main.c "Edit mon", pdna_map.c "Map flags"); the keys are unchanged. */
  CHECK(strcmp(gb_step_name("edit"), "Edit mon") == 0 && strcmp(gb_step_name("view"), "Edit mon") == 0, "AU1-24 edit/view -> Edit mon");
  CHECK(strcmp(gb_step_name("map flags"), "Map flags") == 0, "AU1-24 map flags -> Map flags");
  /* #310: GB crossings read "Transfer up/down"; the plain Gen-3 Bank->GB drop records under "bank-down". */
  CHECK(strcmp(gb_step_name("xferup"), "Transfer up") == 0, "#310 xferup -> Transfer up");
  CHECK(strcmp(gb_step_name("xferdown"), "Transfer down") == 0, "#310 xferdown -> Transfer down");
  CHECK(strcmp(gb_step_name("bank-down"), "Transfer down") == 0, "#310 bank-down -> Transfer down");
  {
    /* text pin (cwd = repo root): the sidecar paste core, the plain Gen-3 DOWN drop's one card write, tags "bank-down" */
    static char src[1 << 20];
    size_t n = 0;
    FILE* sf = fopen("source/pdna_gen12.c", "rb");
    if (sf) { n = fread(src, 1, sizeof src - 1, sf); fclose(sf); }
    src[n] = 0;
    {
      const char* def = strstr(src, "gb_paste_write(const GbEditMon* mon");
      const char* call = def ? strstr(def, "gb_persist_ex(\"") : 0;
      CHECK(n > 0 && def && call, "#310 pin: source/pdna_gen12.c readable, paste core + its gb_persist found");
      CHECK(call && strncmp(call, "gb_persist_ex(\"bank-down\"", 25) == 0,
            "#310 pin: the g3 DOWN paste core persists under \"bank-down\" (Transfer down), not \"paste\"");
    }
  }
}

static void t_everdrive_never_opens(void) {
  FILINFO fi;
  CHECK(build(GBF_RBY), "fixture");
  card_fresh(FM_FAT);
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, false, "/PokeDNA/t.gb") == JA_OFF, "G3 write_ok false: the GB journal never opens");
  CHECK(jrnapp_state(&R) == JA_OFF, "state OFF (never says recorded)");
  CHECK(f_stat(ROOT, &fi) != FR_OK, "and it created no journal directory");
  CHECK(jrnapp_prepare_key(&R, 1) == 0, "prepare on a closed journal does nothing");
}

static void t_hold_record_undo_redo(void) {
  JrnRec rec;
  char nm[25];
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);                                    /* region 0 */
  edit(0x2100 + 7, 10, 0xA5, "Box move", 0);                               /* region 2 */
  CHECK(jrnapp_state(&R) == JA_OK && R.lost == 0, "recording is honest: state %d lost %u", jrnapp_state(&R), (unsigned)R.lost);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  CHECK(jrnapp_tip() == 2, "two steps, tip %u", (unsigned)jrnapp_tip());
  CHECK(memcmp(img, orig, GB_LEN) != 0, "the image carries the edits");
  {
    Jrn* dummy = 0; (void)dummy;
  }
  CHECK(jrnapp_step(-1, nm) == JRN_OK && strcmp(nm, "Box move") == 0, "undo #1 names the step, got '%s'", nm);
  CHECK(jrnapp_step(-1, nm) == JRN_OK, "undo #2");
  CHECK(memcmp(img, orig, GB_LEN) == 0, "G4 undo restores the GB image byte for byte (no checksum fixup needed)");
  CHECK(jrnapp_step(-1, nm) != JRN_OK, "nothing further to undo");
  CHECK(jrnapp_step(1, nm) == JRN_OK && jrnapp_step(1, nm) == JRN_OK, "redo x2");
  memcpy(base, img, sizeof base);
  CHECK(memcmp(img, orig, GB_LEN) != 0, "redo brings the edits back");
  CHECK(jrnapp_flush() == JRN_OK, "flush the cursor markers");
  (void)rec;
}

static void t_offer_after_power_cut(void) {
  uint32_t av = 99, total;
  char stop[25];
  static uint8_t edited[GB_LEN + GBF_RTC_TAIL_64];
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  edit(0x0900, 6, 0x11, "Bag", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush (the exit's rest point)");
  memcpy(edited, img, sizeof edited);
  memcpy(img, orig, sizeof img);                                           /* the power cut: the card kept the ORIGINAL image */
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, true, "/PokeDNA/t.gb") == JA_OK, "reopen on the original image");
  total = jrnapp_offer(&av, stop);
  CHECK(total == 2 && av == 2, "G5 both steps are offered: total %u avail %u", (unsigned)total, (unsigned)av);
  CHECK(jrnapp_reapply() == 2, "re-apply applies both");
  CHECK(memcmp(img, edited, GB_LEN) == 0, "G5 the re-applied image is the edited one, byte for byte");
  /* and a crossed step floors the offer */
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  edit(0x0900, 6, 0x11, "Transfer up", 1);                                 /* crossed */
  edit(0x1100, 6, 0x22, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  memcpy(img, orig, sizeof img);
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, true, "/PokeDNA/t.gb") == JA_OK, "reopen");
  total = jrnapp_offer(&av, stop);
  CHECK(total == 3 && av == 1 && stop[0] != 0, "G5 the crossed step floors the offer: total %u avail %u stop '%s'",
        (unsigned)total, (unsigned)av, stop);
}

/* 4250 (D1) + B486, the GB twin: a copy of a save (same identity key, other path) has its OWN history (separate ring + owner record);
 * the OLD shared ring (legacy, path NULL) goes to its owner alone. */
static void t_owner_copy_not_offered(void) {
  uint32_t av = 99, total;
  char stop[25], hex[17], op[96];
  uint64_t idk;
  FILINFO fi;
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  edit(0x0900, 6, 0x11, "Bag", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  jrn_key_hex(pk_of(TP), hex);
  snprintf(op, sizeof op, ROOT "/r/%s.pdo", hex);
  CHECK(f_stat(op, &fi) == FR_OK && fi.fsize == 36, "the owner record (36 B) landed");
  memcpy(img, orig, sizeof img);
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, true, "/PokeDNA/t-copy.gb") == JA_OK, "open the COPY");
  total = jrnapp_offer(&av, stop);
  CHECK(total == 0 && av == 0, "B486: a copy has its own (empty) history, never the original's edits (total %u)", (unsigned)total);
  CHECK(jrnapp_cutoff() == 0 && !jrnapp_owner_other(0), "no cut-off, and the copy is not told it is somebody else's");
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, true, TP) == JA_OK, "open the original");
  total = jrnapp_offer(&av, stop);
  CHECK(total == 2 && av == 2, "the original is offered both steps: total %u avail %u", (unsigned)total, (unsigned)av);
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, false, TP) == JA_OFF, "Everdrive: never opens");
  CHECK(f_stat(op, &fi) == FR_OK && fi.fsize == 36, "and the existing record is untouched");
  /* F5: the same base name in ANOTHER folder is another file (the hash covers the whole path): its own empty history */
  memcpy(img, orig, sizeof img);
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, true, "/PokeDNA/a/t.gb") == JA_OK, "same-name: open /PokeDNA/a/t.gb");
  total = jrnapp_offer(&av, stop);
  CHECK(total == 0 && av == 0 && !jrnapp_owner_other(0), "F5: /a/t.gb has its own empty history, not /t.gb's edits (total %u)", (unsigned)total);
  /* the OLD shared ring (legacy, path NULL) with owner t.gb: the owner adopts it, the copy never does */
  CHECK(build(GBF_RBY), "legacy: image"); card_fresh(FM_FAT); rd_fattime_hook = jrn_fattime_filter; imgf_clear(&F);
  idk = gb_journal_key(&S);
  CHECK(jrnapp_open_gb(&R, img, idk, 0, true, 0) == JA_OK && jrnapp_prepare_key(&R, idk) == JRN_OK, "legacy: the old layout's journal (path NULL)");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  edit(0x0900, 6, 0x11, "Bag", 0);
  CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 2 && own_plant(idk, TP), "legacy: two steps, owner record names t.gb");
  jrnapp_close(&R);
  memcpy(img, orig, sizeof img);
  CHECK(jrnapp_open_gb(&R, img, idk, 0, true, "/PokeDNA/t-copy.gb") == JA_OK, "legacy: open the COPY");
  total = jrnapp_offer(&av, stop);
  CHECK(total == 0 && av == 0 && !jrnapp_owner_other(0), "4250 (kept): the copy is NOT offered the old shared ring's edits (total %u)", (unsigned)total);
  CHECK(jrnapp_open_gb(&R, img, idk, 0, true, TP) == JA_OK, "legacy: open the owner");
  total = jrnapp_offer(&av, stop);
  CHECK(total == 2 && av == 2, "legacy: the owner adopts the old ring and is offered both steps (total %u)", (unsigned)total);
}

static void t_resync_hashes_the_baseline(void) {
  Jrn* none = 0; (void)none;
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  img[0x0500] ^= 0x33; base[0x0500] ^= 0x33;                               /* a write OUTSIDE the recorder (both copies move) */
  edit(0x0900, 6, 0x11, "Bag", 0);
  CHECK(R.lost >= 1 && R.state == IREC_GAP, "G6 the divergence is counted honestly: lost %u state %d", (unsigned)R.lost, R.state);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  {
    JaHist rows[4]; int more = 0, fl = 0, n;
    n = jrnapp_history(rows, 4, &more, &fl);
    CHECK(n == 2 && rows[0].crossed == 1, "G6 the resynced step is a FLOOR (crossed): rows %d crossed %d", n, n ? rows[0].crossed : -1);
  }
}

static void t_cap_and_foreign_layout(void) {
  Jrn j3;
  JrnCfg c;
  JrnImage im;
  CHECK(world(GBF_RBY, 4), "world at cap 4");
  CHECK(count_slot_files() == 5, "G7 a cap of 4 makes a ring of 5 slot files, got %d", count_slot_files());
  memset(&c, 0, sizeof c);
  c.fs = &jrn_fatfs; c.root = ROOT; c.key = pk_of(TP); c.nreg = NREG; c.reg_size = RSZ;   /* the GEN-3 layout over a GB journal */
  im.ctx = 0; im.get = img_get; im.set = img_set;
  CHECK(jrn_open(&j3, &c, &im) == JRN_E_VERSION, "a Gen-3-layout open of a GB journal is FOREIGN (layout recorded in the header)");
}

static void t_clear_history(void) {
  uint32_t av = 99;
  char stop[25];
  FILINFO fi;
  char hex[17], p[96];
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  CHECK(count_slot_files() == 17, "a default ring is 17 slot files, got %d", count_slot_files());
  CHECK(jrnapp_clear(&R, 4) >= 17, "G8 Clear history removes the slot files");
  jrn_key_hex(pk_of(TP), hex);
  snprintf(p, sizeof p, ROOT "/%s", hex);
  CHECK(f_stat(p, &fi) != FR_OK, "G8 the key directory is gone");
  CHECK(jrnapp_state(&R) == JA_OK && jrnapp_tip() == 0 && jrnapp_cursor() == 0, "G8 reopened EMPTY and still recording");
  CHECK(jrnapp_offer(&av, stop) == 0, "no offer from an empty history");
  CHECK(jrnapp_prepare_key(&R, gb_journal_key(&S)) == JRN_OK, "the new ring is made");
  CHECK(count_slot_files() == 5, "G8 the new ring honours the NEW cap (4 -> 5 slot files), got %d", count_slot_files());
  edit(0x0900, 6, 0x11, "Bag", 0);
  CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 1, "a fresh history records from the image as it is now");
  CHECK(sav_intact(), "the .sav was never touched");
  {
    ImgRec dead; memset(&dead, 0, sizeof dead);
    CHECK(jrnapp_clear(&dead, 0) == JRN_E_ARG, "clearing a journal that is not open is refused");
  }
}

/* D5 (#234 s4 review): a card error part-way through Clear history may have deleted SOME slot files. The journal must then
 * read ERROR and record nothing (never a half ring misread as a history); a clean clear keeps recording. Sweeps the failing
 * write across the whole delete + reopen. At least one K must hit the delete itself (n < 0), or the sweep proves nothing. */
static void t_clear_card_error(void) {
  long K;
  int hit_delete = 0, bad = 0;
  for (K = 0; K <= 60; K++) {
    int n, st;
    if (!world(GBF_RBY, 0)) { CHECK(0, "world K=%ld", K); return; }
    edit(0x0100, 4, 0x5A, "Box move", 0);
    (void)jrnapp_flush();
    rd_fail_at = K;
    n = jrnapp_clear(&R, 0);
    rd_fail_at = -1;
    st = jrnapp_state(&R);
    if (n < 0) { hit_delete++; if (st != JA_ERROR) bad++; }
    else if (st != JA_OK) bad++;
  }
  CHECK(hit_delete > 0, "D5 the sweep reached a failed delete (%d hits)", hit_delete);
  CHECK(bad == 0, "D5 a failed Clear history leaves the journal ERROR (off), never a half ring; %d bad", bad);
}

/* D8 (#234 s4 review): the B-at-exit discard. The card image (saved after step 1) is put back in the buffer, the thrown-away
 * step 2 stays in the history MARKED, and the journal must RE-ANCHOR on the restored image: a new edit after it undoes
 * byte-exactly to the restored image, never to a state the buffer does not hold. */
static void t_discard_reanchor(void) {
  static uint8_t saved[sizeof img];
  char nm[25];
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush 1");
  jrnapp_mark_saved();
  memcpy(saved, img, sizeof img);                                          /* what the card holds */
  edit(0x2100 + 7, 10, 0xA5, "Box move", 0);                               /* the edit the user throws away */
  CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 2, "two steps recorded, tip %u", (unsigned)jrnapp_tip());
  memcpy(img, saved, sizeof img); memcpy(base, saved, sizeof base);        /* B at the exit confirm: the card image is back */
  jrnapp_after_discard(&R);
  CHECK(jrnapp_state(&R) == JA_OK, "D8 still recording after the discard, state %d", jrnapp_state(&R));
  CHECK(jrnapp_cursor() == jrnapp_tip(), "D8 the cursor sits on the tip after the re-anchor (cursor %u tip %u)", (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
  edit(0x0900, 6, 0x11, "Bag", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush after the discard");
  CHECK(jrnapp_step(-1, nm) == JRN_OK, "undo the new edit");
  CHECK(memcmp(img, saved, GB_LEN) == 0, "D8 undo lands on the restored card image byte-exactly (the journal re-anchored)");
}

/* #308: the GB journal key stopped at the first 0xFF ('9' in the GB charset). Fix = escape in gb_jkey.c (names WITH a 0xFF only;
 * every other name keeps its key) + jrnapp_open_gb_compat continuing an OLD-keyed journal through a redirect (jrn_app.c). */
static void set_name(const uint8_t* nm, unsigned n) {
  uint32_t noff = gbf_off(gbt_game(&S), GBF_PLAYER_NAME);
  memcpy(img + noff, nm, n);
  img[noff + n] = 0x50;
  memcpy(orig, img, sizeof orig); memcpy(base, img, sizeof base);
}
static uint64_t newk, legk;
static void keys_now(void) { newk = gb_journal_key(&S); legk = gb_journal_key_legacy(&S); }

static void t_key_entropy(void) {
  static const uint8_t n1[] = { 0x80, 0xFF, 0x81 }, n2[] = { 0x80, 0xFF, 0x82 }, plain[] = { 0x80, 0x81 }, fe[] = { 0x80, 0xFE },
                       ff[] = { 0x80, 0xFF }, fe01[] = { 0x80, 0xFE, 0x01 };
  uint64_t a_new, a_leg, b_new, b_leg;
  CHECK(build(GBF_RBY), "fixture");
  set_name(n1, 3); keys_now(); a_new = newk; a_leg = legk;
  set_name(n2, 3); keys_now(); b_new = newk; b_leg = legk;
  CHECK(a_leg == b_leg, "#308 (documents the bug) the LEGACY key of two names that differ only after a '9' is the same");
  CHECK(a_new != b_new && a_new != 0 && b_new != 0, "#308 (a) the NEW keys of those two names are DISTINCT");
  set_name(plain, 2); keys_now();
  CHECK(newk == legk, "#308 a name without a 0xFF byte keeps its key EXACTLY (nothing existing moves)");
  set_name(fe, 2); keys_now();
  CHECK(newk == legk, "#308 a name with a 0xFE (the escape byte) but no 0xFF keeps its key too");
  set_name(ff, 2); keys_now(); a_new = newk;
  set_name(fe01, 3); keys_now(); b_new = newk;
  CHECK(a_new != b_new, "#308 the escape is injective: '9' alone vs the literal bytes of its escape never share a key");
  { static const uint8_t fe01ff[] = { 0x80, 0xFE, 0x01, 0xFF }, ffff[] = { 0x80, 0xFF, 0xFF };   /* both carry a '9': only the 0xFE escape keeps them apart */
    set_name(fe01ff, 4); keys_now(); a_new = newk;
    set_name(ffff, 3); keys_now(); b_new = newk;
    CHECK(a_new != b_new, "#308 the 0xFE escape is load-bearing: FE 01 '9' vs '9' '9' never share a key"); }
  { GbSession st2 = S; st2.img = 0; CHECK(gb_journal_key_legacy(&st2) == 0 && gb_journal_key_legacy(0) == 0, "no image / NULL: no legacy key either"); }
}

static int world9(const uint8_t* nm, unsigned n, uint64_t* legacy_out, uint64_t* new_out) {
  if (!build(GBF_RBY)) return 0;
  set_name(nm, n);
  keys_now();
  *legacy_out = legk; *new_out = newk;
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  return 1;
}

static void t_old_key_compat(void) {
  static const uint8_t n1[] = { 0x80, 0xFF, 0x81 }, n2[] = { 0x80, 0xFF, 0x82 };
  static uint8_t edited[sizeof img];
  uint64_t leg, nw, leg2, nw2, out = 0;
  char nm[25];
  CHECK(world9(n1, 3, &leg, &nw), "world (a name with a '9')");
  CHECK(leg != nw, "the legacy and new keys differ for this name");
  /* an OLD build created this journal: open under the legacy key, record, flush */
  CHECK(jrnapp_open_gb(&R, img, leg, 0, true, 0) == JA_OK && jrnapp_prepare_key(&R, leg) == JRN_OK, "an old-style journal is created under the legacy key (path NULL = the old layout)");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  edit(0x0900, 6, 0x11, "Bag", 0);
  CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 2, "two steps on disk under the legacy key");
  memcpy(edited, img, sizeof edited);
  jrnapp_close(&R);
  /* (b) the new build opens the SAME save: finds the old-keyed journal and continues it */
  CHECK(jrnapp_open_gb_compat(&R, img, nw, leg, 0, true, "/PokeDNA/t.gb") == JA_OK, "#308 (b) compat open");
  CHECK(jrnapp_tip() == 2 && jrnapp_cursor() == 2, "#308 (b) the OLD journal is continued (cursor %u tip %u), not a fresh empty one", (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
  CHECK(jrnapp_prepare_key(&R, nw) == JRN_OK, "prepare at the safe moment");
  CHECK(jrn_key_resolve(&jrn_fatfs, ROOT, jrn_key_path(nw, TP), &out) == JRN_OK && out == leg, "#308 (b) the REDIRECT (new key, path) -> old now exists (the engine's own .pdr)");
  CHECK(jrnapp_step(-1, nm) == JRN_OK && jrnapp_step(-1, nm) == JRN_OK && memcmp(img, orig, GB_LEN) == 0, "#308 (b) undo through the old-keyed journal is byte-exact");
  CHECK(jrnapp_step(1, nm) == JRN_OK && jrnapp_step(1, nm) == JRN_OK && memcmp(img, edited, GB_LEN) == 0, "#308 (b) and redo");
  CHECK(jrnapp_flush() == JRN_OK, "flush the cursor markers");
  memcpy(base, img, sizeof base);
  edit(0x1100, 6, 0x22, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 5, "recording continues in the adopted journal (tip %u)", (unsigned)jrnapp_tip());
  jrnapp_close(&R);
  CHECK(jrnapp_open_gb_compat(&R, img, nw, leg, 0, true, "/PokeDNA/t.gb") == JA_OK && jrnapp_tip() == 5, "#308 (b) a later session follows the redirect (tip %u)", (unsigned)jrnapp_tip());
  jrnapp_close(&R);
  CHECK(jrnapp_open_gb(&R, img, nw, 0, true, "/PokeDNA/t.gb") == JA_OK && jrnapp_tip() == 5, "#308 (b) even the plain open resolves the redirect (tip %u)", (unsigned)jrnapp_tip());
  jrnapp_close(&R);

  /* (c) ANOTHER save that shares the truncated legacy key (differs only after the '9'): the old journal does NOT anchor to
   * its image, so it is never adopted -- a fresh journal under the new key, no redirect, the old one untouched */
  CHECK(world9(n1, 3, &leg, &nw), "fresh card (the old-keyed journal again)");
  CHECK(jrnapp_open_gb(&R, img, leg, 0, true, 0) == JA_OK && jrnapp_prepare_key(&R, leg) == JRN_OK, "old-style journal for save 1 (path NULL)");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 1, "one step");
  jrnapp_close(&R);
  CHECK(build(GBF_RBY), "save 2's image");
  set_name(n2, 3); keys_now(); leg2 = legk; nw2 = newk;
  CHECK(leg2 == leg && nw2 != nw, "save 2 shares the legacy key but has its own new key");
  CHECK(jrnapp_open_gb_compat(&R, img, nw2, leg2, 0, true, "/PokeDNA/t.gb") == JA_OK, "compat open of save 2");
  CHECK(jrnapp_tip() == 0 && jrnapp_cursor() == 0, "#308 (c) the wrong save's old-keyed journal is NOT adopted (cursor %u tip %u)", (unsigned)jrnapp_cursor(), (unsigned)jrnapp_tip());
  CHECK(jrnapp_prepare_key(&R, nw2) == JRN_OK, "prepare");
  out = 0;
  CHECK(jrn_key_resolve(&jrn_fatfs, ROOT, jrn_key_path(nw2, TP), &out) == JRN_OK && out == jrn_key_path(nw2, TP), "#308 (c) no redirect to the old journal was written");
  jrnapp_close(&R);
  CHECK(build(GBF_RBY), "save 1's image again");
  set_name(n1, 3);
  CHECK(jrnapp_open_gb_compat(&R, img, nw, leg, 0, true, "/PokeDNA/t.gb") == JA_OK, "save 1 compat open");
  CHECK(jrnapp_state(&R) == JA_OK, "save 1 still opens (its old journal is intact)");
  jrnapp_close(&R);
}

/* #303 GB scope: a Game Boy swap is refused outright (no addressable slots), so a GB journal never pairs -- even a
 * byte pattern shaped exactly like a Gen-3 swap in regions 5/6 stays per-step (the guard is jrn_app.c's slot < 0 test). */
static void t_gb_never_pairs(void) {
  uint8_t x[80], y[80];
  unsigned i;
  char nm[25];
  CHECK(world(GBF_RBY, 0), "world");
  for (i = 0; i < 80; i++) { x[i] = (uint8_t)(i * 7u + 1u); y[i] = (uint8_t)(i * 13u + 5u); }
  memset(img + 0x5000, 0, 0x2000); memcpy(base, img, sizeof base);
  memcpy(img + 0x5000 + 4 + 10 * 80, x, 80); memcpy(img + 0x5000 + 4 + 11 * 80, y, 80);
  (void)img_rec_flat(&R, base, img, 8, 4096, "Setup"); memcpy(base, img, sizeof base);
  memcpy(img + 0x5000 + 4 + 11 * 80, x, 80); memset(img + 0x5000 + 4 + 10 * 80, 0, 80);
  (void)img_rec_flat(&R, base, img, 8, 4096, "Swap");              /* the older half carries the name a real swap drop gives it (#314a), else the GB guard is untested */ memcpy(base, img, sizeof base);
  memcpy(img + 0x5000 + 4 + 12 * 80, y, 80);
  (void)img_rec_flat(&R, base, img, 8, 4096, "Box move"); memcpy(base, img, sizeof base);
  CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 3, "three GB steps, tip %u", (unsigned)jrnapp_tip());
  CHECK(jrnapp_step_pair(-1, nm) == JRN_OK && strcmp(nm, "Box move") == 0 && jrnapp_cursor() == 2, "#303 GB: a swap-shaped pair is still ONE step per press ('%s', cursor %u)", nm, (unsigned)jrnapp_cursor());
  { int mv = 0; CHECK(jrnapp_jump(1, nm, &mv) == 0 && mv == 1 && jrnapp_cursor() == 1, "B573 is Gen-3 only: a GB History jump down to Setup (cursor %u)", (unsigned)jrnapp_cursor());
    CHECK(jrnapp_jump(2, nm, &mv) == 0 && mv == 1 && jrnapp_cursor() == 2, "B573 is Gen-3 only: a GB History jump onto a step named Swap moves (cursor %u)", (unsigned)jrnapp_cursor()); }
}

/* ---- z9 (#307): shifting-list steps -- a full-box slot-0 release / move changes 800-1,400 B of a packed list, far past one record (the y19-s4 fix pass
 * made such a step WRITE IMMEDIATELY and drop the session out of hold). With chained steps it RECORDS: app_gb_stage's `recorded` answer (state OK, no lost step) is
 * what gb_hold_commit keeps the hold on; the write-immediately fallback is only for a step beyond JRN_CHAIN_MAX records. */
static uint8_t g_gl[GBS_LIST_BYTES], g_gl2[GBS_LIST_BYTES];

/* The fixture image, one writable non-party box filled to capacity (by gbs_insert of a copy of an existing mon). Returns the box, or -1. */
static int build_full_box(GbfGame g) {
  GbEditMon mon;
  int nb, pb, b, box = -1, slot, cap, cnt, srcbox = -1;
  if (!build(g)) return -1;
  nb = gbs_nboxes(&S); pb = gbs_party_box(&S);
  for (b = 0; b < nb && srcbox < 0; b++) {
    if (b == pb || gbs_load_list(&S, b, g_gl) != GBS_OK) continue;
    if (gb_list_count(S.gen, g_gl, b) > 0 && gb_load(&mon, S.gen, g_gl, b, 0)) srcbox = b;
  }
  if (srcbox < 0) return -1;
  for (b = 0; b < nb && box < 0; b++) {
    if (b == pb || gbs_box_writable(&S, b) != GBS_OK || gbs_load_list(&S, b, g_gl) != GBS_OK) continue;
    if (gb_list_count(S.gen, g_gl, b) >= 0) box = b;
  }
  if (box < 0) return -1;
  if (gbs_load_list(&S, box, g_gl) != GBS_OK) return -1;
  cap = gb_list_capacity(S.gen, box);
  for (cnt = gb_list_count(S.gen, g_gl, box); cnt < cap; cnt++)
    if (gbs_insert(&S, box, &mon, &slot, g_gl) != GBS_OK) return -1;
  if (gbs_load_list(&S, box, g_gl) != GBS_OK || gb_list_count(S.gen, g_gl, box) != cap) return -1;
  memcpy(orig, img, sizeof orig); memcpy(base, img, sizeof base);   /* the FULL box is the session's baseline: the journal opens on it */
  return box;
}
static unsigned diff_bytes(const uint8_t* a, const uint8_t* b) {   /* first..last differing byte, inclusive: what the encoder must carry */
  unsigned i, lo = GB_LEN, hi = 0;
  for (i = 0; i < GB_LEN; i++) if (a[i] != b[i]) { if (lo == GB_LEN) lo = i; hi = i; }
  return lo == GB_LEN ? 0u : hi - lo + 1u;
}

static void t_shifting_step(GbfGame g, int op) {   /* op 0 = release slot 0, 1 = move slot 0 to another box */
  static uint8_t post[GB_LEN + GBF_RTC_TAIL_64];
  const char* what = op ? "box move from slot 0" : "release slot 0";
  int box = build_full_box(g), dst = -1, b;
  uint32_t av = 99, total;
  char nm[25], stop[25];
  unsigned changed;
  uint16_t lost0;
  CHECK(box >= 0, "%s (%d): a full box could be staged", what, (int)g);
  if (box < 0) return;
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, true, "/PokeDNA/t.gb") == JA_OK && jrnapp_prepare_key(&R, gb_journal_key(&S)) == JRN_OK, "%s (%d): journal open + prepare", what, (int)g);
  lost0 = R.lost;
  if (op == 0) CHECK(gbs_delete(&S, box, 0, g_gl) == GBS_OK, "%s (%d): the release lands in RAM", what, (int)g);
  else {
    int to_slot = -1;
    for (b = 0; b < gbs_nboxes(&S) && dst < 0; b++)
      if (b != box && b != gbs_party_box(&S) && gbs_box_writable(&S, b) == GBS_OK && gbs_load_list(&S, b, g_gl2) == GBS_OK &&
          gb_list_count(S.gen, g_gl2, b) < gb_list_capacity(S.gen, b)) dst = b;
    CHECK(dst >= 0 && gbs_move(&S, box, 0, dst, &to_slot, g_gl, g_gl2) == GBS_OK, "%s (%d): the move lands in RAM (to box %d)", what, (int)g, dst);
  }
  changed = diff_bytes(base, img);
  CHECK(changed > 460u, "%s (%d): the shifting step spans %u bytes -- past ONE record's ~460 B (the #307 shape)", what, (int)g, changed);
  (void)img_rec_flat(&R, base, img, 8, 4096, "Box move");
  CHECK(jrnapp_state(&R) == JA_OK && R.lost == lost0, "%s (%d): app_gb_stage's answer is TRUE -- recorded, so the session KEEPS its hold (state %d, lost %u)", what, (int)g, jrnapp_state(&R), (unsigned)R.lost);
  memcpy(post, img, sizeof post);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  CHECK(jrnapp_tip() == 1u, "%s (%d): ONE step recorded, tip %u", what, (int)g, (unsigned)jrnapp_tip());
  CHECK(jrnapp_step(-1, nm) == JRN_OK && strcmp(nm, "Box move") == 0 && memcmp(img, orig, GB_LEN) == 0, "%s (%d): ONE undo restores the image BYTE-EXACT ('%s')", what, (int)g, nm);
  CHECK(jrnapp_step(1, nm) == JRN_OK && memcmp(img, post, GB_LEN) == 0, "%s (%d): ONE redo brings the shifted lists back byte-exact", what, (int)g);
  CHECK(jrnapp_flush() == JRN_OK, "flush the markers");
  /* the pull: the card kept the ORIGINAL full box; the next load offers the step and re-applies it byte-exact */
  memcpy(img, orig, sizeof img);
  CHECK(jrnapp_open_gb(&R, img, gb_journal_key(&S), 0, true, "/PokeDNA/t.gb") == JA_OK, "%s (%d): reopen on the original image", what, (int)g);
  total = jrnapp_offer(&av, stop);
  CHECK(total == 1u && av == 1u, "%s (%d): the offer counts the chain as ONE step: total %u avail %u", what, (int)g, (unsigned)total, (unsigned)av);
  CHECK(jrnapp_reapply() == 1 && memcmp(img, post, GB_LEN) == 0, "%s (%d): the pull is survived: re-apply restores the shifted lists byte-exact", what, (int)g);
}

/* The write-immediately fallback survives for a step BEYOND the chain (> JRN_CHAIN_MAX records): not recorded, state GAP, the caller's `recorded` answer is false. */
static void t_shifting_beyond_chain(void) {
  uint16_t lost0;
  CHECK(world(GBF_RBY, 0), "world");
  lost0 = R.lost;
  { unsigned i; for (i = 0; i < (JRN_CHAIN_MAX + 1u) * 225u; i++) img[0x3000 + i] ^= 0x5A; }   /* 3,825 changed bytes in one region: 17 records > JRN_CHAIN_MAX */
  (void)img_rec_flat(&R, base, img, 8, 4096, "Box move");
  CHECK(R.lost == lost0 + 1u && R.state == IREC_GAP, "beyond JRN_CHAIN_MAX records the step is an honest GAP (the hold fallback applies): lost %u state %d", (unsigned)R.lost, R.state);
  /* positive: a 3,000-byte shift (14 records) is within the cap: ONE step, one undo restores it byte-equal */
  { static uint8_t pre[GB_LEN]; char nm[25]; unsigned i;
    CHECK(world(GBF_RBY, 0), "world 2");
    lost0 = R.lost;
    memcpy(pre, img, GB_LEN);
    for (i = 0; i < 3000u; i++) img[0x3000 + i] ^= 0x5A;
    (void)img_rec_flat(&R, base, img, 8, 4096, "Box move");
    CHECK(jrnapp_state(&R) == JA_OK && R.lost == lost0, "a 3,000-byte shift is recorded (IREC_OK): state %d lost %u", jrnapp_state(&R), (unsigned)R.lost);
    CHECK(jrnapp_flush() == JRN_OK && jrnapp_tip() == 1u, "ONE step recorded, tip %u", (unsigned)jrnapp_tip());
    CHECK(jrnapp_step(-1, nm) == JRN_OK && memcmp(img, pre, GB_LEN) == 0, "one undo restores the 3,000 bytes byte-equal"); }
}

/* B578: a Game Boy save jumps onto its undone branch and back, byte for byte. The order the screen uses: check, to the shared
 * step, aim at the branch's newest step, then to the chosen one. */
static void jump_branch(uint32_t skip, uint32_t parent, uint32_t want_steps) {
  static uint32_t starts[JA_HIST_PAGES];
  JaView v;
  uint32_t steps = 0, q = 0;
  int down = 0, up = 0, moved = 0;
  char stop[25];
  memset(&v, 0, sizeof v); v.starts = starts; v.cap = JA_HIST_PAGES;
  CHECK(jrnapp_branch_open(&v, parent, skip, 0, &steps) == 0 && steps == want_steps && v.w, "B578 GB: the other branch opens (steps %u w %u)",
        (unsigned)steps, (unsigned)v.w);
  CHECK(jrnapp_branch_check(v.w, v.w, &q, &down, &up, stop) == 0 && q == parent, "B578 GB: the check passes, shared step %u", (unsigned)q);
  CHECK(jrnapp_jump(q, stop, &moved) == 0 && jrnapp_branch_aim(v.w) == 0 && jrnapp_jump(v.w, stop, &moved) == 0 && jrnapp_cursor() == v.w,
        "B578 GB: the jump lands on %u (cursor %u)", (unsigned)v.w, (unsigned)jrnapp_cursor());
  memcpy(base, img, sizeof base);
  CHECK(jrnapp_flush() == JRN_OK, "B578 GB: flush");
}
static void t_b578_jump(void) {
  static uint8_t end_a[GB_LEN + GBF_RTC_TAIL_64], end_b[GB_LEN + GBF_RTC_TAIL_64];
  uint32_t fork, a, a1, b;
  char nm[25];
  CHECK(world(GBF_RBY, 0), "world");
  edit(0x0100, 4, 0x5A, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  fork = jrnapp_cursor();
  edit(0x0900, 6, 0x11, "Bag", 0); a1 = jrnapp_cursor(); edit(0x1100, 6, 0x22, "Bag", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  a = jrnapp_cursor(); memcpy(end_a, img, sizeof end_a);
  CHECK(jrnapp_step(-1, nm) == JRN_OK && jrnapp_step(-1, nm) == JRN_OK && jrnapp_cursor() == fork, "back to the fork");
  memcpy(base, img, sizeof base);
  edit(0x2100, 8, 0x33, "Box move", 0);
  CHECK(jrnapp_flush() == JRN_OK, "flush");
  b = jrnapp_cursor(); memcpy(end_b, img, sizeof end_b);
  jump_branch(b, fork, 2);
  CHECK(jrnapp_cursor() == a && memcmp(img, end_a, sizeof img) == 0, "B578 GB: byte-equal to the undone branch's end");
  jump_branch(a1, fork, 1);                                    /* skip = the current line's step off the fork */
  CHECK(jrnapp_cursor() == b && memcmp(img, end_b, sizeof img) == 0, "B578 GB: and back, byte-equal");
}

int main(void) {
  t_key();
  t_everdrive_never_opens();
  t_hold_record_undo_redo();
  t_offer_after_power_cut();
  t_owner_copy_not_offered();
  t_resync_hashes_the_baseline();
  t_cap_and_foreign_layout();
  t_clear_history();
  t_clear_card_error();
  t_discard_reanchor();
  t_key_entropy();
  t_old_key_compat();
  t_gb_never_pairs();
  t_shifting_step(GBF_RBY, 0); t_shifting_step(GBF_RBY, 1); t_shifting_step(GBF_GS, 0); t_shifting_step(GBF_GS, 1);
  t_shifting_beyond_chain();
  t_b578_jump();
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
