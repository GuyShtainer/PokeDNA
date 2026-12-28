# PokeDNA

**Read and rewrite the DNA of your Pokémon saves — on the Game Boy Advance itself.**

PokeDNA is a homebrew tool that runs *on the cartridge* (EZ-Flash Omega DE, EverDrive GBA X5),
reads the flashcart's microSD, and opens your saves the way the games never showed you. It started
as a Generation-III viewer and editor (Ruby, Sapphire, Emerald, FireRed, LeafGreen) and now also
opens the Game Boy generations (Red, Blue, Yellow, Gold, Silver, Crystal), moves Pokémon between
them through its own Bank, keeps an undo history of everything you do, and lists every item,
trainer and person on the map so you can jump to one and switch its flag.

The name says what it does: like reading **DNA** you can inspect the traits a Pokémon was born
with — and because DNA is **mutable**, PokeDNA can *edit* it too, all on real hardware with no PC
in the loop.

**The download contains no game art and no game descriptions or dialogue.** Every sprite, icon,
wallpaper, screen chrome and item description you see on screen is read at run time out of *your own* cartridge
dumps on the SD card, the same way the map viewer has always worked. Without a ROM beside your
save, PokeDNA still opens and edits everything, drawn with its own stand-ins. See *Credits &
legality*.

## What is new in v3.4.3

- **Renaming a box keeps "…" and accented letters that stay in the same place.** Before, every rename of a Gen 3 box replaced
  them in the save by what the screen showed, such as "?"; adding or removing a letter in front of them still does. Box names
  also show "…" as a dot now.
- **Frontier streaks:** the "A challenge is in progress!" warning no longer stays on screen behind the edit box.
- **Merging a Game Boy ROM on a computer** works without a C compiler, with no extra option.

And from v3.4.2:

- **The legitimacy check knows many event Pokémon and those from Colosseum and XD.** One that fits the list in everything PokeDNA
  checks, and whose RNG it can read, reads LEGAL; the rest read CANNOT TELL unless another check finds a
  fault. It only checks; it cannot make them.
- **History can jump back onto steps you had undone and replaced.** `A` on a fork row shows the other branch, `A` on a step there jumps
  onto it, and the branch you leave is kept. History also scrolls past its first page now.
- **Undo in a very long history:** going all the way back no longer blocks saving with a false HALF A MOVE warning, and going far back
  and saving no longer throws away the way forward.

And from v3.4.1:

- **Important fix for undo:** after three or more swaps in a row and putting the last Pokémon down, one press of undo or redo could
  stop partway with one Pokémon in no slot, and saving then could lose it, in every version since v3.0.0. One press now takes the whole chain.
- **A half-finished move can't be saved.** If the card stops reading in the middle of an undo, a redo or a History jump, PokeDNA
  refuses to save until you close without saving; the save on the card stays as it was.

And from v3.4.0:

- **Important fix:** when the card refused a write, the ROM and the save could become unreadable until a restart, in
  every version since v3.0.0. PokeDNA now opens the card again by itself, at most three times in a session.
- **Much faster Game Boy maps and trainer cards:** from up to four minutes to seconds in the emulator. Red, Yellow, Gold and Crystal
  open without a search; a modified Game Boy game is searched once and then remembered on the card.

None of it has run on a real cartridge yet; see *Status*. The full list is in [CHANGELOG.md](CHANGELOG.md).

## Status

**v3.4.3 — repairs to box names, the Frontier edit box and the computer merge tool, still not signed off on a real
cartridge.** Three separate lists, so nothing is claimed twice:

**Tested on real hardware (EZ-Flash Omega DE, by hand)**
- v2.0.0 was validated screen by screen: PC boxes and party, the editor, the verified-write
  pipeline of that release, the Bank, the trainer card, bag, Pokédex, map viewer and the rest of the Gen-3 screens of that release.
- Shorter sessions between August and 2026-09-29 exercised parts of the Game Boy work: opening
  Game Boy saves, ROM registration and art extraction on a Yellow save, creating and editing
  Pokémon, the Day-Care, Pokédex and trainer-card screens, a Bank grab, and a Bank → Emerald drop
  that came back byte-identical. Those sessions found bugs that were fixed afterwards; the fixes
  have not been back on a cartridge.
- No cartridge session has happened since v3.0.0, so nothing new in v3.1.0, v3.1.1, v3.2.0, v3.3.0,
  v3.4.0, v3.4.1, v3.4.2 or v3.4.3 has run on a cart.

**Emulator-tested (not hardware)**
- mGBA scripted screenshot chains over real saves, with a virtual SD card that is power-cut at
  every write to check nothing is lost;
- the new way of saving, which keeps two whole copies: every save writes and checks a second copy
  first, and a save cut short is repaired when PokeDNA opens it. Run in mGBA with a virtual SD card;
  power cuts are tested on the computer, at every write; how a real card behaves is not tested;
