/*
 * Overworld map screen — stage 1: the ROM pipeline.
 *
 * This is the on-cartridge half of the map feature. The parser itself (rom_map.c) is
 * pure C and is already validated on the PC against real retail ROMs; what could only
 * ever be proven on hardware is THIS layer: opening the user's 16 MiB ROM off the
 * microSD through FatFs and random-accessing it while the cartridge ROM window is
 * unmapped. So this screen exists first, deliberately, before any renderer: it reports
 * exactly what it managed to read, so a hardware failure is legible instead of a hang.
 *
 * ---- the flashcart facts this code is written around ------------------------
 *  - During ANY SD transfer the game ROM is unmapped. Code and data live across a
 *    transfer must be EWRAM-resident with IRQs handled by the driver, and NOTHING may
 *    render mid-transfer. Hence the strict read-then-draw split: no f_read happens
 *    while anything is being drawn.
 *  - Read_SD_sectors returns RES_OK UNCONDITIONALLY and DMAs even after a timeout
 *    (projects/rom-load-lab, from the EZ-Flash kernel source). FatFs therefore CANNOT
 *    surface a read error: a failed read arrives as "success" holding garbage. That is
 *    why rom_open()'s structural sanity walk is load-bearing rather than defensive, and
 *    why every value shown here is bounds-checked before it is trusted.
 *  - rmbl_pause()/rmbl_resume() bracket the SD work: the rumble motor is a cart-bus
 *    write and the cart window is gone mid-transfer.
 *
 * PokeDNA ships no Nintendo map data; everything drawn from a ROM is read transiently
 * from the user's own file and never written anywhere.
 */
#include <tonc.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#include "pdna_map.h"
#include "rom_map.h"
#include "map_render.h"
#include "map_gfx.h"
#include "gen3_warp.h"
#include "gen3_flags.h"
#include "fused_rom.h"
#include "map_oam.h"
#include "map_region.h"
#include "map_places.h"
#include "gen3_sbmap.h"
#include "artbuf.h"
#include "gen3_sbdecor.h"
#include "rom_script.h"
#include "gen3_secretbase.h"
#include "gen3_save.h"
#include "data_tables.h"   /* pk_location_name */
#include "ff.h"
#include "ui.h"
#include "snd.h"
#include "rmbl.h"
#include "sys.h"          /* EWRAM_BSS (after tonc.h so the u8 macro is safe) */
#include "log.h"
#include "pdna_app.h"
#include "perf.h"          /* BACKLOG #73: screen-enter span, this screen had none */
#include "rom_maplist.h"   /* P450-S5a: the whole-game scanner (the lists live in the g_entries borrow) */
#include "rom_gift.h"      /* B509-L4: the one-time gift classes (read on demand, again at the flip) */
#include "pdna_scratch.h"   /* BFIX-B F3: the shared call-local buffer */
#include "ml_panelfmt.h"   /* B509-L3: MLF_C_* (the A2 panel's colour codes) */
#include "pdna_maplist.h"  /* the lists menu + list screens (generation-neutral) */
#include "fastseek.h"      /* P450-S5a: the scan arms the ROM handle's link map */
#include "pdna_layout.h"   /* PDNA_ML_* strings, PDNA_MV_OFF_* */
#include "gen3_sbplace.h"  /* B566 S2b: may a decoration stand here */
#include "pdna_decor.h"    /* B566 S2b: its name, and the picker */

#ifndef PATH_MAX
#define PATH_MAX 256
#endif

static void s_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static u16  s_wait(u16 mask) {
  u16 k; do { s_vsync(); k = key_hit(mask); } while (!k);
  if      (k & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R)) snd_move();
  else if (k & KEY_A) snd_ok();
  else if (k & KEY_B) snd_back();
  return k;
}

/* s_wait() returns on the very frame key_poll() saw the press EDGE, and nothing polls
 * again before the caller's own key_hit() runs — so that same edge is still latched and
 * gets consumed a SECOND time. Measured consequences: dismissing "CANNOT ENTER" with B
 * also exited the map view; dismissing it with A opened the place-confirm dialog; and one
 * more A would have committed a save write the user never asked for. Any dialog that hands
 * control back to a key-reading loop must flush first. */
static void s_flush_keys(void) {
  do { VBlankIntrWait(); key_poll(); } while (key_curr_state() & KEY_ANY);
  key_poll();                       /* one clean poll so key_hit's "previous" is empty too */
}

/* Body lines must stay <= 25 columns (panel 216 px, text at x=20). */
static void s_msg(const char* title, u16 ink, const char* l1, const char* l2) {
  /* Clear first: this is sometimes raised straight after another modal (the save path's
   * own SAVED / CHECKSUM panels), and drawing a smaller panel over a larger one left both
   * borders and both "Press A" prompts on screen. */
  ui_clear();
  ui_panel(12, 50, 216, l2 ? 60 : 50, UI_PANEL, UI_BORDER);
  ui_text(20, 58, ink, title);
  ui_hline(16, 70, 208, UI_BORDER);
  if (l1) ui_text(20, 76, UI_TEXT, l1);
  if (l2) ui_text(20, 86, UI_TEXT, l2);
  ui_text(20, l2 ? 96 : 86, UI_DIM, "A ok");
  s_wait(KEY_A | KEY_B);
  /* Same rule as map_dialog: the dismissing press is still latched when this returns, and
   * the map loop would consume it again. It did — dismissing the "PLACED" panel silently
   * re-grabbed the character. Flush here so EVERY dialog in this file is safe by default. */
  s_flush_keys();
}

/* ---- the FatFs side of RomReadFn -------------------------------------------
 * One open FIL for the whole session. f_lseek + f_read; the OS-mode discipline is
 * the driver's, but the rumble motor must be quiet across it. */
typedef struct { FIL f; bool open; } RomFile;
/* EWRAM, not IWRAM: a FatFs FIL carries a 512-byte sector buffer (~600 B total) and the
 * IWRAM .bss it would occupy is stack the rest of the app needs. IWRAM is never unmapped,
 * but neither is EWRAM, so this is still safe to touch during an SD transfer. */
static RomFile EWRAM_BSS s_rf;

static bool rom_fatfs_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  RomFile* r = (RomFile*)ctx;
  if (!r || !r->open) return false;
  UINT br = 0;
  /* Seek ONLY when the file is not already there. This handle carries no cluster link
   * map (FF_USE_FASTSEEK is 1 but opt-in per handle -- source/fastseek.h), so every f_lseek
   * walks the cluster chain from the start — on a fragmented card that is a long chain,
   * and the LZ77 and blockdata paths read strictly sequentially, so the seek they were
   * paying for was almost always a no-op. Fewer SD transactions is also less exposure to
   * the driver's silent-failure path. */
  if (off != r->f.fptr && f_lseek(&r->f, off) != FR_OK) return false;
  if (f_read(&r->f, dst, (UINT)len, &br) != FR_OK) return false;
  /* Short read is the ONLY failure FatFs can still report to us here — see the
   * header note about Read_SD_sectors always returning RES_OK. */
  return br == len;
}

/* ---- BACKLOG #186: the ROM/GB pickers are the SAME core as the .sav browser now --
 * pdna_map.h's browse_pick_spec(). PICK_MAX stays (it sizes the entry buffers below
 * and the _Static_assert further down); everything that used to be a second, minimal
 * picker implementation (ext_matches/pick_row_paint/pick_rom/PickEnt/PickPaint/
 * s_pick_ext) is GONE -- same chrome, same sort/filter/hidden toggles, same file ops,
 * same detail line and footer as the launch browser, only the title/extension-filter/
 * folder-memory-key/menu-extras differ per kind (A1). */
#define PICK_MAX 128

static const char* const k_rom_exts[]    = { ".gba", 0 };
static const char* const k_gbsav_exts[]  = { ".sav", ".srm", 0 };
static const char* const k_gbrom_exts[]  = { ".gb", ".gbc", 0 };

/* Thin helper shared by app_pick_rom() below AND pdna_map()'s own inline "ask for
 * this game's ROM" flow further down (three call sites that used to call pick_rom()
 * directly with a hand-rolled `cwd` reset to "/" every time -- BACKLOG #186's A1
 * folder-memory fix reaches those too now, for free, since they go through the
 * same core). */
static bool rom_pick(char* out, int out_cap, BrowseEntry* ents, int cap) {
  const BrowseSpec spec = {
    .title = "Pick .gba", .filter_label = ".gba", .root_hint = "Open the folder with your ROMs.",
    .match_mode = BR_MATCH_SUFFIX, .exts = k_rom_exts, .cfg_key = "dir_rom", .menu_extra = false,
    .entries = ents, .cap = cap,
  };
  return browse_pick_spec(&spec, out, out_cap);
}

/* ---- STAGE A/B: the scrolling map view -------------------------------------
 * Mode 0 at 1:1 (or an affine BG when zoomed), real metatiles straight out of the user's
 * ROM. The cursor walks the map, crosses connection seams into neighbouring maps, and
 * enters warps. Read-only until the user grabs the character.
 *
 * CONTROLS (Guy's mapping, 2026-07-31 — do not "improve" this):
 *   D-pad  move the cursor; crossing an edge loads the connected map
 *   A      grab the character / drop it here
 *   B      cancel the carry if carrying, else leave the map view
 *   SELECT toggle the camera between the character and the last place you scrolled to
 *   START  enter the door / cave / warp under the cursor
 *   L / R  zoom out / in
 * There is deliberately NO back-stack key: rooms are left the way the game leaves them,
 * by walking onto the exit warp and pressing START.
 *
 * The SD work happens up front with the screen blanked, and again on a map change behind a
 * "Loading" frame; nothing is ever drawn while a transfer is in flight. */

typedef struct {
  const RomCtx* rc;
  uint8_t*      arena;
  PkGame        game;
  uint8_t       group, num;
  RomMapHeader  hdr;
  RomLayout     lay;              /* BY VALUE: re-read on every load                */
  int           cx, cy, zoom, hold;
  bool          hud_dirty, fatal;
  uint8_t       base_id;        /* secretBaseId of the interior we walked into, 0 = unknown */
  uint8_t       decor_sprites;  /* decorations this room has that are OBJ sprites, not tiles */
  /* SELECT camera toggle: where the character is, and the last place we scrolled to. */
  uint8_t       home_group, home_num;
  int           home_x, home_y;
  bool          at_home;
  uint8_t       away_group, away_num;
  int           away_x, away_y;
  bool          have_away;
  /* grab & drop */
  uint8_t*      sb1;
  uint8_t*      sb2;
  bool          carrying;
  bool          placed;                 /* something was committed this session      */
  uint8_t       snap[G3W_SNAPSHOT_SIZE];/* taken BEFORE the first write, for undo     */
  bool          have_snap;
  /* render integrity */
  uint32_t      frame;
  int           repairs, repairs_map, last_repair;
  bool          detect_only;            /* SELECT held on entry: detect + log, no repair */
  bool          said_repaired;
  /* secret bases */
  bool          in_base;                /* the loaded map is a secret-base interior   */
  uint8_t       ret_group, ret_num;     /* the entrance we came in through            */
  int           ret_x, ret_y;
  bool          ret_ok;                 /* ret_* was set by a real entrance (the B-in-base handler needs it) */
  /* P450-S5a: the map lists' borrow of g_entries (app_box_swap_acquire), NULL when not usable */
  uint8_t*      ml_buf;
  bool          ml_held;                /* acquired by this visit: release it at the exit */
  bool          ml_armed;               /* fastseek armed on s_rf.f this visit            */
  /* F-j (B566-S2b): whose base the view stands in travels with the place SELECT swaps away. */
  uint8_t       away_base;
  uint8_t       away_ret_group, away_ret_num;
  int           away_ret_x, away_ret_y;
  bool          away_ret_ok;
  int8_t        base_slot;      /* record apply_base_decor drew; -1 none, ambiguous or not a base map */
  /* B566 S2b: the decoration in the hand. held_id != 0 = holding. held_ids/held_pos are the record's own slots of what
   * was lifted (the item and the dolls on it; all 0 for a new one), so putting it back is exact. */
  uint8_t       held_id;
  int8_t        held_base;      /* the record the held one belongs to */
  int8_t        held_x, held_y; /* where it stood */
  bool          held_new, decor_dirty;
  uint8_t       held_ids[SBP_SLOTS], held_pos[SBP_SLOTS];
  uint32_t      decor_slots;    /* bit = a record slot whose decorations changed this visit */
  uint8_t       hov_id;         /* the name below is of this id */
  char          hov_name[17];
  uint8_t       gh_x, gh_y, gh_w, gh_h;   /* the carried piece drawn at gh_x,gh_y; gh_w 0 = none */
  uint16_t      gh_cell[9];               /* the room's own cells under it (largest footprint 3x3) */
} MapViewState;

/* Secret-base entrances on the CURRENT map. MEASURED max on any real map is 13. */
typedef struct { int16_t x, y; uint8_t id; bool occupied; char owner[8]; } SbEnt;
static SbEnt EWRAM_BSS s_ent[SB_MAX_ENTRANCE];
static int          s_ent_n;
static void scan_secret_bases(uint32_t events_addr);   /* map_switch needs it */
static void apply_base_decor(void);                    /* ditto, and map_view */

static MapViewState EWRAM_BSS s_mv;
/* The shot chains read s_mv's cursor straight out of the live core (tools/g3_shots.py expect_sym s_mv@OFF): the byte
 * offsets are pinned in pdna_layout.h, and these two asserts fail the build when the struct moves them. */
_Static_assert(offsetof(MapViewState, cx) == PDNA_MV_OFF_CX, "PDNA_MV_OFF_CX is stale: update pdna_layout.h");
_Static_assert(offsetof(MapViewState, cy) == PDNA_MV_OFF_CY, "PDNA_MV_OFF_CY is stale: update pdna_layout.h");
_Static_assert(offsetof(MapViewState, group) == PDNA_MV_OFF_GROUP, "PDNA_MV_OFF_GROUP is stale: update pdna_layout.h");
_Static_assert(offsetof(MapViewState, num) == PDNA_MV_OFF_NUM, "PDNA_MV_OFF_NUM is stale: update pdna_layout.h");
_Static_assert(offsetof(MapViewState, sb1) == PDNA_MV_OFF_SB1, "PDNA_MV_OFF_SB1 is stale: update pdna_layout.h");
_Static_assert(offsetof(MapViewState, zoom) == PDNA_MV_OFF_ZOOM, "PDNA_MV_OFF_ZOOM is stale: update pdna_layout.h");
_Static_assert(offsetof(MapViewState, carrying) == PDNA_MV_OFF_CARRYING, "PDNA_MV_OFF_CARRYING is stale: update pdna_layout.h");

/* An object event is an item ball iff it carries the game's ball graphics id — the same
 * test map_oam uses to decide what to grey out, kept in step with it deliberately. */
static bool is_item_ball(const RomObjectEvent* o) {
  return o && o->graphics_id == ((s_mv.game == PK_FRLG) ? 92u : 59u);
}

/* Already collected? The ball's own flag being SET is exactly what stops the game
 * respawning it, so that one bit is both the question and the thing START toggles. */
static bool ball_taken(const RomObjectEvent* o) {
  MapViewState* v = &s_mv;
  return o && o->flag_id && v->sb1 && pk_flag_get(v->sb1, v->game, o->flag_id);
}
static void player_visibility(void);   /* defined below; map_switch needs it */

static RgnMap    EWRAM_BSS s_rgn;      /* the region map, loaded lazily on first use */
static bool                s_rgn_ok;   /* false => levels 3/4 are unavailable        */
static bool                s_rgn_tried;
static MapGfx    EWRAM_BSS gfx;
static MapRender EWRAM_BSS mr;

/* The 5 ids where Ruby/Sapphire's MAPSEC table diverges from Emerald's; everywhere else
 * (and all of FRLG's Kanto block) the shipped table is already exact. */
/* The "there is nothing here" mapsec, which is a DIFFERENT NUMBER PER FAMILY: RSE uses 213
 * (0xD5) and FRLG uses 197 (0xC5). PokeDNA has ONE 256-entry name table, so FRLG's 197 was
 * being printed as the Hoenn entry that happens to sit at that index — the region map read
 * "AQUA HIDEOUT" over open sea in Kanto. MEASURED: 197 is the most common id in all four FRLG
 * views (240-316 cells each), 213 in Hoenn. */
#define MAPSEC_NONE_RSE  213
#define MAPSEC_NONE_FRLG 197

static const char* map_name(PkGame game, uint8_t mapsec) {
  if (mapsec == (game == PK_FRLG ? MAPSEC_NONE_FRLG : MAPSEC_NONE_RSE)) return "NONE";
  if (game == PK_RS) {
    switch (mapsec) {
      case 0x33: return "UNDERWATER 125";
      case 0x34: return "UNDERWATER 126";
      case 0x35: return "UNDERWATER 127";
      case 0x3A: return "BATTLE TOWER";
      case 0x45: return "UNDERWATER 128";
    }
  }
  if (game == PK_FRLG) {   /* the shared table tells its FRLG twins apart with a raw suffix: show the plain name */
    switch (mapsec) {
      case 0x63: return "ROUTE 4";          /* ROUTE 4 FLYDUP */
      case 0x64: return "ROUTE 10";         /* ROUTE 10 FLYDUP */
      case 0xAE: return "NAVEL ROCK";       /* NAVEL ROCK FRLG */
      case 0xB7: return "ALTERING CAVE";    /* ALTERING CAVE FRLG */
      case 0xBB: return "BIRTH ISLAND";     /* BIRTH ISLAND FRLG */
    }
  }
  return pk_location_name(mapsec);
}

/* DCNT_BLANK displays WHITE, so a blank on every seam would strobe. It is not needed
 * either: the LCD's display DMA reads VRAM/PALRAM/OAM and never the cart, so the last good
 * frame may legally stay up for the whole transfer. Only the VRAM overwrite is disruptive,
 * and MEASURED 100% of connected pairs share the primary tileset (~72% the secondary too),
 * so most crossings overwrite nothing. BG0 uses CBB3 + SBB31 + palette bank 15, which a map
 * load provably never touches, so this text stays legible throughout. */
static void loading_frame(const char* name) {
  REG_DISPCNT = DCNT_MODE0 | DCNT_BG0;
  tte_erase_screen();
  tte_set_pos(4, 76); tte_write("Loading");
  tte_set_pos(4, 86); tte_write(name ? name : "");
}

/* Keep the sprite layer in step with the background camera. cam_px/cam_py are the WORLD
 * PIXEL coordinates of screen (0,0) at the current zoom — the same quantity map_gfx feeds
 * the scroll registers, so sprites and tiles can never disagree by construction. */
static void sprites_follow(void) {
  MapViewState* v = &s_mv;
  int ppt = (v->zoom >= 2) ? 4 : (v->zoom ? 8 : 16);
  int cam_px = v->cx * ppt + ppt / 2 - 120;
  int cam_py = v->cy * ppt + ppt / 2 - 80;
  moam_set_camera(cam_px, cam_py, ppt);
  if (v->carrying) moam_carry(true, v->cx, v->cy);
}

static void camera_refresh(void) {
  MapViewState* v = &s_mv;
  if (v->zoom == 0) {
    mgfx_camera(&gfx, &mr, v->cx, v->cy);
  } else if (mgfx_zoom_build(&gfx, &mr, v->cx, v->cy, v->zoom)) {
    mgfx_zoom_show(v->zoom, v->cx, v->cy);
  } else {
    /* The mip dictionary overflowed twice; mgfx_zoom_build left BG2 off, so staying zoomed
     * would show an empty screen while the HUD reported a new cell. Fall back honestly. */
    snd_deny();
    v->zoom = 0;
    gfx.ring_valid = false;
    mgfx_camera(&gfx, &mr, v->cx, v->cy);
    mgfx_z0_show();
  }
  sprites_follow();
}

/* Load a different map in place. Returns false WITHOUT disturbing the current map when the
 * destination fails validation; sets v->fatal only when the old map is already gone. */
/* ---- off-map places: the tables live in map_places.c (pure C, tested against the ROMs) ---- */

/* A short list on L from the widest region view. On FRLG that key already switches the
 * region VIEW (the game's own SWITCH MAP button) so the view rows are folded into the same
 * list — picking an island switches the view for you, which beats cycling blind.
 *
 * MODE 0 ONLY, like map_dialog: in Mode 3 the bitmap framebuffer IS the map's tileset char
 * data, so a ui_panel here draws confetti over the tiles AND destroys them. Map layers off,
 * BG0's tte draws, nothing in VRAM is harmed, no reload needed on the way back. */
