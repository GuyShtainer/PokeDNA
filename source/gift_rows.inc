/* The listed event, GameCube-gift and Colosseum/XD Pokemon (B577). Included by source/gift_check.c only.
 *
 * Source: PKHeX (https://github.com/kwsch/PKHeX), Copyright Kaphotics, GPL-3.0-or-later:
 * EncountersWC3.cs, Distribution3JPN.cs, Encounters3RSE.cs, Encounters3Colo.cs, Encounters3ColoShadow.cs,
 * Encounters3XD.cs and Encounters3XDShadow.cs, as at commit 393742353e7f679f5be8838b30acfd362e05bf98.
 * Modified 2026-12-26: facts only, own layout and order. Numbers only; no PKHeX program code.
 * NOT checked against a game or an original gift.
 *
 * Every table is static const: no row has a name outside gift_check.c. Species are National Dex numbers,
 * sorted. Rows are typed by hand. */
#ifndef GIFT_ROWS_INC
#define GIFT_ROWS_INC

typedef struct { uint16_t species, tid; uint8_t level, group; uint16_t rule; } GiftEv;      /* species = National number */
typedef struct { uint8_t code[7], lang, group; } GiftName;                                  /* 0xFF ends the name; lang = bit per language byte */
typedef struct { uint16_t species; uint8_t level, kind; uint8_t place[4]; } GiftGc;         /* unused place = 0xFF; Poke Spot: level = highest, lowest is 10 */
typedef struct { uint16_t species, move; } GiftMove;                                        /* species National, bit 15 set = XD, clear = Colosseum; sorted */
_Static_assert(sizeof(GiftEv) == 8, "GiftEv");
_Static_assert(sizeof(GiftName) == 9, "GiftName");
_Static_assert(sizeof(GiftGc) == 8, "GiftGc");
_Static_assert(sizeof(GiftMove) == 4, "GiftMove");

/* ---- GiftEv.rule ----------------------------------------------------------- */
enum {
  GM_ANTI = 0,   /* 16-bit seed, +8 when the PID would be shiny                       */
  GM_KEPT,       /* 16-bit seed, PID kept as rolled                                   */
  GM_TABLE,      /* 16-bit table seed, two calls later, +8 when shiny                 */
  GM_XOR,        /* 32-bit seed, high PID half mixed with the ids                     */
  GM_BERRY,      /* seeds 0-213, shiny forced                                         */
  GM_GC,         /* GameCube generator, shiny rolls thrown away                       */
  GM_GC_JP,      /* the same, Japanese only                                           */
  GM_UNREAD_NS,  /* method not checked, never shiny                                   */
  GM_UNREAD      /* method not checked                                                */
};
#define GR_METHOD(r)  ((r) & 15u)
#define GR_S          (1u << 4)     /* origin Sapphire; none of the two = Ruby           */
#define GR_RS         (2u << 4)     /* either                                            */
#define GR_ORIGIN(r)  (((r) >> 4) & 3u)
#define GR_MALE       (1u << 6)     /* trainer gender; none of the two = either          */
#define GR_FEMALE     (2u << 6)
#define GR_GENDER(r)  (((r) >> 6) & 3u)
#define GR_EVENT      (1u << 8)     /* the event (fateful) bit is set                    */
#define GR_SIDFREE    (1u << 9)     /* any secret id; otherwise it must be 0             */
#define GR_FLY        (1u << 11)    /* the row's special move                            */
#define GR_SURF       (2u << 11)
#define GR_REFRESH    (3u << 11)
#define GR_SPITE      (4u << 11)
#define GR_TIDRANGE   (1u << 10)    /* any trainer id 1-2999 (secret id 0); tid is not used */
#define GR_SPECIAL(r) (((r) >> 11) & 7u)

/* ---- trainer names, one group per distinct list of names ------------------- */
enum {
  GN_MYSTRY, GN_WISHMKR, GN_CHANNEL, GN_JP_RUBY, GN_JP_SAPPHIRE, GN_NEGAI, GN_TANABATA, GN_ANA, GN_POKEPARK,
  GN_YOKOHAMA, GN_HADOU, GN_GW, GN_SAPPORO, GN_SUNDAY, GN_FESTA, GN_MITSURIN, GN_EN_RUBY, GN_EN_SAPPHIRE,
  GN_TENTH, GN_AURA, GN_ROCKS, GN_DOEL, GN_SPACEC, GN_10ANIV, GN_PCJP, GN_PCJP_5,
  GN_PCNY_BC, GN_PCNY_BCD, GN_PCNY_CD,   /* Pokemon Center New York, by the machine letters */
  GN_NONE = 0xFF   /* no name is compared */
};
#define GL_JP  (1u << 1)
#define GL_EN  (1u << 2)
#define GL_FR  (1u << 3)
#define GL_IT  (1u << 4)
#define GL_DE  (1u << 5)
#define GL_ES  (1u << 7)
#define GL_ANY_BUT_JP (GL_EN | GL_FR | GL_IT | GL_DE | GL_ES)

/* Source: EncountersWC3.cs (the common, Japanese and international lists), read 2026-12-26. Game character
 * codes of the trainer names. The PC Japan city names are from Distribution3JPN.cs, read 2026-12-26. */