- the host test suite (`tests/`, 451 passing harnesses) running the pure-C cores on the PC against
  a corpus of real saves;
- the retail gate, which boots the actual games in mGBA on saves PokeDNA has edited and checks the
  game accepts them (181 cases).
- No limit on a Game Boy mon's transfer record (emulator): the ninth and later sends are kept in
  `/PokeDNA/xfer/more/` and listed in Transfers, and Transfers says when more records exist than it shows.
- This covers everything new in v3.1.0: map lists and their flag toggles, the Game Boy map
  screens, undo mode, status conditions, the glove, the Mirage day finder, the Day-Care growth
  panel, the museum painting fix, Hall of Fame editing, the unified file browser and the
  Bank/ledger hardening.
- Also what is new in v3.2.0: the Battle Record page, more map places, full flag names, the Legends section and
  counters, gender signs, the legitimacy checks for GBA and Game Boy Pokémon, faster undo and redo, and the Red, Blue
  and Yellow map changes (which game the save is from, more trainers, related flags).
- Also what is new in v3.3.0: undo of whole moves, the Secret Base editor (after an edit, the real Emerald and Ruby
  load the save and show the changed base), the Walda wallpapers, the new bag rows and the screen fixes.
- Also what is new in v3.4.0: opening the ROM and the save again after refused writes, the undo and History repairs, and the
  faster Game Boy maps, trainer cards and CREATE. Blue and Silver were not tested with these.
- Also what is new in v3.4.1: one undo over a chain of four drops, and the refused save after a card that stops reading inside an
  undo. Redo, History jumps, steps brought back at a load, and refused writes of the log and the undo history were tested on the computer only.
- Also what is new in v3.4.2: the event and Colosseum/XD words of the legitimacy check, and the jump onto another branch in
  History, there and back, with a save and a power-off between. The two repairs for a full history, and the
  selection that stays put when a fifth branch list opens, were tested on the computer only.
- Also what is new in v3.4.3: the box name on screen, a rename saved to the virtual SD card and its bytes read back, and the
  Frontier edit box. Merging without a C compiler was tested on a computer.

**Not tested yet (never run on a cartridge, and the emulator cannot show it)**
- the new two-copy way of saving, which writes into your `.sav` in place, and its repair after a real power cut;
- the Gen 3 → Game Boy transfer end to end (Game Boy → Gen 3 has run once);
- the undo/redo history, undo mode, the journal on the card and the power-cut recovery offer;
- a Secret Base changed with PokeDNA, and mixing records after it (neither mixing records nor the Secret Base editor on a
  Sapphire save was run in the emulator);
- taking and giving items in the Bank with real card writes;
- the Bank's and the ledger's self-healing after a card pull mid-write;
- committing a 64 KiB Gen-3 save, and the damaged-save detection that came with it;
- writing a status condition, a map-list flag, or a museum painting to a real save, and the game
  accepting it on a cartridge;
- ROM-hack detection for Game Boy Advance games (writes lock when the registered ROM is not retail);
- Ruby/Sapphire art served from the SD card rather than a fused image;
- the on-cart "Make fast copy (fuse)" writer, and fused Game Boy ROMs, on a real cart;
- the EverDrive GBA X5 on this build (it stays read-only by design);
- rumble settings surviving a reboot;
- a real card that stops reading or refuses a write, and unsaved steps after a real power cut;
- how fast the art-free build is on a real card, which the emulator cannot measure, the faster Game Boy maps included.

Those rows have not been signed off on a cartridge yet. **Back up your `.sav` before you edit
anything.** PokeDNA writes a checked second copy at every save, makes `.bak` backups according to
your *Backup* setting, and keeps an undo journal, but keep your own copy too.

## Screenshots

These frames show v3.4.2 in the mGBA emulator. They come from a test build of the same code with a virtual SD card, because
the emulator has no flashcart. Only text screens are shown, so no game art appears here. The screens that draw sprites, icons
or screen chrome read them from your own ROM at run time, and they are deliberately left out of this page. The event Pokémon is
a generated test record, and some of the Frontier streaks were typed in for the picture.

