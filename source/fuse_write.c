/* fuse_write.c -- see fuse_write.h. FatFs + savefile + fuse_core; no tonc. */
#include <string.h>

#include "fuse_write.h"
#include "log.h"


const char* fw_status_str(FwStatus s) {
  switch (s) {
    case FW_OK:             return "OK";
    case FW_ALREADY:        return "already made";
    case FW_DIFFERS:        return "exists but differs";
    case FW_CANCELLED:      return "cancelled";
    case FW_TORN:           return "torn rename";
    case FW_ERR_ORDER:      return "cleanup not run";
    case FW_ERR_BASE:       return "not a PokeDNA build";
    case FW_ERR_REC:        return "bad locator record";
    case FW_ERR_GAME:       return "bad game file";
    case FW_ERR_KIND:       return "not a retail Gen-3 ROM";
    case FW_ERR_MAGIC:      return "game contains the fuse magic";
    case FW_ERR_TOOBIG:     return "too big";
    case FW_ERR_SPACE:      return "no space";
    case FW_ERR_FRAG:       return "too fragmented";
    case FW_ERR_IO:         return "I/O error";
    case FW_ERR_UNVERIFIED: return "not verified";
    case FW_ERR_DIR:        return "folder error";
    default:                return "?";
  }
}

FuseJob* fw_job_init(void* mem, uint32_t mem_bytes, uint32_t game_bytes, FuseKindFn kind) {
  uintptr_t a = ((uintptr_t)mem + 3u) & ~(uintptr_t)3u;
  uint32_t slack = (uint32_t)(a - (uintptr_t)mem);
  FuseJob* j;
  if (!mem || mem_bytes < slack + (uint32_t)sizeof(FuseJob) + 2u * FW_CHUNK) return NULL;
  j = (FuseJob*)a;
  memset(j, 0, sizeof *j);
  j->scratch = (uint8_t*)a + ((sizeof(FuseJob) + 3u) & ~3u);
  j->cmp = j->scratch + FW_CHUNK;
  j->game_bytes = game_bytes;
  j->kind = kind;
  return j;
}

/* A RomReadFn over one FIL (the base or the game). */
static bool fw_fil_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FIL* f = (FIL*)ctx;
  UINT br = 0;
  if (!f || !dst) return false;
  if (!len) return true;
  if ((uint32_t)f_tell(f) != off && f_lseek(f, (FSIZE_t)off) != FR_OK) return false;
  if ((uint32_t)f_tell(f) != off) return false;
  if (f_read(f, dst, len, &br) != FR_OK || br != len) return false;
  return true;
}

void fw_close(FuseJob* j) {
  if (!j) return;
  if (j->base.obj.fs) f_close(&j->base);
  if (j->game.obj.fs) f_close(&j->game);
}

/* ---- the leftover-.tmp cleanup (design 5.7) ------------------------------------- */
static bool ends_tmp(const char* s) {
  size_t n = strlen(s);
  if (n < 4) return false;
  s += n - 4;
  return s[0] == '.' && (s[1] | 0x20) == 't' && (s[2] | 0x20) == 'm' && (s[3] | 0x20) == 'p';
}

static bool join_path(char* out, const char* name) {
  size_t d = strlen(FW_DIR), n = strlen(name);
  if (d + 1u + n + 1u > FW_PATH_MAX) return false;
  memcpy(out, FW_DIR, d); out[d] = '/'; memcpy(out + d + 1u, name, n + 1u);
  return true;
}

/* Start cluster of `path` (read-only open, borrowing j->game as the probe handle). */
static bool probe_sclust(FuseJob* j, const char* path, uint32_t* out) {
  if (f_open(&j->game, path, FA_READ) != FR_OK) return false;
  *out = (uint32_t)j->game.obj.sclust;
  f_close(&j->game);
  return true;
}

__attribute__((noinline))
static FwStatus cleanup_scan(FuseJob* j, uint32_t* n_out) {
  uint32_t n = 0;
  char p[FW_PATH_MAX];
  if (f_opendir(&j->dir, FW_DIR) != FR_OK) return FW_ERR_DIR;
  for (;;) {
    if (f_readdir(&j->dir, &j->fno) != FR_OK) { f_closedir(&j->dir); return FW_ERR_DIR; }
    if (!j->fno.fname[0]) break;
    if (j->fno.fattrib & AM_DIR) continue;
    if (n >= FW_DIR_CAP || !join_path(p, j->fno.fname)) { f_closedir(&j->dir); return FW_ERR_DIR; }
    if (!probe_sclust(j, p, &j->ents[n].sclust)) { f_closedir(&j->dir); return FW_ERR_DIR; }
    j->ents[n].tmp = ends_tmp(j->fno.fname) ? 1u : 0u;
    n++;
  }
  f_closedir(&j->dir);
  *n_out = n;
  return FW_OK;
}