static const GiftName k_gift_names[] = {
  { { 0xC7,0xD3,0xCD,0xCE,0xCC,0xD3,0xFF }, GL_EN, GN_MYSTRY },                 /* MYSTRY  */
  { { 0xD1,0xC3,0xCD,0xC2,0xC7,0xC5,0xCC }, GL_EN, GN_WISHMKR },                /* WISHMKR */
  { { 0xBD,0xC2,0xBB,0xC8,0xC8,0xBF,0xC6 }, GL_ANY_BUT_JP, GN_CHANNEL },        /* CHANNEL */
  { { 0x79,0x97,0xAE,0xFF },                GL_JP, GN_JP_RUBY },                /* ルビー       */
  { { 0x5B,0x6C,0x7F,0x52,0x51,0xFF },      GL_JP, GN_JP_SAPPHIRE },            /* サファイア   */
  { { 0x68,0x87,0x52,0x9A,0x5C,0xFF },      GL_JP, GN_NEGAI },                  /* ネガイボシ   */
  { { 0x60,0x65,0x96,0x60,0xFF },           GL_JP, GN_TANABATA },               /* タナバタ     */
  { { 0xBB,0xC8,0xBB,0xFF },                GL_JP, GN_ANA },                    /* ＡＮＡ       */
  { { 0x9F,0x59,0x9B,0xAE,0x58,0xFF },      GL_JP, GN_POKEPARK },               /* ポケパーク   */
  { { 0x76,0x5A,0x6A,0x6F,0xFF },           GL_JP, GN_YOKOHAMA },               /* ヨコハマ     */
  { { 0x6A,0x95,0x53,0xFF },                GL_JP, GN_HADOU },                  /* ハドウ       */
  { { 0xC1,0xD1,0xFF },                     GL_JP, GN_GW },                     /* ＧＷ         */
  { { 0x5B,0xA0,0x9F,0x7B,0xFF },           GL_JP, GN_SAPPORO },                /* サッポロ     */
  { { 0x5B,0x7E,0x94,0xAE,0xFF },           GL_JP, GN_SUNDAY },                 /* サンデー     */
  { { 0x6C,0x82,0x5D,0x60,0xFF },           GL_JP, GN_FESTA },                  /* フェスタ     */
  { { 0x70,0x62,0x78,0x7E,0xFF },           GL_JP, GN_MITSURIN },               /* ミツリン     */
  { { 0xCC,0xCF,0xBC,0xD3,0xFF },           GL_EN, GN_EN_RUBY },                /* RUBY    */
  { { 0xCD,0xBB,0xCA,0xC2,0xC3,0xCC,0xBF }, GL_EN, GN_EN_SAPPHIRE },            /* SAPHIRE */
  { { 0xA2,0xA1,0xBB,0xC8,0xC8,0xC3,0xD0 }, GL_EN | GL_FR, GN_TENTH },          /* 10ANNIV */
  { { 0xA2,0xA1,0xC4,0xBB,0xC2,0xCC,0xBF }, GL_DE, GN_TENTH },                  /* 10JAHRE */
  { { 0xA2,0xA1,0xBB,0xC8,0xC8,0xC3,0xFF }, GL_IT, GN_TENTH },                  /* 10ANNI  */
  { { 0xA2,0xA1,0xBB,0xC8,0xC3,0xD0,0xFF }, GL_ES, GN_TENTH },                  /* 10ANIV  */
  { { 0xBB,0xE9,0xE6,0xD5,0xFF },           GL_ANY_BUT_JP, GN_AURA },           /* Aura    */
  { { 0xCC,0xC9,0xBD,0xC5,0xCD,0xFF },      GL_EN, GN_ROCKS },                  /* ROCKS   */
  { { 0xBE,0xC9,0xBF,0xC6,0xFF },           GL_EN, GN_DOEL },                   /* DOEL    */
  { { 0xCD,0xCA,0xBB,0xBD,0xBF,0x00,0xBD }, GL_EN, GN_SPACEC },                 /* SPACE C */
  { { 0xA2,0xA1,0x00,0xBB,0xC8,0xC3,0xD0 }, GL_EN, GN_10ANIV },                 /* 10 ANIV */
  /* PC Japan: six cities, five for the 60505 group */
  { { 0x64,0x53,0x57,0x86,0xAE,0xFF },      GL_JP, GN_PCJP },                   /* トウキョー */
  { { 0x76,0x5A,0x6A,0x6F,0xFF },           GL_JP, GN_PCJP },                   /* ヨコハマ   */
  { { 0x65,0x8B,0x74,0xFF },                GL_JP, GN_PCJP },                   /* ナゴヤ     */
  { { 0x55,0xAE,0x5B,0x56,0xFF },           GL_JP, GN_PCJP },                   /* オーサカ   */
  { { 0x6C,0x58,0x55,0x56,0xFF },           GL_JP, GN_PCJP },                   /* フクオカ   */
  { { 0x5B,0xA0,0x9F,0x7B,0xFF },           GL_JP, GN_PCJP },                   /* サッポロ   */
  { { 0x64,0x53,0x57,0x86,0xAE,0xFF },      GL_JP, GN_PCJP_5 },
  { { 0x76,0x5A,0x6A,0x6F,0xFF },           GL_JP, GN_PCJP_5 },
  { { 0x65,0x8B,0x74,0xFF },                GL_JP, GN_PCJP_5 },
  { { 0x55,0xAE,0x5B,0x56,0xFF },           GL_JP, GN_PCJP_5 },
  { { 0x6C,0x58,0x55,0x56,0xFF },           GL_JP, GN_PCJP_5 },
  /* Pokemon Center New York: "PCNY" and a machine letter (b, c, d). Letters: PKHeX Distribution3NY.cs. */
  { { 0xCA,0xBD,0xC8,0xD3,0xD6,0xFF },      GL_EN, GN_PCNY_BC },                /* PCNYb   */
  { { 0xCA,0xBD,0xC8,0xD3,0xD7,0xFF },      GL_EN, GN_PCNY_BC },                /* PCNYc   */
  { { 0xCA,0xBD,0xC8,0xD3,0xD6,0xFF },      GL_EN, GN_PCNY_BCD },               /* PCNYb   */
  { { 0xCA,0xBD,0xC8,0xD3,0xD7,0xFF },      GL_EN, GN_PCNY_BCD },               /* PCNYc   */
  { { 0xCA,0xBD,0xC8,0xD3,0xD8,0xFF },      GL_EN, GN_PCNY_BCD },               /* PCNYd   */
  { { 0xCA,0xBD,0xC8,0xD3,0xD7,0xFF },      GL_EN, GN_PCNY_CD },                /* PCNYc   */
  { { 0xCA,0xBD,0xC8,0xD3,0xD8,0xFF },      GL_EN, GN_PCNY_CD },                /* PCNYd   */
};

