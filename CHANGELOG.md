# Changelog

All notable changes to PokeDNA. Versions follow semantic versioning (`MAJOR.MINOR.PATCH`).

## v3.4.3 — Box names, the Frontier edit box, merging without a C compiler (2026-12-28)

### Fixed
- Frontier streaks: the "A challenge is in progress!" warning no longer stays on screen behind the edit box.
- Box names show the game's "…" as a dot instead of "?". Renaming a box keeps "…" and accented letters
  that stay in the same place in the name; before, every rename replaced them in the save by what the screen showed.
  Adding or removing a letter in front of them still does.
- `tools/fuse_gb.py` works without a C compiler and says so; `--no-loc` is no longer needed for that.
- The Frontier edit box's bottom line is no longer cut by its border.

The app fixes were tested in the emulator and the tool on a computer; none was tried on a cartridge.

## v3.4.2 — Event and Colosseum/XD checks, jumping back in History (2026-12-26)

### Added
- The legitimacy check now knows many event Pokémon and those from Colosseum and XD. It only checks; it cannot make them.
  A Pokémon that fits the list in everything PokeDNA checks, and whose RNG it can read, reads LEGAL; one that does not
  reads CANNOT TELL, unless another check finds a fault. Emulator-tested, not tried on a cartridge.
  The numbers for event Pokémon and for Colosseum and XD Pokémon come from PKHeX (GPL-3.0-or-later). They were not
  checked against the original gifts or games.
  The species, levels and special moves of the Pokemon Center New York gifts come from Serebii.net; their trainer ids,
  game and machine letters, and the event-egg moves, come from PKHeX (GPL-3.0-or-later). They were not checked against
  the original gifts.
- **History can jump back onto steps you had undone and replaced.** Press A on a "+ 1 other branch" row to see that branch, then A on a step
  to jump onto it. The branch you leave is kept, so you can jump back. History also scrolls past its first page now. Emulator-tested, not
  tried on a cartridge.

### Fixed
- **Undoing to the far end of a very long history no longer blocks saving by mistake.** When the history was full and its cut fell inside a
  chain of four or more swaps, undo could stop with the HALF A MOVE warning on a healthy card, and nothing could be saved after it. Now undo
  puts the whole chain back as it was and says it can't go further. Tested on the PC only, not tried on a cartridge.
- **Going far back in a full history no longer throws away the way forward.** If you undid into the oldest part of a full history and saved,
  the app cleared that part at the next screen and History came up empty the next time you opened the save. The clean-up now waits until a new
  edit needs the room. Tested on the PC only, not tried on a cartridge.
- **Opening a fifth branch list in History keeps the selection where you are.** The oldest open list closes to make room; when it was
  above you, the selection used to land on a different row. Tested on the PC only, not tried on a cartridge.

## v3.4.1 — A half-finished move can't be saved (2026-12-25)

**If you use undo in any version from v3.0.0 on, update.** One press could leave a Pokémon out of the save; see the first line.

### Fixed
- **One undo or redo takes back a whole chain of swaps.** If you put a held Pokémon on a second one, that one on a third, and so on,
  for four or more drops in a row, one press of undo or redo could stop inside the chain. The message said "Swap (half)", one Pokémon was
  in no slot, and saving then could lose it. Pressing undo or redo until the message
  no longer said "(half)", or not saving, kept it. This was so in every version since v3.0.0.
- **PokeDNA now refuses to save after a half-finished move.** If the card stops reading completely in the middle of an undo, a redo
  or a History jump, PokeDNA shows HALF A MOVE. v3.4.0 showed a warning but still let you save; now every save is refused until
  you close without saving. The save on the card stays as it was; everything not saved yet is dropped.
- **A card that refuses a write of the log or the undo history** no longer makes the ROM and the save unreadable until a restart.
  v3.4.0 repaired this for saves and other files, not for these two. Tested on simulated cards (FAT16, FAT32 and exFAT), not
  with a real failing card.

## v3.4.0 — Card recovery, undo repairs, faster Game Boy maps (2026-12-25)