static int places_menu(PkGame g, int views, const char* viewlbl) {
  const int n = map_places_count(g);
  enum { VIS = 8, ROW_H = 12, TOP_Y = 34 };      /* 8 rows is what fits above the note line */
  int sel = 0, top = 0, total = n + (views > 1 ? 1 : 0);
  char l[48];
  for (;;) {
    if (sel < top) top = sel;
    if (sel >= top + VIS) top = sel - VIS + 1;
    REG_DISPCNT = DCNT_MODE0 | DCNT_BG0;
    tte_erase_screen();
    tte_set_pos(8, 6);  tte_write("PLACES");
    tte_set_pos(8, 18); tte_write("Not reachable by pointing");
    for (int i = top; i < total && i < top + VIS; i++) {
      const char* nm = (i < n) ? map_places_get(g, i)->name : "SWITCH MAP VIEW";
      siprintf(l, "%c %s", (i == sel) ? '>' : ' ', nm);
      tte_set_pos(8, TOP_Y + (i - top) * ROW_H); tte_write(l);
    }
    /* B561-L2: the list now outgrows its 8 rows, so say when rows hide above / below. The
     * spots are free: rows end before x 170 and the note starts at y134. */
    if (top > 0)           { tte_set_pos(224, TOP_Y);                        tte_write("^"); }
    if (top + VIS < total) { tte_set_pos(224, TOP_Y + (VIS - 1) * ROW_H);     tte_write("v"); }
    /* The note belongs to the SELECTED row and lives on its own line: eight entries do not
     * fit two lines each, and a caption that moves with the cursor reads better anyway. */
    const char* nt = (sel < n) ? map_places_get(g, sel)->note : (viewlbl ? viewlbl : "next region view");
    siprintf(l, "  %s", nt);
    tte_set_pos(8, 134); tte_write(l);
    tte_set_pos(8, 146); tte_write("A go   B back");
    u16 k = s_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B);
    s_flush_keys();
    if (k & KEY_B) return -1;
    if (k & KEY_A) return sel;
    if (k & KEY_UP)   sel = (sel > 0) ? sel - 1 : total - 1;
    if (k & KEY_DOWN) sel = (sel + 1) % total;
  }
}

static bool map_switch(uint8_t ng, uint8_t nn, int nx, int ny) {
  MapViewState* v = &s_mv;
  RomMapHeader nh; RomLayout nl;

  rmbl_pause();
  bool ok = rom_map_header(v->rc, ng, nn, &nh)
         && rom_layout(v->rc, nh.layout, &nl)
         && mgfx_can_load(v->rc, &nl, APP_ARENA_BYTES);
  rmbl_resume();
  if (!ok) { snd_deny(); v->hud_dirty = true; return false; }

  bool same_ts = (nl.tileset_primary   == v->lay.tileset_primary &&
                  nl.tileset_secondary == v->lay.tileset_secondary);
  if (!same_ts) loading_frame(map_name(v->game, nh.mapsec));

  /* Nothing may run between pause and resume — no vsync, no sound, no rumble: the motor is
   * a cart-bus write and the cart window is gone mid-transfer. log_line is RAM-buffered and
   * therefore safe to call after. */
  rmbl_pause();
  ok = mgfx_load(&gfx, &mr, v->rc, &nl, nh.connections, nh.events, v->arena, APP_ARENA_BYTES);
  rmbl_resume();
  log_line("map: -> %u.%u @(%d,%d) ts%c arena2 %lu/%lu mt-miss %lu cbb2 %lu %s",
           ng, nn, nx, ny, same_ts ? '=' : '!',
           (unsigned long)mgfx_arena_phase2(), (unsigned long)APP_ARENA_BYTES,
           (unsigned long)mgfx_mt_misses(), (unsigned long)mgfx_cbb2_bad(),
           ok ? "OK" : "FAILED");
  if (!ok) { v->fatal = true; return false; }   /* previous map is gone; leave the view */

  v->group = ng; v->num = nn; v->hdr = nh; v->lay = nl;
  v->gh_w = 0;                       /* the reload took the carried piece's picture with it */
  /* A NEGATIVE coordinate means "centre me": the region map names a PLACE, not a tile,
   * so zooming into a section should land in the middle of it rather than in its
   * top-left corner (which is usually out-of-bounds scenery). */
  v->cx = (nx < 0) ? (v->lay.width  / 2) : nx;
  v->cy = (ny < 0) ? (v->lay.height / 2) : ny;
  if (v->cx < 0) v->cx = 0;
  if (v->cx >= v->lay.width)  v->cx = v->lay.width  - 1;
  if (v->cy < 0) v->cy = 0;
  if (v->cy >= v->lay.height) v->cy = v->lay.height - 1;
  v->hold = 0;                       /* or a still-held D-pad re-crosses the seam */
  v->repairs_map = 0;                /* the per-map repair budget is per LOAD */
  /* NPCs are per-map and npc_gfx walks the ROM, so this belongs in the same paused window
   * as the load, not in the render loop. */
  rmbl_pause();
  moam_load_map(v->rc, nh.events, v->sb1, v->game);
  scan_secret_bases(nh.events);        /* patches g.blocks, so BEFORE the ring fill */
  apply_base_decor();                  /* ditto — the interior template is only half the room */
  /* Both of those DELIBERATELY rewrite blockdata that mgfx_load already fingerprinted, so the
   * integrity checker would report the map as corrupting itself, repair it (which re-applies
   * the same patches), and eventually give up with "DISPLAY UNSTABLE". Re-baseline here: this
   * is the last point at which the blockdata is intentionally changed. */
  mgfx_fp_capture(&gfx, &mr, v->arena);
  rmbl_resume();
  v->in_base = (ng == SB_INTERIOR_GROUP);
  if (ng != SB_INTERIOR_GROUP) v->base_id = 0;
  gfx.ring_valid = false;
  camera_refresh();
  if (v->zoom == 0) mgfx_z0_show();
  player_visibility();
  v->hud_dirty = true;
  return true;
}

/* The player's OWN overworld sprite id.
 *   RSE  : Brendan 0 / May   89
 *   FRLG : Red     0 / Green  7
 * playerGender is SaveBlock2 byte 8 in every Gen-3 game (0 = male, 1 = female).
 * This used to pass 8 for "female", which is not a player sprite in ANY of these games —
 * it is a generic girl NPC, which is exactly what showed up on screen. The ids are far
 * apart and per-family, so they have to be a table, not an arithmetic guess. */
static uint16_t player_gfx_id(PkGame game, const uint8_t* sb2) {
  bool female = (sb2 && sb2[8] != 0);
  if (game == PK_FRLG) return female ? 7u : 0u;
  return female ? 89u : 0u;
}

/* The character is only ON the currently loaded map when that map IS their map. Their
 * stored position is map-LOCAL and carries no map identity, so without this gate walking
 * across a seam draws them again at the same local cell on every neighbour — Guy saw the
 * character "reappear again and again" while panning left. While CARRYING they ride the
 * cursor and are legitimately on whatever map you are looking at. */
static void player_visibility(void) {
  MapViewState* v = &s_mv;
  moam_player_visible(v->carrying ||
                      (v->group == v->home_group && v->num == v->home_num));
}

/* moam_init() resets the whole sprite layer INCLUDING the player slot, and map_switch only
 * reloads the NPCs — so every moam_init() must be paired with a set_player or the character
 * silently disappears for the rest of the session (QA pass 2, defect 1: the sprite vanished
 * after any region-map visit and grab then drew a dot with no sweat). Doing both here makes
 * the pairing impossible to forget. Both calls read the ROM, so callers must be paused. */
static void sprites_rearm(void) {
  MapViewState* v = &s_mv;
  moam_init(v->rc);
  moam_set_player(v->rc, player_gfx_id(v->game, v->sb2), v->home_x, v->home_y);
}

/* Find the secret-base entrances on the freshly loaded map, mark the occupied ones OPEN in
 * the blockdata, and remember them for the HUD and for START.
 *
 * Opening the tile is exactly what the game does at map load
 * (SetOccupiedSecretBaseEntranceMetatiles) — a base you have registered shows a tunnel
 * mouth in the shrub/tree/cave instead of a plain tile. Patching g.blocks is the same
 * mechanism, so the render is byte-identical to the game's. */
static void scan_secret_bases(uint32_t events_addr) {
  MapViewState* v = &s_mv;
  s_ent_n = 0;
  if (!sbmap_supported((int)v->game)) return;

  RomMapEvents ev;
  if (!rom_map_events(v->rc, events_addr, &ev) || !ev.bg_count) return;

  /* The save's registry: slot 0 is the player's own base, 1..19 are friends'.
   * Read the two fields we need straight out of the 160-byte records rather than calling
   * sb_read_all — that fills a 20-entry SbRecord[] carrying six-Pokemon parties, about
   * 3 KB of EWRAM, to answer "is this door occupied and whose is it". EWRAM has ~5 KB
   * spare in total, so the full struct is not affordable here. Offsets per
   * gen3_secretbase.h: id @0x00, trainerName[7] @0x02 (Gen-3 encoded). */
  const uint8_t* regs = 0;
  uint32_t off = gen3_secret_base_offset(v->game == PK_EMERALD ? G3_VER_EMERALD : G3_VER_RS);
  if (v->sb1) regs = v->sb1 + off;

  for (int i = 0; i < ev.bg_count && s_ent_n < SB_MAX_ENTRANCE; i++) {
    RomBgEvent bg;
    if (!rom_bg_event(v->rc, &ev, i, &bg)) continue;
    if (bg.kind != ROM_BG_SECRET_BASE) continue;
    SbEnt* e = &s_ent[s_ent_n];
    e->x = bg.x; e->y = bg.y; e->id = (uint8_t)bg.param;
    e->occupied = false; e->owner[0] = 0;
    if (regs && e->id) {
      for (int r = 0; r < SB_COUNT; r++) {
        const uint8_t* rec = regs + (uint32_t)r * SB_RECORD;
        if (rec[0x00] != e->id) continue;
        e->occupied = true;
        int oc = 0;
        for (; oc < 7; oc++) {
          char ch = gen3_decode_char(rec[0x02 + oc]);
          if (!ch) break;
          e->owner[oc] = ch;
        }
        e->owner[oc] = 0;
        break;
      }
    }
    /* Open the door for a base that exists. Vacant entrances stay shut, as in the game. */
    if (e->occupied &&
        (unsigned)e->x < (unsigned)v->lay.width && (unsigned)e->y < (unsigned)v->lay.height) {
      uint32_t idx = (uint32_t)e->y * (uint32_t)v->lay.width + (uint32_t)e->x;
      uint16_t cell = gfx.blocks[idx];
      uint16_t open = sbmap_open_metatile(ROM_CELL_METATILE(cell));
      if (open) gfx.blocks[idx] = (uint16_t)((cell & ~0x03FFu) | open);
    }
    s_ent_n++;
  }
  if (s_ent_n) log_line("map: %d secret-base entrance(s)", s_ent_n);
}

static const SbEnt* sb_entrance_at(int x, int y) {
  for (int i = 0; i < s_ent_n; i++) if (s_ent[i].x == x && s_ent[i].y == y) return &s_ent[i];
  return 0;
}

/* The blockdata cell under the cursor. The cursor is always inside the current map (it
 * switches maps the instant it would leave), so this never needs the off-map path. */
static uint16_t cell_here(int x, int y) {
  if ((unsigned)x < (unsigned)s_mv.lay.width && (unsigned)y < (unsigned)s_mv.lay.height)
    return gfx.blocks[(uint32_t)y * (uint32_t)s_mv.lay.width + (uint32_t)x];
  return 0;
}

/* A DYNAMIC warp (mapNum 0x7F) has no destination in the ROM at all — the game picks one
 * at runtime from state a viewer does not have. That is not a rare curiosity: MEASURED
 * 32 Emerald / 30 Ruby / 9 FireRed maps have NO connections and ONLY dynamic warps, and
 * FireRed's own test save starts on one. With no back-stack key by design, such a room
 * would be a dead end you can only leave by quitting the whole screen.
 *
 * The save already knows the answer. `escapeWarp` (SaveBlock1+0x24) is where Dig and an
 * Escape Rope drop you — i.e. the game's own "get me out of here" destination, kept
 * current by the game itself. Offering it turns a dead end into the exit the player would
 * actually have taken. Read-only: we follow it, we never write it. */
static bool escape_warp_of(const uint8_t* sb1, uint8_t* g, uint8_t* n, int* x, int* y) {
  if (!sb1) return false;
  const uint8_t* w = sb1 + G3W_ESCAPE_OFF;
  int8_t  eg = (int8_t)w[0], en = (int8_t)w[1];
  int16_t ex = (int16_t)(w[4] | (w[5] << 8));
  int16_t ey = (int16_t)(w[6] | (w[7] << 8));
  if (eg < 0 || en < 0) return false;           /* never set on a fresh save */
  *g = (uint8_t)eg; *n = (uint8_t)en; *x = ex; *y = ey;
  return true;
}

/* The warp under the cursor, or NULL. First match wins, matching GetWarpEventAtPosition's
 * ascending scan (measured: no real map has two warps on one tile). Deliberately NOT
 * filtered by metatile behaviour — MEASURED 120 Emerald / 118 Ruby / 263 FireRed warps sit
 * on non-trigger tiles because they are arrival-only landing spots, and hiding those would
 * make rooms look like dead ends. */
static const RomWarp* warp_at(int x, int y) {
  for (int i = 0; i < gfx.warp_n; i++)
    if (gfx.warps[i].x == x && gfx.warps[i].y == y) return &gfx.warps[i];
  return 0;
}

/* The map's DIVE or EMERGE connection, if it has one.
 *
 * Diving is not a warp and not a normal connection: it is a whole-map link recorded as a
 * connection with direction 5 (down, to the underwater map) or 6 (up, back to the surface).
 * The destination keeps the SAME coordinates — that is what makes the two maps feel like one
 * place seen from two depths — so unlike a warp there is no landing tile to look up.
 *
 * Offered anywhere on the map rather than only on deep-water tiles. This viewer already lets
 * you stand on unwalkable ground on purpose, and the destination is equally real from any
 * cell; requiring the exact dive-capable behaviour would just make the feature hard to find. */
static bool dive_conn(uint8_t dir, uint8_t* g, uint8_t* n) {
  MapViewState* v = &s_mv;
  if (!v->hdr.connections) return false;
  int cnt = rom_connection_count(v->rc, v->hdr.connections);
  for (int i = 0; i < cnt; i++) {
    RomConnection c;
    if (!rom_connection(v->rc, v->hdr.connections, i, &c)) break;
    if (c.direction != dir) continue;
    *g = c.group; *n = c.num;
    return true;
  }
  return false;
}

/* A dialog that NEVER LEAVES MODE 0.
 *
 * The obvious implementation — mgfx_exit() to Mode 3, draw a ui_panel, mgfx_enter() back —
 * is actively destructive here. In Mode 3 the bitmap framebuffer occupies
 * 0x06000000..0x06012BFF, which IS the map's tileset char data. So a Mode-3 dialog (a) is
 * drawn on top of the tileset rendered as pixels, which QA correctly reported as
 * "confetti", and (b) OVERWRITES the tiles, so returning to the map needs a full SD
 * reload that the old dialog_back() never did.
 *
 * Instead: switch the map layers off and draw with the HUD's own tte context. BG0 lives in
 * CBB3 + SBB31 and uses palette bank 15, none of which a map load ever writes, so the text
 * is guaranteed legible and nothing in VRAM is harmed. Cost: no SD access, no reload. */
static u16 map_dialog(const char* title, const char* l1, const char* l2,
                      const char* prompt, u16 mask) {
  REG_DISPCNT = DCNT_MODE0 | DCNT_BG0;          /* map hidden; backdrop is black */
  tte_erase_screen();
  tte_set_pos(8, 46);  tte_write(title);
  if (l1) { tte_set_pos(8, 66); tte_write(l1); }
  if (l2) { tte_set_pos(8, 78); tte_write(l2); }
  tte_set_pos(8, 108); tte_write(prompt ? prompt : "A ok");
  u16 k = s_wait(mask);
  s_flush_keys();
  s_mv.hud_dirty = true;                        /* the HUD text was erased */
  return k;
}

/* A paged text page for NPC dialog. map_dialog's two fixed lines cannot hold a real Gen-3
 * message: the decoder emits its own newlines and the longest Emerald line runs past 40
 * characters. Same Mode-0 discipline as map_dialog — the map layers go off, BG0's tte draws,
 * nothing in VRAM is touched, so there is no reload afterwards.
 *
 * Wraps on spaces at COLS characters and pages at ROWS lines. Word-wrapping rather than
 * hard-cutting matters here because the source text is prose the user is meant to read. */
static void map_text_page(const char* title, const char* body) {
  enum { COLS = 28, ROWS = 9 };
  char line[COLS + 1];
  const char* p = body;

  for (;;) {
    REG_DISPCNT = DCNT_MODE0 | DCNT_BG0;
    tte_erase_screen();
    tte_set_pos(4, 8); tte_write(title);

    int row = 0;
    const char* page_end = p;
    while (row < ROWS && *page_end) {
      /* One display line: up to COLS chars, broken at the last space that fits, or at an
       * embedded newline, whichever comes first. */
      const char* q = page_end;
      int take = 0, brk = -1;
      while (take < COLS && q[take] && q[take] != '\n') {
        if (q[take] == ' ') brk = take;
        take++;
      }
      if (q[take] == '\n') {
        /* keep `take` — the newline itself is consumed below */
      } else if (q[take] && brk > 0) {
        take = brk;                      /* back up to the space so a word is not split */
      }
      int i = 0;
      for (; i < take; i++) line[i] = q[i];
      line[i] = 0;
      tte_set_pos(4, 26 + row * 12); tte_write(line);
      page_end += take;
      while (*page_end == ' ') page_end++;
      if (*page_end == '\n') page_end++;
      row++;
    }

    bool more = (*page_end != 0);
    tte_set_pos(4, 146); tte_write(more ? "A more   B close" : "A/B close");
    u16 k = s_wait(KEY_A | KEY_B);
    s_flush_keys();
    if (!more || (k & KEY_B)) break;
    p = page_end;
  }
  s_mv.hud_dirty = true;
}

/* Put the map back after a dialog. No reload needed — nothing touched VRAM. */
static void dialog_done(void) {
  MapViewState* v = &s_mv;
  if (v->zoom == 0) mgfx_z0_show(); else mgfx_zoom_show(v->zoom, v->cx, v->cy);
  v->hud_dirty = true;
}

/* P450-S6: the visit's touched-flag mask lives in the map lists' borrow (rom_maplist.h ml_mask_*). NULL when the borrow is
 * not held (lists off): the old direct-commit paths then stay. */
static uint8_t* ml_mask_ptr(const MapViewState* v) {
  MlLayout L;
  if (!v->ml_buf || !ml_layout(v->rc, &L)) return 0;
  return v->ml_buf + L.off_touched;
}

/* P450 S6 HUD words: the list row of the person/trainer under the cursor, so the HUD says what the lists say (shown/hidden,
 * beaten/ready, story gate, game resets). 0 when the lists were never scanned this visit (the HUD then falls back to the flag
 * alone). A person matches by its flag (no ROM read); a trainer by its map position (rows carry the object index, not the
 * position), which costs a few bracketed ROM reads, only while the cursor is on a trainer. */
static const char* __attribute__((noinline)) hud_state_word(const RomObjectEvent* oe, bool trainer) {
  MapViewState* v = &s_mv;
  if (!v->ml_buf || !v->sb1 || !oe) return 0;
  const MlHeader* h = ml_header(v->ml_buf);
  if (!(h->magic == ML_MAGIC && h->scans > 0)) return 0;
  int nr = 0, nm = 0;
  const MlRow* rows = ml_rows(v->rc, v->ml_buf, &nr);
  const MlMap* maps = ml_maps(v->rc, v->ml_buf, &nm);
  if (!rows || !maps) return 0;
  int mi = -1;
  for (int i = 0; i < nm; i++) if (maps[i].group == v->group && maps[i].num == v->num) { mi = i; break; }
  if (mi < 0) return 0;
  int want = trainer ? ML_LIST_TRAINERS : ML_LIST_PEOPLE;
  for (int i = 0; i < nr; i++) {
    const MlRow* r = &rows[i];
    if (r->map != mi || ML_ROW_LIST(r) != want) continue;
    const bool gift = !trainer && oe->flag_id == 0 && ML_ROW_CLASS(r) == ML_C_GIFT;   /* B509: a daily giver has no hide flag; its row is found by position */
    if (!trainer && !gift && r->flag != oe->flag_id) continue;
    if (trainer || gift) {
      int px = -1, py = -1;
      rmbl_pause();
      bool ok = ml_row_xy(v->rc, &maps[mi], r, &px, &py);
      rmbl_resume();
      if (!ok || px != oe->x || py != oe->y) continue;
    }
    if (gift) return pk_flag_get(v->sb1, v->game, r->flag) ? PDNA_ML_S_GIVEN_HUD : PDNA_ML_S_READY;   /* "given today", not "hidden" (M5) */
    return ml_state_word(want, ML_ROW_CLASS(r), pk_flag_get(v->sb1, v->game, r->flag));
  }
  return (!trainer && oe->flag_id == 0) ? PDNA_A2_W_FIXED : 0;      /* B509: no hide flag and no gift: always here, never "hidden" */
}

/* B566 S2b: stage SaveBlock1 with the moved decorations. When the save stands inside an edited base, the Continue has
 * to draw the room again (sb_redraw_on_load) and, unless a warp is already armed, land on the same tile (SB_LAND_SAME;
 * otherwise the dolls and the own PC are invisible). false = nothing staged; the warp and SB2 are put back here. */
static bool __attribute__((noinline)) decor_stage(const char* name) {
  MapViewState* v = &s_mv;
  int slot = 0, x, y;
  for (; slot < SB_COUNT; slot++)
    if (((v->decor_slots >> slot) & 1u) && sb_me_in(v->sb1, v->sb2, v->game, slot, &x, &y)) break;
  if (slot == SB_COUNT) return app_hold_sb1(name);
  uint8_t snap[G3W_SNAPSHOT_SIZE];
  G3Warp w;
  g3warp_snapshot(v->sb1, v->sb2, snap);
  sb_redraw_on_load(v->sb1, v->game);
  if (sb_landing(v->sb1, v->sb2, v->game, slot, SB_EDITED, &w) != SB_LAND_SAME) return app_hold_sb1(name);
  if (g3warp_apply(v->sb1, v->sb2, v->game, &w) && app_hold_sb12(name)) return true;
  g3warp_restore(v->sb1, v->sb2, snap);
  return false;
}

