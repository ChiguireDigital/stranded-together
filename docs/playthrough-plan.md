# Playthrough plan: the co-op story, episode by episode

Status: written in round 37 (roadmap gap G30, milestone M3). It is a plan and a checklist, not a result: nothing below
was played end to end in co-op yet. It says, for each part of the story, where a test starts (the story-library seed),
which co-op features that part needs, what the guest sees today (v0.51.0 plus round 36), which roadmap gaps bite there,
and what proves the row (the gate).

Sources: docs/coop-roadmap.md (gap ids, probe results), docs/dev-tools.md "Story points: the story library",
tools/testenv/cutscenes.txt and demo-scenes.txt (Order No., episode and area of each catalogued scene),
build-testenv/notes-round35/map-catalogue.md (the boss map; git-ignored notes), docs/enemy-sync.md (the shared Cliff and
the puppet Higgs), docs/coop-session.md (story, section and cutscene follow).

Labels, as in the roadmap: **[verified]** = read from the game data, the code or a run; **[general]** = general game
knowledge, not checked against the data; **[inferred]** = derived from the data's order (for example a mission id sitting
between two known ids). Episode numbers are the game's EpisodeId (0 = the Prologue). Areas: 0 the Prologue, 100 East,
200 Central, 400 West, 500 / 510 / 520 the WW1 / WW2 / Vietnam sections, 600 the Beach, 700 Frange, 1100 / 1200 / 1400
the DC nightmares (docs/dev-tools.md, map-catalogue.md).

## How a row is run

1. **Seed.** A story-library entry (`pwsh -File tools\testenv\Story-Library.ps1 -List`); `start story <slot>` in a hidden
   run with `-SeedSaves story-pack`, or Debug > Test saves > Choose folder > `testenv-saves\story-pack` in the launcher's
   Local test. "Needed" seeds are made from real Local-test play (`Story-Library.ps1 -Add -FromSandbox local-host -Label
   <label>`, roadmap G26). The library holds 10 entries today: the full plan needs 18 (the 5 there plus the 13 of
   "Seeds to capture"; raise the limit with G26).
2. **Hidden gate.** One targeted two-game scenario on the seed, with `launcherini local-test` (the ini the launcher writes,
   not a hand-made one) and `-GuestSeed profile-only`. Each one checks: saves unchanged, `game_server_writes` 0 (M1),
   Steam stats 0.
3. **Local test.** The launcher's Local test (both games on one PC, the launcher ini) played by hand through the row's
   orders. The row's checklist is the "Required co-op features" column.
4. **Two-PC repeat.** Only for three rows (G30): Episode 1 Order 3 (the body bag), Episode 4 (the WW1 Cliff fight) and
   Episode 14 (the finale). It needs M2's first real two-PC session first (G06).
5. **Keep the evidence.** A run a doc cites as evidence goes into `tools/testenv/protected-runs.txt` (and gets a
   `protect.txt` naming the doc) so Prune-TestRuns.ps1 never deletes it (docs/hidden-testing.md).

## Gaps that bite in every row

These apply everywhere and are not repeated in each row: G42 (story follow waits for the host's next save after an order
completes; an order start never reaches the guest), G40 (the host's accepted orders are not shown to her), G41 (she can
accept and finish orders alone: story_guest_lock is off by default), G50 (at every load she gets a copy of everything the
host carries), G62 / G63 (her gear and gains reset to a copy of the host's, and she pays from a refilled copy of his
stock), G67 (her deliveries never count), G68 (dropped cargo exists in one world only), G57 / G59 (no fast-travel follow,
the partner is not on the map), G48 (only 51 of 611 cutscene networks are followable; radio calls and in-field dialogue
never reach her), G31 / G32 (her death, Game Over and Retry have no co-op handling), G117 (pickups are per world).
Proven today and relied on below: the host-held save session and its follow loads (coop-session.md), section follow into
the linear sections, cutscene follow for the catalogued rows, the enemy mirrors in the open world and WW1, the BT field,
weather and voidout events, shared vehicles and PCC structures, the M1 write gate (round 36).

