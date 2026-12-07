# Dev tools

The dev tools (vehicles, player cheats, weather, enemies, items, places) and their real-save rule are documented in
[debug-actions.md](debug-actions.md) "Dev tools". This file covers the **story tools**: reading where the story stands, and
going to a story point, built as groundwork for a later story sync (story sync itself is not built).

## Hidden tests: quickstart, go anywhere, spawn (v0.22)

For hidden runs (docs/hidden-testing.md "Quickstart, go anywhere, inline steps, held sessions"). Every world-changing tool
is the `world` class of `dev_rules.hpp` `Decide`: sandboxed saves only (a hidden run, a Local test on a test save), never a real
save; `dev_status 1 1` acts as a real save to prove the refusal.

### Go anywhere (`dev_goto`, scenario `goto`)

| What | How |
|---|---|
| Sam to a named place | `goto <place>` (tools\testenv\places.txt: 20 places of area 200 from the game's own delivery points) |
| Sam to coordinates | `goto x y z`, or `goto x y` for the topmost ground under x, y |
| The partner (the other game's Sam) | `@guest goto <place>`; both: `@both goto <place>` |
| A vehicle at a place | `goto <place>`, then `action dev_vehicle <kind> <variant> <m>` (spawned m metres ahead of Sam) |
| A new place | stand there, `action log_positions` (or `dev_places`: the area's delivery points), add a line to places.txt |
| Beside a structure | `action dev_place <n> <kind>` (the n-th nearest; kind 20 MULE post, 5 post box, -1 delivery base), then `waitworld 45 goto` |
| A map marker | `action dev_marker 1 <m east> <m north>` (hidden runs: the game's own add), then `action teleport_to_map_marker`, `waitworld 45 goto` |

Within the area the save is in (complete-100: area 200 in every slot). Far jumps stream in after the teleport: the mod places
Sam again when he falls more than 5 m below the target (ground not loaded yet) and the step waits until he stands there; 3.3 to
8 s for 0.1 to 4 km (`20261121-084610-goto-places`). Gaps: no cross-area travel yet (leads in debug-actions.md "Not done");
places of area 100 (Capital / Port Knot City) need a save there (`dev_places` on the story pack's early slots; round 37: `ckc`
and `incinerator-ckc` added from point 11); "Fragile's
safehouse" is not a delivery point of area 200: which spot is meant is open.

Round 35 S0: before `settled`, a static-layer ray under Sam checks the ground. If he still hangs at the height PlaceOn was
given, the step does not pass. With ground further below, he is placed again on it; with none within 300 m, he goes back to
his start and the goto fails (`[dev] goto #n: no ground under (x, y) ...`). For 10 s after `settled`, a fall (1 s, 8 m) also
puts him back at his start (`[dev] goto #n: Sam is falling ...`). Details: docs/debug-actions.md "dev_goto: the ground and
the fall watch".

Places and markers (round 18, docs/debug-actions.md "Dev tools" `dev_place` and "Teleport to map marker"): a place teleport
lands Sam beside the structure, at its stand point or on a ring around its collision box, facing it, and checks he is
outside the box once settled (a post box or MULE post used to swallow him: `place-teleport.txt` keeps the old landing as a
control). The menu's **Teleport to map marker** (Player tab, also on this page) puts him on the ground at the newest map
marker or the one picked; `marker-teleport.txt` adds markers through the game's own add and teleports to a near and a far one.

### Spawn and set (all proven in `20261121-084433-spawn-showcase`)

| What | Action |
|---|---|
| Truck / roadster / trike, any of the 14 variants | `dev_vehicle 2 0 10`, `dev_vehicle 1 0 10`, `dev_vehicle 3 0 10` (kind, variant, metres ahead); `dev_vehicle_remove 0 1` the newest |
| Weather | `dev_weather 0` clear, `1` timefall, `2` heavy timefall, `3` the game's mix |
| Time of day | `set_time_of_day <h>`; `freeze_time 0/1` (the cycle) |
| MULEs / terrorists / BTs | `goto terrorist-camp-nw` (or `mule-camp-sw-ckc`, `mule-camp-sw-lkc`), `dev_enemies 1` resurrect, `2` remove, `3` reset the BTs |
| A cap / hat | `gear 14 15 1` the Bridges cap (36 Santa hat, 49 headcrab, 50 hair ornament; `0` takes it off): the inventory's own worn flag, the game puts it on |
| Glasses | `gear 14 13 1` / `gear 14 14 1` (the two glasses types); `gear 14` lists the accessory entries |
| Cap colour | `gear 15 <0..24>` |
| Boots' durability | `dev_boots 0` read, `dev_boots 1 <percent>` set (SetShoesLifeByRate), `dev_boots 2 1` a 1 s meter, `dev_items 1` new boots |
| God mode / ammo / refill | `dev_god 2`, `dev_ammo 1`, `dev_refill` |
| Weapons and gear (round 22; `20261125-130606-dev-give-solo`) | `dev_give 1` weapons, `2` throwables, `3` tools, `4` equipment, `5` supplies, `6` late, `7` custom; `dev_give 0 <code> [count]` one listed code (the page's **Give ...** buttons; sandboxed saves only; up to `dev_give_max_kg` 30 kg a press; `dev-give-solo.txt`) |
| Delivery cargo (round 37; `20261203-225142-dev-cargo-solo`) | `dev_cargo 1 <n> [count]` one of 6 listed order cargo NameCodes (`6 <code>` by code), `2` drop the newest given piece, `3` pick it up again, `4` status, `5` the game's cargo catalogue, `7 <percent>` wear the newest given piece on Sam (round 40 G55: its contents life and coating, for the cargo condition sync; `two-games-cargo-cond`) (sandboxed saves only; dev_give's switch and budget; `dev-cargo-solo.txt`; docs/debug-actions.md "Dev cargo") |
| Death (round 38; `20261204-003528-two-games-guest-down-open`) | `dev_kill`: Sam's health to 0 through the game's own health setter (sandboxed saves only; "Dev kill" below) |
| Game Over (round 38; `20261204-011014-two-games-guest-gameover`) | `dev_gameover [reason]`: the game's own GameOver request, a voidout's by default (sandboxed saves only; "Dev gameover" below) |
| A faint (round 38; `20261204-015347-two-games-host-faint`) | `dev_faint [x y [z]]`: the game's own Faint request, Sam wakes at the point given (sandboxed saves only; "Dev faint" below) |
| A fast travel (round 41; `two-games-fasttravel-follow`) | `dev_fasttravel [id] 1`: the game's own FastTravel to construction point `id`, else the nearest base / shelter of this area more than 1 km away with a private room (sandboxed saves only; from the open world it stays black in the room setup, so the `1` forces it; "Dev fasttravel" below) |
| A native info-log line (round 40; `20261204-083614-native-infolog-solo`) | `dev_infolog 1 [n]` a test line, `2 <0..4>` a localized order / delivery line, `3 [n]` the same line twice, `0` the status (sandboxed saves only for posts; docs/debug-actions.md "Dev infolog") |
| Raw materials and a road devote (round 45; `20261205-202251-two-games-road-devote`) | `dev_cargo 11 <material 1..5> [n]` the game's n-th raw material piece of that kind (2 metals: 200 a piece); `resource_ledger 3` the material pieces Sam carries; the guest's `world_sync 20 <id \| 0> [material]` her dev devote at an auto-paver (her pieces off her Sam, sent to the host as a road spend: he applies and pays it); the host's `world_sync 21 <n>` refuses her next n devotes (hidden runs) (sandboxed saves only; docs/coop-session.md "Roads and signs") |
| A story point | `start story <n>` with `-SeedSaves story-pack`, or `story_load <n>` in the world |

Not done: delivering dev_cargo's cargo at a terminal (a piece made by NameCode belongs to no order, so no terminal lists it:
docs/debug-actions.md "Dev cargo"; the catalogue's special entries stay refused), an enemy
"here" (`MultiSpawnpoint_ExportedSpawn` / `AIBehaviorGroup_ExportedSpawn` are leads), a vehicle moved to a place (spawn one
there instead).

Read-only censuses, with no tier gate (they write nothing): `enemy_census` (docs/debug-actions.md "Enemy census") and, round
37 (roadmap G28), `actor_census <tag> [kinds] [radius]`, the delivery bots, floating carriers and world cargo with keys
that match across two worlds (docs/debug-actions.md "Actor census"; `two-games-actor-census`,
`tools\testenv\actor-census-compare.py`).

### Dev kill (`dev_kill`; round 38, roadmap G31)

Sam dies: his health goes to 0 through the game's own health setter `0x1427400F0` (flag 1, so no mission damage stat), which
asks for PlayerDied; the game's own death, Seam and Game Over follow. It exists to test the guest's open-world down
(docs/coop-session.md "The guest down in the open world"): `@guest action dev_kill` in `two-games-guest-down-open`. World class
(dev tools on, a sandboxed save only: never on a real save), refused during a goto, carried, or out of play; byte-checked
(the setter's entry, write and PlayerDied request, and RecoverFull's call of it) and run under `__try`. God mode or
ride_together's death guard keeps him alive (`NOT dead`). Details and logs: docs/debug-actions.md "dev_kill".

**Damage** (round 38, roadmap G36): `dev_kill <h>` with `h` > 0 sets his health to `h` instead (below the current value, else
refused): he lives. (It was the partner status test; that display was reverted at the user's request, native UI only:
docs/real-partner-body.md section 10.7.) Same gate, byte checks, setter and `__try`; log `[dev]
damage #n: Sam's health H -> h / M (the game's health setter 0x1427400F0): he lives`. Not on the page's button (it kills).

### Dev gameover (`dev_gameover`; round 38, roadmap G32)

The game's own Game Over: the script command DSMissionLogicCommand GameOver `0x1433C9A60` posts a GameOver request (type 1,
reason 13 by default, a voidout's; no mission) to the flow manager; the Seam, the voidout cutscenes and the Game Over screen
follow (about 90 s before its menu takes input). It exists to test the guest's Game Over (docs/coop-session.md "The guest's
Game Over"): `@guest action dev_gameover` in `two-games-guest-gameover`. World class (dev tools on, a sandboxed save only:
never on a real save), refused during a goto, carried, out of play, without the flow manager, or within 20 s of the last;
byte-checked (the command and the two targets it names) and run under `__try`. Details and logs: docs/debug-actions.md
"dev_gameover".

### Dev faint (`dev_faint`; round 38, roadmap G35)

Sam faints as when MULEs knock him out: the flow manager's Faint request `0x14341F3D0` runs the game's Faint flow (gs bit 14,
the fade, the move to the wake point, the fade in), without the knock-down animation or a cargo theft. The wake point is
`x y [z]`, else the game's own (`0x14269B150`, always logged; it was Sam's own position in the hidden runs). It exists to test
the faint's banner and regroup (docs/coop-session.md "A faint"): `action dev_faint <x y z>` on the host and `@guest action
dev_faint <x y z>` in `two-games-host-faint`. A long move ends on the loading screen's "Resume Game", which waits for a press:
the op presses it for the hidden player (story_jump's checked OnPressAccept), only within 120 s of its own faint. World class
(dev tools on, a sandboxed save only: never on a real save), refused during a goto, carried, out of play, without the flow
manager, or within 30 s of the last; byte-checked (the request, its record id 5, the flow's gs request, the wake point, and
Sam's faint state's four operands) and run under `__try`. Details and logs: docs/debug-actions.md "dev_faint".

### Dev fasttravel (`dev_fasttravel`; round 41, roadmap G57)

Sam fast-travels as a mission script makes him: `DSMissionLogicCommand FastTravel 0x1433C9A10(point id)` posts the flow
manager's FastTravel flow (record 8: gs bit 12, the fade, Sam put at the construction point in this area, the fade in). The
point is `id` (a delivery point's locator id), else the nearest place of this area's place list more than 1 km away; the op
looks the point up first with the flow's own lookup (`0x142C57350`), since the flow does not check it. It exists to test the
fast travel follow (docs/coop-session.md "Fast travel"): `action dev_fasttravel 0` on the host and `@guest action dev_fasttravel
0` in `two-games-fasttravel-follow`. A loading screen's "Resume Game" is pressed for the hidden player as dev_faint's. World
class (dev tools on, a sandboxed save only: never on a real save), refused during a goto, carried, out of play, without the
flow or point manager, or within 30 s of the last; byte-checked (the command and its two operands, the request and its record
id 8, the flow's gs request, the point lookup and the flow's call of it) and run under `__try`. From the open world it does not complete: in runs `20261204-155036` (a terrorist camp's point, no room) and `20261204-160842` (the prepper shelter 'Evo-devo Biologist', point 216, with a room) the game went straight to `PrivateRoom|FastTravel|Loading|SystemPause|DirectIntoPrivateRoom`, then stayed black in `PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom` for 90 / 140 s (the flow travels through the destination's private room: its first state hands the point to `0x1426B99C0`, which keeps the point's `+0xC0` as the room, `0x1FFFFF` none). So the op refuses unless forced (`dev_fasttravel <id> 1`; the game must then be closed), takes only a point with a room (`+0xC0`), and its automatic pick takes delivery bases, prepper shelters and safe houses (place types 0..4). Details and logs:
docs/debug-actions.md "dev_fasttravel".

## Story tools

### What works

| | How | Where |
|---|---|---|
| Read the story state (episode, the orders in progress, what is done) | `[story]` log line on every change, 1 Hz while in a world | host and guest, any session with the dev tools on (read only) |
| Dump it | `story 0` (summary), `story 1` (every main / sub order), `story 2` (the story points), `story 3` (may this game load one?), `story 4` (the world progress: each place's connection level and points, the Q-pid units; round 39 G44) | debug actions, and the Dev tools page's buttons |
| Raise a connection level | `story 5 n`: place n's level up by one, through the game's own `SetForceFirendshipOfHouseholdByGGUUID` (round 39 G44; docs/coop-session.md "World progress") | sandboxed saves only; never the guest |
| Show it | the **Story** section at the top of the Dev tools tab (F9): the state line, the story points, **Load story point** | in game |
| Go to a story point | `story_load <n>`: the game's own Load Game of `manualsave<n>` | sandboxed saves only (Local test, hidden runs); never the guest of a host-held save session |
| Keep story points | `tools\testenv\Story-Library.ps1`: a library of saves at known story points, packed into one test-save folder | `testenv-saves\story` and `testenv-saves\story-pack` (git-ignored) |

Code: `native/mod/story_state.{hpp,cpp}` (`st::story`, ticked from `dev::Tick`), `native/mod/story_rules.hpp` (the pure part,
`st_story_rules_tests`), the rows `story` / `story_load` in `debug_actions.cpp`, the page in `overlay_menu.cpp`
(`StorySection`).

### The rule

Reading is allowed wherever the dev tools are on. **Loading a story point replaces the world a save keeps**, so
`storyrules::DecideLoad` allows it only when this game's saves are sandboxed (`automation::SavesRedirected()`, and not the
hidden-run real-save override `dev_status 1 1`):

| Session | `story_load` |
|---|---|
| a game on its real save (solo, the online host with `host_save=1`, a `host_save=0` pair) | refused: `refused: this game plays on its real save; loading a story point would replace your progress at the next autosave (use the launcher's Local test with a test save, or a hidden run)` |
| the guest of a host-held save session | refused: `refused on the guest: the host's game holds the world (load the story point on the host; its load comes to you)` |
| a sandboxed solo game or `host_save=0` pair | allowed (that world only) |
| the sandboxed host of a host-held save session (the Local test) | allowed; M1 offers the load to the guest, which follows |

The page shows the refusal in amber and greys the button. Nothing in the story tools writes a fact or a mission state.

### How the game keeps the story (proven)

Static research (decompiles in Ghidra, capstone over the on-disk ds.exe, the game data's RTTI enums), confirmed in the
hidden runs below. ds.exe DC, PE timestamp 1706443442.

* **Episode.** `DSMissionGoalsResource` at `[[[0x147C0B000] +0x28] +0x1F0]` (`DSMissionSystemResource` -> its data ->
  `MissionGoals`; null outside a world). Its `Episodes` array (+0x40 count, +0x48 data; 16 episode resources, index 0 the
  prologue) and two persistent facts: `CurrentEpisodeIndexFact` (+0xA0) and `CurrentEpisodeHashFact` (+0x68). Read with the
  FactDatabase int getter `0x141AFC710([0x145794720], &ctx 0x144DD9600, fact)` (a shared-lock lookup). `SetEpisode`
  (`0x14335F3A0`) writes the hash = CRC-32C (the `crc32` instruction, start 0, no inversion) of the episode GUID's two
  qwords and sets the index fact to -2; so the index wins when it is 0..15, else the hash is matched against the Episodes'
  hashes (`storyrules::ResolveEpisode`). Every `story 0` of the runs read index -2 and a hash that matched: Episode 15
  `0x7745F917`, Episode 2 `0x5FBA5950`, the values the research predicted.
* **Orders.** `DSMissionSystem [0x147C0AFF8]`, its main / sub list `[MS+0x618B0]` (`{i32 n, i32 cap, Resource** data}`;
  resource `+0x38` MissionId, `+0x40` Order No., `+0x44` category 0 main / 1 sub, `+0x46` < 2 main or sub, main `+0x1A0`
  EpisodeId) and the mission info by id `0x14333B210(MS+0xA8, id, 0xFF)`. The info has **two** states:
  * `+0x2A` u8 `EDSMissionOrderState`: 1 not started, 2 started, **4 completed** (the game's own `CountCompletedMissions`
    `0x1433CBD90` counts `== 4`). This is the story's progress.
  * `+0x2C` u16 `EDSMissionState`: the current attempt (**4 in progress** = the order being played;
    `CheckDSMissionProgressSimple` is `== 4`), 1 available, 16 success, ...
  The first probe counted "done" from `+0x2C == 16` and found 0 everywhere (run `20261120-044156`); the order state is the
  one that moves.
* `main_total` is 60 (category 0 includes orders beyond the 48 story orders of the data catalogue), `sub_total` 37.

The summary (`storyrules::Summary`, `story::GetSummary()`): episode, the facts as read, main done / total, the highest
completed Order No., main orders started, sub done / total, up to 6 orders in progress (id, Order No., main / sub), and a
CRC-32C over every (MissionId, order state, attempt state) in the game's list order.

### Story points: the story library

There is no chapter select to call: the 84 `*_debugentry` graphs are not in the archives and every `Debug*` script export
is the stub `0x1418E9B10` (`ret 0`). The safe way to a story point is a **save made at that point**, loaded by the game's
own Load Game.

```
pwsh -File tools\testenv\Story-Library.ps1 -List
pwsh -File tools\testenv\Story-Library.ps1 -Add -Source <slot folder or checkpoint.dat> -Label ep2-order05
pwsh -File tools\testenv\Story-Library.ps1 -Add -FromRun build-testenv\runs\<run> -Label ep3-start     # newest save the game wrote in that hidden run
pwsh -File tools\testenv\Story-Library.ps1 -Add -FromSandbox local-host -Label ep3-start              # newest save of a Local test sandbox
pwsh -File tools\testenv\Story-Library.ps1 -Pack
pwsh -File tools\testenv\Start-TestRun.ps1 -Scenario story-points -SeedSaves story-pack
pwsh -File tools\testenv\Story-Library.ps1 -Probe build-testenv\runs\<that run>                       # each entry's episode
```

* An entry is `testenv-saves\story\<NN>-<label>\checkpoint.dat` + `story.json` (title and detail from the save's `[Slot]`
  header, sha256, where it came from by kind and slot only: `own saves: manualsave3`, never a path or an id; the episode and
  state line after `-Probe`). Up to 10 entries.
* `-Pack` writes `testenv-saves\story-pack\DeathStrandingDC\manualsave<10+NN>\checkpoint.dat` (and `STORY-PACK.txt`): one
  folder in the test-save layout. Slots 10..19 stay clear of M1's guest slots 5 / 6.
* Every source is opened read-only and closed at once (refused while the game writes it: `checkpoint.dattemp`); the tool
  writes only below `testenv-saves\story` and `testenv-saves\story-pack`.
* **Making new points from sandboxed play:** play a Local test (or a hidden run) to the point you want, save, then
  `-FromSandbox local-host` (reads `<game>\stranded_together\sandbox\local-host\saves`) or `-FromRun <run>` (reads the run's
  `saves-scratch-changed`). Saves of another account need the foreign-save bypass, which hidden runs and the Local test have.

The library today (`-Probe 20261120-045106-story-points`):

| Slot | Entry | Story state after the load |
|---|---|---|
| manualsave10 | `prologue-order01` (own saves) | Prologue, Order 1 in progress, 0 done |
| manualsave11 | `ep1-order02` (own saves) | Episode 1, Order 2 in progress, 1 done |
| manualsave12 | `ep1-order03-done` (own saves) | Episode 2, nothing in progress, 3 done (Sam in the private room) |
| manualsave13 | `ep2-order05` (own saves) | Episode 2, Order 5 (main) and Order 6 (sub) in progress, 4 done |
| manualsave14 | `postgame-ep15` (complete-100) | Episode 15, 48/60 main and 34/37 sub done, highest Order 70 |

**Using it:** hidden runs `-SeedSaves story-pack`; the launcher's Local test: Debug > Test saves > Choose folder >
`testenv-saves\story-pack` (its layout is `<folder>\DeathStrandingDC\<slots>`). Continue loads the newest entry; then the
Dev tools page's Story section (or the game's own Load Game menu) goes to any other.

Which seeds the co-op playthrough still needs, episode by episode, and in what order to capture them:
docs/playthrough-plan.md (roadmap G26 / G30). Round 37 (G26): a hidden run cannot make the first one, the Episode 1 body bag
(it is Order 3, id 30, not Order 2; a lab start of Order 3 makes no bag: `probe-body-bag`); the plan's "Seeds to capture"
gives the steps to capture it by hand and the check run `story-seed-bodybag`.

### `story_load`: how it loads

In a world only (session global set, a local player, nothing loading; menus and cutscenes are fine, as for M1's guest,
which calls the same function in any state). It checks the slot file below the sandbox's own save folder
(`SavesScratchRoot()\DeathStrandingDC\<account>\manualsave<n>`), then the slot cache refresh `0x141A00DA0(0)`, the exists
check `0x1426376E0(app, 1, n)` and the pause menu's Load Game `0x142636990(app, 1, n)` (all three proven by M1). The pending
load is followed: the world unloads (or the local player changes), then the new world must stand 3 s with its mission goals
before `[story] load of manualsave<n>: in the world after N s` and `[story] after the load of manualsave<n>: <state>`
(timeouts: 30 s to start, 180 s to arrive). At the title the game's own Load Game is the way (the request is refused there).
In a host-held save session the host's in-world Load hook sees it (`[coop] host: in-world Load (type 0x1, index 13 ...) ->
manualsave13 (load #2)`) and the guest follows.

### Why no mission jump

`RequestDSMissionStart` (`0x1433C9C30`), `RequestDSMissionSuccess` / `Fail`, `OpenMissions`, `SetEpisode` and the fact
setters exist and could be called, but every main order is a node graph scripted against the world the earlier orders left
(areas and the chiral network unlocked, NPC and BB state, cargo, cutscenes). A forced start or success skips none of that and
the next autosave keeps the half-set state: a soft-lock risk with nothing to gain over a save made at that point. They are
not built. For story-sync research later they are listed with their bytes in the research notes (the addresses above plus
`0x1433C9C30`, `0x1433C9C80`, `0x1433C9BF0`, `0x1433CFF90`, `0x14335F3A0`, `0x141AFCE50`); any such tool must stay
sandbox-only behind the same rule.

### What future story sync can use

* **Compare:** `story::GetSummary()` on both games (any thread). Two games at the same story point have the same `crc` (the
  two-game run: host and guest both `crc 0x41CFDF14` after the load). A sync can send `{episode, crc, main_done,
  highest_done_order, progress ids}` in the link's STATE message and show "story differs from the host" outside M1 sessions.
* **Bring the guest along:** in a host-held save session the guest already follows every host load (M1), so a story point
  the host loads, by `story_load` or the game's menu, reaches the guest (proven).
* **Diagnose:** `story 1` lists every order's order state and attempt state, the raw material for deciding what a sync
  would have to carry.
* **Test:** the story library gives repeatable starting points in hidden runs (`-SeedSaves story-pack`, `story_load <n>`).

### Byte checks (`story_state.cpp kSites`)

On the first tick: `[story] story tools: 32/32 byte checks ok; probe on, load on, order names on` (round 39: the last 5 are the order names', docs/coop-session.md "The host's orders on the guest's screen"). A mismatch turns off the probe or the load
(`[story] byte check FAILED: <site>`, the page shows `Off (game build differs): story probe: <site>`).

| Check | Address | Gates |
|---|---|---|
| SetEpisode body (the goals path `+0x28` / `+0x1F0`, Episodes `+0x40` / `+0x48`), its hash fact `+0x68` / context / FactDatabase / `crc32`; RIP targets `0x147C0B000`, `0x144DD9600`, `0x145794720` | `0x14335F3A0`, `0x14335F413` | probe |
| the episode getter (index fact `+0xA0`, the same context and FactDatabase as RIP targets) | `0x14333C820` | probe |
| FactDatabase int getter | `0x141AFC710` | probe |
| GetMainMissionIdArray (`[MS+0x618B0]`, `+0x46`, `+0x38`; RIP target `0x147C0AFF8`) | `0x1433CD980` | probe |
| mission info by id; CheckDSMissionProgressSimple (`MS+0xA8`, `+0x2C == 4`); GetMissionCategory (`+0x44`); CountCompletedMissions (`+0x2A == 4`; RIP targets `0x147C0AFF8`) | `0x14333B210`, `0x1433CA510`, `0x14335E670`, `0x1433CBDB5` | probe |
| the goals context GUID (16 data bytes); RTTI `DSMissionGoalsResource` `0x144DC5010`, `FactDatabase` `0x144885B30`, `DSMainMissionResource` `0x144DD7650` (objects are checked against them before every read) | `0x144DD9600` | probe |
| ContinueLastSave (the session `0x147BE6318` and app `0x147BE6330` globals), slot cache refresh, slot exists, pause-menu Load Game | `0x142642A00`, `0x141A00DA0`, `0x1426376E0`, `0x142636990` | load |

The game calls are SEH-wrapped as a last resort only; every pointer and object is checked first. A fault turns that part off
for the run.

Round 40: `story::MissionInfoOf(id, &view)` (story_state.hpp `InfoView`: the info, its resource, `+0x2C` state, `+0x2A`
order state, `+0x30` flags, the resource's `+0x46` kind) reuses the "mission info by id" check above (no new site); a fault
in the lookup turns the probe off. Its user is the order list's show / hide mirror (docs/coop-session.md "The host's orders
in her native order list", the `order_track` action in docs/debug-actions.md), which has its own 5 byte checks.

### Proof runs (hidden, foreground, one at a time)

* `20261120-045106-story-points` (`-SeedSaves story-pack`): **pass**, 0 failures, game exit code 0, saves unchanged, restored,
  no violation, 0 cloud uploads. Continue (Episode 15), the slot list, the page (`01-dev-page-story`), all five story points
  loaded in 3.6..6.6 s each with their state (`10-manualsave10` .. `14-manualsave14`: "Prologue: Porter / [Order No. 1]
  Smart Drug Delivery" on the HUD, Sam in the private room for Episode 2, ...), `story 1`, the real-save refusal through
  `story 3`.
* `20261120-044929-two-games-story` (`host_save=1`, `-GuestSeed profile-only`): **pass**, 0 failures, both exit codes 0, saves
  unchanged, restored, no violation, 0 uploads. Both probes read Episode 15 `crc 0x7FB255DD`; the guest's gate refuses, the
  host's allows; the host's `story_load 13` is offered as load #2, the guest writes it as manualsave6 and loads it; both
  read Episode 2 `crc 0x41CFDF14`; the guest's page (`03-guest-dev-page`) shows the state and the refusal.
* `20261120-044156` and `-044646` (fails, fixed): "done" from the wrong state field; the load was refused in the private
  room by a stop-event gate the game's load does not need; `?action` still counts a refused load as a failure (hence `story 3`).

### Gaps

* No free story jump at the title (use the game's Load Game there). Round 32 adds an order start, a lab-tier complete and the
  episode set inside a loaded world: "Story jump tools" below.
* The library holds five points (the prologue to Order 5, and post-game); Episodes 3..14 need saves made in sandboxed play
  (`-FromSandbox` / `-FromRun`). Building them needs real play (bosses, cutscenes): not automated (round 37 G26: not even the
  body-bag point, see above). The library holds 10 entries; the playthrough plan needs 18.
* A save's `[Slot]` title is in the language it was made in (complete-100's is Portuguese); non-ASCII shows as `?`.
* Reading the facts of a save file offline (without loading it) would need the save's compression format: not done; the
  library's states come from loading each entry (`-Probe`).
* Not run visibly with the launcher's Local test (the hidden two-game run uses the same mod paths with `host_save=1`).

## Story jump tools

Round 32. Jumps inside one loaded world, for story-sync testing: save here as a new story point, jump to another area and
back, log / go to / start an order (and, lab tier, complete or fail it), set the episode, the census of the loaded demo
scenes and play one, play a movie. Code `native/mod/story_jump.{hpp,cpp}` (`st::storyjump`, ticked from `story::Tick`), rules
in `story_rules.hpp`, catalogue in `story_catalogue.{hpp,inc}`. Actions and their exact log lines: docs/debug-actions.md
"Story jump tools". Proven in hidden runs (round 32): the census, save here, an order start (and the lab complete, 0
game-server writes), the linear order probe, and the area jump to 500 / 600 and back. Still open: see "Gaps".

### Tiers (`storyrules::DecideJump`)

* **Sandbox**: the dev tools on, the saves redirected (a sandboxed save), not the guest of a host-held save. Refusals:
  `refused: this game plays on its real save; a story jump changes what the next autosave keeps ...`, `refused on the guest:
  the host's game holds the world (jump on the host; story follow brings its next save to you)`.
* **Lab** (`story_order 2` complete, `4` fail): sandbox, and a hidden run or `story_lab=1` in session.ini (default 0): `refused:
  lab tool, it fakes an order result the game may report online (hidden runs, or story_lab=1 in session.ini)`.
  Round 39 (G41): the one lab op allowed on the guest of a host-held save is `story_order 2`, in a hidden run, with her saves
  redirected and the guest lock active (`DecideJump`'s `guest_lock_test`): the stand-in for her terminal delivery, which the
  lock refuses (coop-session.md "The guest lock").
* Read-only ops (`story_order 0`, `story_area -2`, `story_cut 0` / `4`) need only the dev tools on.
* Round 37 (G29): `story_order N` means the record `storyrules::PickOrderRecord` picks among every main / sub record with
  Order No. N: a running one (the record `story 0` lists) first, then a story id over a DC nightmare rematch (ids 20000-29999,
  `ds/mission/nightmare_mission`: DSMainMissionResource with EpisodeId -1 and no order point; 25130 / 25320 / 25430 / 25500 /
  25610 / 25630 / 25640 carry Orders 1-7, 20130 / 20430 / 20610 / 20615 / 20640 their base orders 16 / 46 / 64 / 65 / 68).
  Before round 37 the first match won, so Orders 1-7 read the nightmare record (Order 2 -> 25320 while 20 ran), and the
  round 32 `story-order-start` / R3 start and lab complete of "Order 4" acted on 25500, not Order 4 (id 50).
* Round 35 S2, `story_order_id <op> <id>` (route C: a mission by its id, for the post-game ones the Order No. list does not reach,
  e.g. `1 20615`, the Higgs rematch): ops 0 log, 5 go to its order point, 1 start only, with `story_order 1`'s sandbox tier,
  world gate and `OrderStartCheck`; never a complete or a fail (no lab ops at all), never the episode set (a mission of a later
  episode is refused), and refused on the guest of any session (`never on the guest (the host's or a solo sandbox only)`); its
  op 0 is refused there too.
* Round 35 rematch, `story_scene <op> <id>` (route 1: a mission's large scene, `ActivateMissionLargeScene`): op 0 log (no
  write, no lazy scene-list fill; also during a cutscene), 1 on, 2 off, every op with `story_order_id`'s sandbox tier; 1 / 2
  only for 615 / 20615 / 20610, never in a cutscene: 1 only inside that mission's running order in its area with BossBattle, 2
  never under a running order or a boss fight; refused on the guest for every op. `story_area <area> <preset>`: the same tier as `story_area` (preset 1 `b01`, area 600).
* The host of a host-held save may jump; once per run: `[story] jump on the host: the guest does not follow until the next
  offered save`. (Round 33 S2: with `section_follow_area=1`, the default, the guest's game follows the host's area by its own
  area change all the same: `storyjump::FollowAreaAt`, the same jump without the tier gate, landing at the host's position or
  the area's arrival point; docs/coop-session.md "Section follow".)
* Round 33 S3: `storyjump::FollowCutscene(now, net, play, ...)` is story_cut's start without the tier gate, for the guest of
  a host-held save (cut_follow.cpp, on the host's CUTPLAN): the network by GUID, its play fact (a wait loop) or
  DSNotifyStartSequence + Start (idle), watched like a story_cut play (`storyjump::FollowCutsceneRunning`, `FollowTick`); the
  guest's Sam is not put back (no `story_cut 3` offer). Read only, asked first by cut_follow (review fixes):
  `storyjump::FollowCutsceneHere` (the network here and startable / absent / never / the registry unreadable) and
  `storyjump::FollowCutsceneScene` (the catalogued demo row of that network and its Scene's origin and radius in this world).
  `storyjump::FollowRefusedOnSam()`: the last FollowArea / FollowAreaAt was refused by the world gate's Sam step. `storyjump::CheckNow()` runs the byte checks at start-up (cut_follow's
  detours patch DSNotifyStartSequence and the network Start next). story_cut's play fact path tells cut_follow on the host
  (`cutfollow::NoteFactStart`): docs/coop-session.md "Cutscenes together".

### The world gate

Every write waits for: a session and a local player, nothing loading, the busy predicate `0x1426303B0(session)` false (a save or
load queued), the area manager idle (`[0x147AE90E8] +0x4C == 0xFFFF`, gs `0x20000000` clear), no cutscene (`roomoutfit::CutsceneState`: gs `0x40`
except the playable private room PrivateRoom|Cutscene|StayPrivateRoom, gs Movie / InGameCutscene, Sam bound to a sequence), and Sam free (`game::PlacementGate`; the order calls skip it: the private room of a story point holds it shut;
`story_cut 2` skips the cutscene part). `story_save` and the arrival of a jump also need the gate free for 3 s. The page shows
the gate's reason ("Not now: ..."). A fault of the busy predicate turns the gate off for the run and drops every running job once (our
cutscene's sequence notice dropped and its network stopped, or its start request withdrawn; an unused arrival pose cleared; the movie
reference released unless the game still points at it). A byte check turns off only its own tool:
`RequestAreaChange` only the area jump, `SetEpisode` only the episode set (an order start that needs an episode change is then
refused).

### What each tool calls

| Tool | Game calls (ds.exe DC) | Watch |
|---|---|---|
| `story_save` | save_guard's `CallCreateSave` (`DSCreateSaveGame`), type 1 / 4 | save_guard's watch: `saveguard::TakeFinished` (60 s) |
| `story_area` | arrival set `0x1432C86C0` (a ground pose for 500 / 510 / 520 / 600, the kept pose for -1; other areas: clear `0x1432C7060`), `RequestAreaChange 0x1426368A0`; the loading screen's `OnPressAccept 0x143258EB0` (see below) | manager `+0x48` / `+0x4C`, gs, 3 s standing (110 s) |
| `story_order` | info by id `0x14333B210`, start `0x1433B80A0`, success `0x1433B82D0`, fail `0x1433B75E0`, `SetEpisode 0x14335F3A0` | the info's `+0x2A` / `+0x2C` at 2 Hz (30 s / 15 s) |
| `story_order_id` (round 35 S2) | info by id `0x14333B210` (the main / sub list `+0x618B0` walked for a resource with that id at `+0x38`), start `0x1433B80A0`; op 5: `dev_goto`. The same byte checks as `story_order` (feature `order`) | the info's `+0x2A` / `+0x2C` at 2 Hz by its id (30 s) |
| `story_scene` (round 35 rematch) | the mission's GUID (its Order list resource `+8`, else a table: 615 / 20615 / 20610), the game's mission-by-GUID lookup `0x14333B970(MS+0xA8, &guid)` (the resource's id `+0x38` must match), its vtable `+0x148` / `+0x150` / `+0x158` getters (SceneActivationFact, SceneUnloadingFact, LargeScene GUID), the bool get `0x141AFCC10` with the DSMissionSceneContext GUID `0x144DD95F0`, `IsRunningMissionLargeScene 0x1433CFCE0`; ops 1 / 2: `ActivateMissionLargeScene 0x1433C7010(&guid, 1 / 0)` (it sets the activation fact in DSMissionSceneContext through `0x141AFD260`, and the unloading fact to the opposite when there is one) | op 1: 1 Hz for 60 s (`[story] scene watch id I +T s: scene fact, unloading fact, running; BossBattle, HiggsFight; the order's attempt / state / flags; area / pending; gs`) |
| `story_episode` | `SetEpisode 0x14335F3A0(&Episodes[E] +8)` | the story summary right after |
| `story_cut` | scene array `0x147BC9218`, the SequenceNetworkInstance registry `[0x147BD3050]`, `SetForcedActivation 0x14241DEC0`, the FactDatabase `[0x145794720]` bool set `0x141AFD260` / get `0x141AFCC10` with the Global context `0x1448887B0`, `DSNotifyStartSequence 0x1433CA200` / `DSNotifyEndSequence 0x1433CA170`, network `Start 0x1424E8520` / `Stop 0x1424E8570`, the gate `0x142E1FC20`, `CanStartCutscene 0x1433CB250`; op 5: `dev_goto` | the scene's stream / content bytes, the network's started / busy bytes and current node (`+0x70`), gs `0x40`, bound, scene_sync's frames (`scene::GetLocalCut`), 4 Hz (30 s spawn, 20 s wait loop, 240 s) |
| `story_movie` (off: `story_movie=1`) | StreamingRef copy `0x141DDB460` / release `0x141DE4320` (a temporary proxy `{ds/movies/movie_list, GUID}`, priority 7; String ctor / dtor `0x14190AA00` / `0x14190AD20`), `PlayMovie 0x143634F70(session +0x880, res)` | the ref's loaded bit (10 s), gs `0x40000` (15 s to open, 600 s at most) |

All calls are SEH-wrapped and made on the game thread. A fault turns only that tool off for the run, with its reason on the
page.

**The loading screen's Accept.** After an in-session area change the switch finishes and the loading screen waits for the
player's Accept: gs holds Setup | SystemPause | WaitCloseLoadingScreen (bit 41). Once the area is the target, nothing is
pending, no AreaChanging / Loading bit is set and bit 41 has held for 2.5 s, the jump presses Accept once: `OnPressAccept
0x143258EB0(nullptr)`, only when the screen (`[[0x147C00128] +0x2C8]`) is shown, session `+0x44C` (load pending) is 0 and
`LoadBusy 0x14324EE40(ls)` is 0. Log: `[story] area jump: the loading screen waited for Accept 2.5 s; OnPressAccept called
(gs cur .. req ..)`. A LoadBusy fault turns the Accept off for the run; the timeout line says whether Accept was pressed.

**The arrival pose.** The linear worlds have no designed spawn: their only AIMarker is `P_1`, a placeholder at (0, 0, 1990),
and with the arrival cleared the spawn `0x142632DE0` put Sam ~100 m under the WW1 terrain (run 20261128-123913, the grey
void). A forward jump into 500 / 510 / 520 / 600 sets the arrival to one of the game's own mission locators on the ground
(`storyrules::ArrivalPoint`: `00320_marker_cliff_area_05`, `locator_00500_marker_gate`, `locator_00630_marker_cliff_01`,
`locator_00650_knot_space_sam_position`, +1 m), the way a ChangeArea node does. Round 35 rematch: `story_area <area>
<preset>` takes a named arrival instead (`storyrules::ArrivalPresetPoint`; preset 1 `b01`, `story_area 600 b01` in a
scenario: `ch_area_locator_b01_from_04_m00610` (-694.44, 165.39, 102.98), Col0 (-0.998, -0.061), +1 m, the private room's
Sleep-graph arrival on the Beach ~133 m from the `cs07_00800` origin; area 600 only). With no preset the jump is unchanged. Logs: `[story] area jump: arrival set to
<locator> (x y z); read back flag 1 ...`, then on arrival `arrival consumed by the spawn; D m from the pose, z +N` and 5 s later
`5 s later in area A at x y z (...) - standing` (or `- FELL (no ground there)`: more than 3 m under the pose). A rejected
request clears the arrival again. RequestAreaChange's args 3 / 4 (construction point / program ids) never place the player:
the battlefields have no construction points, so the jump passes -1 / -1.

**Order complete.** The order counts as complete when its state (`+0x2A`) reaches 4 (Completed); the attempt counter goes
back to 1 at the same moment, so it is not checked. An order with a start point goes to that point's area first
(`point_area`).

**Save slot.** `story_save` names its slot from save_guard's watch; when the watch has no type / index, it takes the
newest `manualsave*` / `autosave*` / `quicksave*` `checkpoint.dat` in the account folder written since the save was asked for
(`story::NewestSlotSince`, 2 s slack).

**The movie (`story_movie`).** Off by default: its play request hung the game in run 20261128-121454. `story_movie=1` in
session.ini turns it on for research; the refusal says so.

### Byte checks (`story_jump.cpp kSites`, `kRips`)

42 sites (prologues, with call and RIP displacements wildcarded, the mission-scene list fill's `+0x30` branch at `0x1433A6FE4`,
and the Global and DSMissionSceneContext fact contexts' 16 bytes each), 27 RIP targets (among them the session, area manager, DSMissionSystem, DSMissionSystemResource, scene array,
sequence network registry, FactDatabase and DSGameState globals, the game's own Global bool set at `0x1426168DB`, and
ActivateMissionLargeScene's / IsRunningMissionLargeScene's DSMissionSystem, lookup, FactDatabase, context and bool set, and
IsRunning -> `0x1433A84B0` -> `0x1433A6F30`) and the streaming manager's vtable `+0x10` (70 checks), checked on the first
use (verified against the on-disk ds.exe with `tools/re/dsre.py`). One summary line: `[story] story jump tools: N/M byte checks
ok; save on|OFF, area on|OFF, order on|OFF (lab on|OFF, fail on|OFF), episode on|OFF, census on|OFF, cut on|OFF (play fact
on|OFF), movie on|OFF, scene on|OFF` (round 35 rematch: `scene` is `story_scene`, feature `kFScene`).
A failed site: `[story] jump byte check FAILED: <site>`; only the tools that use it go off (`story jump: <site>` on the page;
the busy predicate or RequestAreaChange off: every write tool off). `story_save` also needs save_guard's own checks: when
save_guard is not installed (no riding together, no hidden run) they run on the first `story_save`, without hooks:
`[save] byte check FAILED: <site> at 0x.. (story save)`.

### The catalogue

`tools/testenv/cutscenes.txt` (611 cutscenes: name, root SequenceResource GUID, Order No., episode), `demo-scenes.txt` (51 demo
scenes: sequence, Scene GUID, Order No., episode, area, root SequenceNetwork GUID, play fact GUID, play fact name, play fact
persistent; two have no Scene GUID in the data, two no network and no play fact) and `movies.txt` (54 movies of
`ds/movies/movie_list`). Names and ids only. `python -I tools/re/gen_story_catalogue.py` writes `native/mod/story_catalogue.inc`
from them (`--tsv <dir>` first rewrites the three lists from the research TSVs; the network and play fact columns come from
the archive walk and are kept by name).

**How a demo cutscene plays.** A demo Scene is a container; its root SequenceNetwork is the cutscene. 49 of the 51 networks
AutoStart into a looping `Wait_Sequence` whose InterruptHandler (or InterruptNode) leads to a BooleanFact node: false loops back,
true runs on into the cutscene sequence. The fact (`ldfn_00060_Cs02S00850_play` for row 16) is the mission's trigger, always in
the Global context, and the node polls it on each network update. So `story_cut 1` sets that fact (after `CanStartCutscene`),
watches the network leave its wait node, and puts the fact back to its value before 1 s later (a reset network must not replay
at once; eight play facts are persistent, `ldfp_`). A network that is idle and not started (no wait loop) is started the old
way (`DSNotifyStartSequence`, then its `Start`). The scene's content (and so its network) only exists near Sam: the streaming
manager ticks only scenes within their ActivationRadius + 160 m of the focus (its spatial tree), so a far scene is refused with
its distance, and `story_cut 5 row` takes Sam to the scene's origin (the ground under it; read from scene `+0x20`, nothing in
the catalogue) first. A near scene not yet streamed is forced active (`SetForcedActivation`, put back at the end). GUID text is the Windows form; the raw bytes
are its `bytes_le` (as `scenerules::GuidText` prints them). scene_sync's probe and episode lines name the cutscene (`; cut
cs02_s00400`, or `not in the catalogue`). Rows are 0-based: `story_cut 1 <row>`, `story_movie <row>`.

### The page (Dev tools tab, Story section)

World: **Save here** (with "A saved point keeps whatever the tools changed: jump, then save."), the area list, **Jump to
area**, **Return**, **Log area**. Orders: Order No., **Log order**, **Go to start**, **Start order**; lab: **Complete
running**, **Fail order**; Episode and **Set episode**. Cutscenes: **Census**, the demo-scene list (`[loaded]` from the newest
census, "Loaded only"), **Play cutscene**, **Stop**, **Restore Sam**, **Log row**, and **Pause** / **Close pause** / **Skip**
(`scene 2/3/4`). Movies: the list and **Play movie** (it plays once the menu is closed). Death and retry: **Fall death**
(`dev_status 3 40`), **Voidout** (`bt_probe 35`), **Retry** (`coop_session 7`), each with its own gate.

### Probe scenarios (solo, `-SeedSaves story-pack`, `# select: probe`)

| Scenario | What it settles |
|---|---|
| `story-cut-census` | story points 10..13, `story_cut 0` at each with `scene 1 1` on: which demo scenes a world holds (read only) |
| `story-area-jump` | story point 14, `story_area 500` and `-1` back |
| `story-area-jump-600`, `story-area-jump-510-520` | the Beach; WW2 then Vietnam then back (a chain returns to its first origin) |
| `story-save-point` | story point 13, `story_save 1`: the slot it lands in, the slot list after |
| `story-order-start` | story point 12, Order 4: log, start, then (lab) complete (before round 37 this acted on 25500, see G29) |
| `story-order-pick` | round 37 G29: points 11 / 10 / 13, `story_order 0 N` reports the in-progress id `story 0` lists (Order 2 id 20, 1 id 10, 5 id 60, 6 id 65); point 12, Order 4 is id 50, not 25500, then its start and `gear 0` (R3 on the right record) |
| `probe-body-bag` | round 37 G26: point 11, Orders 2 and 3 (`story_order 0`), `dev_places` (area 100), `gear 0`, the world-cargo census, `story_cut 0` and the cs01 rows' scene origins; then (lab) Order 2 completed and Order 3 started and the same reads: can a hidden run make the body-bag seed? No: no body bag appears (run `20261203-233152-probe-body-bag`; docs/playthrough-plan.md "Seeds to capture") |
| `story-seed-bodybag` | round 37 G26, after the seed is captured by hand (entry 05, `manualsave15`): it loads as Episode 1 with Order 3 (id 30) running, Sam's carrier holds a piece, the census shows a held order piece; `gear 0` logs the bag's case, model and attribute. Not run yet (no seed) |
| `story-order-linear` | story point 13, `story_order 1 39`: does the order's graph change the area? |
| `boss-probe-higgs-order-id` | story point 14, `story_order_id 0 / 5 / 1 20615`: does the post-game Higgs mission start by its id, and is a DSHiggsGameActor there after it (the census at 5 / 15 / 30 s)? |
| `boss-probe-higgs-rematch` | round 35 rematch, route 1: story point 14, `story_area 600 b01`, then `story_order_id 1 20615` in area 600 and `story_scene 1 20615` (ActivateMissionLargeScene): does BossBattle hold, does the mission's large scene run, and is a DSHiggsGameActor there (the census at 5 / 15 / 30 s, tags 151-153; tag 154 at the fight scene's origin)? |
| `boss-puppet-probe-higgs` | round 35 puppet Higgs, probe 1: the rematch's route, then `boss_puppet 0` (his model against Sam's 77-joint BE39C83F skeleton, the ground under him), the attack probe, `enemy_attack` / `enemy_ctx 0x58`, body 12 by Sam and 40 s of the fight with `boss_probe_zero_amount=1`: does body 12's pose map onto him by index, what are his rounds (U1s), does he melee (U1m)? |
| `story-cut-play` | story point 13, `story_cut 4 16`: the scene not streamed and its distance from Sam (out of range: `story_cut 1` would be refused), `story_cut 5 16`, the network spawned in its wait loop, `story_cut 1 16` (its play fact), the wait loop left and the fact back, the skip (scene 2 / 4), the end line, `story_cut 3` |

The order complete is in `story-order-start` and `probe-body-bag` only: never in a non-probe scenario.

### Gaps

* A forced complete skips the order's graph tail (no end cutscene, no next order, no episode change); the next autosave keeps
  the half-set story. Sandboxed saves only, and the lab tier; the way back is `story_load`.
* An order left at attempt 2 (start queued, the graph never set 4) cannot be completed: `story_load`.
* An area jump into a linear world (WW1, WW2, Vietnam, the Beach) has no mission there: `story_area -1` or `story_load`.
  In a host-held save session it is a section start all the same (real-partner-body.md section 46; `two-games-section-follow`,
  `two-games-section-follow-beach`; an open region: `two-games-region-follow`). An area jump to an open region (0 / 100 /
  200 / 400) has no arrival point: the game's own spawn, or (the guest's follow) the host's position.
* `story_cut` plays only scenes loaded and activated in this world; a scene's prerequisites (its mission state) are not set, and
  a network that has already played is refused. Only the play fact is set: rows 2, 3, 32 and 38 also need a fact to be false
  first, row 17 needs `ldfp_00060_bb_addiction` (else it plays another cutscene), and the inner wait loops of rows 9, 24 and
  28 wait on facts the mission sets. The play may write mission facts of its own (the network's graph nodes): sandboxed saves only.
* The movie: its play request hung the game (run 20261128-121454), so `story_movie` is off unless `story_movie=1`.
* The area log has no ground distance (no ground probe API here); the complete's "menu open" is `PlacementGate` 1 or 2.