/* Stage the visit's switches and moved decorations as ONE held step, iff there are any (a net-zero visit records
 * nothing). Called in Mode 3 (after mgfx_exit) at the map's exit and before a warp, so undoing the warp does not undo
 * them. A refusal flips every masked flag back and re-reads SaveBlock1 (the in-RAM block must agree with the card) and
 * says so. The exit save writes it: no write path here. */
static void map_flags_stage(void) {
  MapViewState* v = &s_mv;
  uint8_t* mask = ml_mask_ptr(v);                       /* NULL with the lists off: decorations still stage */
  const bool flags = mask && ml_mask_any(mask);
  if (!flags && !v->decor_dirty) return;
  bool ok;
  if (!v->decor_dirty) ok = v->sb1 && app_hold_sb1("Map flags");
  else ok = v->sb1 && decor_stage(flags ? "Map changes" : "Base decor");
  int undone = ok ? 0 : ml_mask_rollback(mask, v->sb1, v->game);
  if (!ok && v->decor_dirty) app_sb1_reload();
  log_line("map: stage flags=%d decor=%d -> %s", (int)flags, (int)v->decor_dirty, ok ? "OK" : "REFUSED");
  ml_mask_clear(mask);
  v->decor_dirty = false; v->decor_slots = 0;
  if (!ok) s_msg("NOT STAGED", UI_WARN, "Nothing was changed.", undone ? "The switches were undone." : 0);
}

/* P450-S6/S8: the ONE flag switch. Flips `flag` in the live SaveBlock1 and in the visit's mask; the save is staged once (map_flags_stage)
 * and written by the exit save. false (nothing changed) when there is no mask/save, the flag is outside the save, or the mask refuses. */
static bool map_flag_toggle(MapViewState* v, uint8_t* mask, uint16_t flag) {
  if (!mask || !v->sb1 || (int)flag >= pk_flags_count(v->game)) return false;
  bool was = pk_flag_get(v->sb1, v->game, flag);
  pk_flag_set(v->sb1, v->game, flag, !was);
  if (!ml_mask_flip(mask, flag)) { pk_flag_set(v->sb1, v->game, flag, was); return false; }
  return true;
}

/* P450-S8: START on a hidden item's marker. Omega only (app_can_edit); the same switch the lists' A runs, no dialog, no map rebuild (the marker
 * redraws from the save's flag on the next frame). */
static void hidden_item_switch(uint16_t flag) {
  MapViewState* v = &s_mv;
  uint8_t* mask = ml_mask_ptr(v);
  if (!app_can_edit()) {
    map_dialog("READ-ONLY", app_readonly_why(), "Cannot switch items.", "A ok", KEY_A | KEY_B);
    dialog_done();
    return;
  }
  if (!map_flag_toggle(v, mask, flag)) { snd_deny(); return; }
  log_line("maplist: hidden item flag %u -> %s on %u.%u", (unsigned)flag, pk_flag_get(v->sb1, v->game, flag) ? "set" : "clear", v->group, v->num);
  snd_ok();
  v->hud_dirty = true;
}

/* ---- B566 S2b: moving and placing decorations inside a base --------------- */

enum { SBREC_IDS = 0x12, SBREC_POS = 0x22 };    /* the record's two 16-byte arrays (gen3_sbdecor.h) */

/* The 160-byte record `slot` of this save's secret bases, or 0. */
static uint8_t* decor_rec_of(int slot) {
  MapViewState* v = &s_mv;
  if (slot < 0 || !v->sb1 || !sbmap_supported((int)v->game)) return 0;
  uint32_t off = gen3_secret_base_offset(v->game == PK_EMERALD ? G3_VER_EMERALD : G3_VER_RS);
  return off ? v->sb1 + off + (uint32_t)slot * SB_RECORD : 0;
}

static uint16_t room_cell(void* ctx, int x, int y) {
  MapViewState* v = ctx;
  const uint16_t m = ROM_CELL_METATILE(cell_here(x, y));
  RomMetatileAttr a;
  uint16_t b = rom_metatile_attr(v->rc, &v->lay, m, &a) ? (uint16_t)(a.behavior & 0xFF) : 0xFF;
  return m == 0x28C ? (uint16_t)(b | SBP_CELL_BROKEN_SAND) : b;
}

/* May decoration `id` stand at the cursor? The one being moved is already lifted out of the record. */
static SbpWhy __attribute__((noinline)) decor_try(const uint8_t* rec, uint8_t id) {
  MapViewState* v = &s_mv;
  SbpRoom r = { room_cell, v, v->lay.width, v->lay.height, -1, -1, -1, -1 };
  int x, y;
  if (sb_me_in(v->sb1, v->sb2, v->game, v->held_base, &x, &y)) { r.me_x = x; r.me_y = y; }
  for (y = 0; y < r.h; y++)                      /* the PC's own cell */
    for (x = 0; x < r.w; x++) {
      const uint16_t m = ROM_CELL_METATILE(cell_here(x, y));
      if (m == 0x220 || m == 0x221) { r.pc_x = x; r.pc_y = y; }
    }
  rmbl_pause();                                  /* the behaviours are ROM reads */
  SbpWhy why = sbp_can_place(&r, rec + SBREC_IDS, rec + SBREC_POS, id, v->cx, v->cy);
  rmbl_resume();
  return why;
}

/* The carried decoration, drawn where it fits. gfx.blocks is patched for the picture only: decor_ghost(false) puts the
 * cells back, and runs before anything reads the room again. */
static void __attribute__((noinline)) decor_ghost(bool on) {
  MapViewState* v = &s_mv;
  const bool was = v->gh_w != 0;
  for (int i = 0; i < v->gh_w * v->gh_h; i++)
    gfx.blocks[(v->gh_y + i / v->gh_w) * v->lay.width + v->gh_x + i % v->gh_w] = v->gh_cell[i];
  v->gh_w = 0;
  int w = 0, h = 0;
  on = on && v->held_id && sbp_perm(v->held_id) != SBP_PERM_SPRITE;
  if (on) {
    sbp_dims(v->held_id, &w, &h);
    uint8_t one[SBREC_POS + SBP_SLOTS];          /* a record that holds this one decoration */
    memset(one, 0, sizeof one);
    one[SBREC_IDS] = v->held_id;
    one[SBREC_POS] = (uint8_t)((v->cx << 4) | v->cy);
    v->gh_x = (uint8_t)v->cx; v->gh_y = (uint8_t)(v->cy - h + 1);
    v->gh_w = (uint8_t)w; v->gh_h = (uint8_t)h;
    for (int i = 0; i < w * h; i++) v->gh_cell[i] = cell_here(v->gh_x + i % w, v->gh_y + i / w);
    rmbl_pause();
    sbdecor_apply(v->rc, &v->lay, one, 0, gfx.blocks, 0);
    rmbl_resume();
  }
  if (!was && !on) return;
  mgfx_fp_capture(&gfx, &mr, v->arena);
  gfx.ring_valid = false;
  gfx.aff_valid = false;                         /* the zoomed-out picture is kept apart from the ring */
  camera_refresh();
}

/* NULL when the held decoration, with the dolls on it, fits at the cursor (and, with `write`, now stands there);
 * otherwise the words that say why not, and nothing is written. */
static const char* __attribute__((noinline)) decor_fit(bool write) {
  static const char* const kWhy[] = {
    0, PDNA_SBD_OFF_ROOM, PDNA_SBD_NOT_FLOOR, PDNA_SBD_NEED_WALL, PDNA_SBD_NEED_HOLDER, PDNA_SBD_TRAINER,
    PDNA_SBD_PC, PDNA_SBD_ME, PDNA_SBD_TAKEN, PDNA_SBD_FULL16, PDNA_SBD_DOLLS_FULL, PDNA_SBD_OFF_ROOM
  };
  MapViewState* v = &s_mv;
  uint8_t* rec = decor_rec_of(v->held_base);
  if (!rec) return PDNA_SBD_OFF_ROOM;
  decor_ghost(false);                            /* judge the room, not the picture */
  const SbpWhy why = decor_try(rec, v->held_id);
  if (why != SBP_OK) return kWhy[why];
  uint8_t ids[SBP_SLOTS], pos[SBP_SLOTS], dp[SBP_SLOTS];
  memcpy(ids, rec + SBREC_IDS, sizeof ids);
  memcpy(pos, rec + SBREC_POS, sizeof pos);
  memcpy(dp, v->held_pos, sizeof dp);
  if (sbp_insert(ids, pos, v->held_id, v->cx, v->cy) < 0) return PDNA_SBD_FULL16;
  uint16_t dolls = 0;                            /* every lifted slot but the item itself */
  bool item = false;
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (!v->held_ids[i]) continue;
    if (!item && v->held_ids[i] == v->held_id && v->held_pos[i] == (uint8_t)((v->held_x << 4) | v->held_y)) item = true;
    else dolls |= (uint16_t)(1u << i);
  }
  if (dolls && !sbp_shift(dp, dolls, v->cx - v->held_x, v->cy - v->held_y)) return PDNA_SBD_DOLLS_FIT;
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (!((dolls >> i) & 1u)) continue;
    for (int k = 0; k < SBP_SLOTS; k++)
      if (ids[k] && sbp_perm(ids[k]) == SBP_PERM_SPRITE && pos[k] == dp[i]) return PDNA_SBD_DOLLS_FIT;
    if (sbp_insert(ids, pos, v->held_ids[i], dp[i] >> 4, dp[i] & 15) < 0) return PDNA_SBD_FULL16;
  }
  if (write) {
    memcpy(rec + SBREC_IDS, ids, sizeof ids);
    memcpy(rec + SBREC_POS, pos, sizeof pos);
  }
  return 0;
}

/* The hand lets go without placing: what was lifted goes back into its own slots, byte for byte. Harmless when the
 * hand is empty. */
static void decor_put_back(void) {
  MapViewState* v = &s_mv;
  if (!v->held_id) return;
  uint8_t* rec = decor_rec_of(v->held_base);
  if (rec)
    for (int i = 0; i < SBP_SLOTS; i++)
      if (v->held_ids[i]) { rec[SBREC_IDS + i] = v->held_ids[i]; rec[SBREC_POS + i] = v->held_pos[i]; }
  v->held_id = 0;
}

/* Draw the room again from the record. If the map cannot be drawn the view ends, with nothing left in the hand. */
static void decor_repaint(void) {
  MapViewState* v = &s_mv;
  if (!map_switch(v->group, v->num, v->cx, v->cy)) { decor_put_back(); v->fatal = true; }
}

static void decor_changed(void) {
  s_mv.decor_dirty = true;
  s_mv.decor_slots |= 1u << s_mv.held_base;
}

static void decor_drop(void) {
  MapViewState* v = &s_mv;
  if (!v->held_new && v->cx == v->held_x && v->cy == v->held_y) {   /* where it stood: nothing changed */
    decor_put_back(); snd_ok(); decor_repaint();
    return;
  }
  if (decor_fit(true)) { snd_deny(); v->hud_dirty = true; return; }   /* the HUD keeps the reason */
  decor_changed();
  v->held_id = 0;
  snd_ok();
  decor_repaint();
}

/* B: a moved one returns to where it stood; a new one just leaves the hand. */
static void decor_cancel(void) {
  snd_back();
  decor_put_back();
  decor_repaint();
}

/* SELECT: put it away. A moved one stays out of the record (with its dolls); a new one was never in it. */
static void decor_stow(void) {
  MapViewState* v = &s_mv;
  if (v->held_new) { decor_cancel(); return; }
  decor_changed();
  v->held_id = 0;
  decor_ghost(false);
  snd_ok();
  v->hud_dirty = true;
}

static void decor_pick_up(int slot) {
  MapViewState* v = &s_mv;
  uint8_t* rec = decor_rec_of(v->base_slot);
  uint8_t* ids = rec + SBREC_IDS;
  uint8_t* pos = rec + SBREC_POS;
  const uint16_t mask = (uint16_t)((1u << slot) | sbp_dolls_on(ids, pos, slot));
  for (int i = 0; i < SBP_SLOTS; i++) {
    v->held_ids[i] = ((mask >> i) & 1u) ? ids[i] : 0;
    v->held_pos[i] = ((mask >> i) & 1u) ? pos[i] : 0;
  }
  v->held_id = ids[slot];
  v->held_x = (int8_t)(pos[slot] >> 4);
  v->held_y = (int8_t)(pos[slot] & 15);
  v->held_base = v->base_slot;
  v->held_new = false;
  sbp_remove(ids, pos, mask);
  snd_ok();
  decor_repaint();
}

/* The picker (Mode 3), then back to the room with the choice in the hand. */
static void decor_choose(void) {
  MapViewState* v = &s_mv;
  mgfx_exit();
  const int id = decor_pick(v->sb1, v->game, v->rc, v->base_slot != 0);
  mgfx_enter();
  rmbl_pause(); sprites_rearm(); rmbl_resume();
  s_flush_keys();
  if (!map_switch(v->group, v->num, v->cx, v->cy)) { v->fatal = true; return; }
  if (!id) return;
  memset(v->held_ids, 0, sizeof v->held_ids);
  memset(v->held_pos, 0, sizeof v->held_pos);
  v->held_id = (uint8_t)id;
  v->held_base = v->base_slot;
  v->held_new = true;
}

/* A on a tile of a base room with nothing in either hand: pick up what is there, else choose a new one. */
static void __attribute__((noinline)) decor_a(void) {
  MapViewState* v = &s_mv;
  if (!app_can_edit()) {
    map_dialog(PDNA_SBD_RO_TITLE, app_readonly_why(), PDNA_SBD_RO_L2, "A ok", KEY_A | KEY_B);
    dialog_done();
    return;
  }
  const uint8_t* rec = decor_rec_of(v->base_slot);
  if (!rec) {
    map_dialog(PDNA_SBD_DLG_TITLE, PDNA_SBD_WHICH_L1, PDNA_SBD_WHICH_L2, "A ok", KEY_A | KEY_B);
    dialog_done();
    return;
  }
  const int slot = sbp_at(rec + SBREC_IDS, rec + SBREC_POS, v->cx, v->cy);
  if (slot >= 0) { decor_pick_up(slot); return; }
  int used = 0;
  for (int i = 0; i < SBP_SLOTS; i++) used += rec[SBREC_IDS + i] != 0;
  if (used >= SBP_SLOTS) {
    map_dialog(PDNA_SBD_DLG_TITLE, PDNA_SBD_FULL16, 0, "A ok", KEY_A | KEY_B);
    dialog_done();
    return;
  }
  decor_choose();
}

/* The HUD's copy of a decoration's name: the ROM is read only when the id changes. */
static const char* decor_hud_name(uint8_t id) {
  MapViewState* v = &s_mv;
  if (v->hov_id != id) {
    rmbl_pause(); decor_name(v->rc, id, v->hov_name); rmbl_resume();
    v->hov_id = id;
  }
  return v->hov_name;
}

/* Ask, then write. Returns true if the placement was committed.
 *
 * WHAT THIS WRITES, and why it is the safe mechanism: g3warp_apply touches exactly 8 bytes
 * of SaveBlock1 (continueGameWarp) plus one bit in SaveBlock2 — NOT `pos`/`location`. On
 * Continue the game boots the map as it was saved (self-consistent, because nothing about
 * it changed) and then runs its own warp code, which rewrites location/pos/mapLayoutId/
 * weather/music/flash and respawns the destination's object events. That is literally the
 * path retail Emerald uses to pull the player out of a link room. Patching `pos` directly
 * instead would require keeping five interdependent fields consistent and would let
 * LoadSavedMapView blit past the end of its own buffer on a smaller destination map. */
static bool do_drop(void) {
  MapViewState* v = &s_mv;
  char l1[40], l2[40];

  if (!app_can_edit()) {
    map_dialog("READ-ONLY", app_readonly_why(), "Cannot place here.", "A ok",
               KEY_A | KEY_B);
    dialog_done();
    return false;
  }

  G3MapBounds b = { v->group, v->num, (uint16_t)v->lay.width, (uint16_t)v->lay.height, true };
  G3Warp w; memset(&w, 0, sizeof w);
  w.group = v->group; w.num = v->num;
  w.x = (int16_t)v->cx; w.y = (int16_t)v->cy;

  int chk = g3warp_check(&b, &w);
  if (chk == G3W_BAD_MAP || chk == G3W_OUT_OF_BOUNDS) {
    map_dialog("CANNOT PLACE", "That spot is outside", "the map.", "A ok", KEY_A | KEY_B);
    dialog_done();
    return false;
  }

  /* Guy asked for unwalkable spots to be allowed, "but be warned" — so warn, do not block.
   * Collision != 0 means the game will not let you walk OFF this tile normally; you can
   * still Fly/Dig/Teleport out, which is why this is a warning and not a refusal. */
  uint16_t cell = cell_here(v->cx, v->cy);
  bool blocked = (ROM_CELL_COLLISION(cell) != 0);
  bool risky   = g3warp_risky_map(v->game, v->group, v->num) || (chk == G3W_RISKY_MAP);

  const char* nm = map_name(v->game, v->hdr.mapsec);
  siprintf(l1, "%.16s (%d,%d)", nm ? nm : "?", v->cx, v->cy);
  /* Only ever a WARNING line here — never repeat the key prompt, which the dialog draws
   * itself. Guy asked to be allowed onto unwalkable tiles "but be warned", so this is the
   * warning, not a refusal. */
  if      (blocked && risky) siprintf(l2, "BLOCKED tile + odd map!");
  else if (blocked)          siprintf(l2, "Tile is NOT walkable!");
  else if (risky)            siprintf(l2, "Odd map - may not load.");
  else                       l2[0] = 0;

  u16 k = map_dialog("PLACE CHARACTER HERE?", l1, l2[0] ? l2 : 0,
                     "A place   B cancel", KEY_A | KEY_B);
  if (!(k & KEY_A)) { dialog_done(); return false; }

  /* One snapshot per visit, taken before the FIRST write, so undo always returns to where
   * the character actually was rather than to the previous experiment. */
  if (!v->have_snap) { g3warp_snapshot(v->sb1, v->sb2, v->snap); v->have_snap = true; }

  /* LEAVE MODE 0 BEFORE COMMITTING. app_commit_sb12() draws its own progress and result
   * panels through the shared Mode-3 UI (busy_panel / grow_in / msg_wait -> ui_clear ->
   * m3_fill), and in Mode 3 that framebuffer IS the tileset char VRAM plus the HUD font
   * charblock. Running it while still in Mode 0 destroyed CBB0/CBB1/CBB3 and turned the
   * whole screen into opaque noise — including the "do not power off" and "SAVED" panels,
   * so a FAILED flash write would have been invisible too (QA pass 2, defect 2).
   * Mode 3 is where those panels belong; the map is rebuilt afterwards. */
  mgfx_exit();
  map_flags_stage();                            /* P450-S6: the visit's switches first, as their own step */
  bool ok = g3warp_apply(v->sb1, v->sb2, v->game, &w) && app_hold_sb12("Map warp");   /* #234 s2: staged; the exit save writes it */
  log_line("map: place %u.%u (%d,%d) blocked=%d risky=%d -> %s",
           v->group, v->num, v->cx, v->cy, (int)blocked, (int)risky, ok ? "OK" : "FAILED");
  if (ok) {
    v->placed = true;
    v->home_group = v->group; v->home_num = v->num;
    v->home_x = v->cx; v->home_y = v->cy;
    /* This visit shows the character at the new spot (home_*); a map opened again reads `pos`,
     * not the pending warp, so say that it starts at the old one. */
    s_msg("PLACED", UI_OK, PDNA_SBM_KEPT, PDNA_MAP_OLD_SPOT);
  } else {
    s_msg("NOT STAGED", UI_WARN, "Nothing was changed.", 0);
  }

  /* Mode 3 has eaten the tilesets and the arena is untouched but the screen is not, so the
   * map is rebuilt from scratch: re-enter Mode 0, re-arm the sprites, reload the map. */
  mgfx_enter();
  rmbl_pause(); sprites_rearm(); rmbl_resume();
  if (!map_switch(v->group, v->num, v->cx, v->cy)) v->fatal = true;
  return ok;
}

/* ---- B566 S3: move the own Secret Base to the vacant entrance under the cursor ------------------------------------ */

/* True when the move can be offered: not while the character is in the hand, a save that may be written, and a base to move. */
static bool base_move_can(void) {
  const uint8_t* own = decor_rec_of(0);
  return !s_mv.carrying && app_can_edit() && own && own[0];      /* id 0 = no base */
}

/* Every question before the move, all in Mode 0; nothing is changed here. true = go on (the caller runs base_move_do at
 * once, which leaves Mode 0); false = the map is back. */