__attribute__((noinline))
static FwStatus cleanup_delete(FuseJob* j, uint32_t n) {
  uint32_t i = 0;
  char p[FW_PATH_MAX];
  if (f_opendir(&j->dir, FW_DIR) != FR_OK) return FW_ERR_DIR;
  for (;;) {
    if (f_readdir(&j->dir, &j->fno) != FR_OK) { f_closedir(&j->dir); return FW_ERR_DIR; }
    if (!j->fno.fname[0]) break;
    if (j->fno.fattrib & AM_DIR) continue;
    if (i >= n) { f_closedir(&j->dir); return FW_ERR_DIR; }      /* the folder changed under us */
    if (j->ents[i].tmp) {
      uint32_t again;
      if (!join_path(p, j->fno.fname) || !probe_sclust(j, p, &again) || again != j->ents[i].sclust) {
        f_closedir(&j->dir); return FW_ERR_DIR;
      }
      if (f_unlink(p) != FR_OK) { f_closedir(&j->dir); return FW_ERR_DIR; }
      log_line("fuse: removed leftover %s", p);
    }
    i++;
  }
  f_closedir(&j->dir);
  return FW_OK;
}

FwStatus fw_cleanup(FuseJob* j) {
  uint32_t n = 0, i, k;
  FRESULT fr;
  FwStatus st;
  if (!j) return FW_ERR_DIR;
  fr = f_mkdir("/PokeDNA");
  if (fr != FR_OK && fr != FR_EXIST) return FW_ERR_DIR;
  fr = f_mkdir(FW_DIR);
  if (fr != FR_OK && fr != FR_EXIST) return FW_ERR_DIR;
  st = cleanup_scan(j, &n);
  if (st != FW_OK) return st;
  for (i = 0; i < n; i++) {
    if (!j->ents[i].tmp || j->ents[i].sclust == 0u) continue;
    for (k = 0; k < n; k++) {
      if (k != i && j->ents[k].sclust == j->ents[i].sclust) {
        log_line("fuse: torn rename");          /* the .tmp and another file share one chain */
        return FW_TORN;                          /* delete NEITHER */
      }
    }
  }
  st = cleanup_delete(j, n);
  if (st != FW_OK) return st;
  j->cleaned = true;
  return FW_OK;
}

/* ---- prepare -------------------------------------------------------------------- */
static bool kind_default(FuseJob* j) {
  return rom_open(&j->rc, fw_fil_read, &j->game, j->game_bytes);
}

/* ASCII case-insensitive path compare that skips a leading "0:" drive prefix (FAT names fold case). */
static const char* fw_skip_drive(const char* p) {
  return (p[0] == '0' && p[1] == ':') ? p + 2 : p;
}
static bool fw_path_eq(const char* a, const char* b) {
  size_t i;
  a = fw_skip_drive(a); b = fw_skip_drive(b);
  for (i = 0; i < FF_MAX_LFN + 8u; i++) {
    char ca = a[i], cb = b[i];
    if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 'a' + 'A');
    if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 'a' + 'A');
    if (ca != cb) return false;
    if (ca == 0) return true;
  }
  return false;
}

