# PokeDNA — Roadmap & Known Issues

The running list of what's planned and what's currently rough. PokeDNA is at **v3.4.3** and
actively developed; this is an honest backlog, not a promise of dates or order. If something here
matters to you, feel free to open an issue or a PR.

## Known issues / current bugs

- **v3.0.0, v3.1.0, v3.1.1, v3.2.0, v3.3.0, v3.4.0, v3.4.1, v3.4.2 and v3.4.3 have not been signed off on a cartridge yet.** The README's *Status* lists
  what has never run on an EZ-Flash Omega DE; the hardware queue is being worked through.
- **History opens one other branch at a time.** To reach that branch's own side branches, jump onto it first.
- **Day-Care take-out** now shows what the Pokémon learned while boarded and lets you pick (v3.1.0, emulator-tested only); Gen 1/2 need your ROM on the card for the learnset.
- **Big builds can fail to load from SD on some cards.** This is a *copy* problem, not a size
  ceiling. If the flashcart hangs at "Load game", re-copy the `.gba` and eject the card safely.

## Planned — editor coverage

- **The legitimacy check, what is left.** It is built for Game Boy Advance Pokémon (emulator-tested): four words
  (LEGAL, CANNOT TELL, QUESTIONABLE, ILLEGAL), placed, gift, roaming, mass-outbreak and in-game trade origins, a
  box sweep and a "Where is it from?" pick list. The check for Game Boy Pokémon is done too, and so are
  lists of many event Pokémon and of Colosseum and XD (v3.4.2); neither list is complete. Left out on purpose, because they would accuse real
  Pokémon or add little: moves by game of origin, trainer name, ball by game, contest stats, egg-move
  combinations, egg cycles, how likely a random seed is, and the third random-number method.
- ~~Gen 1 / Gen 2 support via the boxes~~ — done in v3.0.0: Red/Blue/Yellow/Gold/Silver/Crystal saves
  open and edit natively, and Pokémon travel both ways through the Bank with an exact round trip.

## Planned — graphics & UI

- ~~Pokéblock case chrome~~ — done: the game's own case screen for RS and Emerald, generated
  read from your own ROM at run time, like the bag and trainer card (FRLG has no Pokéblocks).
- ~~Emerald's real pickup animation~~ — done: the transparency matches retail exactly (per-icon
  `BLDALPHA_BLEND(7, 11)`, holders opaque, hand solid) and so does the motion (the 17-frame grab
  dip: open hand descends onto the still-in-place Pokémon, the fist closes, both rise together).
  A matching *place* dip on drop is a possible further beat.

## Planned — companion tooling

- ~~rec2mp4 link-up~~ — done: [rec2mp4](https://github.com/GuyShtainer/rec2mp4) is published; the
  Records screen's `.rec` + `.txt` export is its input.

## Testing / validation

- **Cross-game bank is best-tested Emerald → Emerald.** Keep exercising the bank and cross-game
  transfers with Ruby/Sapphire and FireRed/LeafGreen, including moving Pokémon *between* games.
- Anything touching the SD card, the RTC, or a destructive save operation is not done until it has
  been run on real hardware. The emulator does not model the flashcart's SD path.

## Shipped in v3.4.3

A rename keeps "…" and accented letters that stay in the same place in the **box name**, "…" shows as a dot, a clean **Frontier edit box**, and merging a Game Boy ROM **without a C compiler**. See CHANGELOG.md.

## Shipped in v3.4.2

Many **event Pokémon** and those from **Colosseum and XD** in the legitimacy check; **History jumps back** onto a branch you left, and scrolls; and two **undo repairs** for a very long history. See CHANGELOG.md.

## Shipped in v3.4.1

An **undo fix** (one press takes a whole chain of swaps), no saving after a **half-finished move**, and card recovery for the log and the undo history. See CHANGELOG.md.

## Shipped in v3.4.0

**Card recovery** after a refused write; undo and History **repairs** (power cut, failed read, half a swap); Game Boy **maps, trainer cards and CREATE** that open much sooner, with the places of modified games kept on the card; and cleaner redraws. See CHANGELOG.md.

## Shipped in v3.3.0

An **undo fix** (one press takes back a whole move, and no longer loses a Pokémon); the **Secret Base editor** (team, decorations, moving your own base, keeping a friend's base); Emerald's 16 **Walda wallpapers** from your ROM; bag rows laid out as in the games; and a round of screen fixes on both generations. See CHANGELOG.md.

## Shipped in v3.2.0

The **two-copy way of saving** with its repair; the **legitimacy checks** for GBA and Game Boy Pokémon; the **Battle Record** page; more map **places**, full flag names, the Legends section and two more counters; more Red, Blue and Yellow trainers with their related flags; transfer records without a limit; and faster undo and redo. See CHANGELOG.md.

## Shipped in v3.1.0

Map lists of every item, trainer and person with flag toggles (Gen 3 and Gen 1/2) and Game Boy map screens; **undo mode**; **status conditions** shown and editable; the drawn **glove**; the Mirage **day finder**; the optional on-cart **fuse** writer; Day-Care growth panel; museum painting fix; Game Boy Hall of Fame editing and bag add-item; and a round of Bank, ledger and torn-write hardening. See CHANGELOG.md.

## Shipped since v2.0.0

v3.0.0 added: native **Game Boy saves** (Gen 1 and 2) with every Gen-3 screen mirrored; **transfers
between generations** through the Bank with a byte-exact round trip and the TRANSFERS ledger; the
**undo/redo history** with its on-card journal and power-cut recovery; **LEGALITY** and the
ROM-fed **legit-copy CREATE**; the **art-free release** fed by the user's own ROMs (first-launch
ROM welcome, Extract art, ROM-hack lock-out); Bank and ledger **self-healing**; 64 KiB save support
and damaged-save detection; the Pokédex detail view, current-HP editing, the museum star, the
Ruby/Sapphire bag chrome, persisted rumble settings, and a text-fit lint over every screen.

## Shipped since v1.0.0

Kept here so the backlog above reads as what's left, not as the whole story. v2.0.0 added: the
overworld **map viewer** reading your own ROM off the card; the real **bag** and **trainer card**
screens; **Secret Bases** including other trainers'; the **Day-Care** viewer; the Battle **Frontier**
streaks and **Fly** flags; **Battle Record** export *and* import; a **Pokédex** editor with automatic
registration of edited mons; **animated summary portraits** and back-sprite view; **rumble haptics**
and per-screen animation toggles; backup modes and *Clear backups*; **Copy-to-game** from the bank;
the **Clock fix** screen; and PokeDNA's own **proportional 5×7 font**, which retired the truncated
`JIGGLYPU~` class of layout bug across every screen.

---

*PokeDNA is unofficial and not affiliated with Nintendo / Game Freak / The Pokémon Company. See the
[README](README.md) for the full disclaimer and license (GPLv3).*