static bool __attribute__((noinline)) base_move_ask(uint8_t id) {
  MapViewState* v = &s_mv;
  if (v->carrying || !app_can_edit() || !v->sb1) {
    snd_deny();
    map_dialog("NO BASE HERE", "Nobody has made a base", "at this spot.", "A ok", KEY_A | KEY_B);
    dialog_done();
    return false;
  }
  if (!base_move_can()) {
    snd_deny();
    map_dialog(PDNA_SBM_NOBASE, PDNA_SBM_NONE_L1, PDNA_SBM_NONE_L2, "A ok", KEY_A | KEY_B);
    dialog_done();
    return false;
  }
  G3Warp w;
  const SbLand land = sb_landing(v->sb1, v->sb2, v->game, 0, SB_GONE, &w);
  if (land == SB_LAND_STUCK) {
    snd_deny();
    map_dialog(PDNA_SBD_DLG_TITLE, PDNA_SB_STUCK, 0, "A ok", KEY_A | KEY_B);
    dialog_done();
    return false;
  }
  snd_ok();
  if (land == SB_LAND_DOOR &&
      !(map_dialog(PDNA_SBD_DLG_TITLE, PDNA_SBM_IN_L1, PDNA_SBM_IN_L2, PDNA_SBM_IN_ASK, KEY_A | KEY_B) & KEY_A)) {
    dialog_done();
    return false;
  }
  const uint8_t* own = decor_rec_of(0);
  bool decor = false;
  for (int i = 0; i < SB_DECOR; i++) decor = decor || own[SBREC_IDS + i];
  const bool same = sbmap_interior(own[0]) == sbmap_interior(id);
  const char* l1 = !decor ? 0 : same ? PDNA_SBM_SAME : PDNA_SBM_BAG_L1;
  const char* l2 = (decor && !same) ? PDNA_SBM_BAG_L2 : 0;
  if (!(map_dialog(PDNA_SBM_ASK, l1, l2, PDNA_SBM_GO, KEY_A | KEY_B) & KEY_A)) {
    dialog_done();
    return false;
  }
  return true;
}

/* The move, in do_drop's frame: Mode 3, the visit's switches first as their own step, then record 0, var 0x4026 and the
 * continue warp held as one step "Move base". The landing is read before anything changes. */
static void __attribute__((noinline)) base_move_do(uint8_t id) {
  MapViewState* v = &s_mv;
  G3Warp w;
  uint8_t snap[G3W_SNAPSHOT_SIZE];
  const SbLand land = sb_landing(v->sb1, v->sb2, v->game, 0, SB_GONE, &w);
  const uint32_t off = gen3_secret_base_offset(v->game == PK_EMERALD ? G3_VER_EMERALD : G3_VER_RS);

  mgfx_exit();
  map_flags_stage();
  g3warp_snapshot(v->sb1, v->sb2, snap);
  const bool warp = land == SB_LAND_SAME || land == SB_LAND_DOOR;
  const bool ok = sb_move_own(v->sb1, off, id, v->hdr.mapsec)
               && (!warp || g3warp_apply(v->sb1, v->sb2, v->game, &w))
               && app_hold_sb12("Move base");
  log_line("map: move base to id %u (%u.%u) land %d -> %s", id, v->group, v->num, (int)land, ok ? "OK" : "REFUSED");
  if (ok) {
    if (land == SB_LAND_DOOR) {                  /* the character now wakes up outside */
      v->home_group = w.group; v->home_num = w.num;
      v->home_x = w.x; v->home_y = w.y;
    }
    v->have_away = false;                        /* the remembered SELECT place may hold the old id */
    s_msg(PDNA_SBM_MOVED, UI_OK, PDNA_SBM_KEPT, 0);
  } else {
    g3warp_restore(v->sb1, v->sb2, snap);
    app_sb1_reload();
    s_msg("NOT STAGED", UI_WARN, "Nothing was changed.", 0);
  }

  mgfx_enter();
  rmbl_pause(); sprites_rearm(); rmbl_resume();
  if (!map_switch(v->group, v->num, v->cx, v->cy)) v->fatal = true;   /* the doors are drawn from the record */
}

/* Paint the owner's decorations onto a secret-base interior.
 *
 * A group-25 map in the ROM is a bare TEMPLATE — floor, walls, the PC. Everything that makes
 * it somebody's base lives in that owner's 160-byte save record, and the game composites it
 * into the block layout at load time. Rendering the template alone shows a room the player
 * has never seen, which is what Guy reported.
 *
 * Runs inside map_switch's paused window, right after scan_secret_bases and BEFORE the ring
 * fill, because it patches gfx.blocks[] and the tilemap is built from those.
 *
 * WHICH record: if the player walked in through a door, the BG event gave us the exact
 * secretBaseId, so the answer is exact. Otherwise (the save itself starts inside a base —
 * Guy's Emerald save does) it has to be inferred, and it can be genuinely ambiguous: several
 * secretBaseIds share one interior map. Guessing wrong would draw a stranger's furniture, so
 * an ambiguous match draws NOTHING and says so in the log. */
static void apply_base_decor(void) {
  MapViewState* v = &s_mv;
  v->base_slot = -1;
  if (v->group != SB_INTERIOR_GROUP || !v->sb1) return;

  uint32_t off = gen3_secret_base_offset(v->game == PK_EMERALD ? G3_VER_EMERALD : G3_VER_RS);
  if (!off) return;                                   /* FRLG has no secret bases at all */
  const uint8_t* regs = v->sb1 + off;
  const uint8_t* rec = 0;
  const char* how = "";
  int slot = -1;

  if (v->base_id && sbmap_interior(v->base_id) == (int)v->num) {
    /* Walked in through a door: the BG event handed us the exact secretBaseId. */
    for (int r = 0; r < SB_COUNT; r++)
      if (regs[(uint32_t)r * SB_RECORD] == v->base_id) {
        rec = regs + (uint32_t)r * SB_RECORD; slot = r; how = "door"; break;
      }
  } else {
    /* The save itself starts inside a base — Guy's Emerald save does. Ask the game: it
     * keeps the record INDEX in VAR_CURRENT_SECRET_BASE, and that is the same value
     * InitSecretBaseAppearance uses, so agreeing with it is exact rather than inferred. */
    int idx = sbmap_cur_base_index(v->sb1, v->game);
    if (idx >= 0) {
      const uint8_t* q = regs + (uint32_t)idx * SB_RECORD;
      if (q[0] && sbmap_interior(q[0]) == (int)v->num) { rec = q; slot = idx; how = "var"; }
    }
    if (!rec) {
      /* The var was stale or disagreed. Fall back to matching the interior — but only when
       * the answer is unique. secretBaseId/10 collapses 240 ids onto 24 rooms, so with a
       * full registry roughly half the records are ambiguous, and drawing a stranger's
       * furniture is worse than drawing none. */
      int hits = 0;
      for (int r = 0; r < SB_COUNT; r++) {
        const uint8_t* q = regs + (uint32_t)r * SB_RECORD;
        if (!q[0] || sbmap_interior(q[0]) != (int)v->num) continue;
        hits++; rec = q; slot = r;
      }
      if (hits != 1) {
        log_line("sbdecor: 25.%u ambiguous (%d records) - bare template", v->num, hits);
        return;
      }
      how = "match";
    }
  }
  if (!rec) { log_line("sbdecor: no record for base %u", v->base_id); return; }
  v->base_slot = (int8_t)slot;

  SbDecorStat st;
  bool ok = sbdecor_apply(v->rc, &v->lay, rec, slot, gfx.blocks, &st);

  /* The dolls. The ROM's 14 placeholders are junk wherever they sit, so they go regardless
   * of whether the real ones can be resolved — showing nothing is honest, showing the
   * template's is not. Then re-add the owner's, which sbdecor_sprites gates on the holder
   * metatile the pass above just painted. */
  int nsp = 0;
  if (ok) {
    SbDecorSprite sp[SBD_MAX_SPRITES];
    nsp = sbdecor_sprites(v->rc, &v->lay, rec, gfx.blocks, sp);
    moam_drop_gfx_range(240, 253);
    for (int i = 0; i < nsp; i++) moam_add_sprite(sp[i].gfx, sp[i].x, sp[i].y);
  }
  log_line("sbdecor: base %u slot %d (%s) on 25.%u -> %s placed %u sprite %u/%u bad %u",
           rec[0], slot, how, v->num, ok ? "ok" : "NO TABLE", st.placed, nsp, st.sprites, st.bad);
  v->decor_sprites = (uint8_t)nsp;
}

/* Put a collected item ball back on the ground.
 *
 * The whole edit is ONE BIT: the ball's own flag. The game spawns an item-ball object iff
 * its flag is clear and runs `finditem` when you press A on it, so clearing the flag hands
 * the item back exactly the way the game itself would — no bag write, no quantity to get
 * wrong, no way to exceed a stack limit. It also means the ball is re-collectable rather
 * than granted, which is what Guy asked for ("reactivate them").
 *
 * Only flags[] is touched, so this commits SB1 alone. Same Mode-0 rule as do_drop: leave
 * Mode 0 before app_commit_* draws its Mode-3 panels over the tileset VRAM. */
static bool restore_item_ball(const RomObjectEvent* o) {
  MapViewState* v = &s_mv;
  char l1[40];

  if (!app_can_edit()) {
    map_dialog("READ-ONLY", app_readonly_why(), "Cannot restore items.", "A ok",
               KEY_A | KEY_B);
    dialog_done();
    return false;
  }
  if (!o->flag_id || !v->sb1) { snd_deny(); return false; }

  /* SD I/O: the motor is a cart-bus write and this read walks the ROM off the card.
   * These two call sites were the only ROM reads on this screen outside the bracket. */
  rmbl_pause();
  uint16_t it = rom_script_item_ball(v->rc, o->script);
  rmbl_resume();
  const char* nm = it ? pk_item_name(it) : 0;
  siprintf(l1, "%.20s", nm ? nm : "This item");
  u16 k = map_dialog("PUT IT BACK?", l1, "It can be picked up again.",
                     "A restore   B cancel", KEY_A | KEY_B);
  if (!(k & KEY_A)) { dialog_done(); return false; }

  mgfx_exit();
  pk_flag_set(v->sb1, v->game, o->flag_id, false);
  uint8_t* vmask = ml_mask_ptr(v);                      /* P450-S6: with the lists' borrow held the restore joins the visit's mask */
  bool ok = vmask ? ml_mask_flip(vmask, o->flag_id) : app_hold_sb1("Restore item ball");   /* #234 s2: staged at the exit / the exit save writes it */
  log_line("map: restore ball flag %u item %u on %u.%u (%d,%d) -> %s",
           o->flag_id, it, v->group, v->num, o->x, o->y, ok ? "OK" : "FAILED");
  if (ok) s_msg("RESTORED", UI_OK, nm ? nm : "The item", "is back on the ground.");
  else {
    /* The write failed, so the save on the card is unchanged — but the in-RAM copy is not.
     * Put the bit back or the greyed ball would silently disagree with the card. */
    pk_flag_set(v->sb1, v->game, o->flag_id, true);
    s_msg("NOT STAGED", UI_WARN, "Nothing was changed.", 0);
  }

  mgfx_enter();
  rmbl_pause(); sprites_rearm(); rmbl_resume();
  if (!map_switch(v->group, v->num, v->cx, v->cy)) v->fatal = true;
  return ok;
}

/* What this NPC says, read live out of the ROM's own script bytecode.
 *
 * rom_script.h is explicit that this is a WALKER, not an interpreter: it cannot know which
 * branch the player's flags would take, so it reports how sure it is. Surface that honestly
 * — "SAYS" only when no conditional was passed, "MAY SAY" otherwise — because a confident
 * wrong line is worse than an admitted guess. */
static void show_npc_dialog(const RomObjectEvent* o) {
  MapViewState* v = &s_mv;
  char* const text = (char*)g_pdna_scratch;   /* shared with the parcel file image: never live together (pdna_scratch.h) */
  RomDialogRef ref;

  if (!o->script) {
    map_dialog("NO SCRIPT", "This one has nothing", "to say.", "A ok", KEY_A | KEY_B);
    dialog_done();
    return;
  }
  rmbl_pause();
  bool got = rom_script_find_dialog(v->rc, o->script, &ref);
  int n = got ? rom_text_decode(v->rc, ref.text_addr, text, PDNA_SCRATCH_SZ, 0) : -1;
  rmbl_resume();

  if (n <= 0) {
    map_dialog("NO DIALOG FOUND", "Its script does not lead", "to a plain text box.",
               "A ok", KEY_A | KEY_B);
    dialog_done();
    return;
  }
  map_text_page(ref.certainty == ROM_DLG_CERTAIN ? "SAYS" : "MAY SAY", text);
  dialog_done();
}

/* ---- P450-S5a: the whole-game lists (MAP-LISTS-DESIGN 2.6, 3, 4) ---------------------------------
 * The scanned rows live in the g_entries borrow that map_view takes right after the map loads (so a
 * failed load never holds it) and gives back after the loop. Nothing here writes the save or the card. */

/* The borrow, set up once per acquire. Zeroes what the scan no longer clears (the fastseek table, the
 * touched mask, the hidden-marker pool), decides whether the rows left by the last visit are still
 * ours (magic, ROM identity, and generation: only our own acquire happened since), and arms
 * fastseek on the ROM handle so the scan's backward seeks do not restart from cluster 0. A fused image
 * has no file: nothing to arm. Leaves v->ml_buf NULL (lists off, "START lists" hidden) when the ROM's
 * layout is unknown or the borrow is too small. */
static void ml_borrow_begin(MapViewState* v, uint8_t* buf) {
  MlLayout L;
  uint32_t need = ml_layout(v->rc, &L);
  if (!buf || !need || need > ML_BORROW_BYTES || L.off_window <= L.off_fastseek || L.off_overlay < L.off_touched) return;
  MlHeader* h = (MlHeader*)(void*)buf;
  uint16_t gen = app_box_swap_gen();
  bool same = h->magic == ML_MAGIC && h->scans > 0 && memcmp(h->code, v->rc->code, 4) == 0 &&
              h->rom_size == v->rc->size && h->rev == v->rc->version && (uint16_t)(h->gen + 1u) == gen;
  if (!same) memset(h, 0, sizeof *h);                       /* the first open scans */
  h->gen = gen;                                             /* rewritten at every acquire */
  memset(buf + L.off_fastseek, 0, L.off_window - L.off_fastseek);             /* fastseek.h rule 3 */
  memset(buf + L.off_touched, 0, L.off_overlay - L.off_touched);              /* touched mask + hidden pool, once */
  v->ml_buf = buf;
  if (L.off_overlay - L.off_hidden_pool >= MOAM_MARK_POOL_BYTES) moam_set_marker_pool(buf + L.off_hidden_pool);   /* P450-S8: the hidden-item markers' pool */
  if (s_rf.open) {
    rmbl_pause();
    int frags = fastseek_arm(&s_rf.f, (DWORD*)(void*)(buf + L.off_fastseek),
                             (L.off_window - L.off_fastseek) / 4u, "maplist rom");
    rmbl_resume();
    v->ml_armed = frags > 0;
    log_line("maplist: fastseek cluster %lu B frags %d %s  rows %s", (unsigned long)s_rf.f.obj.fs->csize * FF_MAX_SS,
             frags, frags > 0 ? "armed" : "UNARMED", same ? "reused" : "to scan");
  } else {
    log_line("maplist: fused image, no fastseek  rows %s", same ? "reused" : "to scan");
  }
}

/* What the Gen-3 ops carry (a stack local of map_open_lists). */
typedef struct {
  MapViewState* v;
  MlLayout      L;
  const MlRow*  rows;
  const MlMap*  maps;
  int           nrows, nmaps;
  RomScriptWin* win;
  uint16_t*     lrows;       /* list position -> row index (overlay part 1) */
  uint16_t*     idx;         /* pick_rows_ex's index buffer (overlay part 2) */
  uint8_t*      bm;          /* trainer-name search bitmap (the overlay's tseen part) */
  int           cap;         /* entries each of the two arrays can hold (ml_list_cap) */
  int           ln;
  int           this_map;    /* the map table index of the map the player is on, -1 if none */
  bool          trainers_ok;
  uint8_t*      mask;        /* P450-S6: the visit's touched-flag mask (borrow part, ML_MASK_BYTES) */
  bool          flipped;     /* a switch happened while these ops were up: the map's overlay is stale */
  int           nextras;     /* B509: this map's extra People rows (daily gifts, always-here objects) in the row tail, 0 when none */
} Ml3;

/* Called by the scan after every map, with the ROM unmapped-safe: the bracket is closed around the
 * draw (resume), the next map's reads are bracketed again (pause). Nothing renders mid-transfer. */
static void ml3_progress(int done, int total, void* vp) {
  (void)vp;
  if (done % 16 && done != total) return;   /* 518 maps: a repaint per map is caught half drawn */
  rmbl_resume();
  char l[48];
  siprintf(l, PDNA_ML_PROGRESS_FMT, done, total);
  ui_fill_rect(0, PDNA_ML_PROG_Y - 1, UI_SCR_W, 11, UI_BG);
  (void)ui_ptext_fit(PDNA_ML_TEXT_X, PDNA_ML_PROG_Y, PDNA_ML_TEXT_W, UI_TEXT, l);
  rmbl_pause();
}

static bool ml3_prepare(void* vc) {
  Ml3* c = (Ml3*)vc;
  MapViewState* v = c->v;
  uint8_t* buf = v->ml_buf;
  if (!buf) return false;
  const MlHeader* h = ml_header(buf);
  if (!(h->magic == ML_MAGIC && h->scans > 0)) {              /* no usable rows: scan */
    ui_clear();
    ui_text(4, 4, UI_TITLE, PDNA_ML_TITLE);
    ui_hline(0, 14, UI_SCR_W, UI_BORDER);
    MlStats st;
    rmbl_pause();
    int n = ml_scan_stats(v->rc, buf, ML_BORROW_BYTES, &st, ml3_progress, 0);
    rmbl_resume();
    if (n < 0) {
      log_line("maplist: scan FAILED (list full)");
      memset(buf, 0, sizeof(MlHeader));
      map_flags_stage();                                        /* P450 S-2: the visit's switches leave with their own step */
      v->ml_buf = 0; v->hud_dirty = true;                       /* no lists here: START stops offering them */
      s_msg("MAP LISTS", UI_WARN, "List full: too many", "entries in this ROM.");
      return false;
    }
    ((MlHeader*)(void*)buf)->gen = app_box_swap_gen();          /* the scan leaves gen 0 */
    log_line("maplist: scan %d rows  maps %u  objs-people %u text %u  trainers_ok %d", n, st.maps,
             st.people_objs, st.people_text, (int)ml_trainers_ok(buf));
  }
  c->rows = ml_rows(v->rc, buf, &c->nrows);
  c->maps = ml_maps(v->rc, buf, &c->nmaps);
  c->win = ml_window(v->rc, buf);
  c->trainers_ok = ml_trainers_ok(buf);
  if (!ml_layout(v->rc, &c->L) || !c->rows || !c->maps || !c->win) return false;
  c->lrows = (uint16_t*)(void*)(buf + c->L.off_events);
  c->cap = ml_list_cap(&c->L);
  c->idx = c->lrows + c->cap;
  c->bm = buf + c->L.off_tseen;
  c->mask = buf + c->L.off_touched;
  c->this_map = -1;
  for (int i = 0; i < c->nmaps; i++)
    if (c->maps[i].group == v->group && c->maps[i].num == v->num) { c->this_map = i; break; }
  c->nextras = 0;
  if (c->this_map >= 0) {                                       /* B509: this map's objects that the whole-game lists do not hold */
    int more = 0;
    rmbl_pause();
    int ne = ml_map_extras(v->rc, buf, c->this_map, &more);
    rmbl_resume();
    MlRow* tail = (MlRow*)(void*)c->rows + c->nrows;
    int kept = 0;
    for (int i = 0; i < ne; i++) {                              /* a gift the whole game already lists (same map, object and lock) is not listed twice; one object may hold several locks (B509-L4) */
      bool dup = false;
      for (int j = 0; j < c->nrows && !dup; j++)
        dup = c->rows[j].map == tail[i].map && c->rows[j].idx == tail[i].idx && c->rows[j].flag == tail[i].flag && ML_ROW_LIST(&c->rows[j]) == ML_LIST_PEOPLE;
      if (!dup) tail[kept++] = tail[i];
    }
    c->nextras = kept;
  }
  return c->cap > 0;
}

static int ml3_count(void* vc, int list) {
  const Ml3* c = (const Ml3*)vc;
  int n = 0;
  for (int i = 0; i < c->nrows; i++) if (ML_ROW_LIST(&c->rows[i]) == list) n++;
  return n;
}

/* taken / beaten / hidden: the row's own save flag is set (item taken, trainer beaten, person hidden). */
static int ml3_marked(void* vc, int list) {
  const Ml3* c = (const Ml3*)vc;
  int n = 0;
  for (int i = 0; i < c->nrows; i++)
    if (ML_ROW_LIST(&c->rows[i]) == list && pk_flag_get(c->v->sb1, c->v->game, c->rows[i].flag)) n++;
  return n;
}

static bool ml3_flag(void* vc, uint16_t flag) {
  const Ml3* c = (const Ml3*)vc;
  return pk_flag_get(c->v->sb1, c->v->game, flag);
}

static uint16_t* ml3_idx_buf(void* vc, int* cap) {
  Ml3* c = (Ml3*)vc;
  *cap = c->cap;
  return c->idx;
}

static const char* ml3_place(const Ml3* c, const MlRow* r) {
  return (r->map < c->nmaps) ? map_name(c->v->game, c->maps[r->map].section) : "";
}

/* The search's progress line, drawn between ROM brackets only (the caller has resumed). */
static void ml3_searching(int done, int total) {
  char l[32];
  siprintf(l, PDNA_ML_SEARCHING_FMT, done, total);
  ui_fill_rect(0, PDNA_ML_PROG_Y - 1, UI_SCR_W, 11, UI_BG);
  (void)ui_ptext_fit(PDNA_ML_TEXT_X, PDNA_ML_PROG_Y, PDNA_ML_TEXT_W, UI_TEXT, l);
}