### Faster
- **The map and the trainer card of a Game Boy save open much sooner.** PokeDNA has to find the map and picture tables in
  your ROM first; it now looks for all of them together and remembers them until you leave the map. First opening of the
  map, measured in an emulator with the ROM built into PokeDNA: Red from about 2 minutes to 7 seconds, Gold from almost 4
  minutes to 14 seconds. Not timed on a cartridge, where the ROM is read from the card.
- **Red, Yellow, Gold and Crystal open without a search.** PokeDNA carries a list of where these four games keep their map
  and picture tables. For the map and CREATE it checks your whole ROM against the list first; for the trainer card it checks the
  game's header and the data at those places. If anything differs, it searches as above. In the emulator
  the trainer card opens in 0.2 seconds, and the map page in 0.8 seconds for Red and 1.5 for Gold.
- **Modified Game Boy games are searched only once** (EZ-Flash Omega). PokeDNA keeps the places it found in a small file on the
  card, `/PokeDNA/gbmap1.loc` or `gbmap2.loc`, for up to four games of each generation. If the game changes, it searches again. In
  the emulator, with the game read from a simulated card, the map page of a modified Red took 8.2 seconds the first time and 5.2
  after that, a modified Gold 15.1 and 9.9. Not timed on a cartridge. Blue and Silver use the same file, but were not tested.
- **The first CREATE in a Red, Yellow, Gold or Crystal save is faster**: in the emulator with the ROM built into PokeDNA, 0.9
  seconds instead of 5.5 for Red, 1.7 instead of 11.8 for Gold.
- **CREATE in a modified Red or Gold** also searches only once: the same small file remembers where the game keeps its level-up
  moves. In the emulator, with the game read from a simulated card, finding them took about 44 seconds the first time and 9 after a
  restart for a modified Red, 100 and 18 for a modified Gold. Not timed on a cartridge.

### Fixed
- **Undo and a carried item.** After TAKE ITEM, a move to or from the Bank, then GIVE ITEM, one undo could leave the item on
  no Pokémon. One undo now takes back everything from TAKE to GIVE, or nothing, and a History jump cannot stop in between.
- **Unsaved steps after a power cut.** If the power went off between TAKE and GIVE, bringing the steps back could leave the item
  on no Pokémon. In rare cases a History jump could also stop halfway through a swap of two Pokémon. Both are repaired.
- **A failed card read during undo or a History jump** no longer leaves half a swap or half an item move. If the card stops
  reading completely, PokeDNA shows HALF A SWAP (undo key) or HALF A MOVE (History): do not save then; close without saving, and the save on the card is as it was.
- **A card that refuses a write** could make the ROM and the save unreadable until a restart, in every version since 3.0.0.
  PokeDNA now opens the card again by itself, at most three times in a session. Tested in an emulator and on simulated cards,
  not with a real failing card.
- The PC box no longer shows a mix of two screens after SAVED or a dialog, and the bag list scrolls in whole rows.
- An egg's Name row on the Game Boy pages says EGG. Two footer lines on the Game Boy map page no longer touch, the place picker names
  SELECT and START in full, and the species picker now shows START and B.

## v3.3.0 — Undo fix, Secret Base editor, a cleaner look (2026-12-24)

**If you use undo in v3.0.0 to v3.2.0, update.** One press of undo after moving a Pokémon could lose it; see *Fixed*.

**Hardware status: no new cartridge sign-off since v3.0.0.** Tested in an emulator and by tests on the computer, not on a
cartridge; the Secret Base editor was not run on a Sapphire save, and mixing records after it was not tried. **Back up your
`.sav` first.**

### Fixed: Pokémon and items that could be lost or doubled
- **Undo takes back a whole move.** In v3.0.0 to v3.2.0, one press of undo after moving a Pokémon to the party, to the Day Care
  or from the Bank into a game took back only half of the move. If you then saved, that Pokémon was gone. A swap with
  the party could lose one Pokémon and double the other.
- **Undo while you carry an item** taken with TAKE ITEM could double or lose the item. Undo now waits until you have
  put the item down, and taking and giving it is one step. An item goes back only to the side it came from, the save
  or the Bank, and PokeDNA asks before you close a save with an item in hand.
