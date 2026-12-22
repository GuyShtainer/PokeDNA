/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SAVE_SECOND_H
#define SAVE_SECOND_H

/*
 * save_second -- the rules of the "second copy" save (B559, slice A). PURE C: stdint, stdbool, string,
 * gen1/gen2/gen3_save.h and journal.h only. No tonc, FatFs, stdio, malloc or statics.
 *
 * What it decides: how a save is written in pieces (which pieces, in which order, which check value is
 * spoiled first and put right last), what the record beside the copy says, and, from the pieces found on
 * the card after a power cut, whether the order of writes explains them (proof) or not.
 * Every function reads ONE piece at a time; nobody holds two whole images on the cartridge.
 *
 * Words. Piece: 1024 bytes for Gen 3, 512 for Game Boy; at most 128. Mark: check bytes spoiled first and put
 * right last. Shadow: the edited slot's OLD content, counter one lower, in the other slot. Ops: S(m) spoil
 * mark m; P(g) write the pieces of group g that differ, except mark pieces; V(g) read group g back; F(m) write
 * the whole piece holding mark m from the new image. V skips a mark piece whose F has not run yet.
 */

#include <stdint.h>
#include <stdbool.h>

#define SS_REC_BYTES   1024u
#define SS_PIECES_MAX  128u
#define SS_OPS_MAX     12
#define SS_DIR         "/PokeDNA/second/"

enum { SS_G3 = 1, SS_G2_GS = 2, SS_G2_CRYSTAL = 3, SS_G1 = 4 };   /* 0 = no kind (a record with no plan) */

/* The op codes are the letters of the brief's tables, so a record reads as text. */
#define SS_OP_S 'S'
#define SS_OP_P 'P'
#define SS_OP_V 'V'
#define SS_OP_F 'F'

typedef struct {
  uint32_t len, mark[2];            /* plan length (32768 for Game Boy); byte offset of each mark */
  uint16_t piece;                   /* piece size in bytes: 1024 or 512 */
  uint8_t  kind, nmark, marklen, shadow, nop, slot;
  uint8_t  spoil[2][2], old[2][2];  /* per mark: the spoiled bytes, the OLD bytes */
  struct { uint8_t op, arg; } op[SS_OPS_MAX];
  uint8_t  grp[32];                 /* 2 bits a piece */
  uint8_t  g1old[19];               /* Gen 1: running old sum at the 19 cuts (plan time only, not in the record) */
  uint8_t  mark_out;                /* plan time only. Gen 2: a mark piece also holds a changed byte outside both regions; Gen 3: no shadow, yet the image changes the other slot (then no plan) */
} SsPlan;

_Static_assert(sizeof(SsPlan) <= 128, "SsPlan must stay small: it lives on the cartridge stack");

typedef enum { SS_WHOLE = 0, SS_LOADS = 1, SS_DEAD = 2, SS_UNKNOWN = 3 } SsState;

/* ---- names ---------------------------------------------------------------------------------------- */
/* FNV-1a (32 bit) over the whole path, ASCII lower-cased. */
uint32_t ss_path_hash(const char* path);
/* SS_DIR + file name cut to 48 characters + "." + 8 lower-case hex digits of ss_path_hash + ext
 * (ext carries its dot: ".sav", ".rec", ".kept.sav"). false if cap is too small. */
bool ss_name(const char* path, char* out, unsigned cap, const char* ext);

/* ---- the Gen 3 shadow ----------------------------------------------------------------------------- */
/* dest[s] = section position in the other slot for position s of slotA. If the other slot is
 * gen3_slot_consistent the id sits where it sits now there; else dest[s] = s. false (no shadow) when slotA's
 * counter is 0 (or slotA is not one coherent slot, which no shadow could copy). `save` holds both slots. */
bool ss_shadow_map(const uint8_t* save, int slotA, uint8_t dest[14]);
/* The caller has put the old sections in place: set the counter (+0xFFC) of all 14 sections of the other
 * slot to N-1 (N = slotA's counter), then true only if that slot passes the exact test of ss_state. */