#define ML_SEARCH_BRACKET 32   /* rows decoded per ROM bracket (MAP-LISTS-DESIGN 2.6) */

/* The name search over the filtered rows lrows[0..n): keeps the rows whose label or place contains `text`
 * (case-insensitive), in order, and returns how many. Trainers use one streamed pass over the trainer table
 * (the bitmap) plus the place; the other lists decode each row's label in 32-row brackets with the progress
 * line drawn between brackets. */
static int __attribute__((noinline)) ml3_search(Ml3* c, int list, int n, const char* text) {
  int kept = 0;
  bool bitmap = false;
  if (list == ML_LIST_TRAINERS && c->trainers_ok) {
    rmbl_pause();
    bitmap = ml_search_trainers(c->v->rc, c->win, text, c->bm, true) >= 0;
    rmbl_resume();
  }
  char name[48];
  for (int base = 0; base < n; base += ML_SEARCH_BRACKET) {
    int end = base + ML_SEARCH_BRACKET < n ? base + ML_SEARCH_BRACKET : n;
    if (n > ML_SEARCH_BRACKET) ml3_searching(base, n);
    rmbl_pause();
    for (int k = base; k < end; k++) {
      const MlRow* r = &c->rows[c->lrows[k]];
      const char* pn = ml3_place(c, r);
      bool hit = pn && ml_ci_contains(pn, text);
      if (!hit && bitmap) hit = (c->bm[r->id >> 3] >> (r->id & 7)) & 1;
      if (!hit && !bitmap) {
        name[0] = 0;
        if (ml_row_name(c->v->rc, c->win, r->map < c->nmaps ? &c->maps[r->map] : NULL, r, pn, c->trainers_ok, name, (int)sizeof name)) hit = ml_ci_contains(name, text);
      }
      if (hit) c->lrows[kept++] = c->lrows[k];     /* kept <= k: the compaction never overruns */
    }
    rmbl_resume();
  }
  return kept;
}

static int ml3_open_list(void* vc, int list, const MlFilter* f, const char* search) {
  Ml3* c = (Ml3*)vc;
  MlFilterEnv env = { ml3_flag, c };
  /* the extras (the row tail) belong to "this map" of the People list only: a whole-game list never sees them */
  const int total = c->nrows + ((f && f->where == ML_WHERE_MAP && list == ML_LIST_PEOPLE && c->this_map >= 0) ? c->nextras : 0);
  int n = ml_filter(c->rows, total, list, f, c->this_map, &env, c->lrows, c->cap);
  if (search && search[0] && n > 0) n = ml3_search(c, list, n, search);
  c->ln = n;
  return n;
}

static void ml3_row_text(void* vc, int list, int k, char* name, int ncap, char* place, int pcap, char* state, int scap) {
  Ml3* c = (Ml3*)vc;
  if (k < 0 || k >= c->ln) return;
  const MlRow* r = &c->rows[c->lrows[k]];
  const char* pn = ml3_place(c, r);
  if (pn && pcap > 0) { strncpy(place, pn, (size_t)pcap - 1); place[pcap - 1] = 0; }
  int cls = ML_ROW_CLASS(r);
  bool mark = cls == ML_C_STORY || cls == ML_C_GATED || cls == ML_C_OBJECT;
  char nb[48];
  rmbl_pause();
  bool ok = ml_row_name(c->v->rc, c->win, r->map < c->nmaps ? &c->maps[r->map] : NULL, r, "", c->trainers_ok, nb, (int)sizeof nb);   /* "person N": the place column names the map */
  rmbl_resume();
  if (!ok) strcpy(nb, "?");
  ml_fit_name(name, ncap, nb, mark);       /* bounded: nb is 48 B, name[] is ncap (review F1) */
  const char* sw = ml_state_word(list, cls, pk_flag_get(c->v->sb1, c->v->game, r->flag));
  if (scap > 0) {
    if (r->shared && cls != ML_C_GATED && cls != ML_C_TEMP && cls != ML_C_RESET) siprintf(state, "%s +%d", sw, (int)r->shared);   /* the fixed words are too wide for +N */
    else { strncpy(state, sw, (size_t)scap - 1); state[scap - 1] = 0; }
    state[scap - 1] = 0;
  }
}

/* Where the k-th row of the open list is: its map and entry cell (a ROM read, bracketed). false = unreadable. */
static bool ml3_target(Ml3* c, int k, uint8_t* g, uint8_t* n, int* x, int* y) {
  if (k < 0 || k >= c->ln) return false;
  const MlRow* r = &c->rows[c->lrows[k]];
  if (r->map >= c->nmaps) return false;
  int px = 0, py = 0;
  rmbl_pause();
  bool ok = ml_row_xy(c->v->rc, &c->maps[r->map], r, &px, &py);
  rmbl_resume();
  if (!ok) return false;
  *g = c->maps[r->map].group; *n = c->maps[r->map].num; *x = px; *y = py;
  return true;
}

/* START on a row: aim the map at its entry. The rebuild is map_open_lists' (the same map_switch discipline). */
static bool ml3_jump(void* vc, int list, int k) {
  Ml3* c = (Ml3*)vc;
  (void)list;
  uint8_t g = 0, n = 0; int x = 0, y = 0;
  if (!ml3_target(c, k, &g, &n, &x, &y)) return false;
  c->v->group = g; c->v->num = n;
  c->v->cx = x; c->v->cy = y;
  return true;
}

/* ---- P450-S6: the A switch. The flag flips in the live SaveBlock1 (v->sb1) and the same bit in the visit's mask; the
 * save is staged once, at the exit or before a warp (map_flags_stage), and written by the existing exit save. ---- */
static bool ml3_can_edit(void* vc) { (void)vc; return app_can_edit(); }
static const char* ml3_why(void* vc) { (void)vc; return app_readonly_why(); }

/* B509-L4: a GIFT row whose lock is not a daily flag is a one-time gift. What A does on it (a plain item, a Pokemon, or refused) is the
 * walk's verdict, read from the ROM on demand: here for the panel's word and again at the flip, never stored per row. */
static int __attribute__((noinline)) ml3_gift_kind(const Ml3* c, const MlRow* r) {
  if (ml_is_daily(c->v->rc->kind, r->flag)) return ML_SW_GIFT_DAILY;
  if (r->map >= c->nmaps) return ML_SW_NO_GIFT;
  rmbl_pause();
  int kind = rom_gift_row_kind(c->v->rc, c->win, c->maps[r->map].group, c->maps[r->map].num, r->idx, r->flag);
  rmbl_resume();
  return kind;
}

static int ml3_sw_kind(void* vc, int list, int k, int* shared) {
  const Ml3* c = (const Ml3*)vc;
  if (k < 0 || k >= c->ln || !shared) return -1;
  const MlRow* r = &c->rows[c->lrows[k]];
  *shared = (int)r->shared;
  if (list == ML_LIST_PEOPLE && ML_ROW_CLASS(r) == ML_C_GIFT) return ml3_gift_kind(c, r);
  return ml_sw_kind(list, ML_ROW_CLASS(r), pk_flag_get(c->v->sb1, c->v->game, r->flag));
}

static bool ml3_flip(void* vc, int list, int k) {
  Ml3* c = (Ml3*)vc;
  (void)list;
  if (!app_can_edit()) return false;                 /* M8: a read-only cart never flips, whatever the caller did before */
  if (k < 0 || k >= c->ln || !c->mask || !c->v->sb1) return false;
  const MlRow* r = &c->rows[c->lrows[k]];
  if (r->flag == ML_FIXED_FLAG || ML_ROW_CLASS(r) == ML_C_FIXED) return false;   /* B2: an always-here object has no flag to flip */
  if (list == ML_LIST_PEOPLE && ML_ROW_CLASS(r) == ML_C_GIFT && ml3_gift_kind(c, r) >= ML_SW_EXPLAIN_FROM) return false;   /* B509-L4: the one-time re-check at the flip: a refused gift never flips, whatever the caller did before */
  if (!map_flag_toggle(c->v, c->mask, r->flag)) return false;
  c->flipped = true;
  log_line("maplist: flip flag %u (%s) list %d row %d", (unsigned)r->flag, pk_flag_get(c->v->sb1, c->v->game, r->flag) ? "set" : "clear", list, k);
  return true;
}

static const MlOps k_ml3_ops = { ml3_prepare, ml3_count, ml3_marked, ml3_open_list, ml3_idx_buf, ml3_row_text, ml3_jump,
                                 ml3_can_edit, ml3_why, ml3_sw_kind, ml3_flip };

/* START on an empty tile (or START on the info page): the lists. Leaves Mode 0 first (the shared Mode-3
 * UI draws over the tileset VRAM, as restore_item_ball's panels do) and rebuilds the map after. */
static void __attribute__((noinline)) map_open_lists(void) {
  MapViewState* v = &s_mv;
  if (!v->ml_buf) { snd_deny(); return; }
  Ml3 c;
  memset(&c, 0, sizeof c);
  c.v = v;
  mgfx_exit();
  uint8_t og = v->group, on = v->num;          /* where we stand: the way back if a jump's rebuild fails (F12) */
  int ox = v->cx, oy = v->cy;
  bool ib = v->in_base;                        /* map_switch below re-derives it from the group: a plain exit keeps it */
  const uint8_t bid = v->base_id;
  bool jumped = maplist_open(&k_ml3_ops, &c);  /* a jump aims v->group/num/cx/cy; the rebuild below lands there */
  s_flush_keys();
  mgfx_enter();
  rmbl_pause(); sprites_rearm(); rmbl_resume();
  if (!map_switch(v->group, v->num, v->cx, v->cy)) {
    v->base_id = bid;
    if (!jumped || !map_switch(og, on, ox, oy)) v->fatal = true;   /* a bad jump target: back where we were */
    else v->in_base = ib;
  } else if (!jumped) v->in_base = ib;
  v->hud_dirty = true;
}

/* ---- P450-S5c: the see-through list panel over the map (MAP-LISTS-DESIGN 4b) ------------------------------------
 * The hooks maplist_panel() calls; its ctx is the Ml3 the ops use. The map stays loaded behind the panel. */
/* B509-L3 (A2): the panel's colour. BG0's text is one 4bpp font; ink = (palette bank, font copy). Bank 15 is the HUD's (white at 1); banks 13 and
 * 14 are free of tilesets but inside the palette fingerprint, so they are saved here, set, re-captured, and put back (and re-captured) at the
 * end. The second font copy (ink 2) lives at tile 128 of the HUD charblock, in the affine-map range that is idle while the panel forces zoom 0;
 * tile 95 (a blank glyph) is the round dot, in both copies. Mode 3 excursions (a search, the first scan) wipe VRAM, so mlp_back sets it up again. */
#define PNL_SBB      31                         /* map_gfx.c SBB_BG0_HUD (the HUD text map)                          */
#define PNL_CBB      3                          /* map_gfx.c CBB_HUD                                                  */
#define PNL_COPY0    128                        /* tile of the ink-2 font copy                                        */
#define PNL_DOT      95                         /* the dot's glyph (ASCII 0x7f)                                       */
typedef struct { u8 bank, set; } PnlInk;
static const PnlInk k_pnl_ink[MLF_COLORS] = { {15, 1}, {15, 2}, {14, 1}, {14, 2}, {13, 1}, {13, 2} };   /* white green amber red cyan grey */
#define PNL_RGB(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10)))    /* RGB15 is an inline function: not a constant initialiser */
static const u16 k_pnl_rgb[MLF_COLORS] = { PNL_RGB(31, 31, 31), PNL_RGB(12, 28, 12), PNL_RGB(31, 23, 3), PNL_RGB(31, 9, 8), PNL_RGB(8, 27, 31), PNL_RGB(20, 20, 22) };

/* `save` (5 entries) is filled on the first call of a panel and left alone (NULL) on a re-setup. */
static void mlp_ink_setup(u16* save) {
  if (save) { save[0] = pal_bg_mem[15 * 16 + 2]; save[1] = pal_bg_mem[14 * 16 + 1]; save[2] = pal_bg_mem[14 * 16 + 2];
              save[3] = pal_bg_mem[13 * 16 + 1]; save[4] = pal_bg_mem[13 * 16 + 2]; }
  for (int i = 1; i < MLF_COLORS; i++) pal_bg_mem[k_pnl_ink[i].bank * 16 + k_pnl_ink[i].set] = k_pnl_rgb[i];
  volatile u32* src = (volatile u32*)&tile_mem[PNL_CBB][0];
  volatile u32* dst = (volatile u32*)&tile_mem[PNL_CBB][PNL_COPY0];
  for (int i = 0; i < 96 * 8; i++) { u32 x = src[i]; dst[i] = ((x | (x >> 1) | (x >> 2) | (x >> 3)) & 0x11111111u) << 1; }
  static const u8 dot[8] = { 0, 0x1C, 0x3E, 0x3E, 0x3E, 0x1C, 0, 0 };   /* bit i = column i */
  for (int r = 0; r < 8; r++) {
    u32 w = 0;
    for (int b = 0; b < 8; b++) if (dot[r] >> b & 1) w |= 1u << (4 * b);
    ((volatile u32*)&tile_mem[PNL_CBB][PNL_DOT])[r] = w;
    ((volatile u32*)&tile_mem[PNL_CBB][PNL_COPY0 + PNL_DOT])[r] = w << 1;
  }
}

static void mlp_ink_restore(const u16* save) {
  pal_bg_mem[15 * 16 + 2] = save[0]; pal_bg_mem[14 * 16 + 1] = save[1]; pal_bg_mem[14 * 16 + 2] = save[2];
  pal_bg_mem[13 * 16 + 1] = save[3]; pal_bg_mem[13 * 16 + 2] = save[4];
  for (int r = 0; r < 8; r++) ((volatile u32*)&tile_mem[PNL_CBB][PNL_DOT])[r] = 0;
}

/* Gen 3's `put`: screen entries straight into the HUD text map (16-bit stores, never 8-bit into VRAM). */
static void mlp_put(void* vc, int cx, int cy, const char* s, int col) {
  (void)vc;
  if (col < 0 || col >= MLF_COLORS || cy < 0 || cy >= 20) return;
  const PnlInk ink = k_pnl_ink[col];
  for (int i = 0; s[i] && cx + i < 32; i++) {
    int ch = (u8)s[i];
    int t = ch == 0x7f ? PNL_DOT : (ch >= 32 && ch < 127 ? ch - 32 : '?' - 32);
    if (cx + i < 0) continue;
    se_mem[PNL_SBB][cy * 32 + cx + i] = (SCR_ENTRY)((t + (ink.set == 2 ? PNL_COPY0 : 0)) | (ink.bank << 12));
  }
}

/* The panel's windows: the HUD's dim over the 128 x 144 panel and the two legend lines (the bottom strip is the HUD's WIN1, narrowed to
 * lines 18 and 19 while the panel is up so the map shows between the rows and the legend). */
static void mlp_win(int mode) {
  mgfx_panel_win(mode);
  if (mode >= 1) REG_WININ &= ~(WIN_OBJ << 8);   /* a map sprite never paints over the list or its legend */
  if (mode == 1) {
    REG_WIN0H = (0 << 8) | PDNA_A2_DIM_W; REG_WIN0V = (0 << 8) | PDNA_A2_DIM_H;
    REG_WIN1V = (PDNA_A2_DIM_H << 8) | 160;
  } else REG_WIN1V = (128 << 8) | 160;            /* the HUD's bottom bar (map_gfx.c) */
}

static void mlp_frame(void* vc) {
  (void)vc;
  sprites_follow();
  moam_tick();
}

static const char* mlp_place(void* vc, int* x, int* y) {
  MapViewState* v = ((Ml3*)vc)->v;
  *x = v->cx; *y = v->cy;
  return map_name(v->game, v->hdr.mapsec);
}

/* -1 unreadable, 0 another map (nothing done), 1 done (load=false: the row is on the loaded map and the cursor is
 * there; load=true: the map was switched), -2 the old map is gone. */
static int mlp_follow(void* vc, int list, int k, bool load) {
  Ml3* c = (Ml3*)vc;
  MapViewState* v = c->v;
  uint8_t g = 0, n = 0; int x = 0, y = 0;
  (void)list;
  if (!ml3_target(c, k, &g, &n, &x, &y)) return -1;
  if (g == v->group && n == v->num) {
    v->cx = x; v->cy = y;
    if (v->cx < 0) v->cx = 0;
    if (v->cx >= v->lay.width)  v->cx = v->lay.width - 1;
    if (v->cy < 0) v->cy = 0;
    if (v->cy >= v->lay.height) v->cy = v->lay.height - 1;
    camera_refresh();
    return 1;
  }
  if (!load) return 0;
  bool ok = map_switch(g, n, x, y);
  if (v->fatal) return -2;
  mlp_ink_setup(0);                                /* map_switch -> mgfx_load repainted the palette banks and CBB3: the panel's font copy and dot tile go back (as mlp_back) */
  mgfx_fp_capture(&gfx, &mr, v->arena);
  mlp_win(1);
  return ok ? 1 : -1;
}

static void mlp_leave(void* vc) {
  (void)vc;
  mgfx_exit();
}

/* After a Mode-3 excursion: the map is rebuilt where it was (map_open_lists' tail) and the panel's windows return. */
static void mlp_back(void* vc) {
  MapViewState* v = ((Ml3*)vc)->v;
  bool ib = v->in_base;
  s_flush_keys();
  mgfx_enter();
  rmbl_pause(); sprites_rearm(); rmbl_resume();
  if (!map_switch(v->group, v->num, v->cx, v->cy)) v->fatal = true;
  v->in_base = ib;
  mlp_ink_setup(0);
  mgfx_fp_capture(&gfx, &mr, v->arena);
  mlp_win(1);
}

/* P450-S6: a switch dialog over the panel, in the map's own Mode 0 (the same discipline as map_dialog: the map layers go off,
 * BG0's tte draws, nothing in VRAM is touched, so there is nothing to reload). Body lines are at most 28 glyphs (8 px at x=8). */
static bool mlp_ask(void* vc, const char* title, const char* const* lines, int nl, bool yesno) {
  REG_DISPCNT = DCNT_MODE0 | DCNT_BG0;
  tte_erase_screen();
  const int tc = !strcmp(title, PDNA_ML_DLG_SURE_T) ? MLF_C_RED : (!strcmp(title, PDNA_ML_DLG_CAUTION_T) || !strcmp(title, PDNA_ML_DLG_DAILY_T) || !strcmp(title, PDNA_ML_DLG_TREE_T)) ? MLF_C_AMBER : MLF_C_CYAN;
  mlp_put(vc, 1, 3, title, tc);
  for (int i = 0; i < nl && i < 4; i++) {
    char b[PDNA_ML_DLG_COLS + 1];
    int n = 0;
    for (; n < PDNA_ML_DLG_COLS && lines[i][n]; n++) b[n] = (lines[i][n] >= 32 && lines[i][n] < 127) ? lines[i][n] : '?';
    b[n] = 0;
    mlp_put(vc, 1, 6 + i, b, MLF_C_WHITE);
  }
  mlp_put(vc, 1, 13, ml_dlg_yes(title, yesno), MLF_C_GREY);
  u16 k = s_wait(KEY_A | KEY_B);
  s_flush_keys();
  dialog_done();
  return (k & KEY_A) != 0;
}

static void mlp_widen(void* vc, bool wide) {
  (void)vc;
  mlp_win(wide ? 2 : 1);
}

/* START on an empty tile / on the info page: the panel. A first scan (no rows yet) goes through the full-screen
 * path's progress line first (Mode 3, then the map is rebuilt), then the panel opens on the finished rows. */
static void __attribute__((noinline)) map_open_panel_run(void) {
  MapViewState* v = &s_mv;
  if (!v->ml_buf) { snd_deny(); return; }
  Ml3 c;
  memset(&c, 0, sizeof c);
  c.v = v;
  const MlHeader* h = ml_header(v->ml_buf);
  uint8_t og = v->group, on = v->num;
  int ox = v->cx, oy = v->cy;
  bool ib = v->in_base;
  const uint8_t bid = v->base_id;                      /* a followed row outside group 25 zeroes it */
  if (!(h->magic == ML_MAGIC && h->scans > 0)) {     /* the first open: scan with progress, then rebuild the map */
    mgfx_exit();
    bool ok = ml3_prepare(&c);
    s_flush_keys();
    mgfx_enter();
    rmbl_pause(); sprites_rearm(); rmbl_resume();
    v->base_id = bid;
    if (!map_switch(og, on, ox, oy)) { v->fatal = true; return; }
    v->in_base = ib;
    if (!ok) { v->hud_dirty = true; return; }
  }
  if (v->zoom != 0) {                                  /* the panel is a 1:1 view */
    v->zoom = 0; gfx.ring_valid = false;
    mgfx_camera(&gfx, &mr, v->cx, v->cy);
    mgfx_z0_show();
    sprites_follow();
  }
  const MlPanelEnv env = { mlp_frame, mlp_follow, mlp_place, mlp_leave, mlp_back, mlp_widen, mlp_ask, 0, mlp_put };
  u16 inksave[5];
  mlp_ink_setup(inksave);
  mgfx_fp_capture(&gfx, &mr, v->arena);
  mlp_win(1);
  s_flush_keys();
  int r = maplist_panel(&k_ml3_ops, &c, &env);
  mlp_win(0);
  mlp_ink_restore(inksave);
  mgfx_fp_capture(&gfx, &mr, v->arena);
  tte_erase_screen();
  v->hud_dirty = true;
  if (v->fatal) return;
  s_flush_keys();
  if (r == MLP_STAY) {
    const bool lost = v->group == og && v->num == on && v->base_id != bid;   /* away and back: the friend's room again */
    if (lost) v->base_id = bid;
    if (c.flipped || lost) {                                   /* S6: the map's overlay (taken balls, hidden people) must show the new flags */
      bool cib = v->in_base;
      if (!map_switch(v->group, v->num, v->cx, v->cy)) v->fatal = true;
      v->in_base = cib;
    }
    return;
  }
  if (r == MLP_FAIL) snd_deny();
  /* B, a panel with nothing to show, or View: full screen: back to where it was opened (the full lists then start
   * from the same spot the panel did, so their B returns here too) */
  if (v->group != og || v->num != on || v->base_id != bid) {
    v->base_id = bid;
    if (!map_switch(og, on, ox, oy)) { v->fatal = true; return; }
  } else if (c.flipped) {
    if (!map_switch(og, on, ox, oy)) { v->fatal = true; return; }
  } else {
    v->cx = ox; v->cy = oy;
    camera_refresh();
  }
  v->in_base = ib;
  if (r == MLP_FULL) map_open_lists();
}