FwStatus fw_prepare(FuseJob* j, const char* base_path, const char* game_path) {
  uint8_t hdr[0xC0];
  FuseFind ff;
  FuseRec rec;
  uint32_t bsize, gsize;
  size_t d, n;
  if (!j || !base_path || !game_path) return FW_ERR_BASE;
  if (!j->cleaned) return FW_ERR_ORDER;
  fw_close(j);
  if (f_open(&j->base, base_path, FA_READ) != FR_OK) return FW_ERR_BASE;
  bsize = (uint32_t)f_size(&j->base);
  if (f_size(&j->base) < 0x100) { fw_close(j); return FW_ERR_BASE; }
  /* design 5.1: only a PokeDNA build can be a base (header title starts "PokeDNA") (review F6). */
  if (!fw_fil_read(&j->base, 0xA0, hdr, 12u)) { fw_close(j); return FW_ERR_IO; }
  if (memcmp(hdr, "PokeDNA", 7) != 0) { fw_close(j); return FW_ERR_BASE; }
  ff = fuse_rec_find(fw_fil_read, &j->base, bsize, j->scratch, FW_CHUNK, &j->rec_off, &rec,
                     &j->base_len);
  if (ff == FUSE_FIND_IO) { fw_close(j); return FW_ERR_IO; }
  if (ff != FUSE_FIND_OK) { fw_close(j); return FW_ERR_REC; }
  if (!fuse_layout(j->base_len, j->game_bytes, &j->lay)) { fw_close(j); return FW_ERR_TOOBIG; }
  if (!fuse_base_crc(fw_fil_read, &j->base, j->rec_off, j->base_len, j->lay.offset,
                     j->scratch, FW_CHUNK, &j->base_crc)) { fw_close(j); return FW_ERR_IO; }
  if (f_open(&j->game, game_path, FA_READ) != FR_OK) { fw_close(j); return FW_ERR_GAME; }
  gsize = (uint32_t)f_size(&j->game);
  if (gsize != j->game_bytes || !fw_fil_read(&j->game, 0, hdr, sizeof hdr)) {
    fw_close(j); return FW_ERR_GAME;
  }
  memcpy(j->code, hdr + 0xAC, 4);
  j->rev = hdr[0xBC];
  if (!(j->kind ? j->kind(fw_fil_read, &j->game, j->game_bytes) : kind_default(j))) {
    fw_close(j); return FW_ERR_KIND;
  }
  if (!fuse_name(j->code, j->rev, j->base_crc, j->name, sizeof j->name)) {
    fw_close(j); return FW_ERR_KIND;
  }
  d = strlen(FW_DIR); n = strlen(j->name);
  if (d + 1u + n + 1u > sizeof j->path) { fw_close(j); return FW_ERR_DIR; }
  memcpy(j->path, FW_DIR, d); j->path[d] = '/'; memcpy(j->path + d + 1u, j->name, n + 1u);
  /* Re-fusing a fused copy would unlink the base this job still holds open (review F4). */
  if (fw_path_eq(base_path, j->path)) { fw_close(j); return FW_ERR_BASE; }
  j->have_tr = false;
  j->game_pass = 0;
  log_line("fuse: base=%lu rec=%lu O=%lu total=%lu name=%s", (unsigned long)j->base_len,
           (unsigned long)j->rec_off, (unsigned long)j->lay.offset, (unsigned long)j->lay.total,
           j->name);
  return FW_OK;
}

/* ---- space ---------------------------------------------------------------------- */
FwStatus fw_space(FuseJob* j) {
  DWORD nclst = 0;
  FATFS* fs = NULL;
  uint64_t have, need;
  if (!j) return FW_ERR_IO;
  if (f_getfree("", &nclst, &fs) != FR_OK || !fs) return FW_ERR_IO;
  have = (uint64_t)nclst * fs->csize * FF_MIN_SS;
  need = (uint64_t)j->lay.total + 65536u;
  j->need_kb = (uint32_t)(need / 1024u);
  j->have_kb = (uint32_t)(have / 1024u);
  return have >= need ? FW_OK : FW_ERR_SPACE;
}

/* ---- the generator --------------------------------------------------------------- */
static bool gen_fail(FuseJob* j) { j->failed = true; return false; }

/* A fuse magic anywhere in the game (any alignment, across chunk seams). Pass 1 only. */
static bool magic_in(FuseJob* j, const uint8_t* p, uint32_t n) {
  uint8_t t[16], k_magic[FUSE_REC_BYTES];   /* built, never stored: the plain magic must not be linked twice */
  uint32_t c = j->carry_n_, m = n < 7u ? n : 7u, i;
  fuse_rec_pack(k_magic, 0, 0);
  memcpy(t, j->carry, c);
  memcpy(t + c, p, m);
  for (i = 0; i + 8u <= c + m; i++) if (memcmp(t + i, k_magic, 8) == 0) return true;
  for (i = 0; i + 8u <= n; i++) if (p[i] == 'P' && memcmp(p + i, k_magic, 8) == 0) return true;
  if (n >= 7u) { memcpy(j->carry, p + n - 7u, 7u); j->carry_n_ = 7u; }
  else {
    uint32_t tot = c + n, keep = tot < 7u ? tot : 7u;
    memcpy(t, j->carry, c); memcpy(t + c, p, n);
    memcpy(j->carry, t + tot - keep, keep); j->carry_n_ = keep;
  }
  return false;
}

