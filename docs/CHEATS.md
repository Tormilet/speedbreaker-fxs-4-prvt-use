# Settings > Cheats

Five rows on their own page, between Fixes and Mods, saved in `settings.toml`'s `[cheats]`
table. Each starts off; with every row off nothing in `runtime/game/cheats.cpp` touches the game.
Every row takes effect at once.

How these were found, what else the game holds and what could come next: [CHEATS_RESEARCH.md](CHEATS_RESEARCH.md).

| Row | `[cheats]` key | Variable | What it does |
|---|---|---|---|
| Infinite Nitrous | `infinite_nitrous` | `NFSMW_CHEAT_NITROUS` | Keeps your nitrous bar full, the drag race's too, on a car with nitrous fitted; opponents and cops spend theirs as usual. |
| Infinite Speedbreaker | `infinite_speedbreaker` | `NFSMW_CHEAT_SPEEDBREAKER` | Keeps the Speedbreaker bar full: the game's own switch stops it being spent, the scan fills it. |
| Infinite Money | `infinite_money` | `NFSMW_CHEAT_MONEY` | Spending gives the cash back; prizes are kept. |
| Max Money | `max_money` | `NFSMW_CHEAT_MAX_MONEY` | Raises the cash to 999,999 and keeps it there. |
| Max Bounty | `max_bounty` | `NFSMW_CHEAT_MAX_BOUNTY` | Raises the bounty to 999,999 and keeps it there. |

A variable set to `1` turns its row on for one run without changing the file, like every other
setting's.

## Good to know

- **Only your nitrous.** Every car's nitrous is the same kind of object, the opponents' and the
  cops' too; Infinite Nitrous fills only the one of the car you drive (see below). A car it can't
  tell is left alone, and said so once in the log.
- **Saves.** Cash and bounty are the game's own values: saving with Infinite Money, Max Money or
  Max Bounty on keeps what they gave. Infinite Money gives back spending only: loading a save (of
  any career, an older one of the same career included) or starting a new career keeps exactly the
  cash it has (see below). It never makes the cash lower.
- **The first race.** The bars are found by a scan of the game's memory that takes a few seconds;
  the game reuses its objects from race to race, so after the first race they are found at once.
- **Releases.** Found on the USA release (default.xex TU1). Money, bounty and the Speedbreaker switch are
  in `.data`, at the same place on the European (PAL) releases (the switch still needs its table
  row). The nitrous and Speedbreaker classes are `.rdata`,
  which the PAL builds shift: their PAL addresses go in `runtime/region/pal_es_addresses.inc` and
  `pal_de_addresses.inc` once `survey/region_map.py table` has been run with those discs (until
  then `tests/region_addresses_check.py` names the five addresses it misses, and a PAL release
  uses the USA addresses, where the rows may find nothing).

## How it works

No hook of its own: `cheats::Tick()` runs once per game frame from `GameFrameTime`
(`runtime/game/frame_time.cpp`), on the game's main thread before the frame runs, and writes the
values the rows that are on keep. The game reads them as if it had written them itself.

**Money and bounty** are in player 0's settings block of the front end's database (`FEDatabase*`
at `0x82A2C684`, its `+0x10`, as `game/fixes.cpp` reads it): the cash at `+0xBC`, the bounty's
stored total at `+0x41C + 0x8CA0`. Both pointers are checked (aligned, inside the heaps or the
image) before anything is read through them; before the database exists nothing is written.

**Which save.** Loading a save writes it over the same player settings block, so the block's address
doesn't tell saves apart, and a lower cash alone doesn't tell a purchase from a load. A purchase
changes the cash only; a load changes the career's progress with it. Infinite Money hashes the
progress each frame: the career's case file name (`CareerSettings` `+0x26C`, so the block's
`+0x31C`: `MW-1234-NAME`, random, made by `sub_822C2718` when a career starts and saved with it), the
bounty, the Blacklist place (`+0xB8`) and the special flags (`+0xB4`). When the hash changes, the cash
there is taken as it is; only a drop with the progress unchanged is given back. Two saves with the
very same progress differ only by purchases, which the cheat would have given back anyway; the cash
is never set below what the game holds.