/* P450-S6: the panel is a 1:1 view, so it forces zoom 0 while it is up; whichever way it ends (START, B, View: full screen)
 * the zoom the map had before is rebuilt. */
static void __attribute__((noinline)) map_open_panel(void) {
  MapViewState* v = &s_mv;
  int oz = v->zoom;
  map_open_panel_run();
  if (oz != 0 && v->zoom == 0 && !v->fatal) {
    v->zoom = oz; gfx.ring_valid = false;
    camera_refresh();
    v->hud_dirty = true;
  }
}

/* SELECT: home <-> the place last left. The base identity (which record, and the way back out of its door) is part of a
 * place, so it swaps with it: home is drawn from the save's own var, never with another room's record (F-j). A switch
 * that fails without breaking the map puts everything back. */
typedef struct { uint8_t group, num, base, ret_group, ret_num; bool ret_ok; int x, y, ret_x, ret_y; } MvPlace;

static void __attribute__((noinline)) map_select_swap(void) {
  MapViewState* v = &s_mv;
  const bool leaving = v->at_home;                        /* true: home -> away */
  const MvPlace here = { v->group, v->num, v->base_id, v->ret_group, v->ret_num, v->ret_ok,
                         v->cx, v->cy, v->ret_x, v->ret_y };
  const MvPlace was_away = { v->away_group, v->away_num, v->away_base, v->away_ret_group, v->away_ret_num,
                             v->away_ret_ok, v->away_x, v->away_y, v->away_ret_x, v->away_ret_y };
  const bool had_away = v->have_away;
  MvPlace to = was_away;
  if (!leaving) to = (MvPlace){ v->home_group, v->home_num, 0, 0, 0, false, v->home_x, v->home_y, 0, 0 };

  v->away_group = here.group; v->away_num = here.num; v->away_x = here.x; v->away_y = here.y;
  v->away_base = here.base; v->away_ret_group = here.ret_group; v->away_ret_num = here.ret_num;
  v->away_ret_x = here.ret_x; v->away_ret_y = here.ret_y; v->away_ret_ok = here.ret_ok;
  v->have_away = true;
  v->base_id = to.base; v->ret_group = to.ret_group; v->ret_num = to.ret_num;
  v->ret_x = to.ret_x; v->ret_y = to.ret_y; v->ret_ok = to.ret_ok;

  if (to.group == here.group && to.num == here.num && to.base == here.base) {
    v->cx = to.x; v->cy = to.y;
    camera_refresh();
  } else if (!map_switch(to.group, to.num, to.x, to.y) && !v->fatal) {
    v->base_id = here.base; v->ret_group = here.ret_group; v->ret_num = here.ret_num;
    v->ret_x = here.ret_x; v->ret_y = here.ret_y; v->ret_ok = here.ret_ok;
    v->away_group = was_away.group; v->away_num = was_away.num; v->away_x = was_away.x; v->away_y = was_away.y;
    v->away_base = was_away.base; v->away_ret_group = was_away.ret_group; v->away_ret_num = was_away.ret_num;
    v->away_ret_x = was_away.ret_x; v->away_ret_y = was_away.ret_y; v->away_ret_ok = was_away.ret_ok;
    v->have_away = had_away;
    return;
  }
  v->at_home = !leaving; snd_tab(); v->hud_dirty = true;
}