| | | |
|---|---|---|
| ![One picker for Gen 3 and Game Boy saves](screenshots/save-picker.png)<br>One picker for Gen 3 and Game Boy saves | ![LEGALITY: an event Pokémon that fits the list](screenshots/legality-event.png)<br>LEGALITY: an event Pokémon that fits the list | ![CREATE in a Game Boy save: a legit copy from your ROM, or from scratch](screenshots/create-legit-copy.png)<br>CREATE in a Game Boy save: a legit copy from your ROM, or from scratch |
| ![History: every step, and the branches you left](screenshots/history-branches.png)<br>History: every step, and the branches you left | ![Another branch: jump back onto it](screenshots/history-other-branch.png)<br>Another branch: jump back onto it | ![Undo mode: step back and forward, then apply once](screenshots/undo-mode.png)<br>Undo mode: step back and forward, then apply once |
| ![Gen 3 to Game Boy: what stays behind, and where it is kept](screenshots/transfer-what-wont-travel.png)<br>Gen 3 to Game Boy: what stays behind, and where it is kept | ![Items on the map as a list, with filters](screenshots/map-lists.png)<br>Items on the map as a list, with filters | ![Battle Record: export the Frontier battle for rec2mp4](screenshots/battle-record.png)<br>Battle Record: export the Frontier battle for rec2mp4 |
| ![Event flags, grouped and named](screenshots/legends-flags.png)<br>Event flags, grouped and named | ![Gen 3 counters: money, coins, steps, battles](screenshots/counters.png)<br>Gen 3 counters: money, coins, steps, battles | ![Battle Frontier win streaks, editable](screenshots/frontier-streaks.png)<br>Battle Frontier win streaks, editable |
| ![Gen 2 clock: offset, clock-error flag, shift](screenshots/gen2-clock.png)<br>Gen 2 clock: offset, clock-error flag, shift | ![Event tickets and what each one unlocks](screenshots/event-tickets.png)<br>Event tickets and what each one unlocks | ![Fast copy: merge your own ROM on the cartridge](screenshots/make-fast-copy.png)<br>Fast copy: merge your own ROM on the cartridge |

## What it does

### With and without your own game ROM

The download works by itself. Your own game ROM is optional, and adds what the download leaves out.

| | `PokeDNA.gba` alone | With your own ROM |
|---|---|---|
| Open, edit and save, Bank, undo, History | yes | yes |
| Transfers between generations | yes, except into Red, Blue and Yellow; going into Gold, Silver and Crystal, moves those games lack are dropped | yes, with the `.gb` / `.gbc` of the game you send to |
| Pokémon, item and move names | yes | yes |
| Sprites, box icons, wallpapers, type badges, item icons | plain stand-ins | the real ones, read from your ROM |
| Item and move descriptions | no, the screen says where to add a ROM | yes |
| The map | no | yes |
| *CREATE*, Gen 3 | yes | yes |
| *CREATE*, Gen 1 and 2 | from scratch | also a legit copy, with that game's `.gb` / `.gbc` |

There are two ways to add a ROM:

1. **Leave it on the SD card** and choose it once in *Settings > Game ROM*. Nothing is merged. This is the easy way.
2. **Merge it into one file with PokeDNA**, which is meant to load the art faster: see [Fast copy (fuse)](#fast-copy-fuse---your-own-rom-only).

### Your own ROM supplies the art

Put a `.gba` dump of the game you play beside your save (and `.gb`/`.gbc` dumps for the Game Boy
saves). The first launch asks once whether to add game ROMs; later, *Settings → Game ROM* browses
the card and remembers the choice per game. From then on PokeDNA reads, transiently and on demand:

- box icons, front and back sprites, box wallpapers, type badges and item icons;
- the bag, trainer-card and Pokéblock-case screen chrome;
- item and move descriptions (Gen 3 from the GBA ROM, Gen 2 from the GB ROM);
- the Game Boy sprites and icons, learnsets and the data that *CREATE* and *LEGALITY* need;
- the overworld, for the map viewer.

*Extract art* caches the heavy pieces under `/PokeDNA/art/` so a cold open is faster; *ROM art* can
be switched off, and every place that would have shown art says where it comes from instead.
Nothing is copied anywhere else.

**Modified games (ROM hacks).** PokeDNA is made for the original games. With a modified Game Boy Advance game registered, the
save stays viewable but every write is locked. A modified Game Boy game can be opened and edited: PokeDNA finds its tables by
their shape, and keeps the places in a small file on the card (EZ-Flash Omega). New species, moves or save layouts are not
supported, so keep your own backup.

### PC storage, party and the Pokémon editor (Gen 3)

- Party and all PC boxes on a game-faithful screen: real wallpapers (including the Emerald
  Walda set, recoloured from your save), box names, animated icons, a grab-and-carry hand with the
  retail pickup timing.
- **Emerald-style multi-select** — hold `A` and drag a rectangle, lift the block, carry it to
  another box, drop it where the footprint fits.
- A six-card **summary** (info / skills / IVs / EVs / battle & contest moves) with front and back
  sprites, the 28 Unown forms, the Deoxys formes, a real egg sprite for eggs — and the editor lives
  on the same cards: species, nickname, nature, ability, shininess, gender, level, current HP, held
  item, moves and PP, EVs, IVs, contest condition, Poké Ball, met location / level / origin game.
- **CREATE** on an empty slot builds a new Pokémon at the lowest level its species can have. No ROM is needed.
  In a Game Boy save it asks first: a *legit copy* with the real level and moves from your ROM, or *from scratch*. Legendaries start at their real encounter level; the move picker only offers moves the
  species' generation knows.
- **LEGALITY** on any Pokémon gives one of four words (LEGAL, CANNOT TELL, QUESTIONABLE, ILLEGAL) and lists what a real
  game could not have produced. "Where is it from?" offers the possible origins when it cannot tell, and a
  sweep checks a whole box. Game Boy Pokémon are judged by their own record.
- Copy / paste / move / duplicate / release / hatch, single-Pokémon `.pk3` export, and automatic
  Pokédex registration for anything added to the save.
- **Status condition** (sleep, poison, burn, freeze, paralysis, bad poison) is shown on the party
  screen, the summary and the box panel for Gen 1, 2 and 3, and editable on a party Pokémon.

### The Game Boy generations

Open a Red, Blue, Yellow, Gold, Silver or Crystal `.sav` straight from the file picker and you get
the same screens, in the same design, with the generation's own rules:

- the box grid and party, the summary editor (moves and items filtered to what that game knows,
  Crystal's extra fields where they exist), create / duplicate / release / `.pk1` / `.pk2` export;
- Day-Care, trainer card (editable), bag and pack, event flags, Pokédex, Fly, the Gen-2 clock
  (offsets and the clock-error flag — never an absolute time), Hall of Fame;
- the map: Gen 1 draws the player's current map from the ROM and lets you place the player on
  it; Gen 2 has an all-maps browser;
- Mail is respected: anything that would strand a letter (box, release, duplicate, Day-Care) tells
  you to take it off first, the way the games do.

### Transfers between generations — through the Bank

The **Bank** is 16 named, wallpapered boxes on the card under `/PokeDNA/bank/`, and it is the only
road between saves: put a Pokémon in from one save, take it out in another. One save is open at a
time, so nothing can be cloned by accident.

- **Gen 3 → Game Boy**: a confirm screen lists exactly what travels and what stays (nature,
  ability, met data, held items that have no Gen-1/2 equivalent — an item that cannot travel is
  placed in the bag or left behind, never silently dropped). The Gen-3 original is parked in a
  sidecar record on the card, so the same Pokémon coming **back** is restored byte for byte — the
  round trip is exact, not a re-conversion.
- **Game Boy → Gen 3**: choose *keep as is* (the Gen-1/2 record travels unchanged inside a Gen-3
  shell) or *make legal* (converted into something a Gen-3 game would accept). A Bank Pokémon can
  also be dropped straight into a party slot, fully healed.
- **TRANSFERS** (nav menu) is the ledger: every parked original, where its copy is now, and a
  restore if a copy was lost. Records heal themselves after a card pull mid-write, and there is no limit on how many
  transfers of one Pokémon are kept.

### Undo, redo and the History screen

There are no per-screen "Save X?" prompts any more. Every edit — Gen 3 or Game Boy — is held and
written once when you leave the save, and every step is journaled under `/PokeDNA/journal/`:

- `SELECT`+`L` undoes, `SELECT`+`R` redoes, on the box grid and the summary; a move, a swap
  or an item change undoes as one step.
- **Undo mode**: hold `SELECT`+`L` or `SELECT`+`R` for about three quarters of a second to open a
  full-screen mode that steps back and forward through several edits, then applies them once or
  cancels. A quick tap still undoes or redoes a single step.
- **History** (nav menu) shows every recorded step, which ones are already in the save, and lets
  you jump to any point. Steps you undid and then replaced with something else sit on another
  branch: `A` on its fork row shows it, and `A` there jumps onto it.
- After a power cut the next load offers to re-apply the steps that never reached the save. A cut
  in the middle of writing the save itself is handled first, from the second copy (see *Safety*).
- *History size* and *Clear history* live in Settings. The journal is one folder; delete it and
  nothing else changes.

### The overworld map viewer

With your own `.gba` on the card, *Map* renders the real world from that ROM: a five-step zoom
ladder, map-edge crossing, warps (`START` on doors, stairs, cave mouths), dive and emerge, secret
bases with their owner's decorations, NPCs drawn as hardware sprites whose script bytecode is walked
to show what they say, item balls, and the region map (with the Kanto/Sevii switch on
FireRed/LeafGreen). `A` picks your character up and `A` drops them on the cursor — anywhere,
including tiles you cannot normally stand on, with a warning. **PLACES** (`L` from the widest view)
reaches spots the region map cannot point at: the Sky Pillar, the Sealed Chamber, the Regi chambers and Southern
Island, and on Emerald also Marine and Terra Cave, Faraway Island, Navel Rock, Birth Island, the Artisan Cave,
Trainer Hill and more. FireRed and LeafGreen list Navel Rock and Birth Island.

**Map lists.** A lists menu in the map viewer shows every item, hidden item, trainer and person in
the game, with filters (item type, picked up, battled) and search. Choosing an entry jumps the map
to it. Items and trainers can be switched on or off (their flag is written); a plain person's hide
flag can be switched behind a warning. Gen 1 and Gen 2 have their own lists and map screens (info
page, `L`/`R` zoom, `SELECT` jump, a Town Map region view, the place name in the HUD), with gym
leaders and other story trainers marked from the game's own script bytes. In Red, Blue and Yellow, switching a story
trainer also offers the other flags that win changed (all of them, or only this one), and the map asks once which of
the three games the save is from.

### Everything else in the save

The `START` menu is the map of the tool:

| Menu | What it opens |
|---|---|
| Party / Bank / Daycare | the storage screens beside the PC boxes |
| Trainer | the real trainer card, front and back, for every game — the card *is* the editor (name, ID, money, play time, badges, the Lilycove museum star), plus Game Records |
| Clock fix | compares the cartridge RTC to the in-game clock and repairs a save whose clock runs behind (RSE); the Gen-2 clock screen for Gold/Silver/Crystal |
| Mirage | Mirage Island, written as an LCG pre-image so the game keeps it; a day finder lists which of your Pokémon brings the island soonest and can set the clock to that day |
| Pokédex | seen/caught editor with a per-species detail view, National Dex unlock, bulk marks with one-step undo |
| Bag | the real bag screen, per-pocket, with icons and descriptions from your ROM; TMs show the move they teach |
| Flags & counters | money, counters, Game-Corner coins, Berry Powder, volcanic ash steps and a curated named event-flag browser with a Legends section that asks before every change |
| Bases / Blocks / Tickets | Secret Base editor (team, keep a friend's base, clear; decorations and moving your base are on the map), Pokéblock case editor with the game's own screen, event tickets in the legitimate "received" state |
| Records | **Battle Record** (Emerald): see who the battle was against and both teams, export the recorded battle as a `.rec`, import an old one back — see *From a recorded Frontier battle to a video* below |
| Frontier / Fly | Battle Frontier streaks for every facility and mode; Fly destination flags |
| Transfers / History | the transfer ledger and the undo history, above |
| Map | the overworld map viewer |
| Settings | Game ROM, Extract art, ROM art on/off, backup mode, rumble strength and duration, per-screen animation, History size and Clear history — all in `/PokeDNA/config.cfg` |

### From a recorded Frontier battle to a video

Emerald keeps your last recordable Battle Frontier (or link) battle in the save as a **Battle
Record**: the RNG seed, both teams and every button both players pressed — a replayable battle,
not a video. PokeDNA's **Records** screen reads it out of sector 31 and **exports it to the card**
as a `.rec` under `/PokeDNA/battles/`, named after the facility, mode and your streak at the time,
with a plain-text sidecar carrying what the record cannot (facility, level mode, streaks, both
teams, the export time). An old `.rec` imports back into any save as "the last battle you fought".

**[rec2mp4](https://github.com/GuyShtainer/rec2mp4)**, the companion PC tool, turns that export
into an `.mp4`: it injects the record into a save image, boots *your own* Emerald ROM in a headless
mGBA, lets the game replay the battle itself, and encodes the frames and audio with an info panel
built from the sidecar — teams, moves, EVs and IVs, the outcome, an opening card with the
opponent's own pre-battle line. Panels are designable, batches run one record per CPU, and there
is a desktop GUI. Export on the cart, render on the PC, share the video.

### Safety

- **Writing is EZ-Flash Omega DE only.** The EverDrive GBA X5 browses, views and exports but
  never writes. The Omega's flash write has no retry path, which is why every write is verified
  rather than trusted.
- Every save writes and checks a second copy first (in `/PokeDNA/second/`), then changes your
  `.sav` and reads it back. For Gen 3 saves the
  `.bak` backups of the original follow your *Backup* setting; a Game Boy save always keeps one
  rolling `.bak` of the file as it was before the last save.
- A Gen 3 save file holds two saves, the current one and the one before it. A save from PokeDNA puts
  the state from before your edit in the place of the older one.
- A save cut short is repaired when PokeDNA opens it; if it cannot be sure, it asks or keeps the copy
  aside. After a power cut while saving, **open
  PokeDNA before the game** (Game Boy games can refuse the save until then).
- Other files (Bank boxes, the Bank index, transfer records) go through a verified-write pipeline
  (`.tmp` → byte-compare re-read → rename); Bank boxes and the Bank index keep a rolling backup
  too, and both are restored automatically if a write was cut short.
- A failed save is reported as a failure, never as a success.
- A save the tool recognises as damaged (a 64 KiB dump that grew, two slots that disagree) opens
  on its intact slot and says so.
- A save slot whose sections do not match the game's own sizes opens read-only (the game would not load it either).
- All of PokeDNA's files live in **one folder**, `/PokeDNA/` (config, log, bank, journal, transfer
  ledger, battle exports, art cache). Uninstalling is deleting one folder.
- **Keep your own backups anyway.** Editing save data can corrupt it.

## Fast copy (fuse) - your own ROM only
PokeDNA is an unofficial fan tool, not affiliated with Nintendo, Game Freak or Creatures. No game files ship here.
"Fuse" copies a ROM you dumped from your own cartridge into a file on your own SD card, so PokeDNA reads art faster.
We never download, host or ship a ROM. The fused file contains that game: do not share, upload or attach it anywhere.
PokeDNA's GPLv3 covers the PokeDNA part only. The game is not ours to license and is not covered by it.
Never rename fused files (the loader caches by name). Delete the file to remove the game.
Pokemon and game names are trademarks of their owners; they appear only to say which game is meant.

You do not need this to use your ROM: choosing it in *Settings > Game ROM* is enough. A fast copy is only meant to load the art
faster; its speed has not been measured on a cartridge. It works with an unmodified 16 MB English-language Ruby, Sapphire, Emerald, FireRed or LeafGreen ROM.

### On the cartridge (EZ-Flash Omega DE)

1. Copy `PokeDNA.gba` and your own game's `.gba` to the SD card. Keep about 18 MB free.
2. Start PokeDNA and open a Ruby, Sapphire, Emerald, FireRed or LeafGreen save (the fast copy is refused while a Game Boy
   save is open). Save or discard any unsaved changes.
3. Open *START > Settings > Game ROM*. If no ROM is set yet, a file browser opens: choose your game, then open *Game ROM*
   again. Choose *Make fast copy (fuse)*.
4. Pick `PokeDNA.gba`, then pick your game.
5. Read the notice and press `A`. It writes the file, then checks it twice. `B` cancels until the final check.
6. Restart the console and start the new file from the `/PokeDNA/fused/` folder. Your saves stay where they are.

### On a computer (Windows, macOS or Linux)

You need [Python 3](https://www.python.org/downloads/), and nothing else.

1. Download this repository (*Code > Download ZIP*) and unpack it.
2. Put `PokeDNA.gba` from the [Releases page](https://github.com/GuyShtainer/PokeDNA/releases) and your own game's `.gba` in
   the unpacked folder.
3. Open a terminal in that folder and run this, with your file's name (on Windows, type `py` instead of `python3`):

   ```
   python3 tools/fuse_rom.py PokeDNA.gba "your game.gba"
   ```
4. Read the notice and confirm it. The result is a new file named like `PokeDNA-BPEE-r0-1A2B3C4D.gba`.
5. Copy that file to the SD card and start it. Do not rename it.

`python3 tools/fuse_rom.py --check <file>` checks a merged file again. If the merged data ever fails its check at start,
PokeDNA runs as the plain download. After a PokeDNA update, make a new fast copy from the new `PokeDNA.gba`.

### Adding a Game Boy ROM too (computer only)

One Game Boy ROM fits beside the Gen 3 game. Do the Game Boy step first; the other order is refused:

```
python3 tools/fuse_gb.py PokeDNA.gba "Red.gb" -o gb.gba --for-rom
python3 tools/fuse_rom.py gb.gba "your game.gba"
```

Keep the Game Boy file name to 31 characters or fewer, and name Red, Blue and Yellow files `.gb`.
It works without a C compiler. If you have one (`cc`), the tool uses it and the first open is faster.
The EZ-Flash Omega loads at most 20 MiB, so a second Game Boy ROM does not fit, and `fuse_gb.py` refuses it. With v3.4.3,
Emerald and Red make a file of about 19.1 MB, Emerald and Crystal about 20.2 MB. Any game that is not in the file is
read from the SD card as before.

### What has been tested

- Both ways were tested in the emulator and on a computer, and for Emerald both made the same file, byte for byte.
- **Not yet tried on a real cartridge:** making a fast copy, starting one, and a merged Game Boy ROM. The last one is
  emulator-tested only in the emulator build.
- Installing a merged file to NOR: not supported, untested.

## Hardware & requirements

- A flashcart with SD sector access: **EZ-Flash Omega DE** (read and write) or **EverDrive GBA
  X5** (read-only).
- Your own `.sav` files on the SD card. **PokeDNA ships no saves and no ROM — bring your own.**
- For the art, descriptions, map and the Game Boy creation data: your own dumps of the games the
  saves belong to, on the same card. A Ruby ROM cannot describe an Emerald save and PokeDNA refuses
  the mismatch rather than drawing garbage.

## Download

Grab **`PokeDNA.gba`** from the [Releases page](https://github.com/GuyShtainer/PokeDNA/releases)
— no compiling needed. It is the art-free build (about 1.3 MB). Copy it onto your flashcart's SD card
next to your saves and run it. To add sprites, descriptions and the map from your own game, see
[With and without your own game ROM](#with-and-without-your-own-game-rom).

## How to run

- **GBA flashcart** (EZ-Flash Omega DE / EverDrive GBA X5): copy `PokeDNA.gba` to the card, run
  it next to your `.sav` files and ROM dumps.
- **Emulator:** `PokeDNA.gba` opens in mGBA, but an emulator has no flashcart and no SD card, so
  the save picker, Bank and journal are unavailable. The `delta` build variant below fuses a save
  (and, optionally, a ROM) into the image for emulator use.
- **Nintendo 3DS:** `open_agb_firm` loads it; the same no-SD caveat applies.

**First start.** On a writable card (Omega DE) with no game ROM registered, PokeDNA asks once whether to
add your game ROMs. `A` opens *Settings > Game ROM*; `B` goes on without. It works without them; your own
ROMs add the real sprites, icons, wallpapers and item text. Highly recommended, never required.

## Building

Requires devkitPro `gba-dev` (libtonc), or Docker. A fresh clone cannot build as-is: the name and
stat tables are generated, gitignored, and read local-only reference material that is not in this
repo, so supply it first:

| Input (all gitignored, you provide them) | Read by | If missing |
|---|---|---|
| `reference/pokeemerald_data/` — the `include/` and `src/` folders of a [pret/pokeemerald](https://github.com/pret/pokeemerald) checkout (constants, `src/data/`, `src/pokemon.c`) | `tools/gen_data.py` | fails with `FileNotFoundError` |
| `assets/upstream/pokeruby/include/constants/items.h`, `assets/upstream/pokefirered/include/constants/items.h` and `assets/upstream/pokefirered/src/data/party_menu.h` (pret checkouts) | `tools/gen_data.py` | fails with `FileNotFoundError` |
| `tools/national_dex.txt` (committed: plain numeric internal-id to national-dex table, numbers only) | `tools/gen_data.py` | **stops with an error** if the file is missing or malformed, so a bad run cannot silently zero the displaced ids |
| `reference/pokefirered_data/`, `reference/pokeruby_data/` (`include/constants/flags.h`) | `tools/gen_data.py` | optional: those games get no named event flags |
| `assets/upstream/*/symbols/*.sym` | the `gb_fields` step of the build | optional: the committed fallbacks report every Gen-1/2 field as absent |

```sh
python3 tools/gen_data.py   # once after cloning: writes source/data_tables.c and data_desc.c (gitignored)
make artless                # PokeDNA-artless.gba — the release build
# or
./build.sh                  # Docker, no local toolchain
```

Once `gen_data.py` has run, `make artless` itself reads nothing under `assets/` or `reference/`
(checked by building in a clean checkout with both folders renamed away) and compiles no
game-derived art or text; `tools/check_no_desc_text.sh` runs after the link and fails the build if
any description string slipped in. `make artless` is what the Releases page ships (renamed to
`PokeDNA.gba`).

The legitimacy checks use more generated tables (all gitignored). A fresh clone without them still builds,
on the committed stand-ins, **with fewer checks**. To make them, point `PDNA_ROMS` at your own dumps:

| Generator | Reads |
|---|---|
| `tools/gen_encounters.py --from-rom`, `tools/gen_evolutions.py --from-rom`, `tools/gen_trades.py` | your Ruby, Sapphire, Emerald, FireRed and LeafGreen dumps (`Ruby.gba`, ...) |
| `tools/gen_statics.py --from-rom` | the same dumps, plus `reference/pokeemerald_data/` and a pret/pokeemerald checkout (`--decomp`) to check its scan |
| `tools/gen_gb_legal.py` | your Red, Yellow, Gold and Crystal dumps in `$PDNA_ROMS/gb/` (only the exact dumps it names by SHA-1) |
| `tools/gen_legality.py`, `tools/gen_learnsets2.py` (learnsets) | pret reference material under `reference/` and `assets/upstream/` |

### Other build variants

```sh
make delta-artless  # emulator build: edits its OWN flash save; fuse a .sav / ROM in with
                    # tools/fuse_sav.py, tools/fuse_rom.py, tools/fuse_gb.py
make                # the full-art build — needs asset packs you generate locally under assets/
                    # (see tools/gen_*.py); it is never a release asset
```

## Host tests

The save-format, map-parsing, conversion, journal and rendering cores are pure C and dual-compile
on the PC. `tests/run_host_tests.py` runs the harnesses against real saves you drop into
`tests/fixtures/`; `make retail-gate` boots the real games headlessly in mGBA on edited saves to
prove the games accept them. Each `tests/host_*_test.c` lists its exact compile line in a header
comment. The tests find your ROM and save folder through `tools/pdna_paths.py`: set `PDNA_ROMS`, or
keep the toolkit layout (`<toolkit>/roms` beside `<toolkit>/projects/<this repo>`).

## Known limitations

- Writing is EZ-Flash Omega DE only; the EverDrive GBA X5 is read-only by design.
- The lists under *Status*: v3.4.3 has not been signed off on a cartridge.
- The legality screen gives one of four words: LEGAL, CANNOT TELL, QUESTIONABLE or ILLEGAL. It checks the
  encounter, level, moves, evolution, stats and (for Gen 3) the random-number pattern, and says CANNOT TELL
  where the games do not record enough, for example Game Boy imports and gifts it does not know. PokeDNA compares
  event and Colosseum/XD Pokémon with a list of its own. The list is not complete and not from Nintendo. A match
  means the data fits; it does not prove where a Pokémon came from, and a copy fits too. A pick in "Where is it
  from?" never changes the word and is not saved. Not every subtle case a trade checker covers is checked yet.
  This check is emulator-tested, not run on a cartridge.
- Game Boy Pokémon get their own legitimacy check; when it cannot tell, `A` offers a short list of where they might
  be from. This check is emulator-tested, not run on a cartridge.
- History lists the current branch; a branch you left is opened from its fork row. To reach that branch's own side branches, jump onto it first.
- Without a ROM the art-free screens are text and chips; that is by design.

See **[CHANGELOG.md](CHANGELOG.md)** for what landed when, and **[ROADMAP.md](ROADMAP.md)** for
the backlog.

## Credits & legality

- **Provenance.** The file formats were learned from lawfully owned cartridges and saves, by
  observation first, with the pret decompilations, Bulbapedia and PKHeX used only for facts.
- **Original code, documented reverse engineering.** Every byte of the save parsing, encryption,
  conversion and editing here is original C, written from scratch. PokeDNA drew inspiration from
  [PKHeX](https://github.com/kwsch/PKHeX) — the idea of a friendly save viewer/editor — and contains none of
  PKHeX's program code. Some of its numbers do come from PKHeX (GPL-3.0-or-later): the lists of species that
  the Pokémon XD move tutor can teach Selfdestruct, Sky Attack and Nightmare, and the trainer ids of the
  Pokémon Stadium gifts and the Virtual Console Mew. They were not checked against the games.
  The numbers for event Pokémon and for Colosseum and XD Pokémon come from PKHeX (GPL-3.0-or-later). No PKHeX
  program code is included. They were not checked against the original gifts or games.
  The species, levels and special moves of the Pokemon Center New York gifts come from Serebii.net; their trainer
  ids, game and machine letters, and the event-egg moves, come from PKHeX (GPL-3.0-or-later). They were not checked
  against the original gifts.
  The other reverse-engineered *facts* (struct offsets, RAM maps, flag numbers, map numbers, script opcodes,
  event rules) were learned from or checked against the [pret decompilations](https://github.com/pret),
  [Bulbapedia](https://bulbapedia.bulbagarden.net) and, in a few places, PKHeX, cited in the source as
  reference. The event-flag labels are short names made from pret's constant names; no decompilation code is
  included. The Game Boy legitimacy numbers for Pokémon Blue and Silver come from those decompilations and were
  not compared with a cartridge.
- **What ships in the binary:** species, item, move, ability and location *name* tables and event-flag names
  (short identifiers), factual game-mechanics tables (base stats, level-up learnsets, egg groups, Gen-3
  wild-encounter tables, placed, gift, roaming and mass-outbreak Pokémon, evolution data, in-game trade rows
  as numbers only, three short species lists for the Pokémon XD move tutor and three event trainer ids,
  event Pokémon as numbers with their trainer names, and Colosseum and XD Pokémon numbers, event-egg moves as numbers,
  Game Boy field offsets, base stats and flag numbers, Game Boy learnable moves, lowest levels, evolution,
  catch-rate and trade numbers, Secret Base decoration sizes and placement classes, and the places, sizes and checksums
  of tables in four Game Boy ROMs), the tool's own font and stand-in graphics, and the
  vendored libraries below. **What does not:** sprites, icons, wallpapers, screen chrome, descriptions,
  dialogue, maps — all of that is read from your own cartridge dumps at run time and never stored.
- **Your saves and your ROMs stay yours.** PokeDNA reads them off your own card, transiently, and
  copies nothing anywhere except the optional art cache under `/PokeDNA/art/` on that same card. For modified
  Game Boy games it also keeps up to two small files in `/PokeDNA/`, which hold only places in the ROM, no game data.
- **Vendored libraries keep their own licenses:** the flashcart I/O layer (MIT), the EZ-Flash
  `io_ezfo` driver (Apache-2.0), FatFs (BSD-1-Clause; modified in 2026,
  each change marked "PokeDNA" in `lib/fatfs/`), and libtonc. Their notices are retained.
- PokeDNA's own source is **GPLv3** (see `LICENSE`).

## Trademarks / disclaimer

Pokémon, Nintendo GameCube, Virtual Console, Game Boy, Game Boy Advance and all related names are trademarks of
Nintendo, Creatures Inc. and GAME FREAK Inc. **PokeDNA is an unofficial, non-commercial, fan-made tool and is not
affiliated with, endorsed by, or supported by any of them.** You supply your own save files and
your own copies of the games. Editing save data can corrupt it — keep backups and proceed at your
own risk.

---

© 2026 Guy Shtainer · GPLv3 · built on the [`gba-toolkit`](https://github.com/GuyShtainer) foundation.