## The plan

| Episode | Story content | Seed | Required co-op features | Guest today | Gaps that bite | Gate |
|---|---|---|---|---|---|---|
| **Prologue** "Porter" (ep 0) | Order 1; cs00 scenes, area 0 [verified: demo-scenes cs00 rows]; first BTs, the first voidout [general] | **Existing:** `prologue-order01` (manualsave10, Order 1 in progress). New Game itself has no seed | New Game join (the guest waits for the host's first autosave); cutscene follow (6 catalogued cs00 rows); the first scripted BT encounter; voidout | Waits at the title until the first autosave, which comes late in the Prologue; the New Game path was proven only with an existing slot standing in. Scripted BTs exist on the host only | G39, G104, G38, G48 | Hidden: `two-games-hostsave-newgame` (complete-100; proves the "waiting for the first save" state only, the intro is longer than a run). Local test: New Game on both games, the guest in the world within 1 min of the first autosave (G39 test) |
| **Episode 1** "Bridget" | Order 2 (id 20, mission 00020): "Morphine Delivery: Isolation Ward" ("Deliver morphine to the Bridges isolation ward"; its order point is the Capital Knot City terminal), then Bridget's cutscenes (cs01_s00100..s00400; s00100 stands under the city, z 70). Order 3 (id 30): "[TOP SECRET] Cremation: President's Body", Bridget's body bag to the Incinerator West of Capital Knot City (525.7, 329.0; cs01_s00700 plays there); area 100 [verified, round 37 G26: the save titles of points 11 and 12, the HUD at point 11, the cs01 rows' scene origins in run `20261203-233152-probe-body-bag`]. Before round 37 this row named Order 2 as the body bag: wrong | **Existing:** `ep1-order02` (manualsave11): Order 2 running, Sam 7 m from the terminal with the morphine case (1 piece of 1.5 kg, probe R1); no body bag yet. **Needed:** `ep1-order03-pickup`, right after the body-bag pickup (G26, first seed to capture: "Seeds to capture" below) | Body bag drawn on the partner and stripped from her copy; incineration on the host + story follow; Order 2's timer (00020 is a timed mission [verified fact names, G46]) | Both carry a body bag after a post-pickup load; neither sees the other's; she can incinerate hers and finish Order 3 alone | G51, G50, G41, G46, G90 (necrosis) | Hidden: `story-seed-bodybag` (exists: the seed loads with Order 3 running and the bag on Sam); `two-games-cargo-body-bag` (written round 40, not run: needs this seed; her bag stripped, the host's bag on her screenshot, incinerate, both read Order 3 done, 0 writes). Local test on the seed. **Two-PC repeat** |
| **Episode 2** "Amelie" | Order 5 (id 60) and sub Order 6 (id 65), cs02 rows, area 100; Order 16 = the Octopus catcher (m130, area 100) and the Beach visit after it (cs02_s03610 / s03700, area 600) [verified: demo-scenes rows, map-catalogue F] | **Existing:** `ep1-order03-done` (manualsave12, Ep 2 start, nothing running) and `ep2-order05` (manualsave13, Orders 5 and 6 running; the seed of every boss probe). **Needed:** a point just before Order 16 | Story follow of Orders 5 / 6 (R2: her copy of the running orders is byte-identical); catcher boss sharing; the Beach section follow | Gets the running orders as a duplicate (R2); the Octopus fight is in the host's world only; the Beach visit is followed by section follow (proven for area 600, from point 14) | G107 (Octopus), G105, G104, G45, G87, G43 | Hidden: `two-games-story-follow` and `two-games-cutscene-follow-mission` (point 13, exist), `two-games-section-follow-beach` (exists, point 14). Octopus: `two-games-boss-catcher-octopus` (to write after G106 / G107). Local test: Order 5 delivery with the guest along |
| **Episode 3** "Fragile" | Central region, area 200; Orders 18, 24 and 38 have cs03 rows [verified]; a long open-world episode: roads, MULEs, bots, the first big cargo orders [general]. The nuke (mission 00270, timer and tar disposal) falls between Order 18 (m140) and Order 39 (m320) [inferred], the artist (m240, living cargo) too [inferred] | **None.** **Needed:** a bomb order in progress (00270), a timed premium order, a DC bot and floating-carrier unlock point (G26) | Bomb host-only (strip, barrel drawn, timer relayed); auto-paver roads; floating carriers; DC buddy / delivery bots; living cargo; fast travel and regroup; standard orders, lockers | Her bomb copy runs its own timer; roads, bots and carriers are per world; fast travel is not followed; her deliveries are lost | G52, G53, G46, G75, G76, G80, G77, G70, G44, G57, G58, G88 | Hidden: `two-games-cargo-bomb` (written round 40, not run: needs the bomb seed; no bomb on her after the load, the host's barrel and timer shown, disposal logged); `two-games-actor-census` on the DC seed (exists: bots and carts matched); `dev-cargo-solo` (exists, complete-100: give / drop / pick-up). Local test: one bomb order, one bot dispatch, one road |
| **Episode 4** "Unger" | Order 39 = WW1 Cliff (m320, area 500), cs04 rows (area 500, then 200) [verified] | **None** (no save can exist inside the section: the game refuses saves in 500 / 510 / 520). Today: point 13 + `story_order 1 39` + `story_area 500` (lab route, R1). **Needed:** a save just before Order 39 | Section follow into 500 (proven); shared Cliff (proven by test hits); war-section soldiers mirrored (proven); gimmicks (airplanes, shells, guns); fight end, mission completion and the end cutscene on her side | Follows into WW1, gets her own Cliff and soldiers; Cliff is shared for test hits only; gimmicks hurt her locally; she cannot land the last hit | G110, G111, G114, G101, G94 | Hidden: `two-games-boss-share-ww1`, `two-games-section-enemy-ww1`, `boss-fight-ww1` (exist). Local test: the whole fight to defeat on the new seed. **Two-PC repeat** (the WW1 Cliff fight) |
| **Episode 5** "Mama" | Order 46 = the Quad ("lion") catcher (m430, bt213 field, area 200); carrying Mama (00430 = Order 46) [verified ids, map-catalogue G; the carry facts are unverified] | **None.** **Needed:** an Ep 5 point before Order 46 (G26) | Catcher sharing (Quad); living cargo / carried NPC drawn on the partner; BT capture and the tar sea | The Quad fight and the tar are in the host's world only; Mama is not drawn on the partner | G107 (Quad), G53, G105, G103 | Hidden: `boss-probe-catcher` (exists, complete-100, open-world catcher by `bt_probe 33`; never run), `two-games-bt-trouble-catcher` (exists). Story fight: `two-games-boss-catcher-quad` (to write on the Ep 5 seed) |
| **Episode 6** "Deadman" | No catalogued scenes and no known boss [verified: no cutscenes.txt row with episode 6]; open-world orders [general] | **None.** Optional: any Ep 6 point | Ordinary porter loop: orders, deliveries, structures, MULE camps, vehicles | As in every row: duplicated cargo, her deliveries lost | G67, G68, G69, G71, G73, G99 | Local test only (no row-specific scenario); the M9 porter-loop scenarios once they exist |
| **Episode 7** "Clifford" | Order 54 = WW2 Cliff (m500, area 510); cs05_s00800 (area 200) [verified]; the WW2 cutscenes are not in demo-scenes.txt | **None.** Today: point 13 + `story_order 1 54` + `story_area 510` (R2). **Needed:** a save before Order 54 | As Episode 4, plus the WW2 cutscene rows | As Episode 4; the WW2 intro cutscenes are not followable (held) | G110, G111, G48, G114 | Hidden: `two-games-boss-share-ww2` (exists). Local test on the new seed |
| **Episode 8** "Heartman" | Order 55 (episode 8 in cutscenes.txt) [verified]; Heartman's lab and hourglass, the timed mission 00510 [verified: timer fact names], is Order 55 [inferred: Order 54 = m500]; the TarBelt / Annihilation (m590) sits between m510 and m610 [inferred] | **None.** **Needed:** an Ep 8 point | Heartman's hourglass and handcuff-menu logic (per world); timed order; the TarBelt | The lab is open world: no section follow; the hourglass runs per world | G112, G46, G64 | Local test on the seed; hidden: `two-games-story-heartman` (to write with G112) |
| **Episode 9** "Higgs" | Order 64 = Higgs part 1, a Titan catcher (m610, area 400); Order 65 = the Higgs fight (m615, area 600), cs07 rows [verified] | **None.** Today: the rematch on point 14 (`postgame-ep15`). **Needed:** a point before Order 64 and one past m610 (G26, G109) | Titan sharing; the shared / puppet Higgs (rematch proven; story fight not); tar phase, fistfight, gimmicks; Beach section follow | The puppet Higgs is proven on the rematch only; the Titan and the tar are host-only; the fistfight is not handled | G108 (Titan), G109, G106, G114 | Hidden: `two-games-boss-puppet-higgs`, `two-games-boss-puppet-hits`, `two-games-boss-share-higgs` (exist, point 14 rematch). Story fight: on the new seeds (to write). Local test of the story fight |
| **Episode 10** "Die-Hardman" | No order [verified: map-catalogue notes] | Not needed | Cutscene follow only | Held or not followed for uncatalogued cutscenes | G48, G33 | Local test: the episode passes without a soft-lock for the guest |
| **Episode 11** "Clifford Unger" | Order 67 = Vietnam Cliff (m630, area 520) [verified]; cutscene rows tagged episode 11-12 | **None.** Today: point 13 + `story_order 1 67` + `story_area 520` (R3). **Needed:** a save before Order 67 | As Episode 4 (napalm, mortars, towers) | As Episode 4; the Vietnam cutscenes are not catalogued | G110, G111, G48 | Hidden: `two-games-boss-share-vietnam`, `two-games-section-fall-vietnam` (exist). Local test on the new seed |
| **Episode 12** "Bridges" | Order 68 = the Whale catcher (m640, area 100), scripted weather after it [verified ids, map-catalogue H] | **None.** **Needed:** an Ep 12 point before Order 68 (G26) | Catcher sharing (Whale); scripted weather | The Whale fight is host-only; weather_after_whale_battle may not be in the weather rows | G107 (Whale), G116, G105 | Hidden: `two-games-boss-catcher-whale` (to write on the seed). Local test |
| **Episode 13** "Sam Strand" | Order 69 = Amelie's Beach (m650, area 600, Titan-class) [verified ids, map-catalogue I] | **None.** Today: point 12 + `story_order 1 69` + `story_area 600` (unproven). **Needed:** an Ep 13 point (G26) | Titan sharing (Amelie); the m650 cutscenes; Beach section follow | Section follow lands her on an empty beach (follow without the mission); the m650 cuts are not followed | G108 (Amelie), G48, G58 | Hidden: `two-games-boss-amelie` (to write). Local test |
| **Episode 14** "Lou" | Order 70 = the ending (m660, area 100): BB, the staff roll [verified id; ending rows not catalogued] | **None.** **Needed:** a point before Order 70 | Cutscene follow of the ending; the post-game return | The staff roll holds her; the ending has no catalogued rows; no forced follow at the post-game return | G112, G48, G33 | Local test through the credits. **Two-PC repeat** (the finale) |
| **Episode 15** "Tomorrow is in Your Hands" (post-game) | 48/60 main and 34/37 sub done on the 100% save; the DC rematches (nightmares 1100 / 1200 / 1400, ids 20xxx / 25xxx) and Frange 700 [verified: story-order-pick run, map-catalogue K] | **Existing:** `postgame-ep15` (manualsave14) and complete-100 | Free-roam porter loop; rematches; DC factory (Orders 78 / 79, area 100, episode not in the data [verified: cs56 rows]); racing, firing range | Rematches other than the Higgs puppet are not shared; arrival points for 700 / 1100 / 1200 / 1400 are missing | G113, G58, G127, G112 (factory) | Hidden: the boss-puppet and section-follow scenarios on point 14 (exist), `two-games-actor-census` (exists). Local test of a rematch |

## Seeds to capture (G26), in order

**Why by hand.** Round 37 (G26) checked whether a hidden run can make the first seed itself. It cannot, today: in
`20261203-233152-probe-body-bag` (story point 11, solo) the lab route was tried: `story_order 2 2` completed Order 2 with
its graph tail skipped (the morphine left Sam's back, no cutscene, no next order), `story_order 1 3` started Order 3
(id 30, attempt 4, running), and still no body bag existed anywhere: the world-cargo census read 35 pieces before and
after, Sam's carrier 0 pieces, and Order 3 has no readable order point. The body comes from Order 3's own scripted scenes,
which a forced start skips (as probe R3 found for Order 4). The real route (the morphine delivered at the terminal, Order
2's four cutscenes, Order 3's start and the pickup) would need the terminal's delivery UI driven blind by the virtual pad
plus several scripted scenes, none calibrated: not something two hidden runs can finish. A seed made with lab tools would
also keep a half-set story (docs/dev-tools.md "Why no mission jump"). So the seeds come from real play, below.

**Where each seed goes.** `Story-Library.ps1 -Add` takes the first free entry: entries 00..04 are used, so the next five
land in entries 05..09 (`manualsave15`..`manualsave19`). The library holds 10 entries; the list below needs 13 more, so
the last eight wait until the limit is raised (`$maxEntries` in Story-Library.ps1, after checking the game loads
`manualsave20` and up) or until an entry is dropped.

### 1. `ep1-order03-pickup`: Episode 1, Order 3, the body bag just picked up (first)

The body bag is **Order 3** "[TOP SECRET] Cremation: President's Body" (mission id 30), not Order 2. Order 2 is the
morphine delivery that comes before it.

1. `pwsh -File tools\testenv\Story-Library.ps1 -Pack` (it should list five entries).
2. Launcher: Debug > Test saves > Choose folder > `testenv-saves\story-pack`, then **Play with test save** (one game on
   the `test` sandbox; your own saves are only read). If the test sandbox was used with another folder, press **Reset test
   saves** first.
3. In the game: Load Game > the slot titled `Order In Progress: No. 2 "Morphine Delivery: Isolation Ward" - 00:56:13`
   (`manualsave11`; or F9 > Dev tools > Story > load 11). Sam stands in the Capital Knot City garage with the morphine
   case on his back, 7 m from the delivery terminal. The HUD reads "[Order No. 2] Morphine Delivery: Isolation Ward".
4. Deliver the morphine as the game asks (the HUD's "Deliver morphine to the Bridges isolation ward"). Watch or skip
   Bridget's cutscenes. Do **not** use the Dev tools page's Complete running or Start order: they skip the scenes and no
   body bag appears (run `20261203-233152`).
5. Play on until Order No. 3 "[TOP SECRET] Cremation: President's Body" is running and Bridget's body bag is **on Sam's
   back**. Stop there: before you leave Capital Knot City, and long before the Incinerator West of Capital Knot City
   (about 1 km west, at 525.7, 329.0; the cremation scene cs01_s00700 plays there and ends the order).
6. Save: pause menu > Save, into a free manual slot. If the menu will not save there, use F9 > Dev tools > Story > **Save
   here** (`story_save 1`; the log says `[story] save here: written to manualsave<n>`), or let the game's next autosave
   happen. The capture takes the newest save of any kind.
7. Quit the game from its menu, so no `checkpoint.dattemp` is left behind.
8. `pwsh -File tools\testenv\Story-Library.ps1 -Add -FromSandbox test -Label ep1-order03-pickup`. The printed title must
   say `Order In Progress: No. 3`. (From the two-game Local test instead: `-FromSandbox local-host`.)
9. `pwsh -File tools\testenv\Story-Library.ps1 -Pack`, then the check run
   `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios story-seed-bodybag -SeedSaves story-pack -Id g26-seed`. It passes
   when `manualsave15` loads as Episode 1 with Order 3 (main, id 30) in progress, Sam's carrier holds a piece, and the
   cargo census shows a held piece that belongs to an order. Its `gear 0` lines give the bag's list item, attribute, case
   and model (probe R1's open questions). Then `Story-Library.ps1 -Probe build-testenv\runs\<that run>` records the
   entry's episode, and the run goes into `tools/testenv/protected-runs.txt`.

### 2-11. The other seeds

The same steps 1-3 and 6-9, with your own play in between. Load the nearest existing point (or continue from the previous
new seed), play to the stop point, save, quit, `-Add -FromSandbox test -Label <label>`, `-Pack`, then a `story-points`
run and `-Probe` to confirm its episode and orders (`story 0`: the order in progress).

| # | Label | Play to | Stop when | Check after the load | Needed by |
|---|---|---|---|---|---|
| 2 | `ep3-bomb` | Episode 3, a bomb order (mission 00270 [inferred]) | the bomb is on Sam's back and its timer runs | `story 0` names the order; `gear 0` shows the piece | G52 |
| 3 | `timed-premium` | a premium order with a time limit, accepted | its cargo is picked up and the timer runs | `story 0` names the order; the timer on the HUD | G46 |
| 4 | `dc-bots-carrier` | the point where the floating carrier and the delivery bots are unlocked (Episode 3 [general]) | one floating carrier is out and one delivery bot is on duty | `actor_census 1 3`: bots and carts listed; then `two-games-actor-census` moved onto this seed (both worlds, match rates) | G75, G76, G28 |
| 5 | `ep4-before-o39` | Episode 4 | just before Order 39 starts (WW1, area 500 holds no save) | `story 0`: Order 39 not started; `story_order 0 39` start gate free | G110, G111 |
| 6 | `ep7-before-o54`, `ep11-before-o67` | Episodes 7 and 11 | just before Orders 54 and 67 (WW2 / Vietnam hold no save) | as 5 | G110, G111 |
| 7 | `ep5-before-o46` | Episode 5 | before Order 46 | as 5 | G107 (Quad) |
| 8 | `ep9-before-o64`, `ep9-past-m610` | Episode 9 | before Order 64; past mission 610 | as 5 | G108, G109 |
| 9 | `ep12-before-o68` | Episode 12 | before Order 68 | as 5 | G107 (Whale) |
| 10 | `ep13-before-o69` | Episode 13 | before Order 69 | as 5 | G108 (Amelie) |
| 11 | `ep14-before-o70` | Episode 14 | before Order 70 | as 5 | G112 |

Rows 1-5 fit the library's free entries (05..09). Rows 6-11 (8 saves) need the limit raised first.

## Run evidence

Runs this plan or the roadmap cite are protected from pruning by `tools/testenv/protected-runs.txt` (or a `protect.txt`
in the run folder): today the three M1 runs `20261203-214000-two-games-gate-writes`,
`20261203-214250-two-games-gate-writes-nosync` and `20261203-221005-two-games-gate-writes`, the round-37 M3 runs and the
probe runs the roadmap cites (round 37 G26: `20261203-233152-probe-body-bag`). Add a row's gating run there when its result is written into a doc.
