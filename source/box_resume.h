/* box_resume.h -- P452-A: the pure-C decisions behind "the box hub keeps its state".
 *
 * box_oam.c keeps the 30 grid icons' OBJ VRAM across a box visit (so a return from the trainer card
 * or the dex re-uploads nothing) and the box wallpaper's decoded ROM rung in the g_entries borrow
 * tail. Every "may I trust what I kept" question is answered HERE, with plain integers, so the host
 * suite can pin each invalidation path (tests/host_p452a_test.c) -- a stale icon, palette or
 * wallpaper is a defect, never a feature. No tonc, no GBA headers: <stdint.h> only. */
#ifndef BOX_RESUME_H
#define BOX_RESUME_H
#include <stdint.h>

/* What box_oam keeps between boxoam_exit and the next boxoam_load_box. 16 B of EWRAM. */
typedef struct {
  uint32_t sum;        /* bres_sum over the 30 icon slots' OBJ VRAM at exit                */
  uint32_t cmask;      /* bit s = s_cache_ok[s] at exit (the pose cache held slot s's frame 1) */
  uint16_t epoch;      /* g_rom_epoch at exit                                              */
  uint16_t gen;        /* app_box_swap_gen() right after THIS visit's own acquire          */
  uint8_t  valid;      /* the VRAM snapshot is settled and trustworthy                     */
  uint8_t  gen_known;  /* the borrow was held, so `gen` means something                    */
  uint8_t  gen_ok;     /* computed at enter: nobody else touched g_entries since exit      */
  uint8_t  pad;
} BoxResume;

/* FNV-1a over `words` 32-bit words. */
uint32_t bres_sum(const uint32_t* p, uint32_t words);

/* Exit: the icons in VRAM are exactly "every occupied slot at frame 0, verified" only when the
 * pose animation is parked on frame 0 with nothing pending, no chunk/strip borrowed a slot's
 * tiles, and no unverified tick-time swap (cheap-ROM / compiled) ever wrote them. */
int bres_exit_valid(int frame, int pend, int chunk_on, int any_covered, int unverified_swap);

/* Enter: keep the per-slot occupancy only when the snapshot is valid and the ROM-art epoch is
 * unmoved (an era, register or ROM-art change bumps g_rom_epoch in app_icon_rom_open). */
int bres_enter_keep(const BoxResume* r, uint16_t epoch);

/* First load after enter: keep AND the VRAM still hashes to what exit saw (any other screen that
 * used the OBJ tile memory in between changes it). */
int bres_first_load_allow(const BoxResume* r, uint16_t epoch, uint32_t vram_sum);

/* The borrow's pose cache is still ours: exactly one acquire (our own) happened since exit. */
int bres_gen_ok(int known, uint16_t stored, uint16_t cur_after_acquire);

/* One slot may skip its icon upload: it held an icon and the new content has the same icon
 * identity (same egg flag, and for non-eggs the same species and form). */
int bres_slot_skip(int kept_occ, uint16_t kept_species, uint8_t kept_form, uint8_t kept_egg,
                   uint16_t new_species, uint8_t new_form, int new_egg);

/* A skipped slot whose swap cache is NOT still ours (the borrow was used by another screen): what `cheap` to
 * hand finish_slot_pose, or -1 = take the full per-slot path.
 *   pose_ok 1, cache_bit 0 -> 1  (a cheap cart source: finish_slot_pose re-reads frame 1 with a memcpy)
 *   pose_ok 1, cache_bit 1 -> -1 (a cached SD/ROM source whose cache is gone: refilling it is a verified SD
 *                                 fetch per slot, which only the planned full path batches -- reload it)
 *   pose_ok 0              ->  0 (no pose to restore: a source with no swap cache, or a fetch that failed) */
int bres_skip_cheap(int pose_ok, int cache_bit);

/* ---- A2: the decoded-wallpaper cache in the g_entries tail ---- */
typedef struct {
  uint16_t magic;      /* nonzero when a cache was written                                  */
  uint16_t epoch;      /* g_rom_epoch when written                                          */
  uint16_t wp;         /* wallpaper id                                                      */
  uint16_t tbytes;     /* decoded tile bytes                                                */
  uint32_t fnv;        /* bres_sum over map + palette + tiles as stored                     */
  uint16_t first;      /* RomWpBase.first                                                   */
  uint8_t  cols, rows, used, rs;      /* RomWpBase                                          */
  uint8_t  pad[4];     /* 24 B total: the payload (map, palette, tiles) starts 4-aligned     */
} WpCacheHdr;
#define BRES_WP_MAGIC 0x57C3u
#define BRES_WP_MAP_BYTES  720u      /* == ROM_WP_MAP_BYTES  (checked by _Static_assert in pdna_box.c) */
#define BRES_WP_PAL_BYTES  96u       /* == 3 banks x 16 x 2 B                                          */
#define BRES_WP_TAIL_BYTES 4080u     /* g_entries 19,456 - 15,360 pose cache - 16 canary                */
/* Largest tile blob the tail can hold beside the header, map and palette (3,240 B; the measured
 * worst case among the standard wallpapers is 3,072 B). A bigger one is simply not cached. */
#define BRES_WP_TILES_CAP  (BRES_WP_TAIL_BYTES - 24u - BRES_WP_MAP_BYTES - BRES_WP_PAL_BYTES)

/* Hit only if the header says so AND the borrow is trusted (we wrote it this visit, or gen_ok). */
int bres_wp_hit(const WpCacheHdr* h, uint16_t epoch, uint16_t wp, int trusted,
                uint32_t payload_fnv);
#endif