static void map_view(const RomCtx* rc, uint8_t* arena, PkGame game,
                     uint8_t group, uint8_t num, const G3Warp* start,
                     uint8_t* sb1, uint8_t* sb2, bool open_lists) {
  MapViewState* v = &s_mv;
  memset(v, 0, sizeof *v);
  maplist_visit_reset();                           /* the lists keep their filters (and "this map") for THIS visit only */
  v->rc = rc; v->arena = arena; v->game = game; v->sb1 = sb1; v->sb2 = sb2;
  v->group = group; v->num = num;

  mgfx_enter();                                    /* screen blanked from here */
  rmbl_pause();
  bool ok = rom_map_header(rc, group, num, &v->hdr)
         && rom_layout(rc, v->hdr.layout, &v->lay)
         && mgfx_can_load(rc, &v->lay, APP_ARENA_BYTES)
         && mgfx_load(&gfx, &mr, rc, &v->lay, v->hdr.connections, v->hdr.events,
                      arena, APP_ARENA_BYTES);
  rmbl_resume();

  log_line("map: load %s  peak %lu  phase2 %lu / %lu  %ldx%ld  conn %u warp %u  mt-miss %lu  cbb2 %lu",
           ok ? "OK" : "FAILED", (unsigned long)mgfx_arena_peak(),
           (unsigned long)mgfx_arena_phase2(), (unsigned long)APP_ARENA_BYTES,
           (long)v->lay.width, (long)v->lay.height, gfx.conn_n, gfx.warp_n,
           (unsigned long)mgfx_mt_misses(), (unsigned long)mgfx_cbb2_bad());

  if (!ok) {
    mgfx_exit();
    s_msg("MAP LOAD FAILED", UI_WARN, "Could not read tilesets.", "Re-copy the ROM?");
    return;
  }

  /* P450-S5a: borrow g_entries for the map lists. AFTER the load check above (a failed load returns
   * without ever holding it) and released after the loop below; no `return` may sit between the two
   * (tests/host_maplist_borrow_sites_test.py). A failed acquire just hides "START lists". */
  uint8_t* ml_mem = app_box_swap_acquire(ML_BORROW_BYTES);
  v->ml_held = ml_mem != 0;
  if (ml_mem) ml_borrow_begin(v, ml_mem);

  v->cx = start->x; v->cy = start->y;
  if (v->cx < 0) v->cx = 0;
  if (v->cx >= v->lay.width)  v->cx = v->lay.width - 1;
  if (v->cy < 0) v->cy = 0;
  if (v->cy >= v->lay.height) v->cy = v->lay.height - 1;
  v->home_group = group; v->home_num = num;
  v->home_x = v->cx; v->home_y = v->cy; v->at_home = true;

  /* Sprite layer: still blanked, still paused — both of these read the ROM. The player's
   * own overworld sprite is graphics id 0 (Brendan) or 8 (May); playerGender is SaveBlock2
   * byte 8 in every Gen-3 game. */
  rmbl_pause();
  bool sprites_ok = moam_init(rc);
  if (sprites_ok) {
    moam_load_map(rc, v->hdr.events, sb1, game);
    moam_set_player(rc, player_gfx_id(game, sb2), v->cx, v->cy);
    scan_secret_bases(v->hdr.events);
  }
  /* The save can START inside a secret base — Guy's Emerald save does — so the initial load
   * needs the decoration pass just as much as map_switch does. Outside the `sprites_ok`
   * guard on purpose: decorations are block data, not sprites. */
  apply_base_decor();
  mgfx_fp_capture(&gfx, &mr, v->arena);   /* see map_switch: the patches are intentional */
  rmbl_resume();
  log_line("map: sprites %s", sprites_ok ? "ok" : "unavailable");

  mgfx_camera(&gfx, &mr, v->cx, v->cy);
  player_visibility();
  sprites_follow();
  mgfx_show();

  const u16 DPAD = KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN;
  /* Hold SELECT while the view opens to DETECT ONLY: log and mark, never repair. For
   * root-cause work you want the corrupt frame left on screen to photograph — an
   * auto-repair that silently hides the fault is worse than the fault. */
  v->detect_only = (key_curr_state() & KEY_SELECT) != 0;
  if (v->detect_only) log_line("map: integrity DETECT-ONLY (SELECT held)");
  v->hud_dirty = true;
  if (open_lists) map_open_panel();                 /* START on the info page: the panel comes up first (P450-S5c) */
  while (!v->fatal) {
    s_vsync();
    v->frame++;

    /* ---- render integrity ------------------------------------------------
     * One slice per frame plus the canary: ~0.5% of a frame. Read VRAM in the slot right
     * after VBlankIntrWait. Anything that diverges here was written by something that had
     * no business writing it — the map's own per-step output (screenblocks, the affine
     * map, the mips) is deliberately NOT fingerprinted. */
    /* TILE VIEW ONLY. The region view legitimately owns CBB2, the affine tilemap, the BG
     * palette AND the scratch buffer (hard rule 0: mr_region_enter stages its compressed
     * stream through the arena), so every one of those fingerprints diverges by design
     * while it is up. Checking there reported a real invariant violation that happens to
     * be intentional — which is exactly the false positive it produced on first run. The
     * reload on the way back down recaptures. */
    if (v->zoom <= MGFX_ZOOM_TILE_MAX) {
      uint32_t bad = mgfx_fp_check(&gfx, &mr, v->arena, (int)(v->frame & (MGFX_FP_SLICES - 1)));
      if (bad) {
        bool may = !v->detect_only
                && (int)(v->frame - (uint32_t)v->last_repair) > 30
                && v->repairs_map < 4 && v->repairs < 12;
        log_line("map: CORRUPT %s bits=%02lX at %u.%u zoom %d  repair %d/%d %s",
                 mgfx_fp_name(bad), (unsigned long)bad, v->group, v->num, v->zoom,
                 v->repairs_map, v->repairs, may ? "yes" : "NO");
        /* Straight to the card. Until now NOTHING in this file flushed, so every map
         * diagnostic died at power-off — which is how the corruption stayed a photograph
         * instead of a log line. The user sees a glitch and pulls the plug; that is the
         * one moment the evidence has to already be on the SD. */
        app_log_flush();
        v->repairs++; v->repairs_map++; v->last_repair = (int)v->frame;
        v->hud_dirty = true;
        if (may) {
          /* T2: the existing map_switch IS the repair. It already encodes the whole
           * OS-mode contract, so do not write a second reload path. */
          bool was_carrying = v->carrying;
          loading_frame(map_name(v->game, v->hdr.mapsec));   /* forced: tilesets are suspect */
          rmbl_pause(); sprites_rearm(); rmbl_resume();
          if (!map_switch(v->group, v->num, v->cx, v->cy)) { v->fatal = true; break; }
          v->carrying = was_carrying;
          moam_carry(was_carrying, v->cx, v->cy);
          player_visibility();
          if (!v->said_repaired) {
            v->said_repaired = true;
            map_dialog("DISPLAY REPAIRED", "Map data went bad.",
                       "Reloaded from your ROM.", "A ok", KEY_A | KEY_B);
            dialog_done();
          }
        } else if (v->repairs >= 12 || v->repairs_map >= 4) {
          if (!v->said_repaired) {
            v->said_repaired = true;
            map_dialog("DISPLAY UNSTABLE", "Map data keeps going bad.",
                       "B leaves the map.", "A ok", KEY_A | KEY_B);
            dialog_done();
          }
        }
        continue;                       /* skip this frame's input; state just changed */
      }
    }

    u16 down = key_curr_state();
    int dx = 0, dy = 0;
    /* Above the tile levels the cursor is meaningless — the region map shows whole towns,
     * not tiles — so movement, grabbing and warping are all inert there. */
    const bool in_region = (v->zoom > MGFX_ZOOM_TILE_MAX);

    /* One press = one metatile, holding glides. key_hit alone makes a 100-tile route
     * unusable; auto-repeat alone makes single steps impossible. */
    bool fresh = (key_hit(DPAD) != 0);
    if (fresh) v->hold = 0;
    bool step = fresh;
    if (!fresh && (down & DPAD)) { if (++v->hold > 10) { v->hold = 9; step = true; } }

    /* SHARPEN THE ZOOMED-OUT VIEW WHEN PANNING STOPS.
     *
     * At 1/4 the affine layer can only hold 242 exact metatiles and the window can need 428,
     * so the rest are flat colour. Which 242 is chosen matters enormously, and the lazy
     * first-come dictionary picks badly once you have panned around (see mgfx_zoom_optimise).
     * Re-ranking costs up to 242 metatile renders, so it must not run per step — but the
     * moment the D-pad is released the frame is static and nobody notices the work.
     *
     * Gated on >1% filler and on the window not already being optimised, so a view that is
     * genuinely irreducible (every tile unique) settles after ONE pass instead of thrashing. */
    if (!in_region && v->zoom == 2 && !(down & DPAD) && !v->carrying &&
        mgfx_zoom_wants_opt(&gfx, v->cx, v->cy)) {
      int was = mgfx_zoom_filler_pct(&gfx);
      rmbl_pause();
      mgfx_zoom_optimise(&gfx, &mr, v->cx, v->cy);
      rmbl_resume();
      /* optimise only rewrites the DICTIONARY and invalidates the tilemap; the rebuild is
       * what re-resolves every cell and recounts the filler. Show alone would leave the old
       * tilemap on screen pointing at slots that now mean something else. */
      mgfx_zoom_build(&gfx, &mr, v->cx, v->cy, v->zoom);
      mgfx_zoom_show(v->zoom, v->cx, v->cy);
      log_line("z2opt: (%d,%d) filler %d%% -> %d%% (%d exact)",
               v->cx, v->cy, was, mgfx_zoom_filler_pct(&gfx), gfx.slots_used);
      v->hud_dirty = true;
    }
    if (step) {
      /* ONE STEP = ONE METATILE was why panning felt sluggish when zoomed out: the cursor
       * always moved 1 map cell, but at 1/2 that is half the screen distance and at 1/4 a
       * quarter of it, so crossing a route took 2x / 4x as many presses. Scaling the step
       * with the zoom keeps the SCREEN speed constant — which is what "flying over the
       * map" should feel like — and costs nothing: the window rebuild is per step, not
       * per cell, so bigger steps are strictly cheaper per screen travelled. */
      /* A SINGLE TAP ALWAYS MOVES EXACTLY ONE TILE. Scaling every step by the zoom made
       * the cursor land only on multiples of 4 at 1/4 zoom, so three tiles in four became
       * UNREACHABLE — which is why the Safari Zone passages had "nowhere to press START":
       * the warp tiles were simply being skipped over. Only auto-repeat scales. */
      int sstep = 1;
      if (!fresh) {
        sstep = 1 << v->zoom;                   /* 1 at 1:1, 2 at 1/2, 4 at 1/4 */
        if (v->zoom > MGFX_ZOOM_TILE_MAX) sstep = 1;
        if (v->hold > 60) sstep *= 2;           /* ~1 s of holding, then twice as fast */
      }
      if (down & KEY_LEFT)  dx = -sstep;
      if (down & KEY_RIGHT) dx =  sstep;
      if (down & KEY_UP)    dy = -sstep;
      if (down & KEY_DOWN)  dy =  sstep;
    }

    if (v->held_id) {                  /* a held decoration cannot leave the room */
      if ((unsigned)(v->cx + dx) >= (unsigned)v->lay.width)  dx = 0;
      if ((unsigned)(v->cy + dy) >= (unsigned)v->lay.height) dy = 0;
    }
    if ((dx || dy) && in_region) {
      /* On the region map the D-pad moves the GAME'S OWN cursor between sections, one
       * cell at a time. mr_region_tick does the gliding (full view) or the background
       * scroll (zoomed view), matching what the game does in each mode. */
      int sx = (dx > 0) ? 1 : (dx < 0 ? -1 : 0);
      int sy = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);
      if (mr_region_cursor_move(&s_rgn, sx, sy)) { if (fresh) snd_move(); v->hud_dirty = true; }
      else if (fresh) snd_deny();
    } else if (dx || dy) {
      int nx = v->cx + dx, ny = v->cy + dy;
      int dir = 0;
      /* Cross at most ONE axis per step: the cursor can leave on both at a corner, and the
       * game resolves a diagonal as EAST > WEST > SOUTH > NORTH (GetMapBorderIdAt). */
      if      (nx >= v->lay.width)  dir = ROM_CONN_EAST;
      else if (nx < 0)              dir = ROM_CONN_WEST;
      else if (ny >= v->lay.height) dir = ROM_CONN_SOUTH;
      else if (ny < 0)              dir = ROM_CONN_NORTH;

      if (!dir) {
        v->cx = nx; v->cy = ny;
        camera_refresh();
      } else {
        int along;
        if (dir == ROM_CONN_EAST || dir == ROM_CONN_WEST) {
          if (ny < 0) ny = 0; else if (ny >= v->lay.height) ny = v->lay.height - 1;
          along = ny;
        } else {
          if (nx < 0) nx = 0; else if (nx >= v->lay.width) nx = v->lay.width - 1;
          along = nx;
        }
        /* LAST match wins, matching the game's fill order. A map really can have more than
         * one connection in one direction, with GAPS between them showing the border. */
        const MapConn* c = 0;
        for (int i = (int)gfx.conn_n - 1; i >= 0 && !c; i--) {
          const MapConn* k = &gfx.conn[i];
          if (k->dir != dir) continue;
          if (rom_conn_contains(dir, k->off, k->nb_w, k->nb_h, along)) c = k;
        }
        if (!c) {
          snd_deny();                              /* edge of the world: clamp */
        } else {
          int bx2, by2;
          switch (dir) {
            case ROM_CONN_SOUTH: bx2 = nx - (int)c->off;  by2 = ny - v->lay.height; break;
            case ROM_CONN_NORTH: bx2 = nx - (int)c->off;  by2 = ny + (int)c->nb_h;  break;
            case ROM_CONN_WEST:  bx2 = nx + (int)c->nb_w; by2 = ny - (int)c->off;   break;
            default:             bx2 = nx - v->lay.width; by2 = ny - (int)c->off;   break;
          }
          map_switch(c->group, c->num, bx2, by2);
          if (v->fatal) break;
        }
      }
      if (fresh) snd_move();                       /* silent while gliding, or it buzzes */
      v->hud_dirty = true;
    }

    /* L zooms OUT, R zooms IN (Guy's preference — the reverse felt backwards). */
    int zdir = (key_hit(KEY_L) ? 1 : 0) - (key_hit(KEY_R) ? 1 : 0);
    if (zdir && v->held_id) { snd_deny(); zdir = 0; }

    /* L on the region map = the game's own "SWITCH MAP" button. On FRLG the region map has
     * four views (Kanto + three Sevii groups) that the retail game switches between rather
     * than zooming; L is already a DEAD key there because the zoom clamps at the top of the
     * ladder, so it costs nothing to give it this job. Handled before the zoom block so it
     * consumes the press. */
    if (zdir > 0 && in_region && s_rgn_ok && v->zoom >= MGFX_ZOOM_MAX) {
      /* L at the widest view = PLACES. On RS/Emerald this key was DEAD (one Hoenn view, and
       * the zoom is already clamped) — pressing it did nothing at all, which is exactly what
       * you would do looking for the Sky Pillar. */
      const int npl = map_places_count(v->game);
      int views = mr_region_view_count(&s_rgn);
      int pick = places_menu(v->game, views, mr_region_view_label(&s_rgn));
      if (pick < 0) {                              /* cancelled: repaint the region view */
        mr_region_show(&s_rgn, v->zoom, v->hdr.mapsec);
      } else if (pick >= npl) {                    /* the folded "switch view" row */
        rmbl_pause();
        bool sw = mr_region_next_view(&s_rgn, v->arena, APP_ARENA_BYTES);
        rmbl_resume();
        mr_region_show(&s_rgn, v->zoom, v->hdr.mapsec);
        if (sw) snd_tab(); else snd_deny();
      } else {
        /* Leaving the region view DESTROYS the arena (hard rule 0), so the jump has to go
         * through the same reload path a zoom-down uses — map_switch is that path. A
         * negative coordinate means "centre me on the map".
         *
         * ORDER MATTERS, and getting it wrong cost two visible bugs. map_switch ends with
         * camera_refresh() + the Z0 show, both keyed off v->zoom, so the zoom has to be its
         * FINAL value BEFORE the switch: setting it afterwards built the view for one zoom
         * level and then displayed another, leaving a stale Z0 ring on screen — the wrong
         * tiles, which only a later zoom round trip rebuilt. And the region view runs
         * moam_shutdown(), so without sprites_rearm() the OAM stays dead: no cursor glove,
         * no NPCs, and a screen where nothing appears to respond. */
        mr_region_exit(&gfx, &mr);
        v->zoom = 0;                               /* the list names a place to LOOK at */
        rmbl_pause(); sprites_rearm(); rmbl_resume();
        if (map_switch(map_places_get(v->game, pick)->group, map_places_get(v->game, pick)->num, -1, -1)) snd_ok();
        else { v->zoom = MGFX_ZOOM_MAX; snd_deny(); }
      }
      v->hud_dirty = true;
      zdir = 0;
    }

    if (zdir) {
      int nz = v->zoom + zdir;
      if (nz < 0) nz = 0;
      if (nz > MGFX_ZOOM_MAX) nz = MGFX_ZOOM_MAX;
      if (nz != v->zoom) {
        int was = v->zoom;
        bool was_rgn = (was  > MGFX_ZOOM_TILE_MAX);
        bool now_rgn = (nz   > MGFX_ZOOM_TILE_MAX);

        if (now_rgn && !was_rgn) {
          /* Crossing INTO the region view. This must happen every time, not once: going
           * back down rebuilds the mip dictionary over CBB2 and the affine tilemap, so the
           * region data is gone by the next visit.
           *
           * ⚠️ IT ALSO DESTROYS THE ARENA. The compressed stream is staged there, and the
           * arena is where the map's blockdata, connection strips and warp list live — so
           * the map is NOT valid after this and has to be reloaded on the way back. This
           * was a real bug: VRAM hashes showed the tilesets intact but the Z0 tilemaps
           * rebuilt from overwritten blockdata, i.e. a scrambled map. */
          loading_frame("Region map");
          rmbl_pause();
          s_rgn_ok = mr_region_enter(&s_rgn, v->rc, v->arena, APP_ARENA_BYTES);
          rmbl_resume();
          s_rgn_tried = true;
          if (!s_rgn_ok) mr_region_exit(&gfx, &mr);
          gfx.ring_valid = false;
        }

        /* FRLG has ONE region view, not two. Landing on level 3 there would cost a
         * keypress that changes nothing, so step straight through it in whichever
         * direction we were travelling. Both 2 and 4 are inside the existing clamps. */
        if (now_rgn && s_rgn_ok && mr_region_no_zoom() && nz == 3) {
          nz = (zdir > 0) ? 4 : 2;
          now_rgn = (nz > MGFX_ZOOM_TILE_MAX);
        }

        if (now_rgn && !s_rgn_ok) {
          /* No usable region map in this ROM: refuse the level rather than show garbage.
           * The failed attempt still ate the arena, so rebuild the tile view properly. */
          v->zoom = was;
          snd_deny();
          rmbl_pause(); sprites_rearm(); rmbl_resume();
          if (!map_switch(v->group, v->num, v->cx, v->cy)) v->fatal = true;
        } else {
          v->zoom = nz;
          if (now_rgn) {
            if (!was_rgn) {
              moam_shutdown();                      /* no NPCs on a region map */
              mr_region_cursor_reset(&s_rgn, v->hdr.mapsec);
            }
            mr_region_show(&s_rgn, nz, v->hdr.mapsec);
            v->hud_dirty = true;
          } else if (was_rgn) {
            /* Coming back down. mr_region_exit restores the palettes and invalidates the
             * mip dictionary; the RELOAD is what restores the arena the region upload
             * consumed.
             *
             * ZOOM IN WHERE YOU ARE POINTING. Landing back on the map you left ignores the
             * region cursor entirely, which is the opposite of what a zoom means. The
             * region map only knows SECTIONS, but every map header carries its mapsec, so
             * the section under the cursor resolves to a concrete map. */
            uint8_t tg = v->group, tn = v->num;
            uint8_t ms = mr_region_cursor_mapsec(&s_rgn);
            const uint8_t dsec = mr_region_cursor_dungeon(&s_rgn);   /* read before the exit */
            mr_region_exit(&gfx, &mr);
            if (ms != 0xFF && ms != v->hdr.mapsec) {
              loading_frame(map_name(v->game, ms));
              uint8_t fg, fn;
              rmbl_pause();
              bool found = rom_find_map_by_mapsec(v->rc, ms, &fg, &fn);
              /* B561-L2: a town with no map of its own (a Pokemon Center cell) may hide a dungeon. */
              if (!found && dsec != 0xFF) found = rom_find_map_by_mapsec(v->rc, dsec, &fg, &fn);
              rmbl_resume();
              if (found) { tg = fg; tn = fn; }
              else snd_deny();       /* section with no map of its own: stay put */
            }
            rmbl_pause(); sprites_rearm(); rmbl_resume();
            /* Centre of the destination, since the region cursor names a place, not a tile. */
            if (!map_switch(tg, tn, (tg == v->group && tn == v->num) ? v->cx : -1,
                                    (tg == v->group && tn == v->num) ? v->cy : -1))
              v->fatal = true;
          } else {
            if (nz == 0) { gfx.ring_valid = false; mgfx_camera(&gfx, &mr, v->cx, v->cy); mgfx_z0_show(); }
            else if (mgfx_zoom_build(&gfx, &mr, v->cx, v->cy, nz)) mgfx_zoom_show(nz, v->cx, v->cy);
            else { v->zoom = was; snd_deny(); }
            v->hud_dirty = true;
          }
        }
        snd_tab();
        if (v->fatal) break;
      }
    }


    /* START: enter the warp under the cursor. Nothing while a decoration is in the hand. */
    if (key_hit(KEY_START) && v->held_id) snd_deny();
    if (key_hit(KEY_START) && !in_region && !v->held_id) {
      const SbEnt* se = sb_entrance_at(v->cx, v->cy);
      const RomWarp* w = warp_at(v->cx, v->cy);
      const RomObjectEvent* soe = moam_npc_at(v->cx, v->cy);
      uint8_t dg = 0, dn = 0;
      uint16_t mkf = 0;
      /* P450-S1: a hidden-item marker wins over a hidden-only object (Trick House end); a shown person never yields. */
      bool hmk = soe && moam_is_hidden(soe) && moam_marker_at(v->cx, v->cy, &mkf);
      if (soe && is_item_ball(soe)) {
        if (!ball_taken(soe)) { snd_deny(); }
        else if (!restore_item_ball(soe)) { /* it says why itself */ }
        if (v->fatal) break;
      } else if (soe && !w && !se && !hmk) {
        show_npc_dialog(soe);
        if (v->fatal) break;
      } else if (se) {
        /* A secret-base door. The interior is an ordinary map in group 25, so entering is
         * just a map_switch — but the way BACK is not: the interior's only warp is
         * MAP_DYNAMIC, which resolves to nothing useful. Remember the entrance instead. */
        int room = sbmap_interior(se->id);
        if (!se->occupied) {
          const uint8_t id = se->id;        /* the move reloads the map, which rebuilds the list `se` points into */
          if (base_move_ask(id)) base_move_do(id);
          if (v->fatal) break;
        } else if (room < 0) {
          snd_deny();
        } else {
          snd_ok();
          uint8_t rg = v->group, rn = v->num; int rx = v->cx, ry = v->cy;
          uint8_t bid = se->id;
          const uint8_t was = v->base_id;
          v->base_id = bid;                 /* read by apply_base_decor during the switch */
          /* Land where the GAME lands you. SetSecretBaseWarpDestination uses warp id 0 for
           * all 24 groups, and every interior has exactly one warp. Centring instead put
           * the view up to seven rows away from the door — 25.6 is 7x16 — which is most of
           * why the rooms "did not look placed right". The coordinate cannot be derived
           * from the dimensions: it is usually (w/2, h-2) but six of the 24 break that. */
          int ex = -1, ey = -1;
          RomMapHeader ih; RomMapEvents iev; RomWarp iw;
          rmbl_pause();
          if (rom_map_header(v->rc, SB_INTERIOR_GROUP, (uint8_t)room, &ih) &&
              rom_map_events(v->rc, ih.events, &iev) && iev.warp_count > 0 &&
              rom_warp(v->rc, &iev, 0, &iw)) { ex = iw.x; ey = iw.y; }
          rmbl_resume();
          if (map_switch(SB_INTERIOR_GROUP, (uint8_t)room, ex, ey)) {
            v->ret_group = rg; v->ret_num = rn; v->ret_x = rx; v->ret_y = ry; v->ret_ok = true;
          } else {
            v->base_id = was;
          }
          if (v->fatal) break;
        }
      } else if (!w && (!soe || hmk) && moam_marker_at(v->cx, v->cy, &mkf)) {
        hidden_item_switch(mkf);                   /* P450-S8: a hidden item under the cursor, like a ball's put-it-back */
        if (v->fatal) break;
      } else if (!w && dive_conn(ROM_CONN_DIVE, &dg, &dn)) {
        snd_ok();
        v->base_id = 0;
        map_switch(dg, dn, v->cx, v->cy);          /* dive keeps the coordinates */
        if (v->fatal) break;
      } else if (!w && dive_conn(ROM_CONN_EMERGE, &dg, &dn)) {
        snd_ok();
        v->base_id = 0;
        map_switch(dg, dn, v->cx, v->cy);
        if (v->fatal) break;
      } else if (!w) {
        if (v->ml_buf) map_open_panel();                 /* an empty tile: the panel (P450-S5c; the full lists via its SELECT) */
        else snd_deny();
        if (v->fatal) break;
      } else {
        uint8_t dg, dn; int32_t dxw, dyw;
        rmbl_pause();
        int r = rom_warp_dest(v->rc, w, &dg, &dn, &dxw, &dyw);
        rmbl_resume();
        if (r == ROM_WARP_OK) {
          snd_ok();
          map_switch(dg, dn, (int)dxw, (int)dyw);
          if (v->fatal) break;
        } else {
          /* Say WHY. A silent refusal on a door the user can see is indistinguishable
           * from a bug. */
          snd_deny();
          const char* why = (r == ROM_WARP_DYNAMIC) ? "The game picks this exit"
                          : (r == ROM_WARP_DUMMY)   ? "This warp goes nowhere."
                          : (r == ROM_WARP_BAD_MAP) ? "Destination map missing."
                                                    : "Could not read it.";
          const char* l2  = (r == ROM_WARP_DYNAMIC) ? "at runtime - no fixed one."
                                                    : 0;
          uint8_t eg, en; int ex, ey;
          if (r == ROM_WARP_DYNAMIC && escape_warp_of(v->sb1, &eg, &en, &ex, &ey)) {
            /* Offer the save's own escape point rather than leaving the user stuck. */
            u16 kk = map_dialog("NO FIXED EXIT", "The game picks this one.",
                                "Use your escape point?", "A go   B stay",
                                KEY_A | KEY_B);
            if (kk & KEY_A) {
              /* dialog_done() unconditionally: map_switch leaves the display alone when it
               * REFUSES a destination, and map_dialog left only BG0 enabled — so without
               * this a bad escape point left the map invisible (QA pass 2, defect 4). */
              bool moved = map_switch(eg, en, ex, ey);
              if (v->fatal) break;
              if (!moved) dialog_done();
            } else {
              dialog_done();
            }
          } else {
            map_dialog("CANNOT ENTER", why, l2, "A ok", KEY_A | KEY_B);
            dialog_done();
          }
        }
      }
    }

    /* SELECT: jump between the character's tile and wherever we last scrolled to. */
    if (key_hit(KEY_SELECT)) {
      if (v->held_id) decor_stow();
      else if (v->at_home && !v->have_away) snd_deny();
      else map_select_swap();
      if (v->fatal) break;
    }

    /* Any move away from the character's own tile means the camera is no longer "home". */
    if (v->at_home && (dx || dy) &&
        !(v->group == v->home_group && v->num == v->home_num &&
          v->cx == v->home_x && v->cy == v->home_y)) {
      v->at_home = false;
    }

    /* A: grab the character off its own tile, or drop it where the cursor is. */
    if (key_hit(KEY_A) && !in_region) {
      if (v->carrying) {
        if (do_drop()) {
          v->carrying = false;
          moam_carry(false, v->cx, v->cy);
          moam_player_at(v->cx, v->cy);
          player_visibility();
          moam_drop_puff(v->cx, v->cy);
          rmbl_fire(RCUE_EDIT);
        }
        v->hud_dirty = true;
      } else if (v->held_id) {
        decor_drop();
        if (v->fatal) break;
      } else if (v->group == v->home_group && v->num == v->home_num &&
                 v->cx == v->home_x && v->cy == v->home_y) {
        v->carrying = true;
        moam_carry(true, v->cx, v->cy);
        player_visibility();
        snd_ok();
        rmbl_fire(RCUE_SCROLL);
        v->hud_dirty = true;
      } else if (v->group == SB_INTERIOR_GROUP && v->num < SB_INTERIOR_MAPS && v->sb1 && sbmap_supported((int)v->game)) {
        decor_a();                       /* B566 S2b */
        if (v->fatal) break;
      } else {
        /* Deny with a reason rather than silently: from across a route it is not obvious
         * that A is context-sensitive. SELECT jumps back to the character. */
        snd_deny();
        v->hud_dirty = true;
      }
    }

    if (v->hud_dirty) {
      uint16_t cell = cell_here(v->cx, v->cy);
      char l[48];
      const char* nm = map_name(v->game, v->hdr.mapsec);
      /* "1/4~" carries the tilde on purpose: Z2 cannot be exact (the affine layer caps at
       * 256 distinct tiles and the window needs up to 428), so the label says so. */
      static const char* const ZL[5] = { "1:1", "1/2", "1/4~", "RGN", "RGN+" };
      char zbuf[16];
      const char* zl = ZL[(v->zoom >= 0 && v->zoom <= 4) ? v->zoom : 0];
      /* A permanent marker, so a photo of the screen carries the evidence. */
      /* At 1/4 the label carries how much of the frame is approximated, so a screenshot is
       * self-describing: "1/4~ 0%" is as good as this level gets. */
      if (v->zoom == 2 && !v->repairs) {
        siprintf(zbuf, "%s %d%%", zl, mgfx_zoom_filler_pct(&gfx)); zl = zbuf;
      }
      if (v->repairs) { siprintf(zbuf, "%s !%d", zl, v->repairs); zl = zbuf; }
      /* The top line is 30 characters wide and tte wraps at the edge, so the name field has
       * to give ground when the zoom label grows: "1/4~ 12%" is four characters longer than
       * "1/4~". At 1/4 the map name matters least anyway — you can see the whole region. */
      if (v->zoom == 2) siprintf(l, "%-11.11s %3d,%-3d %s", nm ? nm : "", v->cx, v->cy, zl);
      else              siprintf(l, "%-15s %3d,%-3d %s", nm ? nm : "", v->cx, v->cy, zl);
      tte_erase_screen();
      tte_set_pos(4, 4); tte_write(l);
      /* The cursor's own row: an NPC if one is standing here, otherwise the raw cell.
       * Showing WHICH npc (graphics id, movement type, trainer, and the flag that controls
       * it) is what makes the overlay a tool rather than decoration — the flag in
       * particular explains why an NPC you expect is missing. */
      /* Recomputed, NOT the cached `in_region`: that is sampled at the top of the loop, so
       * on the very iteration a zoom change happens it still holds the OLD level and the
       * HUD would paint tile data over a region map until something else dirtied it. */
      /* B522-E: the glove is orange while the cursor is on something START acts on (a door/warp,
       * a secret-base entrance, an NPC or item ball, a hidden-item marker) and white on bare
       * ground or while carrying. Signs and dive/surface are excluded on purpose: a sign has no
       * lookup the map keeps (it is only a metatile behaviour) and dive is offered from every
       * tile, so orange there would be orange everywhere. Once per HUD recompute = once per
       * cursor move (hud_dirty is set on every move/carry/zoom/map switch), never per frame. */
      /* B566 S2b: what the hand holds or hovers over, in a base whose record is known. */
      const uint8_t* drec = 0;
      const char* dfit = 0;
      int dslot = -1;
      if (v->zoom <= MGFX_ZOOM_TILE_MAX) {
        /* On the character's own tile an empty hand's A picks the CHARACTER up (the A handler above), so no decoration
         * word there; a held decoration is still dropped there. Not in_base: false on the first load. */
        const bool a_takes_me = !v->held_id && v->group == v->home_group && v->num == v->home_num &&
                                v->cx == v->home_x && v->cy == v->home_y;
        if (v->group == SB_INTERIOR_GROUP && !v->carrying && !a_takes_me) drec = decor_rec_of(v->base_slot);
        if (v->held_id) { dfit = decor_fit(false); if (!dfit) decor_ghost(true); }
        else if (drec) dslot = sbp_at(drec + SBREC_IDS, drec + SBREC_POS, v->cx, v->cy);
        uint16_t hvf = 0;
        moam_hover(!v->carrying &&
                   (v->held_id ? !dfit :
                    (dslot >= 0 || warp_at(v->cx, v->cy) || sb_entrance_at(v->cx, v->cy) ||
                     moam_npc_at(v->cx, v->cy) != 0 || moam_marker_at(v->cx, v->cy, &hvf))));
      }
      if (v->zoom > MGFX_ZOOM_TILE_MAX) {
        /* On the region map the cursor and the tile data mean nothing; what is useful is
         * which section you are looking at and how to get back. */
        /* MAPSEC_NONE is a real id meaning "no section here" (open sea, mostly). Printing
         * the table's raw "NONE" leaks an internal constant at the user; say what it means. */
        uint8_t ms = mr_region_cursor_mapsec(&s_rgn);
        const char* sn = (ms != 0xFF) ? map_name(v->game, ms) : 0;
        bool none = (!sn || !sn[0] || !strcmp(sn, "NONE") || !strcmp(sn, "FARAWAY PLACE"));
        siprintf(l, "%s", none ? "- off map -" : sn);
        tte_set_pos(4, 132); tte_write(l);
        tte_set_pos(4, 141);
        const uint8_t dn = mr_region_cursor_dungeon(&s_rgn);   /* B561-L2: Mt. Moon under Route 4 */
        tte_write(dn != 0xFF ? map_name(v->game, dn)
                 : mr_region_view_count(&s_rgn) > 1 ? mr_region_view_label(&s_rgn)
                 : mr_region_no_zoom() ? "region map"
                 : (v->zoom >= 4 ? "whole region" : "zoomed"));
        tte_set_pos(4, 150);
        tte_write(mr_region_view_count(&s_rgn) > 1 ? "L switch map   R in   B back"
                                                   : "D-pad move  R in  B back");
        v->hud_dirty = false;
        /* Fall through rather than `continue`: the B check lives below, and skipping it
         * swallowed a B pressed on the exact frame a zoom change dirtied the HUD. */
        goto hud_done;
      }
      if (drec && (v->held_id || dslot >= 0)) {
        const uint8_t id = v->held_id ? v->held_id : drec[SBREC_IDS + dslot];
        tte_set_pos(4, 132); tte_write(decor_hud_name(id));
        tte_set_pos(4, 141);
        if (v->held_id) tte_write(dfit ? dfit : PDNA_SBD_HUD_FITS);
        else if (app_can_edit()) tte_write(PDNA_SBD_HUD_MOVE);
        tte_set_pos(4, 150);
        tte_write(v->held_id ? PDNA_SBD_HOLD_FOOT : PDNA_SBD_FOOT);
        v->hud_dirty = false;
        goto hud_done;
      }
      const SbEnt* se = sb_entrance_at(v->cx, v->cy);
      if (se) {
        siprintf(l, "SECRET BASE  %s", se->occupied ? se->owner : "(vacant)");
        tte_set_pos(4, 132); tte_write(l);
        tte_set_pos(4, 141); tte_write(se->occupied ? "START enter" : base_move_can() ? PDNA_SBM_HUD : "no base here");
        tte_set_pos(4, 150); tte_write(v->carrying ? "A drop  B cancel carry"
                                                   : "A grab L/R zoom SEL go B back");
        v->hud_dirty = false;
        goto hud_done;
      }
      uint16_t hmf = 0;
      const RomObjectEvent* oe = moam_npc_at(v->cx, v->cy);
      if (oe && is_item_ball(oe)) {
        /* Which item, straight from the ball's own script. rom_script_item_ball returns 0
         * for the handful of balls whose script is not the plain finditem shape (hidden
         * items behind a `special`, mostly) — say so rather than printing "item 0". */
        rmbl_pause();                       /* per-frame HUD block: this is the exact frame a
                                             * cursor step can arm the 8192 Hz PWM ISR */
        uint16_t it = rom_script_item_ball(v->rc, oe->script);
        rmbl_resume();
        const char* nm = it ? pk_item_name(it) : 0;
        bool taken = ball_taken(oe);
        siprintf(l, "%-12s %s", nm ? nm : "ITEM?", taken ? "TAKEN" : "here");
        tte_set_pos(4, 132); tte_write(l);
        tte_set_pos(4, 141);
        tte_write(!taken            ? "already on the ground"
                : !oe->flag_id      ? "no flag - cannot restore"
                :                     "START put it back");
      } else if (oe && !(moam_is_hidden(oe) && moam_marker_at(v->cx, v->cy, &hmf))) {   /* P450-S1: a marker wins over a hidden-only person */
        bool hid = ball_taken(oe);                       /* P450-S8: not a ball here, so a set flag means the person is hidden */
        bool trn = oe->trainer_type != 0;
        const char* sw = hud_state_word(oe, trn);        /* P450 S6: the list's own word (beaten/ready/story gate/shown/hidden/temp/game resets) */
        if (trn) siprintf(l, PDNA_ML_HUD_TRN_FMT, sw ? sw : (hid ? PDNA_ML_S_HIDDEN : ""), oe->graphics_id, oe->movement_type);
        else     siprintf(l, PDNA_ML_HUD_NPC_FMT, oe->graphics_id, oe->movement_type,
                          sw ? sw : hid ? PDNA_ML_S_HIDDEN : "");
        tte_set_pos(4, 132); tte_write(l);
        siprintf(l, "flag %u  elev %u  %s", oe->flag_id, oe->elevation,
                 warp_at(v->cx, v->cy) ? "START enter" : "START talk");
        tte_set_pos(4, 141); tte_write(l);
      } else if (!warp_at(v->cx, v->cy) && moam_marker_at(v->cx, v->cy, &hmf)) {
        bool htaken = v->sb1 && pk_flag_get(v->sb1, v->game, hmf);   /* P450-S8: a hidden item under the cursor */
        siprintf(l, PDNA_ML_HUD_HIDDEN_FMT, ml_state_word(ML_LIST_HIDDEN, ML_C_PLAIN, htaken));
        tte_set_pos(4, 132); tte_write(l);
        tte_set_pos(4, 141); tte_write(htaken ? PDNA_ML_HUD_H_BACK : PDNA_ML_HUD_H_TAKE);
      } else {
        uint8_t hg, hn;
        const char* act = warp_at(v->cx, v->cy)              ? "START enter"
                        : dive_conn(ROM_CONN_DIVE, &hg, &hn) ? "START dive"
                        : dive_conn(ROM_CONN_EMERGE, &hg, &hn) ? "START surface"
                        : v->ml_buf                          ? PDNA_ML_HUD_START
                        : "";
        if (drec && app_can_edit()) act = PDNA_SBD_HUD_ADD;          /* B566 S2b: what A does here */
        siprintf(l, "t%-4u c%u e%-2u %s", ROM_CELL_METATILE(cell),
                 ROM_CELL_COLLISION(cell), ROM_CELL_ELEVATION(cell), act);
        tte_set_pos(4, 141); tte_write(l);
      }
      tte_set_pos(4, 150); tte_write(v->carrying ? "A drop  B cancel carry"
                                                 : drec ? PDNA_SBD_FOOT : "A grab L/R zoom SEL go B back");
      v->hud_dirty = false;
    }
hud_done:

    if (key_hit(KEY_B)) {
      if (v->held_id) {                  /* B566 S2b: the hand first, then leaving the base */
        decor_cancel();
        if (v->fatal) break;
        continue;
      }
      if (!v->carrying && v->in_base && v->ret_ok) {
        /* Back out of a secret base to the door we came in through. There is deliberately
         * no general map stack, and the interior has no usable exit warp, so this is a
         * single remembered slot — the same shape as the SELECT home/away pair. */
        snd_back();
        map_switch(v->ret_group, v->ret_num, v->ret_x, v->ret_y);
        if (v->fatal) break;
        continue;
      }
      if (v->carrying) {                 /* cancel the carry; the character stays put */
        v->carrying = false;
        moam_carry(false, v->home_x, v->home_y);
        player_visibility();
        snd_back();
        v->hud_dirty = true;
      } else break;
    }

    if (v->zoom > MGFX_ZOOM_TILE_MAX) {
      mr_region_tick(&s_rgn, v->zoom);
    } else {
      sprites_follow();
      moam_tick();
    }
  }

  decor_put_back();                                     /* B566 S2b: every way out leaves nothing in the hand */
  moam_shutdown();
  mgfx_exit();
  moam_set_marker_pool(0);                              /* P450-S8: the pool is the borrow's; map_oam lets go before it goes back */
  map_flags_stage();                                    /* P450-S6: the visit's switches, one "Map flags" step, BEFORE the borrow goes back */
  /* P450-S5a: give the borrow back, in this order (MAP-LISTS-DESIGN 3). */
  if (s_rf.open) fastseek_disarm(&s_rf.f);             /* idempotent; not gated on ml_armed */
  v->ml_armed = false;
  if (v->ml_held) {
    if (!app_box_swap_canary_ok() && v->ml_buf) memset(v->ml_buf, 0, sizeof(MlHeader));   /* logs a trip once; a tripped borrow is never reused */
    app_box_swap_release();
  }
  v->ml_held = false; v->ml_buf = 0;
  snd_back();
}