- **An item taken or given in the Bank** could be doubled or lost when the card refused the write. PokeDNA now puts the item
  back where it was and says so.
- **Answering "no" when you leave**, after an earlier save in the same visit, could keep a Pokémon in the Bank that the
  game already had.
- Hatching, creating and re-making a Pokémon are one undo step each.

### Added
- **Secret Base editor** (Ruby, Sapphire, Emerald):
  - add a Pokémon to a base's team (one from your party, one you copied, or a new one) or remove one, in your own base
    and in friends' bases;
  - keep a friend's base: sets the game's own mark that should stop mixing records from pushing it out (not tried);
  - pick up, move, put away and add decorations on the map, with the game's own rules for where each one fits
    (needs your ROM on the card);
  - move your own base to another entrance, also from the map.
- **Emerald's 16 Walda wallpapers** are drawn from your own ROM.
- **A warning before you change your trainer's ID, name or gender:** your Secret Base may stop updating for friends.
- **Moving portraits:** with an Emerald ROM, a Pokémon's summary also shows its second picture when it opens.
- **Game Boy saves:** item descriptions in the Gold, Silver and Crystal pack, pictures of the boarders in the Day Care,
  and a Loading box while a map or trainer card is read from the ROM.

### Changed
- **The bag** looks more like the game: TM and HM names in normal letters in one column, rows that use the full width,
  and a red box around the chosen row, as in Ruby and Sapphire.
- **Footers** say what each key does.
- **History** names more steps by what you did, such as Release, instead of a general name.
- **COPY** is no longer offered on a Pokémon in a Game Boy save, because its copy could not be pasted anywhere.

### Fixed
- **Secret Bases:** v3.2.0 could leave the old door standing open after clearing a base; your next
  Secret Base edit repairs that. After an edit made while your character stands inside a base, the game draws its dolls, cushions and PC
  right away.
- **PC box:** changing boxes no longer shows an empty panel, a key pressed while the box is redrawn is not lost, and a
  Game Boy Pokémon in the Bank is drawn with the picture of its own generation.
- **Summary:** a picture no longer tears or loses its top while it moves.
- **Game Boy saves:** faster pictures, true wording on many screens, the Hall of Fame frame, and names that hold the
  game's own full stop.
- A bred Wobbuffet below level 15 is no longer called QUESTIONABLE.
- Many smaller faults of text and layout, on both the Game Boy Advance and the Game Boy screens.

## v3.2.0 — Safer saving, legitimacy checks, Battle Record (2026-12-23)

**Hardware status: no new cartridge sign-off since v3.0.0.** Everything below is emulator-tested, not tested on a
cartridge. **Back up your `.sav` first.**

- **Known limit: a save already stuck by an older version is not repaired in one visit.** If the event is clear and its person (the guide or Giovanni) is hidden, un-beating the row in the same visit as beating it offers nothing and leaves the save stuck. Beat the row, leave the lists, come back and un-beat it with "A all" to repair it.
- Records past a Game Boy mon's eighth transfer now live in `/PokeDNA/xfer/more/`; older PokeDNA builds keep them but do not show them. Transfers shows "More records not shown." only when records are really left out.

### Added
- **Battle Record page (Emerald):** shows who the battle was against, with a page for both teams (item, nature,
  ability, moves, shiny mark); it also opens from a saved `.rec` file. Trainer names come from your own Emerald
  ROM (first US release), otherwise you see a trainer number. The save does not store who won.
- **Map places:** the PLACES list has many more places, event islands included, and shows when it scrolls;
  FireRed/LeafGreen name dungeons on the region map and label the Sevii Islands properly.
- **Flags and counters:** flag names are shown in full, a new "Legends" section asks before every change, and Berry
  Powder (Emerald, FireRed/LeafGreen) and volcanic ash steps (Ruby/Sapphire, Emerald) can be edited.
- **Red, Blue and Yellow trainers:** more story trainers and gym leaders (Blaine, for example) can be switched between
  beaten and not beaten. When a win also changed a badge, other trainers or hidden people, PokeDNA says how many
  and lets you change all of them or only this one, with a warning when the game could freeze. A few trainers still
  show `?`. Items and TMs are never added or removed.