/* Sources, read 2026-12-26: EncountersWC3.cs (fixed rows), Distribution3JPN.cs (PC Japan: trainer ids
 * 51126, 51224, 60114, 60227, 60321, 60505, level 10, never shiny) and Encounters3RSE.cs (the three
 * GameCube gifts). Trainer ids carry no leading zero: C would read it as octal. */
static const GiftEv k_gift_events[] = {
  {   1,    10, 70, GN_10ANIV,      GM_ANTI },
  {   1,  6808, 70, GN_10ANIV,      GM_ANTI },
  {   1, 60227, 10, GN_PCJP,        GM_ANTI },
  {   4, 60227, 10, GN_PCJP,        GM_ANTI },
  {   6,    10, 70, GN_10ANIV,      GM_ANTI },
  {   6,  6227, 70, GN_TENTH,       GM_ANTI },
  {   6,  6808, 70, GN_10ANIV,      GM_ANTI },
  {   7, 60227, 10, GN_PCJP,        GM_ANTI },
  {   9,    10, 70, GN_10ANIV,      GM_ANTI },
  {   9,  6808, 70, GN_10ANIV,      GM_ANTI },
  {  23, 60114, 10, GN_PCJP,        GM_ANTI },
  {  25,    10, 70, GN_10ANIV,      GM_ANTI },
  {  25,  6227, 70, GN_TENTH,       GM_ANTI },
  {  25,  6808, 70, GN_10ANIV,      GM_ANTI | GR_FLY },
  {  25, 31121, 10, GN_NONE,        GM_GC_JP | GR_MALE },
  {  25, 41205, 10, GN_ANA,         GM_ANTI | GR_MALE | GR_FLY },
  {  25, 50319, 10, GN_YOKOHAMA,    GM_ANTI | GR_MALE | GR_SURF },
  {  25, 50425, 10, GN_GW,          GM_ANTI | GR_FLY },
  {  25, 50701, 10, GN_SAPPORO,     GM_ANTI | GR_MALE | GR_FLY },
  {  25, 60114, 10, GN_PCJP,        GM_ANTI },
  {  25, 60321, 10, GN_PCJP,        GM_ANTI },
  {  25, 60505, 10, GN_PCJP_5,      GM_ANTI },
  {  52, 50318,  5, GN_POKEPARK,    GM_ANTI | GR_MALE },
  {  52, 60114, 10, GN_PCJP,        GM_ANTI },
  {  58, 60114, 10, GN_PCJP,        GM_ANTI },
  {  65,    10, 70, GN_10ANIV,      GM_ANTI },
  {  65,  6808, 70, GN_10ANIV,      GM_ANTI },
  {  69, 60114, 10, GN_PCJP,        GM_ANTI },
  {  79, 60114, 10, GN_PCJP,        GM_ANTI },
  {  90, 60114, 10, GN_PCJP,        GM_ANTI },
  { 113, 60114, 10, GN_PCJP,        GM_ANTI },
  { 115, 60114, 10, GN_PCJP,        GM_ANTI },
  { 123, 60114, 10, GN_PCJP,        GM_ANTI },
  { 125, 60114, 10, GN_PCJP,        GM_ANTI },
  { 126, 60114, 10, GN_PCJP,        GM_ANTI },
  { 128, 60114, 10, GN_PCJP,        GM_ANTI },
  { 144,    10, 70, GN_10ANIV,      GM_ANTI },
  { 144,  6227, 70, GN_TENTH,       GM_ANTI },
  { 144,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 145,    10, 70, GN_10ANIV,      GM_ANTI },
  { 145,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 146,    10, 70, GN_10ANIV,      GM_ANTI },
  { 146,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 149,    10, 70, GN_10ANIV,      GM_ANTI },
  { 149,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 151,  6930, 10, GN_MYSTRY,      GM_UNREAD_NS | GR_EVENT },
  { 151, 20078, 10, GN_AURA,        GM_ANTI | GR_EVENT },
  { 151, 50716, 10, GN_HADOU,       GM_ANTI | GR_EVENT },
  { 151, 60510, 30, GN_POKEPARK,    GM_ANTI | GR_EVENT },
  { 152, 51224, 10, GN_PCJP,        GM_ANTI },
  { 155, 51224, 10, GN_PCJP,        GM_ANTI },
  { 157,    10, 70, GN_10ANIV,      GM_ANTI },
  { 157,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 158, 51224, 10, GN_PCJP,        GM_ANTI },
  { 163, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 179, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 190, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 191, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 196,    10, 70, GN_10ANIV,      GM_ANTI },
  { 196,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 197,    10, 70, GN_10ANIV,      GM_ANTI },
  { 197,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 198, 60114, 10, GN_PCJP,        GM_ANTI },
  { 200, 60114, 10, GN_PCJP,        GM_ANTI },
  { 202, 50701,  5, GN_SUNDAY,      GM_ANTI },
  { 202, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 204, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 207, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 209, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 211, 60114, 10, GN_PCJP,        GM_ANTI },
  { 213, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 215, 60114, 10, GN_PCJP,        GM_ANTI },
  { 216, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 225, 60114, 10, GN_PCJP,        GM_ANTI },
  { 226, 60114, 10, GN_PCJP,        GM_ANTI },
  { 228, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 234, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 235, 60505, 10, GN_PCJP_5,      GM_ANTI },
  { 243,    10, 70, GN_10ANIV,      GM_ANTI },
  { 243,  6227, 70, GN_TENTH,       GM_ANTI },
  { 243,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 244,    10, 70, GN_10ANIV,      GM_ANTI },
  { 244,  6227, 70, GN_TENTH,       GM_ANTI },
  { 244,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 245,    10, 70, GN_10ANIV,      GM_ANTI },
  { 245,  6227, 70, GN_TENTH,       GM_ANTI },
  { 245,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 248,    10, 70, GN_10ANIV,      GM_ANTI },
  { 248,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 249,  6227, 70, GN_TENTH,       GM_ANTI },
  { 250,  6227, 70, GN_TENTH,       GM_ANTI },
  { 250, 10048, 70, GN_NONE,        GM_GC | GR_S | GR_MALE },
  { 251,    10, 70, GN_10ANIV,      GM_ANTI },
  { 251, 31121, 10, GN_NONE,        GM_GC_JP | GR_FEMALE },
  { 251, 60623, 30, GN_POKEPARK,    GM_ANTI },
  { 251, 60720, 10, GN_MITSURIN,    GM_ANTI },
  { 252, 51126, 10, GN_PCJP,        GM_ANTI },
  { 255, 51126, 10, GN_PCJP,        GM_ANTI },
  { 257,    10, 70, GN_10ANIV,      GM_ANTI },
  { 257,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 258, 51126, 10, GN_PCJP,        GM_ANTI },
  { 263, 21121,  5, GN_JP_RUBY,     GM_BERRY | GR_S | GR_FEMALE },
  { 263, 21121,  5, GN_JP_SAPPHIRE, GM_BERRY | GR_S | GR_MALE },
  { 263, 30317,  5, GN_EN_RUBY,     GM_BERRY | GR_S | GR_FEMALE },
  { 263, 30317,  5, GN_EN_SAPPHIRE, GM_BERRY | GR_S | GR_MALE },
  { 270, 60321, 10, GN_PCJP,        GM_ANTI },
  { 273, 60321, 10, GN_PCJP,        GM_ANTI },
  { 283, 60321, 10, GN_PCJP,        GM_ANTI },
  { 300, 60321, 10, GN_PCJP,        GM_ANTI },
  { 302, 60321, 10, GN_PCJP,        GM_ANTI },
  { 303, 60321, 10, GN_PCJP,        GM_ANTI },
  { 307, 60321, 10, GN_PCJP,        GM_ANTI },
  { 311, 60321, 10, GN_PCJP,        GM_ANTI },
  { 312, 60321, 10, GN_PCJP,        GM_ANTI },
  { 315, 60321, 10, GN_PCJP,        GM_ANTI },
  { 335, 60321, 10, GN_PCJP,        GM_ANTI },
  { 336, 60321, 10, GN_PCJP,        GM_ANTI },
  { 337, 60321, 10, GN_PCJP,        GM_ANTI },
  { 338, 60321, 10, GN_PCJP,        GM_ANTI },
  { 358, 60321, 10, GN_PCJP,        GM_ANTI },
  { 359,    10, 70, GN_10ANIV,      GM_ANTI },
  { 359,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 375,  2005, 30, GN_FESTA,       GM_ANTI | GR_MALE | GR_REFRESH },
  { 375,  2005, 30, GN_ROCKS,       GM_ANTI | GR_MALE | GR_REFRESH },
  { 377, 50901, 40, GN_HADOU,       GM_ANTI },
  { 378, 50901, 40, GN_HADOU,       GM_ANTI },
  { 379, 50901, 40, GN_HADOU,       GM_ANTI },
  { 380,    10, 70, GN_10ANIV,      GM_ANTI },
  { 380,  6227, 70, GN_TENTH,       GM_ANTI },
  { 380,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 381,    10, 70, GN_10ANIV,      GM_ANTI },
  { 381,  6227, 70, GN_TENTH,       GM_ANTI },
  { 381,  6808, 70, GN_10ANIV,      GM_ANTI },
  { 385, 20043,  5, GN_WISHMKR,     GM_KEPT | GR_MALE },
  { 385, 30719,  5, GN_NEGAI,       GM_TABLE | GR_MALE },
  { 385, 30719,  5, GN_NEGAI,       GM_XOR | GR_RS },
  { 385, 40122,  0, GN_CHANNEL,     GM_UNREAD | GR_RS | GR_SIDFREE },
  { 385, 40707,  5, GN_TANABATA,    GM_ANTI | GR_FEMALE },
  { 385, 50707,  5, GN_TANABATA,    GM_ANTI | GR_FEMALE },
  { 385, 60707,  5, GN_TANABATA,    GM_ANTI },
  { 385, 60731, 30, GN_POKEPARK,    GM_ANTI },
  { 385, 60830, 30, GN_POKEPARK,    GM_ANTI },
  { 386,    10, 70, GN_SPACEC,      GM_ANTI | GR_EVENT },
  { 386, 28606, 70, GN_DOEL,        GM_ANTI | GR_EVENT },
  /* ---- Pokemon Center New York gifts, their own block (sorted by species within it) ----
   * From Serebii.net, https://www.serebii.net/events/2003.shtml and https://www.serebii.net/events/2004.shtml,
   * read 2026-12-26: the species, the level and the special move. From PKHeX (GPL-3.0-or-later),
   * Distribution3NY.cs and EncounterGift3NY.cs at commit 393742353e7f679f5be8838b30acfd362e05bf98, Modified:
   * the machine letters, the trainer id range, origin and method. The two sources differ on the id range
   * (Serebii says 1-1000; PKHeX's 1-2999 is used). They also differ on the id and game of four Baby and Trade
   * gifts (298, 360, 367, 368), which therefore have no row here. */
  {  25,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  {  44,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 120,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 292,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 295,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 295,     0, 100, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 306,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 306,     0, 100, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 321,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 321,     0, 100, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 330,     0, 45, GN_PCNY_BCD,     GM_XOR | GR_RS | GR_TIDRANGE },
  { 332,     0, 45, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 334,     0, 45, GN_PCNY_BCD,     GM_XOR | GR_RS | GR_TIDRANGE },
  { 336,     0, 30, GN_PCNY_CD,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 342,     0, 50, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 342,     0, 100, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 353,     0, 45, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 355,     0, 45, GN_PCNY_BC,      GM_XOR | GR_RS | GR_TIDRANGE },
  { 359,     0, 35, GN_PCNY_CD,      GM_XOR | GR_RS | GR_TIDRANGE | GR_SPITE },
  { 373,     0, 50, GN_PCNY_BCD,     GM_XOR | GR_RS | GR_TIDRANGE },
};

/* ---- Colosseum and XD ------------------------------------------------------ */
#define GK_XD        0x01u   /* XD (the event bit is set); clear = Colosseum          */
#define GK_JP        0x02u   /* Japanese only                                         */
#define GK_MIROR     0x04u   /* may also be met at the Miror B places                 */
#define GK_THROW     0x08u   /* shiny rolls are thrown away, so never shiny           */
#define GK_BALL      0x10u   /* always a Poke Ball                                    */
#define GK_SHADOW    0x20u
#define GK_UNREAD    0x40u   /* method not checked                                    */
#define GK_SPOT      0x80u   /* Poke Spot: any level from 10 to the row's             */

typedef struct { uint16_t tid; uint8_t flags; } GiftKind;   /* tid 0 = the player's own, not compared */

enum { GC_COLO_STARTER, GC_COLO_TRADE, GC_COLO_EREADER, GC_COLO_SHADOW, GC_XD_GIFT, GC_XD_EEVEE,
       GC_XD_TRADE_D, GC_XD_TRADE_H, GC_XD_SPOT, GC_XD_SHADOW, GC_XD_SHADOW_BALL };

static const GiftKind k_gift_kinds[] = {
  [GC_COLO_STARTER]   = {     0, GK_BALL | GK_UNREAD },
  [GC_COLO_TRADE]     = { 37149, GK_BALL },
  [GC_COLO_EREADER]   = {     0, GK_JP | GK_SHADOW | GK_UNREAD },
  [GC_COLO_SHADOW]    = {     0, GK_SHADOW },
  [GC_XD_GIFT]        = {     0, GK_XD | GK_BALL },
  [GC_XD_EEVEE]       = {     0, GK_XD | GK_BALL | GK_UNREAD },
  [GC_XD_TRADE_D]     = { 37149, GK_XD | GK_BALL },
  [GC_XD_TRADE_H]     = { 41400, GK_XD | GK_BALL },
  [GC_XD_SPOT]        = {     0, GK_XD | GK_SPOT | GK_UNREAD },
  [GC_XD_SHADOW]      = {     0, GK_XD | GK_SHADOW | GK_THROW | GK_MIROR },
  [GC_XD_SHADOW_BALL] = {     0, GK_XD | GK_SHADOW | GK_THROW | GK_MIROR | GK_BALL },
};

/* The five places Miror B can be fought: an XD shadow may also be met there. */
static const uint8_t k_gift_miror[] = { 59, 90, 91, 92, 113 };

#define NP 0xFF
#define P1(a)          { a, NP, NP, NP }
#define P2(a, b)       { a, b, NP, NP }
#define P3(a, b, c)    { a, b, c, NP }
#define P4(a, b, c, d) { a, b, c, d }

/* Sources, read 2026-12-26: Encounters3Colo.cs (starters, trade, e-Reader and shadows, with their places
 * merged per species), Encounters3XD.cs (gifts, trades, Poke Spot and shadows). Every trainer is male. */
static const GiftGc k_gift_gc[] = {
  {  12, 30, GC_XD_SHADOW,     P1(67) },
  {  15, 30, GC_XD_SHADOW,     P1(66) },
  {  17, 30, GC_XD_SHADOW,     P1(66) },
  {  20, 34, GC_XD_SHADOW,     P1(76) },
  {  21, 22, GC_XD_SHADOW,     P1(107) },
  {  24, 33, GC_XD_SHADOW,     P1(70) },
  {  27, 23, GC_XD_SPOT,       P1(90) },
  {  37, 18, GC_XD_SHADOW,     P1(109) },
  {  41, 21, GC_XD_SPOT,       P1(92) },
  {  46, 28, GC_XD_SHADOW,     P1(64) },
  {  49, 32, GC_XD_SHADOW,     P1(70) },
  {  51, 40, GC_XD_SHADOW,     P1(75) },
  {  52, 22, GC_XD_SHADOW,     P1(94) },
  {  55, 33, GC_XD_SHADOW,     P1(88) },
  {  57, 34, GC_XD_SHADOW,     P1(69) },
  {  58, 28, GC_XD_SHADOW,     P1(64) },
  {  62, 42, GC_XD_SHADOW,     P1(87) },
  {  70, 32, GC_XD_SHADOW,     P1(70) },
  {  78, 40, GC_XD_SHADOW,     P1(80) },
  {  82, 30, GC_XD_SHADOW,     P1(67) },
  {  83, 36, GC_XD_SHADOW,     P1(76) },
  {  85, 34, GC_XD_SHADOW,     P1(76) },
  {  86, 23, GC_XD_SHADOW,     P1(107) },
  {  88, 23, GC_XD_SHADOW,     P1(107) },
  {  90, 29, GC_XD_SHADOW,     P1(65) },
  {  97, 34, GC_XD_SHADOW,     P1(69) },
  { 100, 19, GC_XD_SHADOW,     P1(92) },
  { 103, 46, GC_XD_SHADOW,     P1(74) },
  { 105, 44, GC_XD_SHADOW,     P1(73) },
  { 106, 38, GC_XD_SHADOW,     P1(81) },
  { 107, 38, GC_XD_SHADOW,     P1(81) },
  { 108, 38, GC_XD_SHADOW,     P1(84) },
  { 112, 46, GC_XD_SHADOW,     P1(74) },
  { 113, 39, GC_XD_SHADOW,     P2(84, 87) },
  { 114, 30, GC_XD_SHADOW,     P1(67) },
  { 115, 35, GC_XD_SHADOW,     P1(85) },
  { 121, 41, GC_XD_SHADOW,     P1(87) },
  { 122, 42, GC_XD_SHADOW,     P1(87) },
  { 123, 40, GC_XD_SHADOW,     P1(84) },
  { 125, 43, GC_XD_SHADOW,     P1(87) },
  { 126, 36, GC_XD_SHADOW,     P1(77) },
  { 127, 35, GC_XD_SHADOW,     P1(77) },
  { 128, 46, GC_XD_SHADOW,     P1(74) },
  { 131, 44, GC_XD_SHADOW,     P1(73) },
  { 133, 10, GC_XD_EEVEE,      P1(0) },
  { 143, 43, GC_XD_SHADOW,     P1(87) },
  { 144, 50, GC_XD_SHADOW,     P1(74) },
  { 145, 50, GC_XD_SHADOW,     P1(74) },
  { 146, 50, GC_XD_SHADOW,     P1(74) },
  { 149, 55, GC_XD_SHADOW,     P1(162) },
  { 152,  5, GC_XD_GIFT,       P1(16) },
  { 153, 30, GC_COLO_SHADOW,   P4(3, 69, 115, 132) },
  { 155,  5, GC_XD_GIFT,       P1(16) },
  { 156, 30, GC_COLO_SHADOW,   P4(3, 69, 115, 132) },
  { 158,  5, GC_XD_GIFT,       P1(16) },
  { 159, 30, GC_COLO_SHADOW,   P4(3, 69, 115, 132) },
  { 162, 33, GC_COLO_SHADOW,   P1(15) },
  { 164, 30, GC_COLO_SHADOW,   P1(15) },
  { 165, 10, GC_XD_SHADOW,     P1(153) },
  { 166, 40, GC_COLO_SHADOW,   P2(47, 132) },
  { 167, 14, GC_XD_SHADOW,     P1(10) },
  { 168, 43, GC_COLO_SHADOW,   P1(69) },
  { 175, 20, GC_COLO_EREADER,  P1(128) },
  { 175, 25, GC_XD_SHADOW_BALL, P1(164) },
  { 176, 20, GC_COLO_SHADOW,   P1(1) },
  { 177, 22, GC_XD_SHADOW,     P1(94) },
  { 179, 17, GC_XD_SHADOW,     P2(11, 96) },
  { 179, 37, GC_COLO_EREADER,  P1(128) },
  { 180, 30, GC_COLO_SHADOW,   P1(15) },
  { 185, 35, GC_COLO_SHADOW,   P3(104, 125, 30) },
  { 187, 20, GC_XD_SPOT,       P1(91) },
  { 188, 30, GC_COLO_SHADOW,   P1(15) },
  { 190, 43, GC_COLO_SHADOW,   P1(67) },
  { 192, 45, GC_COLO_SHADOW,   P2(109, 132) },
  { 193, 33, GC_COLO_SHADOW,   P2(25, 132) },
  { 194, 21, GC_XD_SPOT,       P1(92) },
  { 195, 30, GC_COLO_SHADOW,   P1(15) },
  { 196, 25, GC_COLO_STARTER,  P1(254) },
  { 197, 26, GC_COLO_STARTER,  P1(254) },
  { 198, 43, GC_COLO_SHADOW,   P1(67) },
  { 200, 30, GC_COLO_SHADOW,   P1(15) },
  { 204, 20, GC_XD_SHADOW,     P1(96) },
  { 205, 43, GC_COLO_SHADOW,   P1(67) },
  { 206, 33, GC_COLO_SHADOW,   P1(29) },
  { 207, 20, GC_XD_SPOT,       P1(90) },
  { 207, 43, GC_COLO_SHADOW,   P2(58, 133) },
  { 210, 43, GC_COLO_SHADOW,   P1(69) },
  { 211, 33, GC_COLO_SHADOW,   P1(15) },
  { 212, 50, GC_COLO_EREADER,  P1(128) },
  { 213, 20, GC_XD_TRADE_D,    P1(116) },
  { 213, 45, GC_COLO_SHADOW,   P1(125) },
  { 214, 45, GC_COLO_SHADOW,   P2(111, 132) },
  { 215, 43, GC_COLO_SHADOW,   P2(58, 134) },
  { 216, 11, GC_XD_SHADOW_BALL, P1(143) },
  { 217, 45, GC_COLO_SHADOW,   P1(132) },
  { 218, 30, GC_COLO_SHADOW,   P1(15) },
  { 219, 38, GC_XD_SHADOW,     P1(80) },
  { 220, 22, GC_XD_SHADOW,     P1(100) },
  { 221, 43, GC_COLO_SHADOW,   P2(58, 134) },
  { 223, 20, GC_COLO_SHADOW,   P2(28, 30) },
  { 225, 45, GC_COLO_SHADOW,   P2(109, 132) },
  { 226, 33, GC_COLO_SHADOW,   P2(28, 30) },
  { 227, 47, GC_COLO_SHADOW,   P2(117, 133) },
  { 228, 17, GC_XD_SHADOW,     P2(11, 100) },
  { 229, 48, GC_COLO_SHADOW,   P1(118) },
  { 231, 20, GC_XD_SPOT,       P1(91) },
  { 234, 43, GC_COLO_SHADOW,   P2(58, 133) },
  { 235, 45, GC_COLO_SHADOW,   P1(132) },
  { 237, 38, GC_COLO_SHADOW,   P3(39, 132, 68) },
  { 239, 20, GC_XD_TRADE_H,    P1(164) },
  { 241, 48, GC_COLO_SHADOW,   P1(118) },
  { 243, 40, GC_COLO_SHADOW,   P3(113, 125, 69) },
  { 244, 40, GC_COLO_SHADOW,   P3(106, 125, 76) },
  { 245, 40, GC_COLO_SHADOW,   P3(110, 125, 55) },
  { 246, 20, GC_XD_TRADE_D,    P1(116) },
  { 248, 55, GC_COLO_SHADOW,   P1(118) },
  { 249, 50, GC_XD_SHADOW,     P1(74) },
  { 261, 10, GC_XD_SHADOW,     P1(162) },
  { 273, 17, GC_XD_SHADOW,     P2(11, 100) },
  { 277, 43, GC_XD_SHADOW,     P1(87) },
  { 280, 20, GC_XD_SHADOW,     P1(119) },
  { 283, 20, GC_XD_SPOT,       P1(91) },
  { 285, 15, GC_XD_SHADOW,     P1(8) },
  { 296, 18, GC_XD_SHADOW,     P1(109) },
  { 296, 30, GC_COLO_SHADOW,   P1(5) },
  { 299, 26, GC_XD_SHADOW,     P1(90) },
  { 301, 18, GC_XD_SHADOW,     P1(8) },
  { 302, 33, GC_XD_SHADOW,     P1(88) },
  { 303, 22, GC_XD_SHADOW,     P1(111) },
  { 304, 21, GC_XD_SPOT,       P1(92) },
  { 307, 20, GC_XD_TRADE_D,    P1(116) },
  { 307, 33, GC_COLO_SHADOW,   P1(31) },
  { 310, 44, GC_XD_SHADOW,     P1(73) },
  { 311, 13, GC_COLO_TRADE,    P1(254) },
  { 315, 22, GC_XD_SHADOW,     P1(94) },
  { 316, 17, GC_XD_SHADOW,     P2(11, 100) },
  { 318, 15, GC_XD_SHADOW,     P1(8) },
  { 322, 14, GC_XD_SHADOW,     P1(9) },
  { 328, 20, GC_XD_SPOT,       P1(90) },
  { 329, 43, GC_COLO_SHADOW,   P1(68) },
  { 333, 33, GC_COLO_SHADOW,   P1(32) },
  { 334, 36, GC_XD_SHADOW,     P1(76) },
  { 335, 28, GC_XD_SHADOW,     P1(71) },
  { 337, 25, GC_XD_SHADOW,     P1(107) },
  { 338, 41, GC_XD_SHADOW,     P1(87) },
  { 343, 17, GC_XD_SHADOW,     P2(11, 96) },
  { 354, 37, GC_XD_SHADOW,     P1(85) },
  { 355, 19, GC_XD_SHADOW,     P1(110) },
  { 357, 49, GC_COLO_SHADOW,   P1(118) },
  { 359, 48, GC_COLO_SHADOW,   P1(118) },
  { 361, 20, GC_XD_SHADOW,     P1(97) },
  { 363, 17, GC_XD_SHADOW,     P2(11, 100) },
  { 373, 50, GC_XD_SHADOW,     P1(73) },
  { 376, 50, GC_COLO_SHADOW,   P1(118) },
};
#undef NP
#undef P1
#undef P2
#undef P3
#undef P4

/* Special moves: a listed move our own tables cannot explain for the species. GameCube rows only.
 * Source: Encounters3Colo.cs and Encounters3XD.cs, read 2026-12-26. */
#define GX 0x8000u
static const GiftMove k_gift_moves[] = {
  /* Colosseum */
  {193,253}, {197,44}, {198,212}, {206,36}, {223,60}, {223,61}, {223,62}, {226,17}, {227,65}, {235,3}, {235,39},
  {235,231}, {245,56}, {296,193}, {296,238}, {333,119}, {359,185},
  /* XD */
  {GX|12,234}, {GX|15,226}, {GX|17,287}, {GX|17,297}, {GX|20,287}, {GX|21,206}, {GX|21,226}, {GX|24,287},
  {GX|37,204}, {GX|37,257}, {GX|46,163}, {GX|46,206}, {GX|46,287}, {GX|49,287}, {GX|51,201}, {GX|51,204},
  {GX|52,47}, {GX|52,163}, {GX|55,204}, {GX|57,179}, {GX|57,270}, {GX|58,204}, {GX|62,56}, {GX|62,270},
  {GX|70,234}, {GX|70,345}, {GX|78,226}, {GX|82,287}, {GX|83,163}, {GX|83,226}, {GX|85,65}, {GX|85,97},
  {GX|85,226}, {GX|86,270}, {GX|88,270}, {GX|88,325}, {GX|90,36}, {GX|90,287}, {GX|97,226}, {GX|100,209},
  {GX|100,243}, {GX|100,287}, {GX|103,246}, {GX|103,287}, {GX|105,47}, {GX|106,287}, {GX|107,170}, {GX|107,270},
  {GX|108,270}, {GX|112,224}, {GX|112,270}, {GX|113,186}, {GX|114,234}, {GX|115,47}, {GX|115,146}, {GX|121,287},
  {GX|122,266}, {GX|123,13}, {GX|123,234}, {GX|123,318}, {GX|125,238}, {GX|125,266}, {GX|126,238}, {GX|126,266},
  {GX|127,12}, {GX|127,66}, {GX|127,206}, {GX|127,270}, {GX|128,287}, {GX|131,56}, {GX|131,215}, {GX|133,44},
  {GX|143,90}, {GX|143,174}, {GX|143,287}, {GX|144,114}, {GX|144,215}, {GX|144,326}, {GX|145,226}, {GX|145,319},
  {GX|145,326}, {GX|146,234}, {GX|146,261}, {GX|146,326}, {GX|149,215}, {GX|149,349}, {GX|152,246},
  {GX|152,338}, {GX|155,179}, {GX|155,307}, {GX|158,242}, {GX|158,308}, {GX|165,60}, {GX|165,287},
  {GX|167,101}, {GX|167,287}, {GX|167,324}, {GX|175,161}, {GX|175,270}, {GX|177,226}, {GX|177,248},
  {GX|179,215}, {GX|204,42}, {GX|204,191}, {GX|204,287}, {GX|216,232}, {GX|216,287}, {GX|219,257},
  {GX|219,287}, {GX|220,54}, {GX|220,204}, {GX|220,246}, {GX|220,341}, {GX|228,185}, {GX|228,204},
  {GX|239,238}, {GX|246,200}, {GX|246,349}, {GX|249,297}, {GX|249,354}, {GX|261,215}, {GX|261,305},
  {GX|273,287}, {GX|277,226}, {GX|280,47}, {GX|285,72}, {GX|285,206}, {GX|285,287}, {GX|296,287},
  {GX|299,270}, {GX|301,186}, {GX|302,105}, {GX|302,270}, {GX|303,47}, {GX|303,206}, {GX|303,334},
  {GX|310,287}, {GX|315,186}, {GX|315,320}, {GX|315,345}, {GX|316,47}, {GX|318,184}, {GX|318,287},
  {GX|322,36}, {GX|322,204}, {GX|334,215}, {GX|335,287}, {GX|335,306}, {GX|337,226}, {GX|338,226},
  {GX|343,287}, {GX|354,270}, {GX|355,109}, {GX|355,270}, {GX|361,47}, {GX|363,62}, {GX|363,204},
  {GX|373,287}, {GX|373,349},
};
/* ---- moves of event eggs that no learnset table lists ---------------------- */
/* From PKHeX (GPL-3.0-or-later), EncountersWC3.cs, the Eggs list, at commit
 * 393742353e7f679f5be8838b30acfd362e05bf98. Modified 2026-12-26: only the (species, move) pairs of its egg rows that
 * pk2_line_sources gives no source for, as numbers, typed by hand. Species = National number. NOT checked against
 * a game or an original gift. Information only: a move in this list proves nothing about one Pokemon. */
static const GiftMove k_gift_egg[] = {
  {  43,  73 }, {  52,  80 }, {  54, 300 }, {  60, 186 }, {  69, 298 }, {  83, 273 }, {  83, 281 },
  {  96, 187 }, {  96, 273 }, { 102, 230 }, { 102, 273 }, { 108, 215 }, { 108, 273 }, { 113, 230 },
  { 113, 273 }, { 115, 273 }, { 115, 281 }, { 172,  57 }, { 172, 266 }, { 172, 298 }, { 174, 321 },
  { 222, 300 }, { 263, 245 }, { 276, 297 }, { 280, 204 }, { 280, 273 }, { 283, 300 }, { 293, 298 },
  { 300,   6 }, { 311, 346 }, { 312, 300 }, { 325, 253 }, { 327,  47 }, { 331, 227 }, { 333, 206 },
  { 341, 346 }, { 359, 180 }, { 359, 273 }, { 360, 321 }, { 371, 273 }, { 371, 334 },
};

#endif /* GIFT_ROWS_INC */