bool ss_shadow_finish(uint8_t* save, int slotA);

/* ---- the plan and the record ---------------------------------------------------------------------- */
/* Gen 3 if len is 131072 or 65536; Game Boy if len is 32768..32816 and g2_detect knows it (GS or Crystal,
 * western) or its Gen 1 checksum holds; plan length is 32768 for Game Boy. Anything else: false. */
bool ss_plan_begin(SsPlan* pl, const uint8_t* img, uint32_t len, int slot, bool shadow);
/* For every piece p ascending: stores the piece's old CRC in rec, compares, sets the group, keeps old mark bytes.
 * oldpiece holds the piece p of the file now on the card (piece bytes). */
void ss_plan_old(SsPlan* pl, uint8_t* rec, const uint8_t* img, unsigned p, const uint8_t* oldpiece);
/* Ops, spoil values and the rest of the record (SS_REC_BYTES at rec). */
void ss_plan_end(SsPlan* pl, uint8_t* rec, const char* path, const uint8_t* img);
/* A record with nop = 0: no usable .sav to start from, or an unknown kind. */
void ss_rec_noplan(uint8_t* rec, const char* path, const uint8_t* img, uint32_t len);
/* Magic, own CRC, len, path hash and every field in range; fills *out from the record. */
bool ss_rec_check(const uint8_t* rec, const char* path, uint32_t len, SsPlan* out);
/* Fields of a record, for the writer (meaningful only for a record ss_rec_check accepted; ss_rec_len may be read first,
 * to learn which len to check against). */
uint32_t ss_rec_len(const uint8_t* rec);
uint32_t ss_rec_tid(const uint8_t* rec);
uint32_t ss_rec_piece_crc(const uint8_t* rec, unsigned p);   /* ss_piece_crc of the OLD piece p */
uint32_t ss_rec_imgcrc(const uint8_t* rec);   /* jrn_crc32_update over the new image's plan length */
/* Gen 3: the trainer ids of the id-0 section of the slot gen3_parse_into picks (+0x0A, u32); Gen 2: the 2 bytes
 * at 0x2009; Gen 1: the 2 bytes at GEN1_OFF_TRAINER_ID (both big-endian). 0 if nothing is readable. */
uint32_t ss_trainer_id(const uint8_t* img, uint32_t len);
/* CRC (jrn_crc32_update chain) of piece p held in buf; the bytes the games use as scratch count as 0: Gen 1 below
 * 0x0598; Gen 2 below 0x0600 and 0x0C60..0x0C6F (Crystal) or 0x0C60..0x0C6A (GS). Every per-piece CRC goes through it. */
uint32_t ss_piece_crc(const SsPlan* pl, unsigned p, const uint8_t* buf);
/* The mark (0 or 1) held by piece p, or -1. */
int ss_mark_of_piece(const SsPlan* pl, unsigned p);

/* ---- the state of a save -------------------------------------------------------------------------- */
/* SS_WHOLE, SS_LOADS (the game still loads it), SS_DEAD, SS_UNKNOWN (a size we do not handle). */
SsState ss_state(const uint8_t* img, uint32_t len);

/* ---- the proof ------------------------------------------------------------------------------------ */
/* cls: 4 bits a piece, 64 bytes; the caller zeroes it and leaves an unreadable piece at 0.
 * Bits: 1 OLD, 2 NEW, 4 SPOILED, 8 SAME (old CRC equals the new CRC). newMark = the NEW bytes of the mark held by
 * piece p (marklen bytes), taken from the second copy. */
void ss_proof_piece(const SsPlan* pl, const uint8_t* rec, uint8_t cls[64], unsigned p, const uint8_t* buf,
                    uint32_t crcNew, const uint8_t newMark[2]);
/* Replays the ops: true if some write k has every OTHER piece as expected before it. false for nop = 0, when every
 * piece is OLD (nothing was written: the user was told so) and when every piece is NEW (nothing to finish). */
bool ss_proof_end(const SsPlan* pl, const uint8_t cls[64]);

#endif /* SAVE_SECOND_H */