- **Red, Blue and Yellow map:** it asks once which game the save is from and remembers the answer. With "I don't know",
  or with a ROM of another Gen 1 game, the map is view only. `SELECT` on the map's info page changes the answer.
- **Beaten or not, on the Game Boy maps:** the Red, Blue and Yellow map now says it for the trainer under the cursor,
  and both Game Boy generations say it for gym leaders too.
- **No limit on a Game Boy Pokémon's transfer records:** the ninth and later transfers are kept as well.
- **Gender signs:** NIDORAN♀ and NIDORAN♂ show their real signs instead of `?` (the map screens do not yet).
- **Legitimacy check for Game Boy Advance Pokémon:** LEGAL, QUESTIONABLE, CANNOT TELL or ILLEGAL, with placed,
  gift, roaming, mass-outbreak and in-game trade origins, a "Where is it from?" pick list and a box sweep.
- **Legitimacy check for Game Boy Pokémon:** judged by their own record, on screen and in the box sweep, with a
  short list of where they might be from when it cannot tell.

### Changed
- **Safer saving:** every save first writes and checks a second copy in `/PokeDNA/second/`; a save cut short is
  repaired when PokeDNA next opens the file; if it cannot be sure, it asks or keeps the copy aside. Emulator-tested,
  not tried on a cartridge.
- **Faster undo and redo with a long history:** a press no longer rereads the whole history file. The cost stays
  flat as the history grows; a redo after many undos in a row still costs about 6 to 7 card reads per step undone.
- **Re-linking a transfer record** that was cut short by a power cut can be finished by trying again.
- **Game Boy map text:** the place name and the hints are readable when a person stands behind them.
- **Game Boy glitch Pokémon:** its box cell no longer looks empty. It is marked BAD and counted, offers only
  LEGALITY and CANCEL, and refuses a drop onto it.
- **Read-only carts:** `A` on a Gen 3 Pokémon now offers VIEW, LEGALITY and CANCEL instead of opening the view
  at once.

### Fixed
- Real Pokémon that versions up to v3.1.1 could call ILLEGAL: party Pokémon that had earned EVs since their last
  level, some party Deoxys, some Pokérus values, unhatched event eggs and moves from the XD move tutor.
- The box sweep called real Game Boy Pokémon kept in a Bank box ILLEGAL.
- If the one-time move of your transfer records to their new folder stopped on a card error, a later start could
  run it again and replace newer records with old ones.

## v3.1.1 — Game Boy screens fix for builds with a fused ROM (2026-12-21)

**Hardware status: unchanged from v3.1.0.** Checked in mGBA and by the host suite only; no
cartridge session has happened since v3.0.0. **Back up your `.sav` first.**

- **Fixed: with your own Game Boy ROM fused into PokeDNA, the screens drawn from that ROM did not
  draw.** This hit the Gen 1 and Gen 2 maps (the info page stayed, with people drawn over it) and
  the trainer cards, the Gen 1 bag, the Gen 2 pack and the Hall of Fame (the menu stayed on
  screen). Fused copies of Red, Blue, Yellow, Gold, Silver and Crystal are affected; reading the
  ROM from the SD card was fine. If you made a fused copy with v3.1.0, make it again with this
  version. Checked in the emulator with Red and Gold.

No other code changes.

## v3.1.0 — Map lists, Game Boy maps, undo mode, status conditions, hardening (2026-12-21)

**Hardware status: no new cartridge sign-off since v3.0.0.** The last session on a real EZ-Flash
Omega DE was 2026-09-29 (a Yellow save: ROM registration and art extraction, creating and editing
Pokémon, a Bank grab); it happened before v3.0.0 and signed no row. Everything below, and
everything v3.0.0 listed as never run on a cartridge, was verified in mGBA (scripted screenshot
chains, a virtual SD card with a power-cut at every write), by the host suite (368 passed, 0
failed) and by the retail gate (the real games booted headlessly on edited saves, 176 cases).
Still never on a cart: Gen 3 → Game Boy end to end, the undo journal and its power-cut recovery,
undo mode, Bank/ledger self-heal after a card pull, the 64 KiB save commit, ROM-hack detection,
Ruby/Sapphire art from the SD card, the on-cart fuse writer, status-condition writes, map-list
flag toggles, the EverDrive on this build, real-card speed. Treat this release as a preview until
those are signed. **Back up your `.sav` first.**