/* ---- the screen ------------------------------------------------------------ */

/* Which game a detected ROM belongs to, so a Ruby ROM can't be used to draw an
 * Emerald save's maps (their map data genuinely differs — Guy's requirement). */
static PkGame rom_game(RomKind k) {
  switch (k) {
    case ROM_EMERALD:                    return PK_EMERALD;
    case ROM_RUBY:  case ROM_SAPPHIRE:   return PK_RS;
    case ROM_FIRERED: case ROM_LEAFGREEN:return PK_FRLG;
    default:                             return PK_EMERALD;
  }
}

void pdna_map(uint8_t* sb1, uint8_t* sb2, PkGame game) {
  (void)sb2;
  if (!sb1) return;

  /* The arena is borrowed from g_pc, which holds unsaved box moves when the PC is
   * dirty. Refuse rather than destroy them — and say why. */
  uint8_t* arena = app_arena_acquire(APP_ARENA_BYTES);
  if (!arena) {
    s_msg("MAP", UI_WARN, "Save your PC box moves", "first, then reopen.");
    return;
  }

  /* BACKLOG #186: the local `cwd[PATH_MAX]` this used to carry between pick_rom()
   * calls is GONE -- browse_pick_spec() now owns the "dir_rom" folder memory itself
   * (persisted, not reset to "/" every time -- an actual improvement over the old
   * per-call `strcpy(cwd, "/")` this function used to need before every pick_rom()
   * call below). 256 B of EWRAM back. */
  static char EWRAM_BSS path[PATH_MAX];
  RomCtx rc;
  bool have = false;
  /* BACKLOG #73 (speed parity): map had no perf span. Enter cost = ROM lookup/open
   * (fused-ROM path in the emulator, SD picker on hardware) through the FIRST info-page
   * paint below, closed just before the first key wait. */
  bool perf_first_paint = true;
  perf_span_begin("map");

  /* The picker's entry list lives INSIDE the borrowed arena — no new EWRAM. */
  BrowseEntry* ents = (BrowseEntry*)arena;
  const uint32_t ents_bytes = (uint32_t)sizeof(BrowseEntry) * PICK_MAX;

  /* ---- the emulator path: a ROM fused into our own cartridge -----------------
   * When tools/fuse_rom.py has appended the user's Pokemon ROM to this image there is no
   * file to pick and no SD to read: rom_open() is pointed at a memcpy out of cartridge
   * space instead. Everything downstream is identical because both readers are RomReadFn.
   * Unfused images fall straight through to the FatFs path below. */
  bool fused = false;
  {
    uint32_t fsz = 0;
    if (fused_rom_present(&fsz)) {
      if (rom_open(&rc, fused_rom_read, 0, fsz)) {
        /* P451: a fused game that is not this save's game no longer ends the screen. It
         * falls through to the SD loop below when an SD ROM is registered for this save's
         * game; WRONG GAME shows only when there is no SD path to fall back to. */
        switch (fused_map_plan(true, rom_game(rc.kind) == game, app_rom_path(game)[0] != 0)) {
        case FUSED_MAP_USE:
          fused = true; have = true;
          log_line("map: fused ROM %s rev%u, %lu MB", rom_kind_name(rc.kind), rc.version,
                   (unsigned long)(fsz >> 20));
          break;
        case FUSED_MAP_WRONG: {
          /* A fused image carries exactly one game. Say so plainly rather than letting
           * the user hunt for a file picker that cannot help them here. */
          char l1[40];
          siprintf(l1, "Fused ROM is %s.", rom_kind_name(rc.kind));
          s_msg("WRONG GAME", UI_WARN, l1, "Re-fuse with this game.");
          app_arena_release();
          perf_span_end();   /* the "map" span must not outlive this early exit (b73 review) */
          return;
        }
        default:
          log_line("map: fused ROM is %s, not this save's game - using the SD ROM", rom_kind_name(rc.kind));
          break;
        }
      }
    }
  }

  for (;;) {
    if (!have) {
      const char* remembered = app_rom_path(game);
      if (remembered && remembered[0]) {
        strncpy(path, remembered, PATH_MAX - 1); path[PATH_MAX - 1] = 0;
      } else {
        /* First time for this game: ask. rom_pick() opens on ITS OWN remembered
         * "dir_rom" folder (BACKLOG #186), not "/" -- an actual improvement here. */
        ui_clear();
        s_msg("MAP NEEDS YOUR ROM", UI_TITLE, "Pick the .gba you play.", "Nothing is copied.");
        if (!rom_pick(path, PATH_MAX, ents, PICK_MAX)) { app_arena_release(); perf_span_end(); return; }
      }

      /* ---- open + identify. No drawing happens between here and rmbl_resume. ---- */
      rmbl_pause();
      memset(&s_rf, 0, sizeof s_rf);
      FRESULT fr = f_open(&s_rf.f, path, FA_READ);
      uint32_t sz = 0;
      bool opened = (fr == FR_OK);
      if (opened) { s_rf.open = true; sz = (uint32_t)f_size(&s_rf.f); }
      bool ok = opened && rom_open(&rc, rom_fatfs_read, &s_rf, sz);
      rmbl_resume();

      if (!ok) {
        if (s_rf.open) { rmbl_pause(); f_close(&s_rf.f); rmbl_resume(); s_rf.open = false; }
        char l1[40];
        if (!opened) siprintf(l1, "Can't open that file.");
        else         siprintf(l1, "%u MB - not a known ROM", (unsigned)(sz >> 20));
        s_msg("UNSUPPORTED ROM", UI_WARN, l1, "Pick another (A).");
        app_rom_path_set(game, "");           /* forget it so we ask again */
        if (!rom_pick(path, PATH_MAX, ents, PICK_MAX)) { app_arena_release(); perf_span_end(); return; }
        continue;
      }

      /* A Ruby ROM cannot describe an Emerald save's maps. Refuse the mismatch
       * rather than render the wrong world. */
      if (rom_game(rc.kind) != game) {
        char l1[40];
        siprintf(l1, "That ROM is %s.", rom_kind_name(rc.kind));
        s_msg("WRONG GAME", UI_WARN, l1, "Need this save's game.");
        rmbl_pause(); f_close(&s_rf.f); rmbl_resume(); s_rf.open = false;
        if (!rom_pick(path, PATH_MAX, ents, PICK_MAX)) { app_arena_release(); perf_span_end(); return; }
        continue;
      }

      /* g_rom_path's slots are GB_ROM_PATH_MAX(128) wide (E3 review item 3) -- a path
       * too long to remember still WORKS for this session (below uses the local
       * `path`/`s_rf`, not a re-read), it just won't survive to next launch, which
       * is the one thing worth telling the user rather than silently losing. */
      if (!app_rom_path_set(game, path))
        s_msg("ROM PATH TOO LONG", UI_WARN, "Works this session, but won't be",
              "remembered next launch (127-char limit).");
      have = true;
      rmbl_fire(RCUE_ROOM);
    }

    /* ---- read everything we want to show, THEN draw (never interleaved) ---- */
    G3Warp cur;
    g3warp_get_current(sb1, &cur);

    RomMapHeader h; RomLayout lay; RomMapEvents ev;
    bool hdr_ok, lay_ok = false, ev_ok = false;
    int npc_shown = 0, npc_total = 0, warps = 0, conns = 0;

    rmbl_pause();
    hdr_ok = rom_map_header(&rc, cur.group, cur.num, &h);
    if (hdr_ok) {
      lay_ok = rom_layout(&rc, h.layout, &lay);
      ev_ok  = rom_map_events(&rc, h.events, &ev);
      if (ev_ok) {
        npc_total = ev.object_count;
        warps     = ev.warp_count;
        for (int i = 0; i < ev.object_count; i++) {
          RomObjectEvent oe;
          if (!rom_object_event(&rc, &ev, i, &oe)) continue;
          /* An NPC spawns iff its flag is CLEAR; flagId 0 means always present.
           * This is the cross-reference that makes the map match THIS save. */
          if (oe.flag_id == 0 || !pk_flag_get(sb1, game, oe.flag_id)) npc_shown++;
        }
      }
      conns = rom_connection_count(&rc, h.connections);
    }
    rmbl_resume();

    ui_clear();
    ui_text(4, 4, UI_TITLE, "MAP (from your ROM)");
    ui_hline(0, 14, UI_SCR_W, UI_BORDER);

    char l[48];
    siprintf(l, "ROM: %s rev%u", rom_kind_name(rc.kind), rc.version);
    ui_text(4, 20, UI_OK, l);
    siprintf(l, "%u groups, %u maps", rc.group_count, rc.total_maps);
    ui_text(4, 30, UI_DIM, l);

    ui_hline(0, 42, UI_SCR_W, UI_BORDER);
    ui_text(4, 46, UI_TITLE, "YOU ARE HERE");
    siprintf(l, "map %u.%u  at (%d,%d)", cur.group, cur.num, cur.x, cur.y);
    ui_text(4, 58, UI_TEXT, l);

    if (hdr_ok && lay_ok) {
      siprintf(l, "size %ldx%ld blocks", (long)lay.width, (long)lay.height);
      ui_text(4, 70, UI_TEXT, l);
      siprintf(l, "mapsec %u  type %u", h.mapsec, h.map_type);
      ui_text(4, 80, UI_DIM, l);
      siprintf(l, "NPCs here: %d of %d", npc_shown, npc_total);
      ui_text(4, 92, UI_TEXT, l);
      siprintf(l, "warps %d  exits %d", warps, conns);
      ui_text(4, 102, UI_DIM, l);
      /* Reading the player's own metatile is the end-to-end proof: save -> ROM
       * header -> layout -> blockdata -> tileset resolution, all off the SD. */
      uint16_t cell = 0;
      bool cell_ok = false;
      if (cur.x >= 0 && cur.y >= 0 && cur.x < lay.width && cur.y < lay.height) {
        rmbl_pause();
        cell_ok = rom_blocks(&rc, &lay, (uint32_t)cur.y * (uint32_t)lay.width + (uint32_t)cur.x, &cell, 1);
        rmbl_resume();
      }
      if (cell_ok) {
        siprintf(l, "tile %u  coll %u  elev %u", ROM_CELL_METATILE(cell),
                 ROM_CELL_COLLISION(cell), ROM_CELL_ELEVATION(cell));
        ui_text(4, 116, UI_OK, l);
      } else {
        ui_text(4, 116, UI_WARN, "Could not read your tile");
      }
    } else {
      ui_text(4, 70, UI_WARN, "Could not read this map.");
      ui_text(4, 80, UI_DIM, "Wrong ROM for this save?");
    }

    ui_hline(0, 137, UI_SCR_W, UI_BORDER);
    ui_text(4, 141, UI_DIM, "A view map  SEL change ROM");
    ui_text(4, 151, UI_DIM, PDNA_ML_INFO_FOOT);
    if (perf_first_paint) { perf_first_paint = false; perf_span_end(); }

    u16 k = s_wait(KEY_A | KEY_B | KEY_SELECT | KEY_START);
    if ((k & (KEY_A | KEY_START)) && hdr_ok && lay_ok) {
      map_view(&rc, arena, game, cur.group, cur.num, &cur, sb1, sb2, (k & KEY_START) != 0);
      app_log_flush();                             /* one write per visit, off the render path */
      continue;                                    /* map_view restored the Mode-3 UI */
    }
    if (k & KEY_SELECT) {
      /* A fused image has exactly one ROM baked in and no filesystem to pick from. */
      if (fused) { snd_deny(); continue; }
      rmbl_pause(); f_close(&s_rf.f); rmbl_resume(); s_rf.open = false;
      app_rom_path_set(game, "");
      have = false;
      continue;
    }
    if (k & KEY_B) break;
  }

  if (s_rf.open) { rmbl_pause(); f_close(&s_rf.f); rmbl_resume(); s_rf.open = false; }
  app_arena_release();
  (void)ents_bytes;
}


/* BACKLOG #55 — a picker that also works from INSIDE a Game Boy session, where the
 * EWRAM arena (g_pc) is held for the session's whole visit (pdna_gen12_show) and
 * app_arena_acquire() therefore always returns NULL. Falling back to mon_decomp (the
 * one 8 KiB EWRAM scratch buffer every single-frame sprite decoder shares, artbuf.h)
 * costs no new EWRAM: the picker is a full-screen modal that paints only text rows
 * (the shared core's row/detail painters never touch mon_decomp), so nothing else needs the buffer
 * while it runs, and the next screen re-fetches its art after artbuf_claim() bumps
 * the epoch and invalidates whatever was memoised there.
 *
 * mon_decomp is smaller than the arena's PICK_MAX slice, so the fallback caps the
 * scan at PICK_MAX_ART entries instead — plenty for a ROM/save folder, and the
 * _Static_assert below is the host-compilable proof the math holds (there is no
 * FatFs to host-test against, but this bound needs no hardware).
 *
 * PC-dirty is a DIFFERENT acquire failure (unsaved Gen-3 box moves, unrelated to a
 * GB session) and app_arena_held() stays false for it (app_arena_acquire sets
 * g_arena_held only on success) — that case still refuses, exactly as before. */
/* BACKLOG #186: BrowseEntry is bigger than the old PickEnt (it also carries size/
 * dosdt, for the shared sort/detail-line code) -- PICK_MAX_ART shrinks to what the
 * SAME 8 KiB mon_decomp buffer actually holds at the new element size. The
 * _Static_assert is the host-compilable proof; the number is derived, not guessed. */
#define PICK_MAX_ART (int)(MON_DECOMP_BYTES / sizeof(BrowseEntry))
_Static_assert(PICK_MAX_ART * sizeof(BrowseEntry) <= MON_DECOMP_BYTES,
               "PICK_MAX_ART * sizeof(BrowseEntry) must fit the shared 8 KiB art buffer");

static BrowseEntry* pick_mem_acquire(int* cap, bool* from_artbuf) {
  uint8_t* mem = app_arena_acquire(PICK_MAX * (uint32_t)sizeof(BrowseEntry));
  if (mem) { *cap = PICK_MAX; *from_artbuf = false; return (BrowseEntry*)mem; }
  if (!app_arena_held()) { *cap = 0; *from_artbuf = false; return NULL; }  /* PC dirty: real refusal */
  artbuf_claim();          /* about to overwrite mon_decomp -- claim BEFORE the first write */
  *cap = PICK_MAX_ART; *from_artbuf = true;
  return (BrowseEntry*)mon_decomp;
}

static void pick_mem_release(bool from_artbuf) {
  if (!from_artbuf) app_arena_release();
  /* mon_decomp is shared scratch, not reference-counted -- nothing to release. */
}

/* Public wrapper for Settings > Game ROM: same picker, arena- or artbuf-backed. */
bool app_pick_rom(char* out, int out_cap) {
  int cap; bool from_artbuf;
  BrowseEntry* ents = pick_mem_acquire(&cap, &from_artbuf);
  if (!ents) return false;                   /* PC dirty: caller explains */
  bool ok = rom_pick(out, out_cap, ents, cap);
  pick_mem_release(from_artbuf);
  return ok;
}

/* The fuse writer's base picker: the same .gba browser and the same remembered folder
 * (dir_rom -- no new config key), only the title says what is being chosen. */
bool app_pick_fuse_base(char* out, int out_cap) {
  int cap; bool from_artbuf;
  BrowseEntry* ents = pick_mem_acquire(&cap, &from_artbuf);
  if (!ents) return false;
  const BrowseSpec spec = {
    .title = "Pick PokeDNA .gba", .filter_label = ".gba", .root_hint = "Open the folder with PokeDNA.",
    .match_mode = BR_MATCH_SUFFIX, .exts = k_rom_exts, .cfg_key = "dir_rom", .menu_extra = false,
    .entries = ents, .cap = cap,
  };
  bool ok = browse_pick_spec(&spec, out, out_cap);
  pick_mem_release(from_artbuf);
  return ok;
}

/* Same browser, Game Boy battery files: a Gen-1/2 save is 32 KiB (+ an optional RTC
 * tail) and carries no signature in its NAME, so the extension filter is deliberately
 * loose and pdna_gen12_mount does the real identification. */
bool app_pick_gb_save(char* out, int out_cap) {
  int cap; bool from_artbuf;
  BrowseEntry* ents = pick_mem_acquire(&cap, &from_artbuf);
  if (!ents) return false;
  const BrowseSpec spec = {
    .title = "Pick GB save", .filter_label = ".sav/.srm", .root_hint = "Open the folder with your saves.",
    .match_mode = BR_MATCH_SUFFIX, .exts = k_gbsav_exts, .cfg_key = "dir_gbsav", .menu_extra = false,
    .entries = ents, .cap = cap,
  };
  bool ok = browse_pick_spec(&spec, out, out_cap);
  pick_mem_release(from_artbuf);
  return ok;
}

/* Same browser, Game Boy CARTRIDGE dumps — the source of Gen-1/2 sprite art, so that a
 * Pokemon imported from Red or Gold can be drawn in the art it actually came from. As
 * everywhere else in PokeDNA, no game art ships with the tool: it is read at runtime from
 * the user's own cartridge, and the caller identifies the ROM by its header before
 * trusting a byte of it. The extension only narrows the list; it proves nothing. */
bool app_pick_gb_rom(char* out, int out_cap) {
  int cap; bool from_artbuf;
  BrowseEntry* ents = pick_mem_acquire(&cap, &from_artbuf);
  if (!ents) return false;
  const BrowseSpec spec = {
    .title = "Pick .gb/.gbc", .filter_label = ".gb/.gbc", .root_hint = "Open the folder with your ROMs.",
    .match_mode = BR_MATCH_SUFFIX, .exts = k_gbrom_exts, .cfg_key = "dir_gb", .menu_extra = false,
    .entries = ents, .cap = cap,
  };
  bool ok = browse_pick_spec(&spec, out, out_cap);
  pick_mem_release(from_artbuf);
  return ok;
}