static bool trailer_ready(FuseJob* j) {
  uint32_t crc, fnv;
  if (!fuse_game_end(&j->gh, &crc, &fnv)) return false;
  if (!j->have_tr) {
    j->tr.code[0] = j->code[0]; j->tr.code[1] = j->code[1];
    j->tr.code[2] = j->code[2]; j->tr.code[3] = j->code[3];
    j->tr.rev = j->rev;
    j->tr.rom_size = j->game_bytes;
    j->tr.game_crc = crc; j->tr.game_fnv = fnv;
    j->tr.base_crc = j->base_crc;
    j->tr.tail_pad = FUSE_TAIL_PAD;
    j->tr.total = j->lay.total;
    fuse_trailer_pack(&j->tr, j->trailer);
    j->have_tr = true;
    return true;
  }
  return crc == j->tr.game_crc && fnv == j->tr.game_fnv;     /* a later pass must agree */
}

static bool fw_gen(void* vj, uint32_t off, uint8_t* dst, uint32_t want) {
  FuseJob* j = (FuseJob*)vj;
  uint32_t done = 0;
  if (!j || !dst) return false;
  if (off == 0u) {                                             /* a new pass */
    j->next_off = 0; j->game_pass++; j->game_pos = 0; j->carry_n_ = 0; j->fin_ = false;
    fuse_game_begin(&j->gh, j->game_bytes);
  }
  if (off != j->next_off || (uint64_t)off + want > j->lay.total) return gen_fail(j);
  while (done < want) {
    uint32_t o = off + done, n = want - done;
    if (o < j->base_len) {
      uint32_t r0 = j->rec_off, r1 = j->rec_off + FUSE_REC_BYTES, a, b;
      if (n > j->base_len - o) n = j->base_len - o;
      if (!fw_fil_read(&j->base, o, dst + done, n)) return gen_fail(j);
      a = o > r0 ? o : r0; b = (o + n) < r1 ? (o + n) : r1;   /* patch the record */
      if (a < b) {
        uint8_t rb[FUSE_REC_BYTES];
        fuse_rec_pack(rb, j->lay.offset, j->game_bytes);
        memcpy(dst + done + (a - o), rb + (a - r0), b - a);
      }
    } else if (o < j->lay.offset) {
      if (n > j->lay.offset - o) n = j->lay.offset - o;
      memset(dst + done, 0xFF, n);
    } else if (o < j->lay.trailer_off) {
      if (n > j->lay.trailer_off - o) n = j->lay.trailer_off - o;
      if (!fw_fil_read(&j->game, o - j->lay.offset, dst + done, n)) return gen_fail(j);
      if (!fuse_game_feed(&j->gh, dst + done, n)) return gen_fail(j);
      if (j->game_pass == 1u && magic_in(j, dst + done, n)) { j->magic_bad = true; return gen_fail(j); }
      j->game_pos += n;
    } else if (o < j->lay.tail_off) {
      if (n > j->lay.tail_off - o) n = j->lay.tail_off - o;
      if (!j->fin_) { if (!trailer_ready(j)) return gen_fail(j); j->fin_ = true; }
      memcpy(dst + done, j->trailer + (o - j->lay.trailer_off), n);
    } else {
      memset(dst + done, 0xFF, n);
    }
    done += n;
  }
  j->next_off = off + want;
  return true;
}

/* ---- hooks into sf_write_verified_stream_ex --------------------------------------- */
static bool fw_prog(void* u, int pass, uint32_t done, uint32_t total) {
  FuseJob* j = (FuseJob*)u;
  return !j->progress || j->progress(j->uctx, pass, done, total);
}