### Map lists
- The map viewer gets whole-game lists of **items, hidden items, trainers and people**, with
  filters (item type, picked up or not, battled or not), a search, and a jump to any entry.
- Items and trainers can be switched on or off (their flag is written); a plain person's
  hide flag can be switched behind a warning. The map HUD says the state of the person or
  trainer under the cursor, and hidden items and people are marked on the map.
- Real person names and place names instead of numbers; the Gen 3 lists cover all five games.

### Game Boy maps get the same treatment
- Gen 1 and Gen 2 map screens open on an info page, zoom with L/R, jump with SELECT, show the
  place name (Town Map entry or landmark), and have a region (Town Map) view.
- Gen 1 and Gen 2 have their own whole-game lists (items, hidden items, trainers, people). Gym
  leaders, other story trainers, and event items are marked as story, read from the game's own
  script bytes; ordinary trainers show Beaten / Ready.
- Gen 2: a fruit tree says it grows back daily; place the player anywhere with the usual warning
  and one undo.

### Undo mode
- Holding `SELECT`+`L` or `SELECT`+`R` for three quarters of a second opens a full-screen undo
  mode: step back and forward through several edits, see which are marked, then apply them
  once or cancel. A quick tap still undoes or redoes a single step. A swap's two halves count as one.

### Status conditions
- Sleep, poison, burn, freeze, paralysis and bad poison are shown on the party screen, the
  summary and the box panel (Gen 1, 2 and 3) and editable on a party Pokémon (not on a fainted
  one or an egg), written through the verified-write path.

### The glove
- The map pointer and the grab hand are a new drawn glove (orange over doors, entrances, NPCs and
  markers); on Ruby/Sapphire your own ROM's glove is used when it is registered.

### Mirage Island day finder
- On the Mirage screen, a finder checks every Pokémon in your party, boxes and Bank and lists the
  five soonest days Mirage Island will show up because of it, then can set the save's clock to that day.

### Fast copy (fuse), optional and local
- *Settings → Game ROM → Make fast copy (fuse)* writes a copy of PokeDNA with your own game ROM
  fused in, onto your own card (Omega only, verified write), for faster art reads. Game Boy ROMs
  can be fused too (the PC tool `tools/fuse_gb.py`; one Game Boy ROM fits beside a Gen-3 ROM in
  the 20 MiB cart limit), and are read from the fused image first, the SD card second. The fused file contains a
  commercial game: never share it. The release itself contains none.

### Smaller additions and fixes
- Day-Care: taking a Pokémon out of a Day-Care that grew while boarded shows what changed first
  (levels, which move replaces which) and lets you leave it inside, take it and learn the
  moves, or take it and keep its moves.
- Museum: a painting PokeDNA writes now shows in the game (the game's own "painting made" flags
  are set), and the star repairs saves written before.
- Hall of Fame (Gen 2) can be edited, added to and deleted from.
- Game Boy bag: add items from a real picker; Gold routes a Ball to the Balls pocket; a
  cancelled count never zeroes a TM.
- One file browser for every picker (saves and ROMs): sort, hidden files, jump, file menu.
- Pokédex detail view for every generation; a Game Boy dex page loads in about 2 s instead of
  about 30 s in the emulator.
- A full Gen 1/2 box offers a box picker on CREATE and DUPLICATE; the first grab on a card with
  no Bank folder no longer fails silently; the PC grid reopens on the last box viewed.
- Accented letters (é, umlauts, ×, gender signs) survive Game Boy ↔ Gen 3 round trips; every
  fixed-font draw is bounded so a bad glyph shows `?` instead of garbage.