**The bars** are floats from 0 to 1 in objects on the physical heap:

| Bar | Classes (vtable at `+0`) | Bar at |
|---|---|---|
| Nitrous | `0x8208DF10`; `0x8208E020` in drag races | `+0xA4` |
| Speedbreaker | `0x820928F0`, `0x82092A14` | `+0x84` |

**The game's Speedbreaker switch.** The game has a debug switch of its own,
`Tweak_InfiniteRaceBreaker` (a byte at `0x82A2D1C6`; the name is the decompilation's,
`LocalPlayer::DoGameBreaker`): while it is set, the charge isn't spent (the check at `0x8246C228`
jumps over the store at `0x8246C240`). Infinite Speedbreaker sets it each frame it is on and
clears it once when switched off (the switch is the game's and off otherwise), so not even one
frame's worth is spent; the scan above still fills the bar to the top, which the switch alone
doesn't (it only stops the spending). There is a nitrous switch as well (`Tweak_InfiniteNOS`,
`0x82A2CE71`), but it is every car's: Infinite Nitrous doesn't use it.

While one of the two rows is on, the physical heap's committed pages are scanned for those vtables,
2 MB a 60 fps frame and in proportion to the frame's measured length at other rates (1 MB a frame
at 120 fps: the same megabytes a second), between 256 KB and 4 MB a frame
(`cheats::rules::FindWords`: 16 words compared at a time, without a branch per word, which the
compiler vectorizes; about 0.07 ms a 60 fps frame, 0.03 ms a 120 fps one, a sweep of a few hundred
megabytes in a few seconds). An object is followed only if its bar reads as a fraction, so a stray word equal to a
vtable is left alone. Each frame, a followed object that still has its vtable and a fraction for a
bar gets the bar filled; one that doesn't is dropped, so memory freed or reused since is never
written (the scan picks it up again if it becomes one of those objects again). At most 32 objects per bar.

**Nitrous fitted.** A car without nitrous has the bar too, but the game neither spends it nor gives
a boost: filling it would only show a full bar that does nothing. The bar is filled only when the
car has nitrous fitted, asked as the game's `IEngine::HasNOS` does (`0x824225A8`, shared by both
classes): the nos attributes' layout at the bar object `+0xD0`, their `NOS_CAPACITY` (`+0x10`) and
`TORQUE_BOOST` (`+0x4`) both above 0 (field order from the decompilation's `Gen::nos`).

**Whose nitrous.** The game's own nitrous code (`0x82424B8C`) asks the car the same way: the bar's
object sits at `R + 0x58` of a larger one, whose `R + 0x48` is the owner; the owner's virtual at
`+0x58` is `GetDriverClass` (0 the player, 1 traffic, 2 a cop, 3 a racer, 6 a remote car).
`cheats::rules::DriverClass` reads that virtual's code in guest memory and follows it as far as a
getter goes (`addi r3,r3,d`, `b`, then `lwz`/`lhz`/`lbz r3,d(r3)` or `li r3,N` before `blr`; on the
USA release `lwz r3,0x9C(r3)`), instead of calling it. No address of its own, so nothing more for
the PAL tables. The class is read again whenever the owner changes: the game hands an object to
another car between races. Checked against the game in the external trainer that preceded this
page: the player's bar held in races, drag races and pursuits, the opponents' and cops' spent.

The decisions (which bar reads as a fraction, the cash keeper, the scan) are in
`runtime/game/cheats_rules.h`, header only, checked by `tests/cheats_rules_test.cpp` with the rows
themselves.

## Frame rate and world step

`cheats::Tick()` runs once a frame, before the frame, whatever the frame rate or the length of the
world step (the 120 fps Simulation Rate of `feature/world-step-120` included): the bars are filled
at the start of each frame, so at most the steps of one frame are spent before they are full
again, and the money rows read and write the same block at any rate. The scan is paced by the
frame's length (above), not by the number of frames. The external trainer these cheats came from
was run on a 120-world-step build with the same results: the player's bar held, the others spent.