/* Every byte of pass 0 (as written) and pass 2 (re-read off the card, final file). */
static void fw_seen(void* u, int pass, uint32_t off, const uint8_t* buf, uint32_t n) {
  FuseJob* j = (FuseJob*)u;
  if (pass == 0) {
    if (off == 0) fuse_crc_begin(&j->crc_w);
    fuse_crc_feed(&j->crc_w, buf, n);
  } else if (pass == 2) {
    uint32_t a, b;
    if (off == 0) { fuse_crc_begin(&j->crc_f); fuse_game_begin(&j->gh_f, j->game_bytes); j->tr_f_got = 0; }
    fuse_crc_feed(&j->crc_f, buf, n);
    a = off > j->lay.offset ? off : j->lay.offset;
    b = (off + n) < j->lay.trailer_off ? (off + n) : j->lay.trailer_off;
    if (a < b) (void)fuse_game_feed(&j->gh_f, buf + (a - off), b - a);
    a = off > j->lay.trailer_off ? off : j->lay.trailer_off;
    b = (off + n) < j->lay.tail_off ? (off + n) : j->lay.tail_off;
    if (a < b) { memcpy(j->tr_f + (a - j->lay.trailer_off), buf + (a - off), b - a); j->tr_f_got += b - a; }
  }
}

/* After a clean sf_write_verified_stream_ex: the independent re-derivations the byte compare
 * does not give by itself: the card's final bytes hash to what the write pass wrote, the
 * canonical game hash of the FINAL file equals the trailer's, and the trailer is self-valid. */
static bool final_checks(FuseJob* j) {
  FuseTrailer t;
  uint32_t crc, fnv;
  if (fuse_crc_end(&j->crc_w) != fuse_crc_end(&j->crc_f)) return false;
  if (j->tr_f_got != FUSE_TRAILER_BYTES || memcmp(j->tr_f, j->trailer, FUSE_TRAILER_BYTES) != 0) return false;
  if (!fuse_trailer_unpack(j->tr_f, &t)) return false;
  if (!fuse_game_end(&j->gh_f, &crc, &fnv)) return false;
  return crc == t.game_crc && fnv == t.game_fnv && t.base_crc == j->base_crc;
}

FwStatus fw_make(FuseJob* j, bool replace, SfProgressFn progress, void* uctx) {
  SfStreamEx ex;
  SfStatus st;
  FwStatus fs;
  if (!j) return FW_ERR_IO;
  if (!j->cleaned) return FW_ERR_ORDER;
  if (!j->base.obj.fs || !j->game.obj.fs) return FW_ERR_BASE;
  j->progress = progress; j->uctx = uctx;
  j->failed = false; j->magic_bad = false; j->game_pass = 0; j->have_tr = false;
  memset(&ex, 0, sizeof ex);
  ex.cmp = j->cmp; ex.uctx = j; ex.progress = fw_prog; ex.seen = NULL; ex.tmp = FW_TMP;

  if (!replace && f_stat(j->path, &j->fno) == FR_OK) {
    st = sf_verify_stream(j->path, fw_gen, j, j->lay.total, j->scratch, FW_CHUNK, &ex);
    if (st == SF_OK) return FW_ALREADY;
    if (st == SF_ERR_CANCEL) return FW_CANCELLED;
    if (j->magic_bad) return FW_ERR_MAGIC;
    if (st == SF_ERR_VERIFY && !j->failed) return FW_DIFFERS;
    return FW_ERR_IO;
  }

  fs = fw_space(j);
  if (fs != FW_OK) return fs;
  ex.seen = fw_seen;
  ex.prealloc = true; ex.clmt = j->clmt; ex.clmt_items = FW_CLMT_ITEMS; ex.max_runs = FW_RUNS_MAX;
  st = sf_write_verified_stream_ex(j->path, fw_gen, j, j->lay.total, j->scratch, FW_CHUNK, &ex);
  j->runs = ex.runs; j->contiguous = ex.contiguous;
  switch (st) {
    case SF_OK:
      if (!final_checks(j)) { log_line("fuse: final checks failed"); return FW_ERR_UNVERIFIED; }
      log_line("fuse: wrote %s runs=%lu%s", j->name, (unsigned long)ex.runs, ex.contiguous ? " (contiguous)" : "");
      return FW_OK;
    case SF_ERR_CANCEL:     return FW_CANCELLED;
    case SF_ERR_SPACE:      return FW_ERR_SPACE;
    case SF_ERR_FRAG:       return FW_ERR_FRAG;
    case SF_ERR_UNVERIFIED:
    case SF_ERR_RENAME:     return FW_ERR_UNVERIFIED;
    default:
      if (j->magic_bad) return FW_ERR_MAGIC;
      log_line("fuse: write failed (%s)", sf_status_str(st));
      return FW_ERR_IO;
  }
}