### Safety hardening
- The Bank index and every Bank box keep a rolling backup and recover from it; a missing or
  rolled-back counter resyncs instead of refusing every transfer; a truncated Bank box reads
  "unread", never "not found".
- A torn write of the item list or a transfer record heals on the next open; orphan `.tmp`
  files are swept; a refused write never leaks a FAT cluster.
- A 64 KiB Gen-3 save is committed at 64 KiB; a slot whose checksums fail is treated as damaged.
- Many wording and text-fit fixes: panels, footers and dialogs that ran past the screen edge now fit.

### Build
- The release is again the art-free `PokeDNA.gba` (1,136,996 bytes), built with `make artless`; the description-text, linked-object and release-guard checks pass on it.


## v3.0.0 — Game Boy saves, transfers, undo history, art-free (2026-10-08)

**Hardware status: mostly not yet signed off on a cartridge.** v2.0.0 was validated screen by
screen on an EZ-Flash Omega DE. Everything below was verified in mGBA (scripted screenshot
chains, a virtual SD card power-cut at every write), by the host suite (168 harnesses over real
saves) and by the retail gate (the real games booted headlessly on edited saves, 123 cases).
Four shorter cart sessions (August to late September) exercised parts of it — opening Game Boy
saves, a Yellow summary edit, Day-Care, Pokédex, trainer card, a Bank grab, a Bank → Emerald drop
that came back byte-identical — and found bugs that were fixed afterwards and not re-run on a
cart. Never on a cart: Gen 3 → Game Boy end to end, the undo journal and its power-cut recovery,
Bank/ledger self-heal after a card pull, the 64 KiB save commit, ROM-hack detection, Ruby/Sapphire
art from the SD card, the EverDrive on this build, rumble settings persistence, real-card speed.
The hardware queue is the source of truth; treat this release as a preview until it is signed.

### The release is art-free
- **`PokeDNA.gba` on the Releases page is now the art-free build** (about 1 MB). It compiles no
  game-derived sprites, chrome, maps, descriptions or dialogue (name tables and factual
  game-mechanics tables are compiled in); `tools/check_no_desc_text.sh` fails the build if a
  description string, a generated art array or an oversized ROM gets in. The full-art build still exists for local use and is never released.
- **Your own ROM supplies the art, at run time:** box icons, front/back sprites, wallpapers, type
  badges, item icons, the bag / trainer-card / Pokéblock-case chrome, item and move descriptions
  (Gen 3 from the `.gba`, Gen 2 from the `.gbc`), the Game Boy sprites and icons, and the
  learnset / encounter data CREATE and LEGALITY use. Ruby and Sapphire are served too.
- **First launch asks once whether to add game ROMs**; *Settings → Game ROM* registers them per
  game (also from inside a Game Boy save); *Extract art* caches the heavy pieces under
  `/PokeDNA/art/`; *ROM art* can be switched off. Every place that would have shown art says
  where it comes from instead.
- **ROM-hack detection:** a registered ROM that is not a retail dump keeps the save viewable but
  locks every write, and says why.
- Reads are cancellable (B) and no longer die on a slow card; the icon cache is one store.

### Game Boy saves (Red, Blue, Yellow, Gold, Silver, Crystal)
- Open a Gen-1/2 `.sav` straight from the picker into the box grid; the same screens in the same
  design as Gen 3: box grid and party, the summary editor (moves and items filtered to that
  game, Crystal's extra fields), create (ROM-free for Gen 1), duplicate, release, move, `.pk1` /
  `.pk2` export, EXPORT ALL / RELEASE ALL.
- Day-Care, trainer card (editable), bag and pack, event flags, Pokédex (with the new per-species
  detail view every generation shares), Fly, the Gen-2 clock screen (offsets and the clock-error
  flag), Hall of Fame.
- Map: Gen 1 draws the player's current map from the ROM and places the player on it with a
  warning and an undo; Gen 2 has an all-maps browser.
- Mail is respected: box / release / duplicate / Day-Care refuse while a letter is attached, the
  way the games do, instead of stranding a mail slot.

### Transfers between generations, through the Bank
- The Bank is the only road between saves (one save open at a time, so nothing clones).
- **Gen 3 → Game Boy** with a confirm screen that lists what travels and what stays; held items
  that cannot travel are placed or left behind, never dropped silently; the Gen-3 original is
  parked in a sidecar so the **round trip back is byte-exact**.
- **Game Boy → Gen 3**: *keep as is* or *make legal*; a Bank Pokémon can drop straight into a
  party slot, and a full party offers to send someone to a box first.
- **TRANSFERS** screen: every parked original, where its copy is, restore / re-link / mark
  finished; records and the ledger heal themselves after a card pull mid-write.

### Undo, redo and the History screen
- No per-screen "Save X?" prompts: every edit (Gen 3 and Game Boy) is held and written once at
  exit, and journaled under `/PokeDNA/journal/`.
- `SELECT`+`L` / `SELECT`+`R` undo and redo on the box grid and summary; a swap's two halves and
  a chained swap undo as one press, with an all-or-nothing rollback.
- **History** (nav menu) lists every step, which are already saved, and jumps to any point.
- After a power cut the next load offers to re-apply the steps that never reached the save.
- *History size* and *Clear history* in Settings; the EverDrive stays untouched.

### Editing and legality
- **LEGALITY** on any Pokémon; **CREATE** asks *legit copy* (built from the ROM's own encounter
  and evolution data, at a level the game could produce) or *from scratch*; static legendaries
  start at their real level; the move picker only offers the species' generation.
- Current HP is editable; the Lilycove museum star is settable (and heals older saves); the
  Pokédex has a detail view; Shedinja keeps its 1 HP when moved to the party; a party Pokémon's
  mail byte is written the way the games write it.

### Safety and robustness
- Bank boxes and the Bank index keep a rolling backup and restore themselves when a primary is
  missing or short; a failed Bank or ledger write names the file that still holds your bytes.
- A failed save is reported as a failure, never a success; cancelling never costs a Pokémon.
- 64 KiB Gen-3 dumps are committed at 64 KiB; a save damaged by an earlier build (two slots that
  disagree) opens on its intact slot and says so.
- Copying a Pokémon can no longer clone it into another save (the clipboard empties on close).
- Build-time guards: every save-image write goes through one funnel; the build fails if the
  variant marker, the stack budget or the EWRAM budget is violated.

### Also
- Pokéblock case with the game's own screen; the real Ruby/Sapphire bag chrome; retail pickup
  timing in the PC; rumble strength and duration persist; dozens of texts that overflowed their
  panel now fit (a lint checks every footer against the 240 px screen).
- The emulator-only `delta` builds are a test vehicle and are not released.

### Known issues (open at release)
- History shows the current branch only; undo and redo take about a second in the emulator.
- Editing a *copy* of a save can make the *original* offer to re-apply the copy's steps.
- A card that fails inside a rename can cross-link a file and its `.tmp`; a failed backup with a
  full backup shelf can lose the oldest backup. Both are being hardened.
- A Day-Care take-out does not teach the moves learned while boarded.
- Without a ROM the art-free screens are text and chips, by design.

## v2.0.0 — everything since the first release (2026-08-04)

*The original v2.0.0 download was withdrawn on 2026-10-08; use the art-free build from v3.0.0.*

**Validated on real hardware** (EZ-Flash Omega DE), against real Generation-III saves, with the
pure-C cores additionally covered by the host test suite. Back up your `.sav` before you edit
anything — PokeDNA keeps an immutable backup itself, but keep your own too.

### Added
- **Overworld map viewer** — reads *your own* Pokémon ROM off the SD card at runtime and renders
  the real world: a five-step zoom ladder, map-edge crossing, warps in and out of buildings,
  dive/emerge, secret-base entrances and interiors (the owner's decorations, correct collision),
  NPCs walked from the ROM's own script bytecode, item balls, and a region map. Grab your
  character and put them anywhere — including places you should not be able to stand.
- **PLACES list** (L on the widest region view) for the spots the region map cannot point at:
  the Sky Pillar and its top floor on Hoenn, Navel Rock and Birth Island on Kanto/Sevii.
- **The real bag screen** for Ruby/Sapphire, Emerald and FireRed/LeafGreen, both genders, with
  full item descriptions and per-pocket browsing.
- **Real trainer cards** for all three games — front and back pages, five star tiers, both
  genders — with the underlying achievements editable.
- **Battle Record** (Emerald): read the recorded battle out of the save, export it to the card,
  and import an old one back as if it were the last battle you fought.
- **Battle Frontier** win streaks, **Fly** destination flags, **Mirage Island**, **Pokéblocks**,
  event tickets, egg hatching, Deoxys formes, a Pokédex undo, and an in-game **clock fix**.
- **Emerald-style multi-select** in the PC: hold A and drag a rectangle, carry the block between
  boxes, drop it whole.
- A **proportional font** of our own, so item and Pokémon names print in full — `SUPER POTION`
  and `No01 FOCUS PUNCH` where nine characters used to be the ceiling.
- TMs and HMs now show the move they teach, the way the games do.

### Fixed
- The SD driver returned **success** after exhausting its read retries, handing back stale bytes
  that FatFs then reported as `FR_OK`. Failure is now reported as failure.
- FatFs bounced unaligned buffers on the wrong mask, so half of Emerald's metatile tables were
  read two bytes early — the cause of the corrupted map rooms.
- The nav menu recomposited itself on every keypress and visibly stacked; it is drawn once now.
- Dozens of truncated strings across the box panel, summary, bag, pickers and dialogs.

### Known limitations
- Writing is EZ-Flash Omega DE only; EverDrive GBA X5 runs read-only by design.
- Deeper encounter/move legality checking is still basic.

## v1.0.0 — first public release (2026-06-15)

First downloadable build, **validated on real hardware (EZ-Flash Omega DE).** Editing was exercised
end-to-end on a real cart: flags/counters, copy/duplicate/move, the SD bank (byte-identical
round-trips that survive a power-cycle), and a full from-scratch Pokémon edit (species + stats +
moveset) that loads and **battles correctly in the actual game** with no corruption or crashes.
Every write still keeps an immutable backup first — keep your backups regardless.

### Added
- **Viewer:** party + all PC boxes on a game-faithful screen (real box wallpapers incl. the Emerald
  "secret"/Walda set, box names); a 6-card Pokémon summary (info / skills / IVs / EVs / battle &
  contest moves) with front sprites, type badges and the 28 Unown forms; full trainer card +
  Game-Record stats. All the hidden data: IVs, full per-stat EVs, nature, ability, shininess,
  computed stats, met info.
- **Editor (EZ-Flash Omega DE only):** species, nickname, nature, ability, shininess, gender, level,
  held item, moves, EVs/IVs; copy / paste / move / duplicate / release; `.pk3` export; a **bank** of
  16 named, wallpapered boxes on the SD card; trainer card (name, sex, TID/SID, money, play-time,
  badges, Battle-Frontier symbols); a data editor for money, counters, the bag, and a comprehensive
  named **event-flag** browser. EverDrive GBA X5 runs read-only.
- **Safety:** verified-write pipeline (`.tmp` → byte-compare re-read → rename) behind an immutable
  backup; box moves are batched and saved on one prompt when you leave the save.

### Known limitations / planned
- Edited or injected Pokémon are **not** registered in the Pokédex (seen/caught).
- The **Poké Ball** and **met / caught location** can't be edited yet.
- A deeper "encounter legality" check and minor cosmetic polish are still to come.

### How to run
- **GBA flashcart** (EZ-Flash Omega DE / EverDrive GBA X5): copy `PokeDNA.gba` to the SD, run it next to your `.sav` files.
- **Emulator:** open `PokeDNA.gba` in mGBA.
- **Nintendo 3DS:** launch `PokeDNA.gba` via `open_agb_firm`.

### Notes
- The original v1.0.0 download was withdrawn on 2026-10-08; the art-free `PokeDNA.gba` on the
  Releases page is the only binary. The source repository has never contained game art.
- PokeDNA is unofficial and not affiliated with Nintendo, Game Freak, or The Pokémon Company.
  PokeDNA's own code is GPLv3.
