# Co-op roadmap: what is not synced yet, and the milestones to get there

Status: audit of **v0.51.0** (round 35), made 2026-12-03. Read-only research: 25 agents read the mod, the docs, the
round notes, the user's real play-test logs and recent hidden-run logs, then ran 3 hidden probe runs (story-pack seeds
10-13, two games). Every gap below was checked by a second agent that tried to refute it; refuted claims are listed in
"Dropped or corrected" at the end. Labels: **[verified]** = read from code/data/a run, **[general]** = general game
knowledge, not yet checked against the game data. File:line references are as of commit e4b91a0.

Counts: 128 gaps (merged from ~280 raw findings) in 14 milestones. Severity: 3 blocker, 55 major, 57 minor, 13 polish.
Severity scale: **blocker** = a co-op playthrough cannot go on / soft-lock / account or save risk; **major** = the core
loop is clearly wrong; **minor** = noticeable; **polish** = cosmetic. Effort: S < M < L < XL.

## Summary

Stranded Together v0.51.0 covers a lot of co-op already: bodies, poses and gear, shared vehicles and riding, PCC structures, enemy mirrors and camp ownership, BT field, weather and voidout events, story, section and cutscene follow, the shared Cliff, and the puppet Higgs. All of that is proven only in hidden two-game runs on one PC. Nobody has played it on two real PCs with two Steam accounts, and the Steam transport cannot be exercised in a hidden run at all (steam_transport.cpp:674 drops messages from the PC's own Steam id).

The largest gaps follow from the session model. The guest is a disposable copy of the host's save, and story follow fires only when a mission is COMPLETED and the host then saves (story_rules.hpp:108-112). As a result:
(1) Starting an order, its steps, its timer and its cargo never reach the guest. The probes show she does get orders that were already accepted before the host's last offered save: R2 gave byte-identical orders and carrier contents. But she gets them as a DUPLICATE. Her copy of the cargo is a second body bag or bomb, it runs in her world, and she can deliver it alone, because story_guest_lock is off by default and protects main orders only.
(2) Her deliveries, gear, materials and grade are wiped at every load. Her resource payments come from a refilled copy of the host's stock.
(3) Her open-world death, Game Over, Retry and faint have no co-op handling. She can soft-lock in the Seam, and while she is down the host's follow saves are blocked behind her KnotSpace state.
(4) Any game-server write her sandbox makes that is not one of the few hooked sites goes out under her account (online_gate.cpp:189-211). This includes mission progress, rankings, wasted cargo and highway devotes.

Your guesses are right. Buddy bots, delivery bots and floating carriers have no code at all: each world runs its own copies of the saved bots. Mission cargo is broken: the Episode 1 Order 2 body bag is duplicated onto the guest and is never drawn on the partner (partner_gear.cpp:968-972 'bodies: not drawn'), and bombs are duplicated with their own timers. The catcher bosses and the Titans (Octopus, Quad, Whale, Higgs part 1, Amelie) are not synced. Fast travel, a partner on the map, pings, and handing cargo to each other are also missing.

The audit merged about 280 findings into 128 gaps across 14 milestones. The order is:
- Guest account safety first.
- Then a real two-PC baseline and test seeds.
- Then deaths and Game Over.
- Then story and order awareness, mission cargo and regrouping.
- Then the core loop: guest inventory, then shared cargo and deliveries.
- Then bots, carriers and vehicles.
- Then combat, projectiles and BTs.
- Then bosses.
- Then world and social polish.

Several milestones depend on design choices only you can make; they are listed under decisions.

## Your examples

* **Buddy bots and delivery bots** (G75, major, M10): You guessed right: there is no bot code (only shot_wire.hpp:497 classes a bot hit as npc). A bot the host summons after his save is invisible to her. A saved follow-bot follows HER Sam in her world [inferred], so the same bot follows different players. Riding a bot shows the partner seated in mid-air. Delivery bots on a route keep running and delivering in her sandbox (any writes covered by G01). Her dispatches are thrown away. Bot cargo is duplicated.
* **Floating carriers** (G76, major, M10): The carrier (DSHoveringCartEntity / DSCartGameActorUnit) is logged once as 'another parent type' and never sent. The partner pulls or rides nothing, and the cargo on it is invisible. Saved carriers exist in both worlds and her copy can be moved alone. Cart counts already differ (18 vs 17). A hitched carrier is missing from the vehicle copy.
* **The Episode 1 corpse to the incinerator** (G51, major, M6): Episode 1 Order 2 (story library ep1-order02, manualsave11; mission 00020 per demo-scenes cs01 rows) [verified]. Carrying the body to the incinerator is [from general game knowledge]. Both players carry a body bag after a post-pickup load. partner_gear lists 'bodies: not drawn', so neither sees the other's bag. If she incinerates hers first, her world completes Order 2 alone. Whether her copy necrotizes is unknown. Probe: slot 11 is pre-pickup (1 piece of 1.5 kg), so the bag's case and model are still unknown. places.txt has only incinerator-lkc (area 200), while this order's incinerator is in the East (area 100) [general].
* **Bomb / hazardous cargo** (G52, major, M6): After a load she carries her own copy, whose timer runs in her world: it can explode on her back after the host disposes of his, or she disposes of hers alone. Model 22 'blx0 (bomb)' exists, but ModelFromCase never returns it, so the bomb is not drawn. The Order Nos. of bomb orders are unverified in the repo (mission 00270 facts start_nuclear_timer and is_bomb_in_tar_swamp from data). If the bomb is created on acceptance after the save, she simply lacks it.
* **Mission cargo in general** (G50, major, M6): Probe R2: identical carriers after a follow (9 pieces, the same NameCodes). Her copies of order cargo are real in her world. She can deliver them (lock off), drop them, lose them, or have them time out. Nothing strips or marks them, and nothing tells her the cargo menu is a copy.

## Milestones at a glance

| # | Milestone | Size | Needs | Gaps | Worst |
|---|---|---|---|---|---|
| M1 | Guest account safety: the guest's game never writes to the game server | M | - | 5 | blocker |
| M2 | First real two-PC session and session robustness | L | M1 | 18 | blocker |
| M3 | Test infrastructure: story seeds, dev cargo, census probes, playthrough plan | M | - | 5 | major |
| M4 | Deaths, Game Over, faint and holds for both players | L | M3 | 9 | blocker |
| M5 | Story progression and order awareness | XL | M1, M3 | 10 | major |
| M6 | Mission-specific cargo: no duplicates, drawn correctly, host-owned | L | M3, M5 | 6 | major |
| M7 | Navigation and regroup: fast travel, map, pings, arrival points | M | M2 | 5 | major |
| M8 | Guest inventory and progression | L | M6 | 5 | major |
| M9 | Shared cargo and deliveries (the co-op porter loop) | XL | M5, M6, M8 | 8 | major |
| M10 | Bots, carriers, vehicles and structures | XL | M9, M3 | 11 | major |
| M11 | Enemy combat correctness | XL | M4, M3 | 14 | major |
| M12 | Projectiles, held gadgets and BTs | L | M11 | 5 | major |
| M13 | Bosses and section content | XL | M12, M3 | 9 | major |
| M14 | World presentation, UI and social polish | L | M7 | 18 | minor |

Order: guest account safety first, then a real two-PC baseline and test seeds, then deaths, story/order awareness and
mission cargo, then the porter loop (inventory, shared cargo, deliveries), then bots/carriers/vehicles, then combat,
projectiles and BTs, then the remaining bosses, then world/UI/social polish. M1 and M3 need nothing else and can start
together.

## Decisions for you

These change the design of a milestone; the recommended option is written first where there is one.

1. Cargo ownership model: should the host hold the one authoritative cargo table, with the guest's pack only proxies (recommended, M9)? Or should the guest keep her own disposable copy and only order cargo be host-owned (cheaper; G50 strip plus G62 carry-over)?
2. Can the guest take orders? (a) Refuse all guest order accepts and deliveries with a banner (cheap, M5). (b) Relay her deliveries so they complete the host's orders (XL, M9). (c) Let her run standard orders in her sandbox and lose them, as today.
3. story_guest_lock: turn it on by default for main AND sub orders once a scenario proves the terminal UI does not hang? Should the launcher expose it?
4. Story follow catch-up: may the mod make the host's game take a quick save right after an order completion or start, so the guest follows within seconds? It breaks the current rule 'No save is ever forced'. The alternative is a 'Sync guest now' button and banner.
5. Guest progression: carry her loadout across story-follow loads only, or also keep a per-guest kit file across sessions? Should her deliveries and likes ever credit the HOST's save?
6. Resource duplication: accept that the guest pays from a refilled copy of your materials (a co-op bonus), or build a ledger that debits your stock?
7. Guest death and Game Over: always reload your newest save and teleport her to you, or try to revive her in place? Should a voidout or Game Over of one player affect the other (a shared Seam)?
8. Online for the guest: run her game fully offline in sessions (closes the server-write risk and the differing online world, but she sees no other players' structures), or mirror your online world to her?
9. Achievements and Steam stats on the guest's account from your story: allow, block, or decide after measuring?
10. Open-world lethal play: enable enemy_hits_lethal (needs the corpse and necrosis work, G90), keep it off with an in-game notice, or turn lethal hits into staggers?
11. Bosses: may the guest land the killing blow (boss_hits_lethal)? Revisit Higgs phase 4 (his rounds hitting her) and the guest boss health bar, both currently off by your choice?
12. Stealth levers K1/F1/C1/R2 are on by default at your request, and they make a single-taken MULE attack her even when it should not know about her. Keep them, or switch them off once R1 is proven?
13. Pause policy: should either player's pause pause both games, or only show 'Paused by <partner>' while fights keep their owner?
14. Guest's own fast travel: refuse it ('the host leads travel'), or allow it and offer the host a teleport?
15. Host Knot Space or Game Over while she is in the open world: banner only (she keeps playing), or hold her input as today?
16. Bots and carriers: owned by whoever summons them (like vehicles), or always host-owned with the guest's summons as requests?
17. Difficulty: lock the guest's difficulty to yours, or only warn?
18. Optional and DC features priority: racing together, firing range, 'listen together' music, built-in voice chat (vs Discord), real map markers on the host's save. Which matter to you?
19. Seeds: you need to play Local-test sessions to capture story-library saves (Episode 1 Order 2 just after the body-bag pickup is the first one needed). When can you do that?

## What the probe runs found

* R2 (two games, story_load slot 13): after a story-follow load the guest gets the host's in-progress orders identically. Order 6 (sub, id 65) reads 'attempt 0x2C=4 flags 0x30=0x14C' on both sides, and both carriers read '16 slots, 9 pieces' with the same pieces and positions within 0.01 m. So orders accepted BEFORE the host's last offered save do exist in her world, as her own copy with her own cargo. Orders accepted after that save are missing. Whether her delivery of that copy completes anything on the host is not answered (it does not: no relay exists in code). [verified from data/code]
* Carrier dump (R1): personal equipment and cases have list-item attribute=1, a nonzero case (ladder 12, weapon case 2) and model byte 1. Order or other cargo has attribute 0, case 0, model 0. This supports '+0x3A Personal=1 vs order cargo=0' as a strip rule, but attribute 0 alone does not prove order cargo: the point-10 1.5 kg pieces also have attribute 0. DeleteBaggage safety was not tested.
* No body bag was found at any probed point. Point 11 (ep1-order02) is a pre-pickup save: Order 2 (main, id 20) is in progress and the carrier holds 1 piece of 1.5 kg. The Episode 1 Order 2 corpse case type, its model and necrosis questions stay open until a post-pickup save exists (Story-Library -FromSandbox).
* Point 10 (Prologue Order 1): 6 pieces, one of 15.0 kg with attribute 0, case 0, model 2. That is presumably the Order 1 cargo [unverified].
* IMPORTANT tool bug: 'story_order 0 N' resolves a MAIN Order No. to a different record than the one in progress. Order 2 reads id 25320 while the in-progress record is id 20, Order 5 reads 25610 vs 60, Order 1 reads 25130 vs 10. Sub orders match (Order 6 = id 65). Any order HUD or test gate must read the 'story 0' probe, not story_order 0, until this is fixed. Lab results for main orders (story_order 1/2/4) may have acted on the 25xxx record.
* R3: starting a main order creates NO cargo. 'story_order 1 4' at point 12 left Sam with 0 pieces even though the log says 'order 4 attempt 1 -> 4, order state 1 -> 2 ... running'. Order cargo comes from the world, a postbox or the order's pickup scene, so a guest following a pre-pickup save sees the same pre-pickup state.
* R3 lab complete of Order 4 (id 25500): 'attempt 4 -> 1, state 2 -> 4, done_crc 0xD4CBA8A1 -> 0x84144258, graph tail skipped'. done_crc moves for a forced main completion, and the end cutscene, next order and episode change are skipped, as documented. Standard orders were not tested (CARGO-05 stays open).
* In all 3 runs the gate logged only OTGC READS (rankings, find_qpid_objects, find_missions, lookup, get_wasted_baggages) and no write and no drop. Hidden runs drop writes, so what a real terminal delivery sends to the server, and whether the game tolerates a dropped write, is still unmeasured. This needs the fix in milestone M1 plus a non-lab delivery.
* Not probed, because the tooling does not exist yet: bots and carriers (no census action), bomb and hazard orders (no seed), the body bag (no post-pickup seed), order timers (no timer reader), guest death and Game Over (no lethal scenario), and real-network questions (need two PCs). These are scheduled in milestones M3 and M2.

## M1: Guest account safety: the guest's game never writes to the game server

Size **M**. Needs: nothing.

**Status (round 36): implemented, two hidden runs pass; not yet tested in a real two-PC session.**
* G01: every OTGC write a locked guest builds is failed locally at the request task send (the game's own no-response
  path), with a backstop at the generic send. Proven in the real game with `gate_test_late=1`: the guest's
  `urn:otgc_create_road` was failed once, with no retry, and the private room was playable 60 s later.
* G02: the gate goes in for every host-save guest, world sync on or off (`two-games-gate-writes-nosync`).
* G03: `steam_stats.cpp` hooks ISteamUserStats012 in both games. Hidden runs block; a real guest uses `guest_stats`
  (default 1, log and pass; the decision is still open).
* G04: the Net census logs count and crc at the join and every 10 min. The launcher's Local test on the 100% save shows
  870 Net structures with crc 0xB77E8985 on both games, so at the join both worlds see the same Net set. A real two-account
  session is still to be measured.
* G05: in a hidden run the host's real-use rules log "would send" lines.
* Supervisor fields: `game_server_writes_blocked`, `game_steam_stat_writes`, and the unresolved "built, never seen at a
  send" writes.
* Runs: `20261203-214000-two-games-gate-writes`, `20261203-214250-two-games-gate-writes-nosync`.

**Goal.** A guest sandbox can play orders, deliveries, voidouts, roads, signs and DC activities without sending one write under her account. The host's own real-use uploads stay vanilla.

**Why now.** Every later milestone puts the guest into order and delivery play. Today any OTGC write outside the hooked sites leaves under her account with the host's world data. Running real two-account tests before this is fixed risks the testers' real profiles.

**Deliverables**

* Generic OTGC write drop for a host_save guest at the request send or dispatch point (after the ctor at 0x141B91D30), with an allow-list for reads and '[gate] dropped OTGC write <name>' logged once per name
* Gate installed and locked for every host_save guest, independent of world_sync
* Steam stats and achievement call logger on the guest, plus the policy you choose
* Net-structure census comparison host vs guest, and a decision on an offline guest
* Hidden-test key that runs the host's real-use gate with passes turned into 'would send'
* game_server_writes_blocked counter in link-status.json

**Exit criteria**

* Hidden two-game run: the guest completes a sub order (story_order 2), pays an auto-paver, places a sign, and is annihilated by a lab catcher. Supervisor game_server_writes=0, the guest log shows the dropped names, and her game is still responsive 60 s later (no retry storm or error dialog)
* Hidden run with world_sync=0 on the guest: '[gate] dropped RegisterNew' and 0 writes
* Unit tests: GateDrops(role 2, sync off, host_save) true; OtgcWriteName covers otgc_set_mission_progress, put_ranking_records, put_wasted_baggages, set_recycle_materials, devote_highway_resources, set_strand, add_mission_order
* Host real-use gate run: the host's own build is logged 'would send' and the guest's is 'dropped'

**Risks**

* After construction a request may already be queued, so dropping it may stall the online manager's state machine. A 'failed' completion path has to be found, as offline mode does it
* Some writes may come from paths that never pass the OTGC ctor
* Forcing the guest offline may show connection-error prompts

### Gaps in M1

#### G01: Guest's game-server writes are only logged, not dropped (mission progress, order, rankings, wasted cargo, recycle, strand, highway devote, profile)

*Session; blocker; effort M; confidence high.*

* **Now:** H_otgc calls the original request ctor and then only counts and logs '[gate] OTGC WRITE request'. Only RegisterNew, drain, telemetry, the materials upload, sendLike and create-road are dropped. In real play any other write built in the guest's sandbox is sent under her account with host-world data. One was seen: urn:otgc_set_mission_progress after a crater record. That CR path is now refused, but her native catcher annihilation would produce the same write. Hidden runs only catch it because the supervisor fails on game_server_writes, and probe R3 saw no writes because hidden runs drop them.
* **Approach:** On a host_save guest (role 2, g_guest_locked), drop every request whose name passes wrules::OtgcWriteName at the send or dispatch point after the ctor, or return a request the sender treats as failed. Keep reads. Log once per name. Keep the per-site drops as defence in depth. Publish a blocked counter. Interim: launcher hint to the guest to use the game's offline setting [unverified option].
* **Test:** Hidden two-game run: guest sub-order completion (story_order 2), standard delivery (after G27), auto-paver payment, sign placement, lab catcher annihilation on the guest. Gate: game_server_writes=0, dropped names logged, game responsive 60 s later.
* **Evidence:** native/mod/online_gate.cpp:189-219 (logs and returns r), 52-67 and 221-244 (only these sites drop); world_rules.hpp:295-327; bt_void_rules.hpp:32-41; build-testenv/notes-round35/r35-catchers.md section 0; docs/world-sync.md:571 (devoteHighwayResources not gated); docs/coop-session.md:70-71 (D1-8)
* *Merged from:* SESS-11, CARGO-21, PS-09, STORY-05, EQ-27, UI-13, BT-06, WORLD-ENVIRONMENT-M1, CARGO-18 (OTGC part), CARGO-20 (OTGC part), EQ-03 (online part), WORLD-05 (devote upload)

#### G02: A guest with 'Share structures' off gets no online gate at all

*Session; major; effort S; confidence high.*

* **Now:** With world_sync=0, world_share leaves wanted=false and gate::Install returns 'not needed' before hooking anything. Her builds, likes and road uploads in the host's copied world reach the server under her account.
* **Approach:** Install and lock the gate for every role=guest, host_save=1 game, independent of world_sync. Unit test GateDrops(role 2, sync off).
* **Test:** Unit test. Hidden world build with world_sync=0 on the guest: '[gate] dropped RegisterNew', 0 writes.
* **Evidence:** world_share.cpp:3355-3361; online_gate.cpp:256-262, 307; world_rules.hpp:295-299; launcher_model.hpp:107
* *Merged from:* SESS-12

#### G03: Steam achievements and stats on the guest's account from the host's story (follow loads, sandbox completions, boss fights)

*Session; minor; effort S; confidence medium.*

* **Now:** No mod code touches ISteamUserStats. Whether the guest's game unlocks story or boss achievements after loading a host save past an achievement point, or after a sandbox delivery or followed cutscene, is unverified (D1-8).
* **Approach:** Log first: hook steam_api64 SetAchievement, IndicateAchievementProgress, SetStat and StoreStats through the GetProcAddress pattern of steam_owner.cpp, on the guest only. Then apply your policy (allow, block, or defer to the host). Add a game_steam_stat_writes counter to the supervisor.
* **Test:** Hidden two-game run with story follow, cut follow and a lab completion on the guest: count calls. Real two-PC check of the guest's profile.
* **Evidence:** grep SetAchievement|StoreStats|UserStats in native/: none; docs/coop-session.md:70-71, 564-566
* *Merged from:* PS-10, SESS-13, UI-16, STORY-MISSIONS-M2

#### G04: The guest's game pulls its own online world (others' Net structures, signs, lost cargo) with her account

*Session; minor; effort M; confidence medium.*

* **Now:** OTGC reads (find_qpid_objects, lookup, get_highway_resources, get_wasted_baggages; seen in probe R3) run under her account. Net structures keep their own numbers in each world, so the host and guest may see different online bridges, ladders, signs or lost cargo. No run has measured how large the divergence is.
* **Approach:** Measure with a Net-structure census on both sides at join and at +10 min. Then either force the guest offline (also closes G01 at the source) or drop her fetch reads and mirror the host's Net set as offline copies (W1 pattern).
* **Test:** Real two-PC: census near Capital Knot City at join and after 10 min. Gate after the fix: equal sets and no new find_qpid_objects on the guest.
* **Evidence:** docs/world-sync.md:85-100, 582-583; online_gate.cpp:211-218 (reads pass); probe R3 read list
* *Merged from:* SESSION-ROBUSTNESS-M2, WORLD-07, UI-SOCIAL-M1

#### G05: The host's real-use gate rules never run in a game (hidden runs drop everything)

*Infrastructure; minor; effort S; confidence medium.*

* **Now:** g_automation makes GateDrops true for every call. The host's real rule (vanilla for his own builds, likes and roads; drop mod-made and mirrored structures) is tested only as pure logic. A bug could upload guest-made structures under the host's name.
* **Approach:** Add a hidden-test key that runs the real-use rules with every pass turned into a logged 'would send' drop.
* **Test:** Two-game world build: the host's own build is 'would send', the guest's build is 'dropped', 0 real writes.
* **Evidence:** world_rules.hpp:295-303; online_gate.cpp:224, 236, 309-310; docs/world-sync.md:94-123
* *Merged from:* SESSION-ROBUSTNESS-M3

## M2: First real two-PC session and session robustness

Size **L**. Needs: M1.

**Goal.** Two friends on two PCs with two Steam accounts can host and join through the launcher, play 2 hours with reconnects, and get clear messages for every failure.

**Why now.** Every proof so far is from one PC over UDP loopback. The Steam transport, real RTT and loss, Steam send limits, the DualSense path and a fullscreen host have never run. Every later feature is meaningless if the session does not hold on real hardware.

**Deliverables**

* docs/friend-test.md: a scripted two-PC checklist with pass criteria
* Ported Steam transport and accept-policy unit tests from ref-ddt
* Steam SendRate and SendBufferSize configured, save burst paced from pending bytes, per-channel KB/s in status
* -net variants of 7 key scenarios at 2 impairment profiles
* Persistent host secret (re-Host keeps the code) plus a 'New code' button
* Restartable Steam transport
* In-game reject and version text, version in the join code, feature-parity table
* Leave, quit and drop notices, and an F9 Leave co-op entry
* Log rotation (.prev.log), a mod minidump, an emergency-stop scenario
* [perf] per-subsystem tick timing and a 60-min soak
* Pad-safe input blocking at the game's input manager, and a pad-usable co-op menu
* Default ship/kill table for off-by-default keys, plus launcher 'Co-op systems' switches
* Cross-feature SYNC digest with an 'out of sync' banner and Resync
* Save backup restore in the launcher

**Exit criteria**

* Two PCs, two accounts, Steam relay: connect, save transfer under 30 s, story follow, ride, camp fight, link pull and reconnect, both quit paths. Both Collect-logs bundles are clean and the guest has 0 game_server_writes
* The same checklist passes on a second network (mobile hotspot)
* The -net batch passes at 200 ms, 60 ms jitter and 3% loss, with no camp ownership flip-flop above 2 per minute
* Host game killed and relaunched: the guest reconnects without relaunching
* DualSense Edge on the guest during a cutscene hold and a ride: Sam does not move. The co-op menu is usable by pad
* Soak: tick p99 under 2 ms, working-set growth under 100 MB/h

**Risks**

* Steam relay behaviour may expose timing rules that need redesign rather than tuning
* The DualSense input path may need deeper decoding
* It needs a second PC and a second account (the user's friend)

### Gaps in M2

#### G06: Never played on two real PCs over Steam with two accounts

*Session; blocker; effort M; confidence high.*

* **Now:** Every proof is a hidden one-PC UDP loopback run or your Local test. The Steam transport drops messages from its own id, so two games on one account cannot test it. The installed copy is v0.42.0, so no real-install log exists for rounds 31-35. docs/testing.md has only a 4-line how-to.
* **Approach:** Write docs/friend-test.md with a checklist and pass criteria (relay and direct connect, save transfer time, story follow, ride, camp, link pull, both quit paths, Collect logs). Port the ref-ddt Steam unit tests. Use the launcher's real Host and Join (launcher-generated ini).
* **Test:** Two PCs, two accounts, a mid-game host save, Steam relay, then a mobile hotspot. Gate: connected, transfer done, 0 guest writes, no reconnects in 30 min.
* **Evidence:** steam_transport.cpp:674; docs/testing.md:87-96; dist/release-notes-0.50.0.md:10; tests/net_tests.cpp (only TestLinkHandshake)
* *Merged from:* SESS-01

#### G07: Steam send rate and buffer never configured; no global bandwidth budget

*Session; major; effort S; confidence medium.*

* **Now:** All traffic is unreliable SendMessageToUser. A LimitExceeded (25) is counted as send_fail and the message is dropped, while the link's reliable layer retransmits into the same buffer. The save burst (16 packets per tick at the title, 4 in the world) measured 190-440 KB/s on loopback, possibly above Steam's defaults. Correction: saves stay about 1.7 MB (save_xfer.hpp:52); they do not grow late in the game. Some prioritisation exists already (save-burst drop, a retransmit byte budget). About 28 KB/s at a camp.
* **Approach:** Set SendRateMin/Max and SendBufferSize at transport start. Read pending bytes from the quick connection status and pace the save burst from it. Publish send_fail, pending bytes and per-channel KB/s.
* **Test:** Unit test with the fake ABI returning 25. Two PCs: host offers a save at a camp. Gate: send_fail stays 0, transfer under 30 s, pose rate unchanged.
* **Evidence:** steam_transport.cpp:625-654; steam_net_abi.hpp:186, 351; link.cpp:912-933, 1738; save_xfer.hpp:52; docs/enemy-sync.md:775
* *Merged from:* SESSION-ROBUSTNESS-M1, SESS-03

#### G08: Network impairment tested for vehicles only

*Session; major; effort M; confidence high.*

* **Now:** Only two-games-veh-route-net sets test_net_*, and the impairment works on the UDP link only. Time-based rules (3 s camp silence, the 250 ms fact window, 1 s pose freshness, the 5 m / 3 s truck release, the 30-frame cutscene lag) have never run under loss or jitter.
* **Approach:** Add -net variants of hostsave-late, hostsave-linkloss, camp ownership, boss Cliff share, cutscene-follow, world-build and story-follow at two profiles. Scale time rules by measured RTT where possible.
* **Test:** Batch at 80 ms / 20 ms / 1% and 200 ms / 60 ms / 3% bursty loss. Gate: clean-run criteria, camp flip-flop at most 2 per minute, save under 30 s.
* **Evidence:** tools/testenv/scenarios/two-games-veh-route-net.txt; link.cpp:1075-1089; config.hpp:660-664
* *Merged from:* SESS-02

#### G09: After a host crash or relaunch the guest can never reconnect (a new secret on every Host)

*Session; major; effort S; confidence high.*

* **Now:** core_model.cpp:341 calls NewSecret() on every Host click. The guest's game keeps the old secret, so after the host relaunches she gets bad_code until she quits and joins with the new code. The launcher text 'They can join again with the same code' is wrong in this case. session.ini is one_shot, so a host who restarts from Steam plays vanilla.
* **Approach:** Keep the secret for the session lifetime in launcher settings, plus a 'New code' button. Guest title text: 'Host's game closed: waiting for them to Host again'.
* **Test:** Unit: Host twice gives the same code. Hidden linkloss variant: host killed and relaunched with the same secret; the guest reconnects and gets the late-join offer.
* **Evidence:** core_model.cpp:333-356; core_text.cpp:589-592; coop_session.cpp:108; docs/launcher.md:411-414
* *Merged from:* SESS-04

#### G13: Crash evidence is lost: log truncated on relaunch, no minidump, emergency stop only unit-tested

*Session; major; effort S; confidence high.*

* **Now:** log.cpp opens the log with 'w' and no size cap. No MiniDumpWriteDump. The game's VEH crash-reports even guarded faults. The tick-death emergency stop has never run in a game.
* **Approach:** Rotate to .prev.log, keep 3, cap the size. Mod exception filter that writes a minidump into Collect logs. Scenario that forces a tick fault. Audit seh_guard coverage of the round 31-35 hooks.
* **Test:** Hidden 'fault in tick' op: session STOPPED logged, game alive 30 s later, previous log kept.
* **Evidence:** log.cpp:44-51; core_install.cpp:337; docs/coop-session.md:886; memory note game-veh-vs-mod-seh
* *Merged from:* SESS-21

#### G14: CPU, frame-time and memory cost of all sync systems unmeasured

*Session; major; effort S; confidence high.*

* **Now:** No per-subsystem tick timing. Hidden runs use low graphics on an RTX 5080. A weaker PC or a leak over a 2-hour session would go unnoticed.
* **Approach:** QPC buckets per subsystem in sync::Tick, a '[perf]' line every 10 s, values in Status and the JSON. A 60-min soak scenario at a camp in rain with textures on.
* **Test:** Soak gate: tick p99 under 2 ms, working set growth under 100 MB/h. One real session on a mid-range PC.
* **Evidence:** dllmain.cpp:150-200; enemy_census.cpp:928, 1057; docs/hidden-testing.md:443-448
* *Merged from:* SESS-20

#### G16: The PlayStation pad (your DualSense Edge) bypasses the mod's input blocks, and the F9 menu is keyboard-only

*Session; major; effort M; confidence high.*

* **Now:** Wait, hold and carry blocks filter XInput, keyboard and mouse only. scePad/HID pads reach the game: she can move during a cutscene hold, and X can press RideOff. ImGui has only NavEnableKeyboard, so a pad-only guest cannot accept 'Teleport to host' or Leave.
* **Approach:** Zero buttons and sticks at the game's input manager (kInputMgr 0x147BE6330, device-neutral; already used by ride_together) while a hold or carry is active. Feed ImGui gamepad nav from the same state. Pad chord to open a co-op radial.
* **Test:** Test op injecting pad state during a hold. Local test with the DualSense Edge during a cutscene hold and a ride: Sam does not move, and the menu works by pad.
* **Evidence:** overlay_input.cpp:20-35, 155-175; overlay.cpp:233; ride_together.cpp:278-283; docs/debug-menu.md:265-266; docs/real-partner-body.md 24.11
* *Merged from:* SESS-18, UI-24 (pad part)

#### G21: Off-by-default and probe-only features need a ship/kill decision before real players

*Session; major; effort M; confidence high.*

* **Now:** Off by default: story_guest_lock, enemy_hits_lethal (open world), boss_hits_lethal, friendly fire, shots_bt_drop, bt_crystals, bt_sky, boss_puppet_life_line, vehicle_real_native, the Higgs mirror, story_movie (hangs). Meanwhile the K1/F1/C1/R2 stealth-breaking levers are ON at your request.
* **Approach:** A decision table with one row per key: ship ON, ship OFF with a launcher checkbox, or delete. Record it in coop-session.md. Each flip to ON gets one targeted scenario.
* **Test:** Per-flip lean scenario, for example the story_guest_lock refusal run.
* **Evidence:** config.hpp:163, 275, 280, 326, 331, 461, 581, 583, 690, 697; docs/enemy-sync.md:2563-2580
* *Merged from:* SESS-22

#### G10: A Steam transport fault or resolve timeout kills the link for the rest of the run

*Session; minor; effort M; confidence high.*

* **Now:** g_failed is latched and never cleared. Players must quit and relaunch. This is rare: Steam is required and the launcher checks for it.
* **Approach:** Tear down and re-resolve on the transport thread with backoff. Latch SEH faults per attempt. 'Steam not ready: retrying' label.
* **Test:** Unit test with the fake ABI faulting once. Hidden test op that forces SteamFailed, then connected within 60 s.
* **Evidence:** link.cpp:951-955, 1107, 1890; steam_transport.cpp:551-581; steam_transport.hpp:189
* *Merged from:* SESS-05

#### G11: In-game reasons for a link rejection are missing, and update coordination is weak

*Session; minor; effort S; confidence high.*

* **Now:** The launcher shows 'The connection was refused' with the reason, and a game-version mismatch has an in-game banner. In game, though, a mod build mismatch, bad code or busy guest shows only 'Connecting...' forever. The join code carries no version. A ds.exe patch can turn features off on one side only, and the pair silently degrades.
* **Approach:** Map RejectReason to the title label and banners. Put the mod version in the DST1 code so Join warns before launch. Add a feature-parity table (both sides' HELLO parts bits) to the In-game page and F9 Status.
* **Test:** Hidden mismatched build id and wrong secret: waitlog the label text. Unit test of join-code parsing.
* **Evidence:** coop_rules.hpp:129-159; coop_session.cpp:2133-2137; link.cpp:538-541, 1014; core_text.cpp:593-597; core_model.cpp:341-342
* *Merged from:* SESS-06, SESS-07

#### G12: Partner leave and drop notices are thin; no in-world Leave

*Session; minor; effort S; confidence high.*

* **Now:** Host banners run only while connected, so the host sees nothing when the guest leaves. On the guest, a host game exit or crash looks the same as a network drop. Correction: a host quit-to-title and a game-version mismatch ARE shown. No F9 Leave; a relaunch within 3 s gets REJECT busy.
* **Approach:** CLOSE carries a reason. Host banners '<guest> left' and '<guest> lost connection'. Guest label '<host> closed the game'. F9 'Leave co-op'.
* **Test:** Hidden variants: guest quits, then the host banner; host process exits, then the guest label within 5 s.
* **Evidence:** coop_session.cpp:2131-2228; link.cpp:956-964; link_session.hpp:45
* *Merged from:* SESS-08, UI-31

#### G15: Link diagnostics: no loss, jitter or bandwidth; 'connecting' never escalates

*Session; minor; effort S; confidence high.*

* **Now:** Status shows RTT, rx, tx, route and reason only. rel_retransmits is computed but not shown. The launcher card says 'a few seconds' forever.
* **Approach:** Add loss %, jitter, retransmits per second and per-channel KB/s to status. After 60 s, a checklist card. Host notice 'a guest is trying to connect'.
* **Test:** Unit test of the status JSON. Guest started without a host for 90 s: the card escalates.
* **Evidence:** status.hpp:8-21; link.hpp:18-42; core_text.cpp:577-580; link_session.hpp:43-45
* *Merged from:* SESS-24

#### G17: Platform, overlay and install matrix untested (Steam overlay, fullscreen, HDR, GPUs, AV, non-ASCII paths, Win10, Proton, Epic store)

*Session; minor; effort M; confidence medium.*

* **Now:** HDR draws the overlay as plain UNORM (very bright). Swapchain recreation while the menu is open can fail. A fullscreen host broke a previous Local test. The binaries are unsigned. The log mangles non-ASCII text. An Epic or non-Steam DS install gets no clear 'unsupported' message.
* **Approach:** Clean-PC checklist in docs/packaging.md. HDR colour conversion. Rebuild the ImGui backend on ResizeBuffers. UTF-8 log. AV submission or signing. Launcher store detection.
* **Test:** Fresh VM or second PC run through the checklist. Two-PC matrix with the Steam overlay, alt-tab and HDR.
* **Evidence:** docs/debug-menu.md:261-278; docs/launcher.md:742-775; online_gate.cpp:200-201; core_model.cpp:336-339; hidden-testing.md:35
* *Merged from:* SESS-25, SESS-26, SESSION-ROBUSTNESS-M6

#### G18: Edge cases: several Steam accounts on the host PC, the host's read racing the game's own save rename, the title-ready time rule

*Session; minor; effort S; confidence medium.*

* **Now:** All three are unit logic only or never seen in a run. A slow first-launch title (shader build over 30 s) may receive the load too early.
* **Approach:** Wait for steam::QuerySelfId. Watch MoveFileExW for dattemp. Replace the 30 s rule with a game signal that the title page is active.
* **Test:** Hidden two-account-folder tree; a guest with a 45 s title delay.
* **Evidence:** docs/coop-session.md:257-263, 881-886
* *Merged from:* SESS-33

#### G19: No cross-feature desync digest or one-button resync

*Session; minor; effort M; confidence medium.*

* **Now:** Features heal themselves on their own (the world CHECK every 2 s, enemy RESYNC, story mismatch on load). Nothing compares the whole state or shows 'out of sync'.
* **Approach:** SYNC digest every 10 s: done_crc, episode, area, structure crc, vehicle set, boss phase, weather slot, feature bits. Guest banner. F9 Resync offers the newest save, then a teleport.
* **Test:** Forced divergence: banner within 15 s, digests equal after Resync.
* **Evidence:** world_share.hpp:14; world_share.cpp:1356-1363, 1842-1848; coop_session.cpp:1330; enemy_combat.cpp:1727-1735
* *Merged from:* SESS-19

#### G20: Late join into special host states (section, boss, cutscene, vehicle, private room)

*Session; minor; effort M; confidence medium.*

* **Now:** She gets the newest saved state, which may not contain the host's section or boss. The teleport offer lasts 90 s, is one-time and lives in F9 only. There is no landing spot next to a vehicle.
* **Approach:** After a late-join load, run FollowDecide and auto-teleport. When the host rides, seat her as passenger or place her beside the vehicle. Keep the offer until it is used, and make it pad-acceptable.
* **Test:** hostsave-late variants with the host in WW1, on a trike, in a cutscene: the guest within 20 m or in the same area within 60 s.
* **Evidence:** coop_session.cpp:112, 1844, 2183-2186; docs/coop-session.md:491-516
* *Merged from:* SESS-29

#### G22: Players cannot switch sync systems or co-op rules: the launcher regenerates session.ini on every launch

*Session; minor; effort S; confidence high.*

* **Now:** The launcher exposes only host_save, share_world, vehicle damage, gunfire, voice, sound, tags and collision. No switches for enemy sync, boss share, cut, section or story follow, story_guest_lock, voice_subtitles, story_follow_wait_s, riding, BT or Odradek. Hand edits are lost (one_shot). That also blocks the stealth workaround the docs give players.
* **Approach:** An Advanced 'Co-op systems' and 'Co-op rules' page plus a persisted 'extra ini lines' box. Show the partner's per-feature state.
* **Test:** Unit test of the writer. Launcher-ini hidden run logs '[config] story_guest_lock=1'.
* **Evidence:** launcher_model.hpp:50-108; core_model.cpp:109-171; docs/launcher.md:411-437
* *Merged from:* SESS-23, UI-SOCIAL-M4

#### G23: Host save backups have no restore path

*Session; minor; effort S; confidence high.*

* **Now:** The launcher keeps the 5 newest backups, but there is no restore button. Players must copy folders by hand.
* **Approach:** Tools > Restore a save backup, with a pre-restore backup, refused while ds.exe runs. Optional session-end summary of mod-made content in the save.
* **Test:** Launcher unit tests with the fake Env.
* **Evidence:** docs/launcher.md:55-63, 763
* *Merged from:* SESSION-ROBUSTNESS-M4

## M3: Test infrastructure: story seeds, dev cargo, census probes, playthrough plan

Size **M**. Needs: nothing.

**Goal.** Every later milestone can be proven: seeds at cargo-heavy and boss points, a sandbox dev_cargo tool, bot, carrier and cargo census actions, a correct order probe, and a per-episode playthrough plan.

**Why now.** The probes could not answer the body bag, bomb, bot, carrier, timer or death questions because seeds and census tools are missing. The story library has 5 of 10 slots used and no Episode 3-14 saves. Can run in parallel with M1 and M2.

**Deliverables**

* Story-library entries made from real Local-test play: Ep1 Order 2 after the body-bag pickup, a bomb order in progress, a timed premium order, a floating-carrier and bot unlock point (DC), and Ep 5, 9, 12 and 13 boss points
* dev_cargo op: CreateAndAddBaggageToPlayer by NameCode, sandbox-only, with an allow list
* Census actions: DSDeliveryBotGameActorUnit, DSCartGameActorUnit, world DSBaggage2 (NameCode, position), collectibles
* FillOrder fixed to pick the in-progress record, and the 25xxx record explained
* docs/playthrough-plan.md: one row per episode with seed, expected guest experience, gap ids and gate
* A 'protected' tag in Prune-TestRuns for runs that docs cite

**Exit criteria**

* Re-run of R1 and R2 on the post-pickup seed shows the body bag's case, model and attribute on both carriers
* 'story_order 0 2' at point 11 reports id 20, the same as the 'story 0' line
* dev-cargo-solo hidden run: give, drop, pick up and deliver a Normal M case at a terminal. Saves unchanged, 0 writes
* Census actions list bots and carriers in both worlds of a two-game DC seed, with match rates logged

**Risks**

* Seeds need real play time from you in the Local test
* CreateAndAddBaggageToPlayer may not create delivery cargo the terminal accepts

### Gaps in M3

#### G26: Story library has no seeds for Episodes 3-14 or cargo-heavy points

*Infrastructure; major; effort L; confidence high.*

* **Now:** 5 of 10 entries are used: Prologue Order 1, Episode 1 Order 2 (pre-pickup, per probe R1), Episode 2, Episode 2 Order 5, post-game Episode 15. Bomb orders, the post-pickup body bag, bots and carriers, and the Octopus, Quad, Titan, Whale and Amelie points cannot be reached in hidden runs. story_order 1 N helps for linear areas only.
* **Approach:** Capture saves in Local-test play with Story-Library -FromSandbox: Episode 1 Order 2 right after the body-bag pickup (first), a bomb order, a timed order, a DC bot and carrier point, and Episodes 5, 9, 12 and 13 boss approaches. Raise the library limit if needed.
* **Test:** Each seed loads and reports its episode and orders. R1 and R2 re-run on the body-bag seed.
* **Evidence:** docs/dev-tools.md story library table; build-testenv/notes-round35/map-catalogue.md section 1, 4; probe R1 point 11 (1 piece of 1.5 kg)
* *Merged from:* STORY-29, CARGO-31 (seed part)

#### G27: No cargo test path: dev_give refuses cargo, and no delivery, order or locker scenario exists

*Infrastructure; major; effort M; confidence high.*

* **Now:** give_rules excludes cargo. The 100% save carries no delivery cargo. No scenario covers delivery or drop.
* **Approach:** Sandbox-only dev_cargo by NameCode through CreateAndAddBaggageToPlayer (0x142CD6A60) or CreateBaggage at Sam's feet, with an allow list. Scenarios two-games-cargo-drop, -order-deliver and -locker. Reuse the byte-checked AddBaggageToTemporaryList and PlaceTemporaryListBaggagesAroundPlayer.
* **Test:** dev-cargo-solo: give, drop, pick up and deliver at a terminal. Saves unchanged, 0 writes.
* **Evidence:** docs/dev-tools.md:59-61; give_rules.hpp:8-12; dev_tools.cpp:85, 192-195; shot_sync.cpp:72-75
* *Merged from:* CARGO-31

#### G30: No end-to-end playthrough plan; run evidence is pruned after 3 days

*Infrastructure; major; effort L; confidence high.*

* **Now:** There are 361 scenarios, 204 of them two-games, and none plays an order's accept-carry-deliver loop. Cliff run folders have been pruned. Correction: the corpse delivery is Episode 1 Order 2 (story library ep1-order02; demo-scenes cs01 rows), not Episode 2.
* **Approach:** docs/playthrough-plan.md with one row per episode: seed, required features, expected guest experience, gap ids, gate. Run as Local-test sessions. Protect cited runs from pruning.
* **Test:** Per row: a Local test with the launcher ini. Two-PC repeats of Episode 1 Order 2, the WW1 Cliff fight and the finale.
* **Evidence:** tools/testenv/scenarios; Prune-TestRuns.ps1:26; tools/testenv/cutscenes.txt cs00/cs01 rows
* *Merged from:* SESS-32

#### G28: No census actions for bots, carriers, world cargo and collectibles; cargo actor ids differ between worlds

*Infrastructure; minor; effort M; confidence high.*

* **Now:** The probes could not answer the bot and carrier questions because no action lists them. Cargo actor counts differ between two loads of the same save (DSBaggageGameActor 1571 vs 1576, carts 18 vs 17), so actor ids cannot key a shared table.
* **Approach:** Census actions for DSDeliveryBotGameActorUnit, DSCartGameActorUnit (id, GUID, transform), world DSBaggage2 (NameCode, position, via the shot_sync baggage-manager walk) and collectibles. Match rates logged per world.
* **Test:** Two-game load of complete-100 and a DC seed: matched and unmatched counts logged.
* **Evidence:** docs/enemy-sync.md:139-148; shot_sync.cpp:72-75
* *Merged from:* CARGO-ORDERS-M06, probe suggestion 2

#### G29: story_order resolves a main Order No. to a 25xxx record instead of the in-progress one

*Infrastructure; minor; effort S; confidence high.*

* **Now:** At point 11 the in-progress record for Order 2 is main id 20, but story_order 0 2 reports id 25320. Order 5: 60 vs 25610. Order 1: 10 vs 25130. Sub orders match. Lab start, complete and fail of main orders may act on the wrong record, and any order HUD built on story_order would show main orders as not started.
* **Approach:** FillOrder prefers the record with attempt 4 or state 2, or lists all records with that Order No. Explain what the 25xxx record is. Re-check the R3 conclusions on the correct record.
* **Test:** story_load 10, 11 and 13: story_order 0 N reports the same id as 'story 0'. Repeat R3.
* **Evidence:** native/mod/story_jump.cpp:1009-1060; probe runs 20261203-204052, -204541
* *Merged from:* CRIT-04, probe item 5

## M4: Deaths, Game Over, faint and holds for both players

Size **L**. Needs: M3.

**Goal.** Any death, voidout, Game Over, Retry or faint of either player ends with both players back in the same world, near each other, within 30 s, with a notice on both screens. No soft-lock, no stale save, no minutes-long input block.

**Why now.** These are the most common failure paths in a real playthrough (Demens rounds, falls, catchers, MULE knock-outs), and today they can soft-lock the guest or block the host's story saves behind her KnotSpace state. They block a full two-player playthrough.

**Deliverables**

* Open-world DownStep: when the guest is down, run the host's waiting save or request the host's newest save, then Teleport to host. StoryLoadWhileDown armed outside sections
* Guest H_wreq on 0x14362D750: her Retry and Continue redirect to the host's newest save, then teleport. Type-2 quick-save slots removed from coop-guest after each load
* Host KnotSpace/GameOver moment as banner-only in the open world (or a grace period plus death guard), and a 'Keep playing' choice on cutscene holds
* Host Retry and repatriation measured. Guest held until the host's post-retry save, then teleported
* Faint moment plus a regroup offer after a relocation over 200 m. Faint code in the SEH1 beacon
* Partner-down and vitals line under the name tag, and host-side '<guest> is down' banners
* Real-death scenarios with enemy sync

**Exit criteria**

* Hidden: guest killed in the open world (lethal test op or 300 m dev drop): back beside the host within 30 s, the host's pending follow save not blocked, 0 writes
* Hidden: guest Game Over then Retry, right after a fresh load with no checkpoint: no stuck screen, she loads the host's newest save
* Hidden: host Knot Space while the guest walks: her position keeps changing and a banner shows, with no 'guest held' line
* Hidden: host faints at a camp: the guest gets a banner and offer and ends within 10 m of the host
* two-games-enemy-camp real host death and real guest death: the down hold works, no MULE walk-off, sync back on after the reload
* Local test: real New Game, the guest enters the Prologue at the first autosave within 1 min

**Risks**

* The Seam may not use a load at all, so a different hook point would be needed
* Swallowing the guest's Retry could confuse the Game Over UI
* A real New Game cannot be done in a hidden run

### Gaps in M4

#### G31: Guest death in the open world: the Seam has no co-op handling, and her KnotSpace blocks the host's follow saves

*Player state; blocker; effort M; confidence medium.*

* **Now:** Her down timeout, fall rescue and death guard need a linear section (rescue_rules DownStep in_section gate). In the open world she waits in her own Seam, whose way back is a load of her own save, which she does not have. StoryCapBlock lists KnotSpace, and StoryLoadWhileDown is armed only by the section DownStep, so host story saves queue behind her. Sources: lethal Demens rounds (enemy_shots_hurt=1), big falls (a 520-damage fall in your play test), crashes. Correction: DS has no drowning.
* **Approach:** Let DownStep run in open regions. While she is down: load the waiting host save, or request the host's newest save (GSTATE, OFFER reason like late join), then teleport to the host. Send a down code to the host for a banner. Optional open-world fall rescue as a setting.
* **Test:** Hidden open-world guest death (health setter 0x1427400F0 set to 0, or a 300 m dev drop): she is back beside the host within 30 s, and a fake host story change during her down loads within 25 s. 0 writes.
* **Evidence:** rescue_rules.hpp:141-211; coop_rules.hpp:372-386; scene_sync.cpp:2074-2079; config.hpp:298; ride_together.cpp:541-556; docs/coop-session.md:632-663
* *Merged from:* PS-01, PLAYER-STATE-M04, COMBAT-16, PS-25, WORLD-15 (death part)

#### G32: Guest Game Over, Retry and Continue (including mission Game Overs) are invisible to the session and may soft-lock or load a stale state

*Player state; major; effort M; confidence medium.*

* **Now:** On the guest, only the title flow, the load page, the converted load, New Game and the title load are hooked. The in-world load request 0x14362D750 is host-only. Her autosaves are refused and every load except (-2,5) clears the checkpoint record, so a Retry right after a load may do nothing (stuck Game Over), or reach a title load that the gate blocks. Type-2 quick saves are not refused and land in coop-guest. Mission Game Overs from her own copy (broken body bag, nuke timer, 00550 gas, Heartman timeup) take the same path. World counters, teleport and story verify are not re-run.
* **Approach:** Install H_wreq on the guest. Swallow her Retry and Continue, request the host's newest save, then teleport. Remove her non-host slots after each load (file side) or find a safe type-2 refusal bit. Also confirm whether the pause-menu Load is already blocked by H_decide.
* **Test:** Hidden: guest Game Over after a fresh load with no checkpoint (dev catcher or forced GameOver), then her Retry. Gate: '[coop] guest: in-world load request -> host's newest save #N', no stuck screen, world counter moved on both, teleport line.
* **Evidence:** coop_session.cpp:532-583, 611-632, 2336-2349; docs/coop-session.md:61-64, 148-170, 870-875; bt_sync.cpp:1051-1095
* *Merged from:* PS-02, PLAYER-STATE-M05, SESSION-ROBUSTNESS-M5, SESS-09, STORY-09, STORY-30, PS-24, SESS-10, UI-SOCIAL-M2, SESS-17 (in-world Load)

#### G33: Holds block the guest's input for up to 10 min while her world keeps running (host Knot Space or Game Over, unfollowed host cutscenes)

*Player state; major; effort S; confidence high.*

* **Now:** SectionHold returns hold for the host's GameOver or KnotSpace moment before any section rule, in the open world too. A host cutscene the guest cannot follow holds her with block_input. Her game is not paused: replayed rounds, BTs and timefall can hurt her while she cannot move, and she may be held while driving.
* **Approach:** Open world: banner only for KnotSpace and GameOver, or a grace period that holds only when she is not alerted or riding, with the death guard and ride shield while held. A 'Keep playing' choice and an elapsed timer on cutscene holds. Show the host's subtitles (G48).
* **Test:** Unit test of SectionHold for an open-world host KnotSpace. Hidden: host down while the guest walks by pad script: her position keeps changing and there is no 'guest held' line.
* **Evidence:** scene_rules.hpp:1284-1313, 1398-1405; scene_sync.cpp:808, 2131, 2205; coop_session.cpp:2239-2240; config.hpp:298
* *Merged from:* PLAYER-STATE-M02, UI-SOCIAL-M3

#### G34: Host Retry and repatriation: the guest is sent to the newest autosave, not the host's checkpoint, and the real path is unmeasured

*Player state; major; effort M; confidence medium.*

* **Now:** Correction: the guest DOES get '<host> is in Knot Space' and Game Over banners plus a hold. The host's Retry is followed approximately with the newest autosave, which may predate the order, so her cargo and timer state differ. Whether a non-voidout repatriation is a load at all has never run.
* **Approach:** Measure with a real host death. Hold the guest until the host's post-retry save and offer that one, or teleport her to the host's post-retry pose and mark her mission state stale. A distinct 'repatriation' reason.
* **Test:** Story point 11 with the host in Order 2: story_order 4 fail, then coop_session 7. Gate: guest within 20 m of the host, story tag matches after the first host save.
* **Evidence:** docs/coop-session.md:61-63, 248-252, 870-875; scene_rules.hpp:883-905; docs/real-partner-body.md:4646
* *Merged from:* PS-03, STORY-MISSIONS-M3, SESS-16 (retry part)

#### G35: A faint (knocked out by MULEs) moves the player about 2 km away with no follow and no notice

*Player state; major; effort M; confidence medium.*

* **Now:** Faint (gs bit 14) is not a scene moment, so there is no banner either way, and the beacon down code is never a faint. The game teleports the fainted player away; the other is left at the camp with mirrors released as 'host far'. Relayed PHIT melee may faint the guest.
* **Approach:** Faint as a banner moment. After the faint ends with a jump over 200 m, a one-time regroup offer or an automatic guest teleport. Faint code 3 in SEH1 byte 22.
* **Test:** Hidden camp run with a forced host faint: banner, position jump in the log, guest within 10 m after the offer.
* **Evidence:** docs/enemy-sync.md:868-873; scene_rules.hpp:883-892; enemy_rules.hpp:1656-1670; coop_rules.hpp:356
* *Merged from:* PLAYER-STATE-M01, PS-14 (faint part)

#### G37: A real player death in combat with enemy sync has never run

*Combat & bosses; major; effort S; confidence high.*

* **Now:** The down hold and the 'MULEs walk off when the host dies' fix were proven only with the enemy_sync 9 fake. Unknown: whether sync comes back cleanly after the host's Game Over reload, and what happens to camps she owns while she is down.
* **Approach:** Scenario steps that kill each player for real during a camp fight in a sandbox.
* **Test:** two-games-enemy-camp variants A (host dies, retries) and B (guest dies while owning the camp): hold works, sync back on, no walk-off, no stuck KnotSpace.
* **Evidence:** docs/enemy-sync.md:1640, 1921, 2337-2342; docs/coop-session.md:61-63
* *Merged from:* COMBAT-REMAINING-M3

#### G39: Starting from New Game and the Prologue is unproven

*Player state; major; effort M; confidence medium.*

* **Now:** The guest waits at the title for the host's first autosave. That path was proven only with an existing slot standing in (op 9). Hidden runs stop at HDR Settings, and the Prologue's long no-save stretch could keep her at the title for a long time.
* **Approach:** Local test first. If the wait is long, show an ETA banner and let her watch the host's catalogued cutscenes from the title wait.
* **Test:** Local test New Game with both games: the guest is in the world within 1 min of the first autosave.
* **Evidence:** docs/coop-session.md:245-247, 876-879
* *Merged from:* SESS-16 (New Game part)

#### G36: No partner status: health, blood, stamina, BB, cargo condition, battery, down

*UI & social; minor; effort S; confidence high.*

* **Now:** Name tags carry a name only (STN1). The host gets nothing when the guest is down, only a voidout toast. The guest gets host GameOver and KnotSpace banners only.
* **Approach:** A 1 Hz vitals block on STN1 with a capability bit: health, blood, stamina, skeleton and vehicle battery, boots, down code. A bar under the tag and banners '<partner> is down / in the Seam / back'. Display only.
* **Test:** Codec unit test. Hidden: damage op on the guest, the host status shows the change, a fake down shows the banner.
* **Evidence:** nametags.cpp; pose_wire.hpp; link.hpp:30, 67-70; bt_sync.cpp:1085-1095; scene_sync.cpp:2130-2131
* *Merged from:* PS-04, UI-26, EQ-31, PS-20 (display)

#### G38: Voidouts are a blast on the other screen only; craters are never shared

*Player state; minor; effort M; confidence medium.*

* **Now:** The blast is mirrored (bt_void=1) with a toast. The crater record is dropped (kCraterDropped) because it made a mission-progress server write. The host's crater reaches the guest only through a later save. A guest voidout's crater stays in her sandbox. No shared game-over rule.
* **Approach:** Arm story follow on a host crater-list change. After G01, consider applying the crater without its write. Decide the voidout rule with you.
* **Test:** Lab host voidout: VB on the guest, 0 writes, crater on the guest after the next follow.
* **Evidence:** bt_void_rules.hpp:32-51; config.hpp:569-581; docs/enemy-sync.md:4400-4402, 4896-4930
* *Merged from:* PS-11, BT-05, WORLD-20

## M5: Story progression and order awareness

Size **XL**. Needs: M1, M3.

**Goal.** The guest always knows what the host is doing (orders, destinations, timers, cutscene dialogue), cannot advance the story alone, and catches up quickly when the host starts or finishes a mission.

**Why now.** Today the guest follows blind between saves. She can complete main or sub orders in her sandbox and diverge, and missions the host starts never reach her. This is the backbone that mission cargo (M6) and shared deliveries (M9) build on.

**Deliverables**

* ORD1: the host's in-progress list (progress_order, progress_id, main, already read by story_state.cpp) plus destination and timer once decoded, shown on the guest as a 'Host's orders' panel
* story_guest_lock on by default with bits for main and sub, a scenario proving it, a terminal banner for the guest, and a launcher option
* Story trigger armed on a main order start (state 1->2) and on order failure, plus a 'Sync guest now' prompt or an optional host quick save
* StoryFollowBlock and StoryCapBlock extended: BossBattle, Result, riding, the terminal, radio, Onsen, HeartmanRoom, Renovation, the combat alert. A 10 s countdown before a cap load
* World-progress CRC (connection stars, prepper joins, Q-pid) arming a low-priority follow
* Guest mission-node and arrival logging, then a hold or refusal while the host leads
* Order timer census and display
* Subtitle relay (SUB1) for unfollowed cutscenes, radio and telops. Cutscene catalogue extended to main-order networks plus WW2 and Vietnam
* Summary diff after followed cutscenes
* world_anim 'loaded' mirrors on the guest (no mission event)

**Exit criteria**

* Story point 13, two games: the guest panel lists 'Order 5 (main), Order 6 (sub)' within 3 s
* Lock scenario: the guest's main and sub deliveries are refused with a banner, her done_crc is unchanged and no terminal UI hang (screenshot)
* The host accepts an order and autosaves: the guest follows and has the order active within 30 s of that save
* Unit tests for every new block bit. Story-follow-gate run: no load while riding past the cap
* An uncatalogued host cutscene: the guest overlay shows the host's subtitles

**Risks**

* A refused success call at a real terminal may hang the result UI
* No safe mission start is known, so a real mission mirror stays out of reach and only information is mirrored
* Arming follows on order starts adds more full reloads

### Gaps in M5

#### G40: The host's accepted and in-progress orders are never relayed or shown to the guest

*Story & missions; major; effort M; confidence high.*

* **Now:** Probe R2: orders accepted before the host's last offered save exist identically in her world (attempt 4, same cargo). Orders accepted after it are missing (no cargo, waypoint or scripted content) until the host completes one and saves. The host's story probe already reads progress_order, progress_id and main (up to 6), but StoryTagMsg carries none of it. The guest has no 'host is on Order N' HUD.
* **Approach:** Phase 1: ORD1 carrying the in-progress list (from story 0, not story_order, see G29) plus the carried pieces' NameCodes at 1 Hz and on change. Guest overlay panel with localized names, then destination pins through G59. Phase 2: arm a follow on order start (G42). A real mission mirror stays out of scope until a safe mission start is found.
* **Test:** Story point 13, two games: guest log and overlay show 'Order 5 (main), Order 6 (sub)' within 3 s. The host accepts an order by pad and the guest panel updates.
* **Evidence:** story_rules.hpp:95-113; scene_rules.hpp:142-146; story_state.cpp:321-326; probe R2
* *Merged from:* CARGO-01, STORY-01, UI-06, STORY-MISSIONS-M6

#### G41: The guest can accept and complete orders alone in her sandbox (lock off by default, main orders only, unproven)

*Story & missions; major; effort S; confidence high.*

* **Now:** story_guest_lock defaults to off and no scenario has proven it. Story-follow scenarios set it to 0. Even when on, it refuses only main orders (kind 1 or less, category 0). Sub orders feed done_crc, and standard orders, fabrication, lockers and bots stay sandbox-only with no warning at terminals.
* **Approach:** Scenario first, including what the terminal UI does when success returns 0. Then on by default with bits (1 main, 2 sub), written by the launcher. Banner on the guest's TerminalOperation. Refuse a main order accept by the guest.
* **Test:** Story point 11 and point 13: the guest delivers her main and sub copy, gets the refusal banner and lines, her done_crc is unchanged, the terminal screenshot shows no hang, 0 writes.
* **Evidence:** config.hpp:156-163; story_lock.cpp:23-24, 52-67, 79, 108; story_state.cpp:295-315; tools/testenv/scenarios/two-games-story-follow.txt:23; docs/coop-session.md:446-459
* *Merged from:* CARGO-03, STORY-04, WORLD-ENVIRONMENT-M4, CARGO-ORDERS-M01, UI-08

#### G42: Story follow depends on the host's next save; a mission start never arms it and nothing prompts a save

*Story & missions; major; effort L; confidence high.*

* **Now:** Only completed ids, the episode and section changes arm the follow. No save is forced. The host banner appears after 180 s. Near MULE camps the game refuses forced auto saves. A late joiner gets the newest saved state only.
* **Approach:** Arm the trigger on a main order start (state 1 to 2) and on order fail, coalesced with the 20 s minimum gap. Host 'Sync guest now' (F9 plus hotkey) that asks for the game's own save at a safe point, or an optional host quick save after done_crc changes (your decision: it breaks 'no save is ever forced'). Guest banner 'waiting for <host> to save'.
* **Test:** The host accepts an order (story_order 1, sandbox) and autosaves: the guest has the order within 30 s of that save. With the quick-save option on, the follow happens within 30 s with no manual save.
* **Evidence:** story_rules.hpp:108-112; coop_rules.hpp:197-204; config.hpp:155-170; docs/coop-session.md:404-417; docs/enemy-sync.md 13.8
* *Merged from:* STORY-03, SESS-15

#### G45: Mission steps run separately in each world; a guest ahead of the host fires arrival scripts alone; a loaded mission runs twice

*Story & missions; major; effort XL; confidence medium.*

* **Now:** No mission-fact census or wire exists. An order in the host's save runs in both worlds after a load (seen in WW1 and WW2, and the story-pack seeds), with independent objectives, NPCs and set pieces. The lock touches only order start and success, so her arrival nodes and cutscenes fire alone.
* **Approach:** Log first: hook the mission node advance (from the StartMission and CompleteMission wrappers 0x1433C9C30 / 0x1433C9C80) on the guest and count divergences. Then hold her at triggers with a banner while the host leads, or refuse the advance. Long term: a per-mission fact whitelist delta from the host.
* **Test:** ep1-order02 seed: the guest teleported to the destination ahead of the host. Log node and cutscene starts and the story crc, then repeat with the hold.
* **Evidence:** docs/coop-session.md:514-516, 574-581; story_lock.cpp; map-catalogue.md section 1
* *Merged from:* STORY-02, CARGO-ORDERS-M02, STORY-06

#### G46: Order timers and outcomes are separate per world and invisible to the partner

*Story & missions; major; effort M; confidence medium.*

* **Now:** Timed missions (00020, 00050, 00070, 00270 nuke, 00360, 00510 hourglass, 00530, 00590, 00650 [fact names from data]) count down in each world. A host fail moves no done_crc, so her copy keeps running and can fail or succeed differently.
* **Approach:** Census the host's active DSMissionEventTimer and DSCountTimer (remaining seconds, mission id) and show it in ORD1. Arm a follow on host order fail. Suppress guest timer expiry while a host mission is mirrored.
* **Test:** Timed-order seed (G26): the guest overlay matches within 1 s. Host lab fail, then the guest follows.
* **Evidence:** story_rules.hpp:108-111; ds_archive 00510 graphs; RTTI DSCountTimer
* *Merged from:* STORY-08, CARGO-10

#### G48: Only 51 of 611 cutscene networks are followable; radio calls, telops, BB flashbacks and in-field dialogue never reach the guest

*Story & missions; major; effort L; confidence high.*

* **Now:** Correction: for an uncatalogued cutscene the guest is HELD behind a banner, not left playing. She sees nothing. Mission radio and telops run only on the host. Boss cutscenes are deliberately never followed. BB flashbacks (bit 51) are not shared. The WW2 and Vietnam cutscenes are missing from demo-scenes.txt.
* **Approach:** SUB1 subtitle relay through partner_voice's subtitle hook (text resource id plus speaker), shown as a 'Host's story' box during holds. Extend the catalogue to every main-order network (a generator from cutscenes.txt, verified per entry). Catalogue the radio calls later.
* **Test:** Uncatalogued host cutscene: guest overlay shows the lines and '[sub] rx n'. One newly catalogued scene followed within 2 s.
* **Evidence:** tools/testenv/demo-scenes.txt (51 rows); cutscenes.txt (611 rows); partner_voice.cpp:44-48; docs/coop-session.md:535-541, 567-573; map-catalogue.md R2/R3
* *Merged from:* STORY-15, UI-22, STORY-18

#### G43: After 120 s the story-follow cap loads into boss fights, the result screen, terminals, rides, radio calls, the private room or a fight

*Story & missions; minor; effort S; confidence high.*

* **Now:** StoryFollowBlock lacks bits 4, 21, 23, 24, 25, 27, 30 and any combat alert. StoryCapBlock ignores TerminalOperation, PauseMenu, PrivateRoom, HandcuffDevice, BossBattle, Result and riding. After story_follow_wait_s the full reload cuts in, and her vitals are reset to the host's mid-fight.
* **Approach:** Add the missing bits plus an 'alerted or in camp combat' reason. Put BossBattle, AfterBeatBoss, Result, the terminal and riding in the never-cut set, or show a 10 s countdown banner before a cap load.
* **Test:** Unit test per bit. story-follow-gate with story_follow_wait_s=10 while riding or in a terminal: no load until she leaves.
* **Evidence:** coop_rules.hpp:348-396; game_actions.hpp:208, 216-221; config.hpp:157-162
* *Merged from:* STORY-MISSIONS-M4, UI-19, PS-12, PS-17 (cap part)

#### G44: Standard orders, connection stars, prepper joins and chiral network coverage do not arm story follow

*Story & missions; minor; effort M; confidence medium.*

* **Now:** done_crc folds main and sub resources of kind 0-1 (main 60, sub 37). Standard orders are not in that list [inferred]. Connections made through numbered orders do move it. Host progress made only through standard orders reaches the guest at the next main or sub completion, or at a section or load. Her PCC may refuse at sites the host just connected.
* **Approach:** A 'world progress' CRC (delivery-point levels, prepper facts, Q-pid areas) that arms a low-priority follow with a larger minimum gap.
* **Test:** complete-100: the host completes a standard order, done_crc is checked, the progress CRC arms the follow, levels match after the follow.
* **Evidence:** story_state.cpp:41-44, 292-341; docs/dev-tools.md:116-131; probe R3
* *Merged from:* CARGO-05, WORLD-03 (step 1), STORY-13, WORLD-04

#### G47: Followed cutscenes drive the guest's own copy of the mission graph (next orders, granted items, writes)

*Story & missions; minor; effort M; confidence medium.*

* **Now:** cut_follow sets the host's play fact in her sandbox. Her graph may continue past the scene, start sub orders, grant items such as the Q-pid, cuffs or Odradek upgrades, or build writes. All unverified.
* **Approach:** Summary and inventory diff before and after each followed scene. If it moves, extend the lock to all categories for 30 s after a followed scene.
* **Test:** two-games-cutscene-follow-mission with the diff: progress and done_crc unchanged after 30 s, 0 writes.
* **Evidence:** docs/coop-session.md:545-548, 560-566; docs/real-partner-body.md:8565-8581
* *Merged from:* STORY-MISSIONS-M5, CARGO-32

#### G49: Build orders: world_anim=645 fires the mission event in both worlds; material drops into construction areas are not shared

*Story & missions; minor; effort S; confidence medium.*

* **Now:** Partly synced: a guest build becomes a GBUILD, and the host's 645 creation completes the host's 'build X' order (wanted). A host build mirrored on the guest with 645 may complete her copy of the order, or write online. Guest material drop-offs into a construction area stay local. world_anim=bits is not built.
* **Approach:** Keep 645 on the host and use 'loaded' (+0x644, no event or stats) for mirrors on the guest. Material drop as a host-side donation event later (G67).
* **Test:** Build-tutorial seed: the host builds, and the guest log shows no mission event and no writes.
* **Evidence:** docs/world-sync.md:28, 49, 573-574, 602-603
* *Merged from:* CARGO-ORDERS-M03, STORY-11, WORLD-ENVIRONMENT-M3 (645 part)

## M6: Mission-specific cargo: no duplicates, drawn correctly, host-owned

Size **L**. Needs: M3, M5.

**Goal.** Story cargo (the Episode 1 Order 2 body bag, bombs and the nuke, living cargo and carried NPCs, delicate and special cases) exists once, carried by the host, drawn on his partner body for the guest, with no second timer or necrosis in her world.

**Why now.** You flagged this. Every load currently gives the guest a working duplicate of the host's mission cargo, which can resolve, explode or deliver on its own. That breaks story missions from Episode 1 on.

**Deliverables**

* After a guest load, a carrier walk with a pure rule header (cargo_rules style, unit-tested) that strips or locks order cargo (attribute 0 plus a mission link, not equipment), together with the lock from M5, and a banner
* Body bag, BombBarrel and living cargo drawn on the partner with the exact baggage-model path. Case 13 (Delicate) mapped
* The host's bomb timer and disposal relayed in ORD1
* Cargo life and coating bytes in STC1
* An Episode 1 Order 2 incinerator place entry in places.txt (the East incinerator; only incinerator-lkc, area 200, exists today)

**Exit criteria**

* Post-pickup Episode 1 Order 2 seed, two games: the guest carrier census shows no body bag, the host's guest-side screenshot shows the bag on the host, the host incinerates, the guest follows and both read Order 2 done, no 'crater record added', 0 writes
* Bomb seed: the guest has no bomb after the load, sees the barrel and timer, the host disposes of it in tar, and the guest gets the 'disposed' notice
* Control run with stripping off shows the duplicate (proves the rule is what acts)

**Risks**

* Stripping cargo from her copy of an in-progress order may fail or abort that order in her world
* The body bag and Mama may be entities, not DSBaggage2
* Order numbers of bomb and living-cargo orders are unverified in repo tables

### Gaps in M6

#### G50: The guest spawns with a duplicate of everything the host carries, mission cargo included, at every load

*Mission cargo; major; effort M; confidence high.*

* **Now:** Probe R2: identical carriers after a follow (9 pieces, the same NameCodes). Her copies of order cargo are real in her world. She can deliver them (lock off), drop them, lose them, or have them time out. Nothing strips or marks them, and nothing tells her the cargo menu is a copy.
* **Approach:** After every guest load, walk her carrier (partner_gear ReadItems: +0x3A attribute, +0x3B case, +0x3E volume) with a pure unit-tested rule: attribute 0 plus a mission link means order cargo. Strip it with DeleteBaggage, or lock it. Only together with G41, and test what her in-progress order does without cargo. Banner: 'The host carries the order cargo'.
* **Test:** Post-pickup ep1-order02 seed: her census shows the order pieces stripped and equipment kept, cargo-menu screenshot. Control run shows the duplicate.
* **Evidence:** docs/coop-session.md:55-60; bt_tar_rules.hpp:163-199; shot_sync.cpp:72-75; probe R1/R2 attribute data
* *Merged from:* CARGO-02, PS-06, STORY-MISSIONS-M1, UI-07

#### G51: The Episode 1 Order 2 corpse (body bag to the incinerator) is duplicated, never drawn on the partner, and can resolve or fail alone

*Mission cargo; major; effort M; confidence medium.*

* **Now:** Episode 1 Order 2 (story library ep1-order02, manualsave11; mission 00020 per demo-scenes cs01 rows) [verified]. Carrying the body to the incinerator is [from general game knowledge]. Both players carry a body bag after a post-pickup load. partner_gear lists 'bodies: not drawn', so neither sees the other's bag. If she incinerates hers first, her world completes Order 2 alone. Whether her copy necrotizes is unknown. Probe: slot 11 is pre-pickup (1 piece of 1.5 kg), so the bag's case and model are still unknown. places.txt has only incinerator-lkc (area 200), while this order's incinerator is in the East (area 100) [general].
* **Approach:** Strip her copy after the load (G50) with the lock on (G41). Draw the host's bag with the exact baggage model (bag_model.cpp; add BodyBag to SendModel). Incineration on the host plus story follow is the whole sync. Catalogue the incineration scene if one exists. Add a place entry.
* **Test:** Post-pickup seed (G26): her bag is stripped, the guest's screenshot shows the bag on the host, the host incinerates by pad, both read Order 2 done, no crater line, 0 writes.
* **Evidence:** native/mod/partner_gear.cpp:968-972; cargo_rules.hpp:46-50; docs/enemy-sync.md:3997-3999; tools/testenv/places.txt:26; tools/testenv/demo-scenes.txt cs01 rows; probe R1 point 11
* *Merged from:* CARGO-06, STORY-07 (body bag)

#### G52: Bombs and hazardous cargo (the nuke in mission 00270, BombBarrel and Danger cargo) are duplicated with their own timers

*Mission cargo; major; effort M; confidence medium.*

* **Now:** After a load she carries her own copy, whose timer runs in her world: it can explode on her back after the host disposes of his, or she disposes of hers alone. Model 22 'blx0 (bomb)' exists, but ModelFromCase never returns it, so the bomb is not drawn. The Order Nos. of bomb orders are unverified in the repo (mission 00270 facts start_nuclear_timer and is_bomb_in_tar_swamp from data). If the bomb is created on acceptance after the save, she simply lacks it.
* **Approach:** Host-only: strip after load, draw the barrel, relay the timer and disposal in ORD1. Optionally replay the explosion effect without damage.
* **Test:** Bomb-order seed (G26): she has no bomb after the load, sees the barrel and timer, the host dumps it in tar, and her log shows 'disposed'.
* **Evidence:** partner_gear.cpp:179; cargo_rules.hpp:30-43; archive scn_00270_nuclearweapon_script
* *Merged from:* CARGO-09, STORY-07 (nuke)

#### G53: Living cargo and carried NPCs (LivingThing contents, Mama in 00430, the artist in 00240) are not drawn and are duplicated

*Mission cargo; minor; effort M; confidence low.*

* **Now:** The partner shows an empty back. Her world either has her own copy or no NPC at all, and the dialogue and tiredness triggers fire only for the carrier. Which orders use LivingThing is unverified. 00430 maps to Order 46, Episode 5 [map-catalogue]; the Mama carry facts and the 00240 mapping are unverified.
* **Approach:** Find whether these are baggage or attached entities. Draw them with the exact model or a puppet body on the partner's back. Strip her copy.
* **Test:** Episode 5 seed: the guest's screenshot shows the NPC on the host.
* **Evidence:** cargo_rules.hpp:30-43; map-catalogue.md:55; RTTI DSDBBMamaComponent
* *Merged from:* CARGO-12, STORY-10

#### G54: The partner's cargo is drawn approximately; real terminal cargo never seen; Delicate (case 13) never drawn

*Mission cargo; minor; effort M; confidence high.*

* **Now:** Cutscene props are used. Models 7-9, 11-12, 14, 23-26 and 28 have no prop. Arms and hands slots (2, 3, 6, 7) are not sent. DeliveryCase accepts case 13, but ModelFromCase returns kNone for it, so delicate cargo is invisible.
* **Approach:** Move every piece to bag_model's exact-model path, map case 13, send arms and hands after a drawn run.
* **Test:** With dev_cargo (G27): real cases on the back, arms and hands, screenshots from both sides.
* **Evidence:** cargo_rules.hpp:30-71; partner_gear.cpp:160-185; docs/real-partner-body.md:3538-3541
* *Merged from:* CARGO-15, STORY-07 (drawing part)

#### G55: Cargo condition, contents rules and wear are judged separately per world and never shown on the partner

*Mission cargo; minor; effort S; confidence high.*

* **Now:** Life (+0x34) of carried pieces is already read for gates (bt_tar CargoSnap) but not sent. Contents types (Delicate, keep horizontal, Cool, timefall-sensitive) are not read. A mirrored rain spot is real timefall in the receiver's world. Whether a shot replay hits cargo is untested.
* **Approach:** Two bytes (life and coating) per STC1 cargo item, versioned. A damaged texture variant on the prop. Make bt_rain cargo wear optional. Shot replays ignore cargo.
* **Test:** Wire unit test. A dropped dev case: the guest sees its life fall.
* **Evidence:** bt_tar_rules.hpp:163-199; cargo_rules.hpp:13-16; docs/enemy-sync.md:515, 521-529, 4641-4642
* *Merged from:* CARGO-11, CARGO-27, PS-19

## M7: Navigation and regroup: fast travel, map, pings, arrival points

Size **M**. Needs: M2.

**Goal.** The players never lose each other: fast travel and region changes bring the partner along, the partner is on the map and the compass, and either player can ping a spot.

**Why now.** From the mid-game, fast travel and cross-region travel split the pair constantly. The only fix today is F9 Teleport, which a pad player cannot open. This is cheap, high-value glue for a whole playthrough.

**Deliverables**

* Host fast-travel detection (gs bit 12 end plus a jump over 500 m) leading to an automatic guest teleport. A policy for the guest's own fast travel (refuse with a banner, or announce it)
* Arrival points for open regions (the facility nearest the host), Frange 700 and nightmares 1100/1200/1400. A vehicle-pose landing beside the vehicle
* Partner marker on the guest's map (sandbox marker pool). Overlay pip on the host. Off-screen edge arrow and distance
* MKR1 shared route pins, PNG1 pings and a quick-chat wheel
* A 'partner far, not synced' indicator

**Exit criteria**

* Hidden: the host fast-travels inside one region: the guest is within 10 m within 20 s, with mirrors re-established
* Cross-region fast travel and drive-off: the guest is within 20 m within 30 s, with no 10-min hold
* Guest map screenshot shows the host marker following within 2 s. The host's real save contains no extra marker after a save and reload
* A ping at 60 m is drawn within 1 m on the partner's screen and gone after 15 s

**Risks**

* Marker writes on the host's real world must never persist
* Map projection for an overlay pip is not decoded

### Gaps in M7

#### G57: Fast travel is not followed in either direction

*World; major; effort M; confidence high.*

* **Now:** The follow keys on area only, so host fast travel inside a region never fires it. FastTravel (bit 12) counts as 'asleep', so the partner vanishes and vehicle and enemy mirrors are released as 'host far'. Cross-region fast travel is followed only as an area change, which is unproven. The guest's own fast travel is not touched and can strand her.
* **Approach:** Host: detect the end of FastTravel with a jump over 500 m and send SCN1 FAST. Guest: a banner, then an automatic Teleport to partner once the host's pose is fresh and on foot, with a 90 s fallback offer. Your rule for the guest's own fast travel: refuse with a banner, or announce it to the host.
* **Test:** two-games-fasttravel-follow on complete-100: the guest within 5 m within 20 s, mirrors re-established. A guest fast travel is refused or announced.
* **Evidence:** scene_rules.hpp:907-925; player_sync.cpp:239-246; vehicle_sync.cpp:165-167; docs/coop-session.md:67, 395; docs/debug-actions.md:2452
* *Merged from:* PLAYER-STATE-M03, STORY-MISSIONS-M7, WORLD-08, WORLD-10, SESS-17 (fast travel)

#### G58: No landing spot in open regions or next to the host's vehicle; no arrival point for Frange 700 or nightmares 1100/1200/1400

*World; major; effort M; confidence medium.*

* **Now:** The region follow lands her at the host's pose only if it is under 1 s old and on foot. Arrival points exist for 500, 510, 520 and 600 only. A host who drives off at once leaves her waiting under a hold (cap 10 min). Riding only delays the follow. Frange and the nightmares need a fresh on-foot pose, unproven. The firing-range challenge does not run on her side, and scores could be written (covered by G01).
* **Approach:** Arrival points at the facility nearest the host's last pose. A vehicle-pose landing 3 m beside the vehicle (ground snap). Arrival points for 700, 1100, 1200 and 1400 from data. For Frange, decide between 'no follow, banner' and 'follow'.
* **Test:** two-games-region-follow-ft: Central to East fast travel then drive-off: same area within 30 s, under 20 m after the snap, no hold. The host enters Frange: no stuck load.
* **Evidence:** docs/coop-session.md:485-516; story_rules.hpp:245-285; scene_rules.hpp:917-925
* *Merged from:* WORLD-09, STORY-27, STORY-23 (arrival), STORY-26, EQ-29

#### G59: The partner is not on the map or compass, there is no off-screen indicator, and route pins are not shared

*UI & social; major; effort M; confidence high.*

* **Now:** Each map shows only its own Sam. Tags are hidden on the map (HandcuffDevice is in the stop mask), fade from 150 m, are gone at 300 m, and are not drawn off-screen. The marker pool read and add are byte-checked (dev_tools) but used only by dev tools in hidden runs.
* **Approach:** Guest: a reserved sandbox user marker following the host from STP1 at 1 Hz. Host: an overlay pip, or a marker removed before every host save. Overlay edge arrow plus distance and a compass strip. MKR1 shared pins stored in the host's world, with guest pins re-applied after each load.
* **Test:** Two games 500 m apart: the guest's map screenshot shows the marker following within 2 s, the host's real save has no extra marker after a reload, an off-screen partner gives an edge arrow '800 m'.
* **Evidence:** dev_tools.cpp:1534-1793; debug_actions.cpp:493; game_actions.hpp:208; docs/real-partner-body.md 10.4/10.5
* *Merged from:* UI-01, UI-02, UI-03, WORLD-21

#### G60: No pings, quick-chat or text chat

*UI & social; major; effort M; confidence high.*

* **Now:** There is no way to point at a spot or send a message in the game. Players need Discord.
* **Approach:** PNG1 ping: camera ray plus the existing ground snap, a 3D overlay pin with distance for 15 s, and a known UI sound. A quick-chat wheel of fixed localized phrases. Optional overlay text chat.
* **Test:** Host pings a rock 60 m away: the guest draws the pin within 1 m, gone after 15 s. A ping while the map is open is queued.
* **Evidence:** grep chat/ping in native/mod: none (automation voice_ping only)
* *Merged from:* UI-04

#### G61: Players far apart run unsynced worlds with no 'too far' indication

*World; minor; effort S; confidence high.*

* **Now:** With the partner body in another region, nothing is mirrored and her enemies run their own AI. Parked vehicles are reported within 250 m only, truck follows end past 300 m, and her diverged copies snap when the host comes close.
* **Approach:** Distance on the tag. Banner '<host> is in the West: enemies and vehicles not shared'. Extend snap-and-rebind to vehicles. Long term: far camps owned by her, with outcomes carried back.
* **Test:** Region-follow with section_follow_area=0: the banner shows, and reconciliation happens within 5 s of rejoining.
* **Evidence:** docs/enemy-sync.md:769-781; vehicle_sync.cpp:165-167
* *Merged from:* WORLD-19, COMBAT-17

## M8: Guest inventory and progression

Size **L**. Needs: M6.

**Goal.** The guest keeps her own loadout (weapons, gadgets, PCC, consumables) across story-follow loads and sessions, resource payments are fair, and BB and private-room state make sense.

**Why now.** Every completed order wipes what the guest fabricated, carried and spent, so her play never counts. This must exist before shared cargo (M9) can give her lasting items.

**Deliverables**

* Snapshot her equipment before a follow load (excluding order cargo per the M6 rule), then restore with CreateAndAddBaggageToPlayer after the load, outside the dev gate for this co-op use. Later a per-guest kit file in coop-guest
* A verified remove path for consumables
* A session materials ledger or a debit on the host (your choice)
* BB stress gate (kAgitOnHost) settled, and a BB state byte for the pod look
* Private-room partner hide and an 'in private room' tag. Room exit scenario
* Player-tab Heal and time rows gated in real host_save sessions

**Exit criteria**

* Hidden: the guest dev_gives a sticky gun and 2 hematic grenades, the host follows a fake story change, and her inventory still has them while the host's order cargo is not on her
* Hidden: world-contrib-ui extended, the guest's materials after the reload equal the host's minus her session spend (if the ledger is chosen)
* Private-room run: no floating partner on the host's screen, and the tag shows

**Risks**

* Restoring weapon level GUIDs exactly
* There is no known safe remove path for consumables
* Balance choices need your input

### Gaps in M8

#### G62: The guest's loadout and gains reset to a copy of the host's Sam at every load

*Player state; major; effort M; confidence high.*

* **Now:** Weapons, gadgets, PCC charges, ammo, grenades, crystals, materials, boots wear, hot-spring and cryptobiote boosts, EX grenades from the private room, and mail read flags all revert at every story-follow load and every session. Her loadout is always the host's. CreateAndAddBaggageToPlayer is proven for equipment (dev_give run 20261125-130606), and the guest is sandboxed, so the add path is plausible.
* **Approach:** Before a follow load, snapshot her equipment (NameCodes and counts from the give_rules allow list, excluding order cargo per G50). After the load, re-apply the difference with CreateAndAddBaggageToPlayer outside the dev gate for this co-op use. Later, a per-guest kit file in coop-guest so it survives sessions, and a verified remove path for consumables.
* **Test:** Hidden: the guest dev_gives a sticky gun and 2 hematic grenades, a fake follow plus save, then she still has them (minus thrown ones). No real-save write, 0 writes.
* **Evidence:** docs/coop-session.md:55-60; docs/dev-tools.md:59; give_rules.hpp:1-12; dev_tools.cpp:85
* *Merged from:* CARGO-19, PS-05, GADGETS-BOTS-M01, UI-09, COMBAT-REMAINING-M4, PS-18, PS-20 (wear), PS-21, UI-28

#### G63: Resource duplication: the guest pays from a refilled copy of the host's materials, crystals and PCC

*Player state; minor; effort M; confidence high.*

* **Now:** Her payments and builds are applied to the host's real structures, while her stock refills from the host's save at every load. Effectively unlimited materials. A balance issue, not a broken mechanic.
* **Approach:** Your choice: accept it as a co-op bonus, or build the session ledger (debit the host's stock, or a separate guest wallet tracked by the host).
* **Test:** world-contrib-ui extended: after the reload the guest's materials equal the host's minus her spend.
* **Evidence:** docs/world-sync.md:245, 461, 584; docs/hidden-testing.md:675-686
* *Merged from:* CARGO-17, PS-07

#### G64: BB state: the mirror may stress the host's BB; story BB states and the pod look are not shared

*Player state; minor; effort S; confidence medium.*

* **Now:** kAgitOnHost=true is pending the Stage 5 gate (an unattributed 'Lou's stress level' notice was seen). Story-driven BB changes reach her only with the next follow. The partner's pod is an orange, tilted stand-in with no BB state.
* **Approach:** Run the gate and set kAgitOnHost=false if needed. A BB state byte in the vitals block (G36) for the pod look. Probe the 'BB working' field before any sync.
* **Test:** Gazer mirror scenario with a control leg. Pod look check with a stressed BB on the host.
* **Evidence:** bt_mirror_rules.hpp:35-37; docs/hidden-testing.md:2031, 2206; docs/real-partner-body.md 12.7/13.7; audio-research.md 15.7
* *Merged from:* PS-15, PS-16, CARGO-33

#### G65: Private room: what the partner sees, room exit, and room gains thrown away

*Player state; minor; effort S; confidence medium.*

* **Now:** Entry runs the bed cutscene and a load, so the partner is probably hidden on entry, but whether it stays hidden while in the room is unknown. The room-to-field path has no scenario. Rest, shower grenades and BB time are lost at her next load. The host's room resets enemy ownership.
* **Approach:** Hidden poses while PrivateRoom or DirectIntoPrivateRoom is set, plus an 'in private room' tag. A room-exit scenario for both roles. Room gains kept through G62.
* **Test:** two-games-private-room extended: no partner body on the host's screen, the tag shows, the body reappears within 1 s after exit.
* **Evidence:** coop_rules.hpp:359; docs/real-partner-body.md:6754, 33, 35.4, 43.2; player_sync.cpp:1193-1211; docs/enemy-sync.md:274, 570
* *Merged from:* PS-17, WORLD-11, UI-21

#### G66: F9 Player-tab Heal, Teleport and time of day work on the host's real save

*Player state; polish; effort S; confidence high.*

* **Now:** No sandbox gate on these rows (unlike Dev rows). The debug menu is on by default for real sessions. A guest's time change fights weather sync.
* **Approach:** Gate Heal and time to sandboxed saves in host_save sessions. Keep Teleport to partner. Disable the guest's time change while bt_weather=2 (or under G115 sync).
* **Test:** Unit test of the availability rules.
* **Evidence:** debug_actions.cpp:311-330; launcher_model.hpp:55; config.hpp:451
* *Merged from:* PS-26, SESS-31

## M9: Shared cargo and deliveries (the co-op porter loop)

Size **XL**. Needs: M5, M6, M8.

**Goal.** Two porters can carry one order together: the host holds a cargo table, the guest can pick up, hand over, drop and deliver the host's cargo, and her deliveries credit the host's save.

**Why now.** This is the core Death Stranding co-op fantasy, and it is XL. It needs the order relay (M5), no duplicates (M6) and guest inventory (M8) first.

**Deliverables**

* Host-held cargo table with host-assigned ids (actor ids differ between worlds), matched by NameCode and position
* BAG1 world-baggage census and props for dropped, thrown, spilled and lost cargo, and pick-up arbitration
* GIVE and proxy carry using CreateAndAddBaggageToPlayer on the guest. The piece returns to the host on link loss
* DLV1 delivery relay: the guest's delivery commit is detoured and the host completes the order through its success path
* Locker, postbox and MULE-post take/store refused with a banner first, then host-authoritative
* Vehicle carrier contents owned by the host. Guest load and unload become requests
* MULE theft of her proxies into the host's MULE posts
* Co-op result banner

**Exit criteria**

* Hidden: the host hands an order case to the guest, she delivers it at the terminal, the host's order completes and is saved, 0 writes, and a link drop mid-carry returns the piece
* Hidden: the host drops a case and the guest sees the prop within 1 m. A pick-up race leaves exactly one owner
* Guest standard delivery: the host's delivery count rises

**Risks**

* The delivery commit function and its terminal dependency on the local Sam are unknown
* Whether CreateAndAddBaggageToPlayer creates order cargo the terminal accepts
* There are many cargo paths (catapult, bots, vehicles, MULEs)

### Gaps in M9

#### G67: The guest's deliveries (standard, premium, lost cargo, story) never count: no delivery relay, grade, likes or connection credit

*Cargo & orders; major; effort XL; confidence high.*

* **Now:** Her deliveries complete only in her sandbox and are thrown away. The host's terminal never gets them, so two porters cannot split a workload.
* **Approach:** Host-authoritative DLV1: detour her delivery commit (the DSDeliveredBaggageArgs / MsgMissionDeliveryPointNotify path) into a request {delivery point, piece NameCode, condition}. The host validates it against the cargo table (G68/G69) and completes the order in its world (AddBaggageToDeliveryPoint 0x142CD1350 plus its success path). Her local completion is refused. Until then, refuse with a banner (G41). Guest ledger file for display.
* **Test:** Proxy piece (G69): the guest delivers, the host log shows the order completed, the host's next save has it, the guest follows. Standard order: the host's delivery count rises.
* **Evidence:** docs/coop-session.md:55-66; docs/world-sync.md:563-568; grep AddBaggageToDeliveryPoint in native/mod: none
* *Merged from:* CARGO-04, PS-08, STORY-14, SESS-14, WORLD-03 (step 2)

#### G68: Dropped, placed, thrown, spilled and lost cargo exist only in one world

*Cargo & orders; major; effort L; confidence high.*

* **Now:** A dropped piece is invisible to the partner. Cargo swept by a river or spilled in a fall vanishes from her drawn back and appears nowhere on the host. Cargo dropped before a save can be picked up twice. Lost cargo found in one world stays in the other. Actor ids differ between worlds.
* **Approach:** Phase 1: a BAG1 census of world DSBaggage2 near each player (NameCode, model, transform), drawn as collision-off props. Phase 2: a host-held table with session ids and GBUILD-style pick-up requests. Lost cargo goes in the same table.
* **Test:** The host drops a case and the guest sees the prop within 1 m. The guest drops one and the host sees it. A pick-up race leaves one owner.
* **Evidence:** docs/world-sync.md:563-568; docs/enemy-sync.md:143; shot_sync.cpp:72-75, 2434-2439
* *Merged from:* CARGO-13, PS-13, CARGO-20, WORLD-15 (cargo loss), GADGETS-BOTS-M02 (landing)

#### G69: No hand-over: players cannot give cargo, gear or PCCs to each other or carry one order together

*Cargo & orders; major; effort XL; confidence medium.*

* **Now:** Inventories are separate and hers is a copy. Correction: an inventory-add path exists (CreateAndAddBaggageToPlayer, thunk 0x142CD1440, used by dev_give with arbitrary baggage codes). world-sync.md:573 'no inventory-add path' is stale. Missing: a remove path, order-cargo identity, arbitration.
* **Approach:** Host-authoritative proxy carry: the host moves a piece into holding, the guest gets a proxy by NameCode in a pure rule table, her delivery becomes DLV1, and on link loss the host takes it back. Start with equipment and materials, then order cargo. Reuse for refused-build refunds.
* **Test:** Test op gives a proxy weapon case. ep2-order05: the host hands over an order piece, she walks it to the terminal, the host's order completes. A link drop returns it.
* **Evidence:** docs/dev-tools.md:59-61; dev_tools.cpp:85, 192-195; debug_actions.cpp:495-497; docs/world-sync.md:573
* *Merged from:* CARGO-14, UI-29

#### G71: Cargo in shared vehicles is per world (props only); loading and unloading are not shared

*Vehicles; major; effort L; confidence medium.*

* **Now:** The STM1 cargo block draws case props. No safe call puts a piece into a vehicle carrier. The same truck has different contents in each world, and her loads vanish at a reload.
* **Approach:** The host's census of the vehicle carrier is the truth. Guest load and unload become requests (proxies, G69). Her copy of the carrier is cleared after a load.
* **Test:** With dev_cargo: the host loads the shared truck, the guest drives it and sees props. Phase 2: an unload request completes the host's delivery.
* **Evidence:** docs/real-partner-body.md:3506-3514, 3538-3544; pose_wire.hpp:666-667
* *Merged from:* CARGO-22

#### G73: MULE cargo theft: the host's MULEs cannot rob the guest, and her own MULEs rob only her sandbox

*Cargo & orders; major; effort XL; confidence medium.*

* **Now:** The host's MULEs see a cargo-less stimulus body. Tackles and theft never reach her. Grabs at her body are only logged. In a camp she owns, theft goes into her disposable world.
* **Approach:** After the cargo table exists: a host MULE grab at her body steals her proxy pieces into the host's MULE post. Meanwhile, suppress the theft step in her world inside host-owned camps.
* **Test:** Camp seed, the guest carries proxy cargo, a MULE grab: the host's post lists the piece and her baggage loses it.
* **Evidence:** docs/enemy-sync.md:225, 770, 1577-1578; dist/release-notes-0.40.0.md
* *Merged from:* CARGO-28, ENEMY-04, PS-14 (theft)

#### G70: Lockers, postbox contents and MULE-post or camp loot are per world (duplicates and losses)

*Cargo & orders; minor; effort M; confidence high.*

* **Now:** Her private locker is a copy: she can take the host's stored items, and what she stores is lost. A stored-cargo list (+0x670) is never copied. MULE posts (type 20) are excluded from sync, so she can loot her copy again. The host is never harmed.
* **Approach:** Phase 1 (S): refuse guest locker and post take or store with a banner (detour the menu commit, sandbox only). Phase 2: host-authoritative lockers and posts through the cargo table.
* **Test:** complete-100: the guest opens a private locker and a camp post and gets refusal banners. The host's contents are unchanged.
* **Evidence:** docs/world-sync.md:563-568; world_rules.hpp:26, 41-50; docs/enemy-sync.md:225
* *Merged from:* CARGO-16, CARGO-ORDERS-M04, ENEMY-05

#### G72: Recycling and terminal material storage are per world

*Cargo & orders; minor; effort M; confidence medium.*

* **Now:** Guest recycling adds materials only to her terminal and is lost at the reload. Its OTGC recycle write is covered by G01.
* **Approach:** Refuse with a banner until the ledger (G63) exists, then a host RECY request.
* **Test:** complete-100: the guest recycles and gets the refusal, 0 writes.
* **Evidence:** online_gate.cpp:207-211; grep recycle in native/mod: none
* *Merged from:* CARGO-18

#### G74: No co-op credit or result summary after deliveries

*UI & social; polish; effort S; confidence high.*

* **Now:** The host's result rates only his delivery. Her help (carrying, enemies downed, structures) earns nothing visible.
* **Approach:** An RES1 summary plus a co-op banner after the host's Result (her carried cargo from the table, OUTCOME counts, W1 builds). Never write grade fields.
* **Test:** Host delivers after the guest downed 3 MULEs: both screens show the summary.
* **Evidence:** online_gate.cpp:221-229; docs/coop-session.md:55-56
* *Merged from:* CARGO-30, UI-10

## M10: Bots, carriers, vehicles and structures

Size **XL**. Needs: M9, M3.

**Goal.** Buddy and delivery bots, floating carriers, garages, catapults, roads, signs and the rule-only structures behave as one world for both players.

**Why now.** Director's Cut gadgets are used constantly from the mid-game, and today each world runs its own copy of every saved bot and carrier. They depend on the cargo table (M9) for their cargo.

**Deliverables**

* Interim: hide or freeze the guest's copies of host-owned bots and refuse guest bot dispatch with a banner
* Bots as shared units (census, VOWN owner, frozen mirror posed from a new 32-joint frame), BotRiding attached
* Floating carrier as a fourth vehicle kind (STM1 cargo, ride and hitch)
* Garage store, fabricate, repair and recycle as host requests. Parking slot census
* Battery copy at ownership hand-over
* Road completion arming follow, then a GCONTRIB relay. Sign census and mirror
* Catapult launch relay and cargo pod mirror
* dev_build runs for the catapult, jump ramp, chiral bridge, bridges and safe house. PCC refund, ladder pick-up arbitration, world_anim=bits

**Exit criteria**

* Hidden DC seed: the host calls a buddy bot and walks 50 m. The guest census shows the bot placed with p95 under 0.5 m and no bot following the wrong Sam, 0 writes
* Hidden: the guest pulls a loaded carrier 40 m and the host sees it within 0.3 m with case props
* Garage scenarios A to C: unit counts and parking slots equal in both worlds
* Six dev_build structure scenarios pass ADD, mirror, DUR, REM and a reload
* Host road completion: the guest gets the road after the follow, 0 writes

**Risks**

* Bot and carrier unit ids may not match between worlds (carts already differ, 18 vs 17)
* The highway system is not decoded
* The garage store function is not found

### Gaps in M10

#### G75: Buddy bots and delivery bots (DC) are not synced: each world runs its own copy of every saved bot

*Gadgets & bots; major; effort XL; confidence high.*

* **Now:** You guessed right: there is no bot code (only shot_wire.hpp:497 classes a bot hit as npc). A bot the host summons after his save is invisible to her. A saved follow-bot follows HER Sam in her world [inferred], so the same bot follows different players. Riding a bot shows the partner seated in mid-air. Delivery bots on a route keep running and delivering in her sandbox (any writes covered by G01). Her dispatches are thrown away. Bot cargo is duplicated.
* **Approach:** Interim: hide or freeze her copies of host-owned bots and refuse guest dispatch with a banner. Then shared units like vehicles: census DSDeliveryBotGameActorUnit by id and GUID, a VOWN owner (whoever the bot follows), frozen mirrors posed from a new 32-joint bot frame, dispatched bots on her map at 1 Hz, BotRiding attached via PartnerSeatAt, bot cargo through the cargo table.
* **Test:** DC seed (G26): the host calls a bot and walks 50 m. The guest census shows the bot with place p95 under 0.5 m and no bot following the wrong Sam. Her bot is visible to the host. 0 writes.
* **Evidence:** grep DeliveryBot in native/mod: shot_wire.hpp:497 only; docs/character-catalog.md:136, 248; vehicle_share.cpp:54-57; enemy_sync.cpp:60; docs/real-partner-body.md:4281, 4630, 4898
* *Merged from:* EQ-01, EQ-02, EQ-03, EQ-04, CARGO-25, CARGO-26

#### G76: Floating carriers: deploying, pulling, riding downhill and hitching to vehicles are not synced

*Gadgets & bots; major; effort L; confidence high.*

* **Now:** The carrier (DSHoveringCartEntity / DSCartGameActorUnit) is logged once as 'another parent type' and never sent. The partner pulls or rides nothing, and the cargo on it is invisible. Saved carriers exist in both worlds and her copy can be moved alone. Cart counts already differ (18 vs 17). A hitched carrier is missing from the vehicle copy.
* **Approach:** A fourth vehicle kind in vehicle_share and vehicle_sync: census, VOWN, follower posed at 30 Hz, the collision-off rule, STM1 cargo props, the partner placed relative to it while riding, the hitch state carrying the towing vehicle id. Prove identity matching first (G28).
* **Test:** Two games: the guest deploys and loads a carrier and pulls it 40 m, the host sees it within 0.3 m. Ride down a slope with foot offset under 0.15 m. Tow with the trike for 300 m with p95 under 0.5 m.
* **Evidence:** docs/real-partner-body.md:3049; vehicle_sync.cpp:672-681; docs/enemy-sync.md:143; partner_gear.cpp:175; give_rules.hpp:8-9, 118
* *Merged from:* EQ-05, EQ-06, EQ-07, CARGO-23

#### G80: Auto-paver roads are not shared (a road built by the host is missing for the guest; her devotes are lost)

*World; major; effort L; confidence high.*

* **Now:** Roads are not a story change, so her world keeps bare terrain until a later follow. The shared truck can drive over a road that does not exist in her world. Her paver devotes build only in her sandbox. The devote upload is ungated (G01).
* **Approach:** Phase A: the host watches Stage type 36 completion and arms a follow, with a banner. Phase B: decode the highway manager (0x147C173B0) and relay a GCONTRIB to the host, then set her copy complete with the road effect, never uploaded.
* **Test:** Unfinished-road seed: the host pays, the guest follows, the road is present, 0 writes. ride-truck along it before and after.
* **Evidence:** docs/world-sync.md:569-572, 582; online_gate.cpp:24-39, 207-210
* *Merged from:* WORLD-05, STORY-12

#### G82: Garage lifecycle: storing, the stock, fabricate, repair, recycle and the lift are unproven or unsynced

*Vehicles; major; effort M; confidence high.*

* **Now:** A guest summon is relayed. Her store removes the vehicle in her world, but the host applies a guest REM only when she owns it and is within 5 m, so it may come back. Her garage UI can show stock the host never changed. Fabricate, repair and recycle are per world. The garage-store function is not found.
* **Approach:** Find the store counterpart of 0x142D5CB20 and make guest stores a host-validated request. Fabricate, repair and recycle as requests or greyed out. A parking-slot census in the STATE join check.
* **Test:** Mountain Knot garage scenarios A to C: unit counts and parking slots equal in both worlds, no FAULT.
* **Evidence:** docs/real-partner-body.md:3716-3719, 3800-3801, 4076-4077; vehicle_wire.hpp:142-146
* *Merged from:* CRIT-01

#### G77: Cargo catapult launches and landed pods (category 15) exist only in the launcher's world

*Gadgets & bots; minor; effort L; confidence medium.*

* **Now:** The catapult structure is shared. The shell flight and the landed pod (category 15, excluded from SyncedCategory) are not. A guest launch sends sandbox cargo the host never gets.
* **Approach:** Refuse guest launches with cargo until the cargo table exists. Flight drawn as a prop along the owner's frames. Mirror the landed pod as a W1 construction point (offline bit) with host-owned contents.
* **Test:** dev_build 12: the host fires, and the guest sees the flight and a pod at the landing site.
* **Evidence:** world_rules.hpp:30, 34, 41-53; docs/debug-actions.md:2232
* *Merged from:* EQ-08, CARGO-24, WORLD-ENVIRONMENT-M2

#### G78: Catapult, jump ramp, chiral bridge, 30 m and 45 m bridges and the safe house are shared by category rule only and never built in a run

*Gadgets & bots; minor; effort S; confidence high.*

* **Now:** Probably mirrored like the proven types, but placement, printers, bridge extend, chiral bridge runtime state and jump-ramp launches with shared vehicles (airborne follower, ride kept) are unproven.
* **Approach:** dev_build runs per type and one real PCC UI build each for the DC types. A jump-ramp vehicle run. Probe DSChiralBridgeComponent state.
* **Test:** two-games-world-build-{catapult,jumpramp,chiralbridge,bridge30,bridge45,safehouse}: ADD, mirror, DUR, REM, reload, 0 writes. Jump ramp with a passenger: p95 under 1 m and the ride is not ended.
* **Evidence:** world_rules.hpp:31, 41-50, 80-83; docs/world-sync.md:578-581
* *Merged from:* EQ-09, EQ-10, EQ-11, WORLD-22

#### G79: Structure-sync leftovers: no refund for refused builds, one print at a time, ladder pick-up arbitration, evictions and decay unproven, contributor names

*Gadgets & bots; minor; effort M; confidence high.*

* **Now:** A refused GBUILD loses her PCC item, though a refund path now exists via CreateAndAddBaggageToPlayer. A partner's print blocks your own hologram for about 18 s. An unknown removal path near her body can remove the host's ladder. A double pick-up gives two items. REM evicted and decay have never run. The contributor list (+0x228) is not synced.
* **Approach:** Refund on refusal through dev_tools' add path. Mirror without the printer queue. Pick-up evidence detour plus host arbitration. Eviction and decay runs. Contributor entry in W2 STATE.
* **Test:** Refused GBUILD: PCC count unchanged. Simultaneous ladder pick-up: one item total. two-games-world-evict and -decay pass.
* **Evidence:** docs/world-sync.md:28, 519, 573-603; dev_tools.cpp:85; give_rules.hpp:81-82
* *Merged from:* EQ-22, EQ-23, WORLD-ENVIRONMENT-M3, UI-12, PS-23 (contributor part)

#### G81: Signs (the game's player-to-player messages) are not shared

*World; minor; effort M; confidence high.*

* **Now:** Signs stay in the placer's world. Possibly already dropped on the guest via RegisterNew, which is unproven.
* **Approach:** Gate check run first. Then decode the sign list (callers of 0x142D4C4B0 and the 0x5E handler) and apply the W1 census, mirror and GSIGN pattern.
* **Test:** two-games-sign-gate: 0 writes. two-games-sign-share: both worlds show both signs, kept after a reload.
* **Evidence:** docs/world-sync.md:91-98, 557-562; world_rules.hpp:295-303
* *Merged from:* WORLD-06, UI-30

#### G83: A shared vehicle's battery is not copied between worlds

*Vehicles; minor; effort M; confidence high.*

* **Now:** Each world drains or charges its own battery. On hand-over the vehicle may be empty or full when it should not be, or stop in one world only. The battery write and notify exist only in the dev repair.
* **Approach:** Apply the owner's battery (+0x898 plus CallBatteryNotify) at each VOWN grant and at 1 Hz while parked.
* **Test:** The host drains the truck to 20% and the guest takes it: her readout shows 20%. She charges, and the host reads her value.
* **Evidence:** vehicle_share.cpp:60, 310, 3064-3065, 3171-3173; docs/real-partner-body.md:3891-3899
* *Merged from:* EQ-12

#### G84: Long-trip leftovers: driving out of streaming range, persistence across a real save and reload, native lamps and sounds

*Vehicles; minor; effort M; confidence high.*

* **Now:** A vehicle out of the other world's range has no actor there and teleports back on return. No run proved a parked place survives a real host save and reload. Lamps and engine sound come from the STA1 mirror (vehicle_real_native=0).
* **Approach:** A 2 km drive-away scenario, a forced host save, a guest follow, then compare the persisted entry. Decide on vehicle_real_native after a screenshot run.
* **Test:** The guest parks 2 km away, the host saves and reloads, the guest follows: the unit is within 0.5 m in both worlds, one unit per id.
* **Evidence:** docs/real-partner-body.md:4029-4034, 4070-4084, 4609-4620
* *Merged from:* CRIT-02

#### G85: Other players' online vehicles are dropped from both worlds while vehicle sync is on

*Vehicles; minor; effort M; confidence medium.*

* **Now:** Requests with flag 0x800 are dropped on both games. Neither player finds other porters' abandoned trucks. No one is told.
* **Approach:** The host admits its own online vehicles and announces them with ADD. The guest mirrors by id and keeps dropping her own. Until then, a note in the co-op docs and the launcher.
* **Test:** Online seed with Net vehicles: the host count is unchanged, the guest mirrors each at 0.0 m, no duplicates.
* **Evidence:** docs/real-partner-body.md:3729-3730 (23.5, D2-3)
* *Merged from:* CRIT-03

## M11: Enemy combat correctness

Size **XL**. Needs: M4, M3.

**Goal.** Fights with MULEs, Demens and MULE trucks stay synced through mission spawns, pauses, saves and deaths, and the guest's non-lethal toolkit works for real.

**Why now.** The core enemy sync is shipped but rests on test triggers. Real strand and bola, melee, rams, Demens camps, mid-session spawns and pauses have never run, and actor-id keying can bind a mirror to the wrong MULE.

**Deliverables**

* Per-GUID IDTAB in the open world, a print recompute on census changes, host-only enemies logged and drawn (puppet or marker)
* Demens camp runs of the hit, camp and shots scenarios
* Real strand and bola relay, and the cause of the 22 s untie
* Melee, tackle, vehicle-ram and thrown-cargo hit capture
* Pause-aware ownership (the stop state on the pose), ownership kept across a host save
* Stealth: R1 proven, then levers K1/F1/C1 off by default if you agree. Sensor-pole POLE relay. Aural stimuli
* Hit feedback on her screen. Replay noise suppressed. Muzzle flash
* MULE truck rams, exits and player-boarded MULE trucks
* Carried-MULE state on the enemy wire
* Corpse and necrosis P5 (if lethal is chosen)

**Exit criteria**

* Hidden: dev_enemies on the host only after sync is on: no mirror binds a differing GUID
* Hidden at terrorist-camp-nw: sync on, non-lethal HIT applied, Demens rounds replayed, ownership handed over and back, 0 writes
* two-games-enemy-restrain-real: the host's MULE is tied 60 s or more by her real strand and by a dev_give bola
* The guest owns a camp and opens the map for 10 s: ownership kept, no reset
* A host MULE truck rams the guest: hit relayed

**Risks**

* Actor-id pools may collide often
* The bola's restraint is not its damage message (enemy-sync.md:1057)
* Stealth defaults were set by your explicit request

### Gaps in M11

#### G87: The all-or-nothing enemy fingerprint gate and actor-id keyed mirrors break with mission spawns and reinforcements

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** Host-only mission enemies present at world start switch ALL enemy sync off. Once sync is on the print is never recomputed, so enemies spawned mid-session (order ambushes, reinforcements, dev_enemies trucks) are never mirrored, or bind by actor id to an unrelated enemy in her world (no per-actor GUID check). Reinforcements are per world. Sections already use an id map.
* **Approach:** A per-GUID IDTAB (or the section IDMP map) in the open world. Bind only on a GUID match and log host-only ids, drawn as a puppet or marker. Recompute on census changes. Suppress the guest's reinforcement calls while synced.
* **Test:** Hidden: dev_enemies on the host only after sync is on: no binding with a differing GUID. A host order with spawns: matched GUIDs stay mirrored.
* **Evidence:** enemy_sync.cpp:5121-5167; enemy_rules.hpp:599-607, 622-679; enemy_census.cpp:795-876; docs/enemy-sync.md:143-148
* *Merged from:* ENEMY-01, COMBAT-REMAINING-M1, COMBAT-14

#### G88: Demens (terrorist) camps have never run with enemy sync

*Combat & bosses; major; effort S; confidence high.*

* **Now:** Their lethal rounds replayed on her can kill her in the open world (G31). Hits, outcomes, ownership and fire replay are unverified for them.
* **Approach:** Run the hit, camp and shots scenarios at terrorist-camp-nw and fix what differs.
* **Test:** Sync on, non-lethal HIT applied, rounds replayed, ownership round trip, 0 writes.
* **Evidence:** docs/enemy-sync.md:1089; tools/testenv/places.txt:27-28; config.hpp:298
* *Merged from:* COMBAT-REMAINING-M2

#### G90: Corpses, necrosis and incineration are per world

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** Her owned-camp kill leaves a corpse in her world and a fainted MULE on the host. The host's kill hides her mirror. A host carrying a corpse shows nothing. A host necrosis voidout reaches her as a blast only. A gazer RESET cancels her pending corpse voidout. Corpses matter only once open-world lethal is on.
* **Approach:** P5: the host decides every death, a corpse state on the wire (lying pose), carried corpse drawn on the partner (G51 path), incineration and necrosis relayed as events, never a crater on the guest.
* **Test:** Demens camp: host kill shows a corpse on the guest. Guest-owned kill shows dead on the host. Necrosis on the host gives VB only, 0 writes.
* **Evidence:** enemy_sync.cpp:3576-3580, 4450-4462; enemy_rules.hpp:634-639; docs/enemy-sync.md:225, 1577-1578, 4008-4015
* *Merged from:* ENEMY-03, CARGO-07

#### G91: Real strand and bola tie-ups on mirrors are unproven; tied MULEs get up after about 22 s

*Combat & bosses; major; effort M; confidence high.*

* **Now:** Only the test action ran. The relay and the weapon-41 fallback exist, but the bola's restraint is not its damage message (0x102 as damage never restrains), so whether a real bola produces a HIT at all is unknown. The untie at about 22 s is unexplained.
* **Approach:** Real-input strand and a dev_give bola with logging. Fix the bytes. Mirror the untie authoritatively from the host, or re-apply.
* **Test:** two-games-enemy-restrain-real: the host MULE is tied 60 s or more by her real strand and by her bola, with native evidence.
* **Evidence:** docs/enemy-sync.md:1049-1057, 1658-1694, 1744-1755, 2324-2350; enemy_rules.hpp:1511-1526
* *Merged from:* ENEMY-10, EQ-17, EQ-14 (relay part)

#### G92: Guest melee, tackles, vehicle rams and thrown cargo on mirrors are untested

*Combat & bosses; major; effort S; confidence medium.*

* **Now:** Her pad melee was proven only on the puppet Higgs. A ram on a frozen mirror may do nothing or apply twice.
* **Approach:** Scenario steps for pad-X melee, a roadster ram at 30 km/h and a thrown case. Fix what is dropped.
* **Test:** two-games-enemy-hit extended: HIT sent and applied, OUTCOME faint, no local damage on her copy.
* **Evidence:** docs/enemy-sync.md:1082-1084, 1571-1572, 6169-6191
* *Merged from:* COMBAT-12

#### G94: No co-op pause policy: menus, the map or a pause over 3 s hand fights back; ownership breaks on host saves and two camps

*Combat & bosses; major; effort M; confidence medium.*

* **Now:** The host's pause freezes every mirror, Cliff and the puppet on her screen. Her map or menu over 3 s hands an owned camp back. A host save resets ownership (rare: the game refuses saves near camps). Two camps at once and a link loss mid-fight are untested. F9 does not pause the game.
* **Approach:** Send the stop state in the pose. Ownership keeps its owner while that state is fresh. Optional 'pause both' via the cutscene pause mirror. Keep ownership across a save. Visible hold banners.
* **Test:** The guest owns a camp and opens the map for 10 s: owner kept. Host pause with pause-both on: 'paused by host', then resume.
* **Evidence:** docs/enemy-sync.md:1557-1583; docs/real-partner-body.md 43.2, 10.5
* *Merged from:* UI-17, SESS-30, COMBAT-15

#### G99: MULE trucks: rams on the guest, MULE exits, player-stolen MULE trucks, chases

*Vehicles; major; effort L; confidence high.*

* **Now:** Only MULE-driven host trucks are shared (V3). Rams never reach her. Chase redirect bits are off. A MULE getting out and a player in a MULE truck are not built. The follow ends past 300 m.
* **Approach:** Relay truck contacts through the partner_tackle vehicle-hit path. A boarded MULE truck becomes a shared vehicle (VOWN). Build the MULE exit as a seat verdict. Chase redirect after a gate.
* **Test:** A host MULE truck rams the guest: the hit is relayed. The guest drives a parked MULE truck and the host sees it.
* **Evidence:** docs/enemy-sync.md:2342-2345, 2667-2722; config.hpp:417-427
* *Merged from:* COMBAT-13

#### G89: The guest's lethal rounds are silently refused in the open world

*Combat & bosses; minor; effort S; confidence high.*

* **Now:** Near host-owned enemies her lethal rounds do nothing (one log line only). They are allowed in sections. Non-lethal works.
* **Approach:** Your decision on enemy_hits_lethal (it needs G90). Meanwhile, an in-game notice, or converting a lethal hit to a non-lethal stagger.
* **Test:** Lethal-on variant at a Demens camp: OUTCOME dead, a corpse on the host, 0 writes.
* **Evidence:** config.hpp:319-331; enemy_combat.cpp:1519-1522; dist/release-notes-0.48.0.md
* *Merged from:* ENEMY-02

#### G93: MULE melee relay gaps (push 0x15E, ElectricZone 0x17B, grabs, tackle 0x171, spears)

*Combat & bosses; minor; effort M; confidence high.*

* **Now:** The baton works (her health 1000 to 988 in a run). Kick and push are relayed but were never exercised. Her push, the electric rod and grabs are not relayed. The tackle path is unproven. Mode 1 logs 0 but hurts.
* **Approach:** Add the attack-select and grab sites. Relay a grab as a 'held' escape. Fix the mode 1 reading. Spears go with G101.
* **Test:** enemy-attacks extended with forced ids: '[phit] relayed' for each and her state changes.
* **Evidence:** docs/enemy-sync.md:3879-3916; config.hpp:386-392
* *Merged from:* ENEMY-08

#### G95: Stealth and detection are per player: stealth-breaking levers, sensor poles, alert zones, cargo sensing, smoke and noise

*Combat & bosses; minor; effort M; confidence medium.*

* **Now:** K1, F1, C1 and R2 are on by default but act only on single takes, which only the debug action starts (automatic hand-over is whole-camp). R1 is on and unproven. Poles and alert zones ping only the local Sam, so she walks through host-owned pole fields unseen. Whole-camp ownership covers camps near her. The partner stimulus is visual only: no aural cue and no smoke occlusion.
* **Approach:** Prove R1, then turn the levers off by default if you agree. A POLE relay to the host's camp alert. Aural stimuli for her shots and steps. Smoke via G101.
* **Test:** BEHIND setup: no turn within 10 s. The guest with cargo crosses poles: the host's camp alert rises.
* **Evidence:** config.hpp:395-425; enemy_sync.cpp:4249-4286; docs/enemy-sync.md:27, 1127-1129, 2557-2589
* *Merged from:* ENEMY-07, ENEMY-06, EQ-25, WORLD-14, CARGO-ORDERS-M05, EQ-19 (occlusion)

#### G97: The guest gets no hit feedback on mirrors (no hit marker, pain voice or stagger); only the nearest 6 are posed

*Combat & bosses; minor; effort M; confidence high.*

* **Now:** Shooting a mirror feels like shooting a statue until the OUTCOME arrives.
* **Approach:** On HITRES, play a local stagger with zero damage and the HUD marker. Raise the posed count when bandwidth allows.
* **Test:** '[enemy] hit feedback played' and a still showing the stagger.
* **Evidence:** docs/enemy-sync.md:1084-1088; config.hpp:285-295
* *Merged from:* COMBAT-11

#### G98: Bullet replay leftovers: replay noise alerts her MULEs, rounds stop on frozen mirrors, no muzzle flash, cargo and BT hits unproven

*Combat & bosses; minor; effort S; confidence high.*

* **Now:** Correction: weapon 92 was fixed in round 21 (wide attack ids). About 1 in 10 MULE rounds stops on a mirror. shots_bt_drop=0 has never run.
* **Approach:** Exclude mirrors from the ray, suppress replay AI noise, spawn a muzzle effect, run the BT-drop and cargo steps.
* **Test:** two-games-shots plus a cargo piece and a gazer in range.
* **Evidence:** shot_wire.hpp:43-56; shot_sync.cpp:1176-1178, 1565; docs/enemy-sync.md:436-447, 548-552, 851-853
* *Merged from:* COMBAT-18

#### G100: Knocked-out or tied MULEs carried as cargo are not drawn or shared

*Combat & bosses; minor; effort M; confidence medium.*

* **Now:** The host carries a MULE while her mirror stays put. Her carry stays in her world.
* **Approach:** A 'carried by host' state on the enemy frames: hide the mirror and place it at the drop. Refuse her pick-up of host-owned mirrors.
* **Test:** The host restrains and lifts a MULE: the mirror is hidden and then placed at the drop.
* **Evidence:** cargo_rules.hpp:46-71; docs/enemy-sync.md 14.7
* *Merged from:* CARGO-08

#### G96: Single-MULE take anomalies (walk-away to a fixed spot near 1650, 1092; slow notice from behind)

*Combat & bosses; polish; effort M; confidence high.*

* **Now:** Only on debug-forced single takes. Automatic whole-camp takes fought correctly in 4 of 4 runs.
* **Approach:** Probe the DSMuleCPPositionHolder. Copy the host's goal on a take.
* **Test:** Round-25 scenario: 0 of 6 walk-aways.
* **Evidence:** docs/enemy-sync.md:2530-2555, 2582-2584
* *Merged from:* ENEMY-09

## M12: Projectiles, held gadgets and BTs

Size **L**. Needs: M11.

**Goal.** Grenades, launchers, bola ropes, sticky shots, hematic and smoke grenades are seen on both screens, and BT encounters can be shared: host BTs sense the guest, scripted BT scenes and open-world catchers are visible and helpable.

**Why now.** Combat from Episode 3 is grenade- and BT-heavy, and today the partner sees nothing fly and cannot help in a catcher fight. The catcher work is also the stepping stone for the boss milestone.

**Deliverables**

* P3b throwable replay (THROW frames from the DSThrowable spawn, damage-less copy) for grenades, launchers, bola, sticky gun, smoke, hematic and decoy
* Damage-less replay of a smoke throwable on the host side, so the host's AI vision is occluded
* Held-item fallback props, maser gun classification
* Gazer stimulus for the partner body (B2)
* Host-only scripted BT fields drawn as markers or mirrors, plus a banner
* Catcher pairing (PairCatchers) and a puppet for one-sided catchers

**Exit criteria**

* two-games-grenades: lethal, electric and hematic grenades visible on the other screen. An electric grenade stuns a host MULE. A hematic kill is gone in both worlds
* bt-field-mknot-s: the guest alone in gazers, the host's gazers notice the partner, toast and hunt on both
* boss-probe-catcher run, then a two-game pair: her relayed hits lower the host catcher's life, 0 writes

**Risks**

* One spawn path for all throwables may not exist
* Gazer detection may not accept a second position

### Gaps in M12

#### G101: Throwables and projectiles are invisible on the other screen (grenades, launchers, bola rope, sticky gun, smoke, hematic grenades, decoys, thrown cargo, MULE spears)

*Combat & bosses; major; effort L; confidence high.*

* **Now:** Only bullets are replayed. Effects cross only through HITs on mirrors and bt_kill=2 (gazers die with no visible cause). Smoke and decoys work only in the thrower's world. The host's MULEs see her through her smoke.
* **Approach:** P3b: hook the DSThrowable / GrenadeEjector / bola rope / sticky bullet spawn and send THROW {type, origin, velocity, fuse}. Replay a damage-less copy (cutscene grenade props exist). Area damage only in the owner's world. A real smoke throwable on the host for her throws.
* **Test:** two-games-grenades: arcs and explosions visible, an electric grenade stuns a host MULE, a hematic kill is gone in both worlds, smoke breaks 'engaging her'.
* **Evidence:** docs/enemy-sync.md:89-90, 223, 436-440, 770, 1083; partner_gear.cpp:108-111, 857, 1659; give_rules.hpp:54-74; config.hpp:278-280
* *Merged from:* WEAPON-01, EQ-18, EQ-14 (visual), EQ-15, EQ-19 (visual), GADGETS-BOTS-M02, BT-04

#### G104: Scripted BT encounters in missions exist only on the host

*Combat & bosses; major; effort XL; confidence medium.*

* **Now:** The follow brings the area but not the mission, so mission-only fields and scripted reveals exist on the host only, and keyed fields have no match on her side. Which Prologue and Episode 1-3 fields are mission-only is unverified.
* **Approach:** Short term: show host-only gazers as marker or mirror copies plus a banner. Long term: relay scene activation facts.
* **Test:** Story points 10 and 11: the host plays the first BT encounter, both censused, markers drawn on the guest.
* **Evidence:** docs/coop-session.md:406-416, 514-516; docs/enemy-sync.md:3927; map-catalogue.md row M
* *Merged from:* BT-02

#### G105: Open-world catcher fights after a capture are not shared

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** The partner gets edges and a marker (class sent as 0). They cannot help. Her grab ends in an annihilation in her world. Pairing is designed only.
* **Approach:** S3 link-kind catcher and Quad profiles, PairCatchers, a puppet for one-sided cases, never a guest write (G01).
* **Test:** boss-probe-catcher, then a two-game pair: her hits lower the host catcher's life, 0 writes.
* **Evidence:** r35-catchers.md:9, 125-159, 208; docs/enemy-sync.md:4189, 5019ff; config.hpp:580
* *Merged from:* BT-03

#### G102: Held gadgets missing from the receiver's inventory are not drawn; the maser gun is unclassified

*Gadgets & bots; minor; effort M; confidence high.*

* **Now:** Her inventory drifts from the host's, so the partner's hands look empty. It is unknown whether maser shots go through the bullet enqueue.
* **Approach:** Stream weapon resources by GUID, or use a class fallback prop. shots_echo probe for the maser gun.
* **Test:** The guest holds a sticky gun the host lacks: a prop is drawn. Maser: the sent counter rises.
* **Evidence:** held_items.hpp:5-11; docs/real-partner-body.md:6506-6508; shot_sync.hpp:1-12
* *Merged from:* EQ-26, EQ-16

#### G103: The host's BTs do not sense the guest; the partner cannot rescue or react

*Combat & bosses; minor; effort L; confidence high.*

* **Now:** Each world runs full BT gameplay for its own Sam. Fields, weather, markers, toasts, rain, tar and kills are shared. B2 (stimulus injection) is not done.
* **Approach:** Gazer stimulus for the partner body in the host's world (as M2 did for MULEs).
* **Test:** bt-field-mknot-s: the guest alone among gazers is noticed by the host's gazers, with a toast and hunt on both.
* **Evidence:** docs/enemy-sync.md:3917-3928, 4076-4134
* *Merged from:* BT-01

## M13: Bosses and section content

Size **XL**. Needs: M12, M3.

**Goal.** Every story boss can be fought by both players (shared, linked or puppet), and section and finale content runs for the guest.

**Why now.** Titans and catchers are the next planned item. They need the BOSS-11 infrastructure, catcher pairing (M12) and new seeds (M3). Cliff and Higgs are only partly proven.

**Deliverables**

* design35b S3: S3-0 census, link profiles for the Titan, Quad and catcher, BossActors beyond Cliff and Higgs, PairCatchers, clamp-to-phase-floor
* Octopus (Order 16, m130), Quad (Order 46, m430), Whale (Order 68, m640): link or puppet, plus tar-sea mirroring
* Higgs Titan (Order 64, m610) and Amelie (Order 69, m650): a puppet Titan plus the tar sea
* Higgs story fight (Order 65, m615): puppet through phase 3 and the fistfight. A seed past m610
* Real Cliff fights to defeat in WW1/WW2/VW, hide-after-freeze, WW2 and VW cutscene rows
* War gimmick freeze and replay. Rematch arrival points. Section content for TarBelt m590, Heartman m510, DC factory m800-820, ending m660
* Guest boss bar and the boss_hits_lethal decision

**Exit criteria**

* For each boss: a hidden two-game run where the boss census sees it, the guest sees a paired copy or puppet, her hits lower its life, the host's mission completes, and 0 writes
* Real Cliff defeat in WW2 and Vietnam: her copy is sane after NotifyBeatBoss
* Higgs rematch through phase 3: never 'hidden: phase 3'

**Risks**

* Boss fights are mostly unreachable with the current order tools
* No Titan freeze lever exists
* The guest's world has no mission, so arenas may be empty

### Gaps in M13

#### G106: Boss infrastructure knows only Cliff and Higgs (no Titan or catcher link profiles, census or pairing)

*Combat & bosses; major; effort L; confidence high.*

* **Now:** Built in S2: the profile table, BST1 byte 7, kBhtMeasured, the link slot, and classes reserved (titan 3, quad 4, catcher 5, warrior 6). Not built: link rows, PairCatchers, the S3-0 census, and BossActors beyond classes 1 and 2. The rename debt is already paid (kGsPlayerDied).
* **Approach:** design35b S3 in order. Keep these classes out of the defaults until a two-game run passes.
* **Test:** S3-0 census in boss-probe-catcher and P-T1/P-T2. A catcher pair run.
* **Evidence:** boss_share_rules.hpp:169-171, 357-378; boss_rules.hpp:25, 461-466; enemy_census.cpp:999-1030; build-testenv/notes-round35/design35b.md
* *Merged from:* BOSS-11

#### G107: Story catcher bosses are not shared: Octopus (Order 16, m130, Episode 2, area 100), Quad / lion (Order 46, m430, Episode 5, bt213 area 200), Whale (Order 68, m640, Episode 12, area 100)

*Combat & bosses; major; effort XL; confidence medium.*

* **Now:** These are open-world mission bosses on the host only. The guest's world has no mission, so no boss and probably no tar flood [inferred]. She sees at most the bt_catcher marker, cannot help and is never hurt. The whale's bombs and attack paths are invisible. The Octopus and Whale have no DamageComponent, so their life lookup is unresolved. All three are unreachable with the current order tools. Order and mission numbers verified from map-catalogue rows F, G and H.
* **Approach:** Link profiles via DSCatcherBaseComponent (apply 0x142A68DA0), or a puppet stand-in posed from SBS1, plus the tar mirror (bt_tar=2) and bomb replay (G101). Seeds from G26.
* **Test:** Per boss seed: census sees it, the guest sees a pair or puppet, her hits reach it, the mission completes on the host, 0 writes.
* **Evidence:** build-testenv/notes-round35/map-catalogue.md rows F, G, H, section 4, 6; enemy_census.cpp:1003-1030; tools/testenv/scenarios/boss-probe-catcher.txt (never run)
* *Merged from:* BOSS-01, BOSS-02, BOSS-04, STORY-21

#### G108: Titan fights are not shared: Higgs part 1 Titan (Order 64, m610, Episode 9, area 400), Amelie's Beach (Order 69, m650, Episode 13, area 600)

*Combat & bosses; major; effort XL; confidence medium.*

* **Now:** Release notes: 'Not done yet: the giant catcher fights'. The guest sees no Titan or tar sea, and Amelie's beach is empty in her world (follow without mission). There is no Titan freeze lever, so only a life link is possible. The m650 cutscenes are not followed. Amelie needs story point 12 plus story_order 1 69. The m610 route has no seed. Section follow into 600 lands at the host's pose or locator_00650_knot_space_sam_position.
* **Approach:** Titan link profile (life [dmg+0x880]+0x50) or a puppet Titan posed at 2 Hz plus the tar-sea mirror. An Amelie cutscene body. Measured hits relayed. Catalogue the m650 scenes.
* **Test:** Point 12 plus order 69 plus area 600: the host's census sees the Titan, the guest's puppet is shown, her test hits apply.
* **Evidence:** map-catalogue.md rows D, I, R5; r35-amelie.md sections 0-1b; story_rules.hpp:253, 259-285; dist/release-notes-0.50.0.md
* *Merged from:* BOSS-03, BOSS-05, STORY-17 (Amelie part)

#### G109: Higgs story fight (Order 65, m615, Episode 9): the puppet is proven only on the rematch; tar phase, fistfight, gimmicks and cutscenes are missing for the guest

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** The puppet is hidden in his phase 3. The fistfight (gs bit 34) is not handled. He never shoots her (your decision). Whales, web and tar are not in her world. Fight cutscenes are never followed, and the intro run fails (cs07_00800 condition false). Her real pad punch on the puppet has not landed in a run.
* **Approach:** Keep the puppet in phase 3 with the tar mirror. Show a puppet pair during the fistfight. Optional phase 4 if you change your mind. A seed past m610.
* **Test:** Rematch through phase 3 and the fistfight: never 'hidden: phase 3', a puppet during gs 34.
* **Evidence:** boss_puppet_rules.hpp:344-364; docs/enemy-sync.md:5958-5980, 6207-6231; runs 20261203-184329/-184550 FAIL
* *Merged from:* BOSS-06

#### G110: Cliff WW1, WW2 and Vietnam (Orders 39, 54 and 67; m320, m500, m630; areas 500, 510, 520): shared only by test hits; real fight, end and cutscenes unproven

*Combat & bosses; major; effort M; confidence high.*

* **Now:** The shared Cliff passed WW1, WW2 and Vietnam hidden runs with area jumps and boss_hit. Not done: hide-after-freeze, pose blending, the 77-joint check. The WW2 and Vietnam cutscenes are not catalogued. Mission completion and exit on her side, and the tank and napalm events, are unproven. She cannot finish him (boss_hits_lethal=0).
* **Approach:** Full sandbox fight to defeat per section, the freeze-hide fix, catalogue rows, your decision on boss_hits_lethal.
* **Test:** WW2 and Vietnam: real rounds until defeat, her copy's life at 0, end cutscene followed or held, 0 writes.
* **Evidence:** docs/enemy-sync.md:5500-5508, 5697-5700, 5826-5836; map-catalogue.md rows A-C, R2/R3; config.hpp:671-702
* *Merged from:* BOSS-07, STORY-16

#### G111: War-section gimmicks run separately per world (airplanes, shell launchers, fixed guns, mortars, napalm, towers); wave soldiers spawn 20-60 m apart

*Combat & bosses; minor; effort L; confidence medium.*

* **Now:** Only soldiers are mirrored. About 1 in 4 enters more than 20 m off. The gimmicks target their own Sam and hurt her locally.
* **Approach:** Census gimmicks in sections, freeze her copies, replay the host's shells (G101).
* **Test:** WW1: her launchers fire 0 times and the host's shells are replayed.
* **Evidence:** map-catalogue.md row A census; enemy_rules.hpp:629-633
* *Merged from:* BOSS-08

#### G112: Scripted story content beyond the follow: TarBelt and Annihilation (m590), Heartman's hourglass (m510), the DC factory (m800-820), the ending (m660, Order 70, Episode 14)

*Story & missions; minor; effort L; confidence low.*

* **Now:** Correction: area 1400 is nightmare 4 (the 20610 arena), not Heartman's lab. The lab is an open-world facility [general], so no section follow happens, and the 00510 hourglass and handcuff-menu logic runs per world. The factory is open world (area 100). Its cuts (Orders 78 and 79) are catalogued, but doors, the maser unlock and fights are unverified. m590's episode and boss state are unverified. The staff roll holds the guest. The ending has no catalogued rows.
* **Approach:** Catalogue the cuts. Mirror the hourglass and factory door state. Re-enable the guest's handcuff menu after Heartman's lab. A forced follow at the post-game return.
* **Test:** Seeds per point (G26): the guest gets cuts or banners, doors open within 2 s, she lands in post-game.
* **Evidence:** scene_rules.hpp:113-117, 707-710; story_rules.hpp:209; tools/testenv/demo-scenes.txt (Orders 78/79, no Order 70); coop_rules.hpp:356, 380
* *Merged from:* STORY-19, STORY-20, STORY-24, STORY-22

#### G113: DC rematches and Frange VR combat are not synced (except the Higgs rematch puppet)

*Combat & bosses; minor; effort L; confidence low.*

* **Now:** Cliff rematches are shared only if both worlds spawn him. Catcher and Titan rematches have nothing. Enemy sync deliberately excludes 700, 1100, 1200 and 1400. Ranking writes are covered by G01.
* **Approach:** Reuse the per-class profiles. Arrival points (G58). A Frange spectator banner.
* **Test:** Story point 14: each rematch, the guest follows, both censused.
* **Evidence:** enemy_rules.hpp:622-625; map-catalogue.md rows K, M; docs/coop-session.md:515-516
* *Merged from:* BOSS-09, STORY-23 (rematch part)

#### G114: The guest has no boss UI and cannot land a killing blow

*Combat & bosses; polish; effort S; confidence high.*

* **Now:** boss_hits_lethal=0 and boss_puppet_life_line=0, both by your choice. If the host goes down the fight stalls.
* **Approach:** Prove boss_hits_lethal=1 in a sandbox (the host applies the final hit). Revisit the bar with you.
* **Test:** WW1 with lethal on: her hits take Cliff to 0, the host's mission completes, the guest gets no BeatBoss.
* **Evidence:** config.hpp:687-697; docs/enemy-sync.md:6220-6222
* *Merged from:* BOSS-10

## M14: World presentation, UI and social polish

Size **L**. Needs: M7.

**Goal.** The worlds look and sound the same (time, weather, pickups, music, lifts), and the social layer feels like a co-op game (likes, subtitles, partner activity, invites, settings).

**Why now.** These items do not block a playthrough but are what players notice once everything works. Many are S effort and can be picked up between larger milestones.

**Deliverables**

* Host-authoritative clock sync
* Scripted weather probe and relay
* Collectible pickup table (memory chips, crystals, cryptobiotes)
* Music cue relay, optional 'listen together'
* Facility lift and gate state, and the partner hidden on lowered lifts
* Partner activity on the tag, photo-mode gating, weapon selector gating
* Partner-to-partner likes (presentation only), contributor names
* Partner subtitles option, localization string table, CJK fonts
* Difficulty mismatch warning
* Rankings, racing and firing-range co-op rules
* Steam invite and rich presence, code pinning, UDP encryption for the save transfer
* Odradek scan marks, gadget looks, duplicate-NPC guard

**Exit criteria**

* two-games-time-sync: guest within 0.05 h of the host within 5 s
* The host collects a crystal and it is gone in the guest's world within 1 s
* The terminal lift with the host on it: no body under the floor on the guest's screen
* Steam 'Join Game' starts the guest's launcher Join with the code (real two-PC)

**Risks**

* Many items need RE of systems not yet decoded (music, map icons, lifts)

### Gaps in M14

#### G86: Odradek scan marks are not shared (only the wave is)

*Gadgets & bots; minor; effort M; confidence medium.*

* **Now:** Each player sees only their own terrain, cargo and BT marks.
* **Approach:** Send the result marks with SOD1 and draw them as overlay marks for the scan duration.
* **Test:** The host scans: the guest's screenshot shows the marks within 1 s.
* **Evidence:** docs/enemy-sync.md:3789 (19.1)
* *Merged from:* EQ-24, UI-27

#### G115: Time of day is not synced

*World; minor; effort S; confidence high.*

* **Now:** Each clock runs from its own load, so skies differ. Mission time sets reach her only by save. A sandboxed guest can set her own time.
* **Approach:** The host sends {hours, day, cycle} every 5 s (piggybacked on WXBEAT). The guest applies SetTimeOfDay when drift exceeds 2 game-minutes, outside cutscenes. Refuse her own set while linked.
* **Test:** two-games-time-sync: within 0.05 h within 5 s, plus a 10-min drift soak.
* **Evidence:** game_actions.cpp:40, 410-413, 768-792; debug_actions.cpp:150-152, 328
* *Merged from:* WORLD-01

#### G116: Scripted mission weather may not be in the WX rows (for example weather_after_whale_battle)

*World; minor; effort M; confidence medium.*

* **Now:** WX copies forecast rows only when the slot and mask are equal. Forced weather events probably run on the host only.
* **Approach:** Probe whether forced events change the eff rows. If not, relay the event GUID and offset and replay it on the guest.
* **Test:** Solo probe then bt-weather with the seed: raw rain equal at both Sams.
* **Evidence:** bt_wx.hpp:1-21; bt_rules.hpp:1501-1557; map-catalogue.md:46
* *Merged from:* WORLD-02

#### G117: Collectibles and pickups (memory chips, crystals, cryptobiotes, material caches, supplies) are consumed per world

*World; minor; effort L; confidence high.*

* **Now:** Items the host took stay on her map. Her pickups are lost. Memory chips she finds never reach the host's collection.
* **Approach:** A pickup table (bt_kill-style): the host reports collected ids and the guest hides them. Her pickups become requests the host collects. A banner first if no grant path exists.
* **Test:** Crystal cluster: the host takes one and it is gone for the guest within 1 s. A guest pickup gives the host +n, 0 writes.
* **Evidence:** config.hpp:571-581; dev_tools.cpp:41, 158-159; docs/coop-session.md:55-60
* *Merged from:* WORLD-12, WORLD-13, CARGO-29

#### G121: Facility lifts, gates and doors react only to the local Sam

*World; minor; effort M; confidence medium.*

* **Now:** The host riding the terminal lift sinks through the floor or hovers on her screen. Gates are open in one world only. It happens many times per session.
* **Approach:** A 'partner at the terminal lift' state: hide or fade the body and tag it. Keep facility gates open while the partner is inside the gate volume.
* **Test:** The host on the Capital Knot lift: the guest's screenshots show no body below ground.
* **Evidence:** No lift or gate code in native/mod; docs/real-partner-body.md:3008
* *Merged from:* CRIT-05

#### G122: Partner activity is not shown (menu, terminal, paused, map); tags stay over the weapon selector; photo mode untested

*UI & social; minor; effort S; confidence high.*

* **Now:** A frozen body with a normal tag. Weapon selector bit 7 is not in the stop mask. Photo mode's flag is unknown.
* **Approach:** A dominant stop-state byte, shown as a tag suffix and a banner after 30 s. Hide tags on bit 7. Find the photo-mode flag and gate the overlay.
* **Test:** The host opens the map: tag 'Host - map'. Photo mode screenshot shows no tag.
* **Evidence:** pose_wire.hpp:16-25; game_actions.hpp:208, 216-221; docs/real-partner-body.md 10.5
* *Merged from:* UI-18, UI-SOCIAL-M5, UI-20

#### G124: No partner subtitles by default, Fragile is silent, and the mod UI is English-only with no CJK glyphs

*UI & social; minor; effort M; confidence high.*

* **Now:** voice_subtitles=0 with no launcher key. A Fragile guest sends only 'muted'. Banners and the title label are English. Non-Latin names render as boxes.
* **Approach:** A launcher subtitle option with a name prefix. Text emotes for Fragile. A string table by game language. Merged game fonts. The host name in the title handshake.
* **Test:** Launcher ini voice_subtitles=1 shows '<name>: ...'. A Japanese game shows translated banners. A 'テスト' tag renders.
* **Evidence:** config.hpp:596-604; core_model.cpp:109-171; docs/real-partner-body.md 10.5; docs/coop-session.md:812-816
* *Merged from:* UI-23, UI-24 (localization part)

#### G126: Difficulty and settings are not matched between the two games

*UI & social; minor; effort S; confidence low.*

* **Now:** Each player can change difficulty. Shared fights then use different damage rules. Where difficulty is stored is unknown.
* **Approach:** Compare in HELLO, show a mismatch banner, optionally lock the guest's option.
* **Test:** The guest changes difficulty: both logs report it and the banner shows.
* **Evidence:** grep difficulty in native/mod: none; docs/coop-session.md:56-57
* *Merged from:* UI-25

#### G127: Rankings, DC racing, firing range and Bridge Link have no co-op meaning

*UI & social; minor; effort L; confidence medium.*

* **Now:** Each world races or ranks alone. Ranking, race and strand writes are covered by G01. The race reset sequence touches vehicle-share state. The partner is not in Bridge Link.
* **Approach:** After G01: a co-op race start (RCE1 countdown) with the race car as a shared vehicle and a time-compare banner. A session-only Bridge Link row in the overlay.
* **Test:** Both on the track: the same countdown within 100 ms, no guest ranking writes.
* **Evidence:** story_rules.hpp:359, 376; vehicle_share.cpp:3064-3074; RTTI DSRaceMissionResource
* *Merged from:* UI-14, STORY-25, EQ-28, UI-15, PS-23 (Bridge Link part)

#### G24: The join code is the only credential, UDP mode is unencrypted, and the raw log shows the peer IP and SteamID

*Session; polish; effort M; confidence high.*

* **Now:** Anyone with the code can take the guest slot while she is offline. The code expires per hosting session. Steam traffic is encrypted by Steam, but LAN/UDP sends the host's save readable (HMAC only).
* **Approach:** Pin the first guest SteamID per session. Encrypt channel 4 in UDP mode. Redact IDs in the raw log.
* **Test:** Unit: pinning rejects a second id. Crypto vectors.
* **Evidence:** core_model.cpp:341-342; link_session.cpp SendOn/WriteTag; link.cpp:1100
* *Merged from:* SESS-27

#### G25: Steam invite, Join Game and rich presence code exists with no callers

*UI & social; polish; effort M; confidence high.*

* **Now:** Players copy and paste the DST1 code. SetRichPresence, TakeJoinRequest and ParseJoinRequest are never called.
* **Approach:** Host: rich presence 'connect' and 'status'. Guest: handle the join request or +connect in the launcher.
* **Test:** Real two-PC: Steam Join Game opens the launcher Join with the code.
* **Evidence:** steam_owner.cpp:122, 263; steam_net_callbacks.cpp:142; steam_join_code.cpp:183, 237
* *Merged from:* SESS-28

#### G118: Music: scripted songs, BGM phases, combat music and the DC music player are per world

*World; polish; effort M; confidence medium.*

* **Now:** Mission songs and BGM run on the host. Frozen mirrors never alert, so there is no combat music for her.
* **Approach:** Relay the host's cue or phase on SCN1. Drive her combat BGM from 'engaging her'. Optional 'listen together'.
* **Test:** Scripted song on the host: the same cue posted on the guest within 1 s.
* **Evidence:** docs/audio-research.md:78; grep bgm/music in native/mod: none
* *Merged from:* WORLD-18, EQ-30

#### G119: Wildlife is simulated separately in each world

*World; polish; effort M; confidence medium.*

* **Now:** Cosmetic: different animals in different places.
* **Approach:** The mirror pattern within 60 m, if ever wanted.
* **Test:** Animal census on both near a river.
* **Evidence:** shot_wire.hpp:495-499
* *Merged from:* WORLD-16

#### G120: The partner leaves no snow trench or footprints, always looks clean and dry, and Sam's particles float on invisible bones

*World; polish; effort M; confidence medium.*

* **Now:** No partner terrain stamping and no wetness, mud, tar or blood mirroring. Rain and dust particles stay on the hidden skeleton.
* **Approach:** Find Sam's wet, dirt and tar shader variables and send them in the look block. Stamp terrain at the partner's feet. Re-parent or suppress particles.
* **Test:** Echo in rain and in snow: screenshot comparison.
* **Evidence:** docs/real-partner-body.md:794; partner_source.cpp:23-25
* *Merged from:* WORLD-17, CRIT-06

#### G123: No likes between players; the guest's likes are silently dropped

*UI & social; polish; effort M; confidence medium.*

* **Now:** Mirrored structures are 'own' in both worlds, and her sendLike is dropped (correct for safety). There is no feedback.
* **Approach:** LKE1: her like becomes a local presentation-only like on the host (counter plus Sam's ReceivedLike line). A one-time banner explaining it.
* **Test:** The guest likes the host's ladder: '[like] rx 1', counter pop, 0 writes.
* **Evidence:** online_gate.cpp:221-230; docs/world-sync.md:109-114
* *Merged from:* UI-11, PS-22, WORLD-23

#### G125: No voice chat between players

*UI & social; polish; effort L; confidence medium.*

* **Now:** voice_sync relays game lines only. Players use Discord or Steam.
* **Approach:** Document Discord and Steam voice in the launcher. A built-in option via ISteamUser voice plus a positional emitter only if wanted.
* **Test:** Two-PC only.
* **Evidence:** config.hpp:596-604; partner_voice.cpp
* *Merged from:* UI-05

#### G128: Gadget looks: exo battery and broken state, stabilizer glide, hologram device

*Gadgets & bots; polish; effort S; confidence low.*

* **Now:** The partner's skeleton always looks fully powered. The glide is pose-only. Whether a hologram decoy item exists is unverified (RTTI only).
* **Approach:** Battery and broken state in the outfit block driving the emission parts. A glide state bit plus a prop. Hologram probe first.
* **Test:** The guest drains her skeleton and the host sees a dark emission.
* **Evidence:** exo_parts.hpp:19-25; pose_wire.hpp:88-106; grep Glider/FakeHolo in native/mod: none
* *Merged from:* EQ-13, EQ-21, EQ-20

#### G129: The partner's chosen character can be a second copy of a story NPC present in gameplay

*UI & social; polish; effort S; confidence low.*

* **Now:** partner_cutscene_hide acts only in cutscenes. Two Fragiles can stand side by side in in-engine scenes.
* **Approach:** When a matching NPC is within 30 m, fall back to the porter body or a hologram.
* **Test:** A story spot with Fragile present: no two identical characters in frame.
* **Evidence:** docs/real-partner-body.md:8119; docs/character-catalog.md
* *Merged from:* CRIT-07

## Gap index by area

**Cargo & orders**

* G67 (major, M9): The guest's deliveries (standard, premium, lost cargo, story) never count: no delivery relay, grade, likes or connection credit
* G68 (major, M9): Dropped, placed, thrown, spilled and lost cargo exist only in one world
* G69 (major, M9): No hand-over: players cannot give cargo, gear or PCCs to each other or carry one order together
* G73 (major, M9): MULE cargo theft: the host's MULEs cannot rob the guest, and her own MULEs rob only her sandbox
* G70 (minor, M9): Lockers, postbox contents and MULE-post or camp loot are per world (duplicates and losses)
* G72 (minor, M9): Recycling and terminal material storage are per world

**Combat & bosses**

* G37 (major, M4): A real player death in combat with enemy sync has never run
* G87 (major, M11): The all-or-nothing enemy fingerprint gate and actor-id keyed mirrors break with mission spawns and reinforcements
* G88 (major, M11): Demens (terrorist) camps have never run with enemy sync
* G90 (major, M11): Corpses, necrosis and incineration are per world
* G91 (major, M11): Real strand and bola tie-ups on mirrors are unproven; tied MULEs get up after about 22 s
* G92 (major, M11): Guest melee, tackles, vehicle rams and thrown cargo on mirrors are untested
* G94 (major, M11): No co-op pause policy: menus, the map or a pause over 3 s hand fights back; ownership breaks on host saves and two camps
* G101 (major, M12): Throwables and projectiles are invisible on the other screen (grenades, launchers, bola rope, sticky gun, smoke, hematic grenades, decoys, thrown cargo, MULE spears)
* G104 (major, M12): Scripted BT encounters in missions exist only on the host
* G105 (major, M12): Open-world catcher fights after a capture are not shared
* G106 (major, M13): Boss infrastructure knows only Cliff and Higgs (no Titan or catcher link profiles, census or pairing)
* G107 (major, M13): Story catcher bosses are not shared: Octopus (Order 16, m130, Episode 2, area 100), Quad / lion (Order 46, m430, Episode 5, bt213 area 200), Whale (Order 68, m640, Episode 12, area 100)
* G108 (major, M13): Titan fights are not shared: Higgs part 1 Titan (Order 64, m610, Episode 9, area 400), Amelie's Beach (Order 69, m650, Episode 13, area 600)
* G109 (major, M13): Higgs story fight (Order 65, m615, Episode 9): the puppet is proven only on the rematch; tar phase, fistfight, gimmicks and cutscenes are missing for the guest
* G110 (major, M13): Cliff WW1, WW2 and Vietnam (Orders 39, 54 and 67; m320, m500, m630; areas 500, 510, 520): shared only by test hits; real fight, end and cutscenes unproven
* G89 (minor, M11): The guest's lethal rounds are silently refused in the open world
* G93 (minor, M11): MULE melee relay gaps (push 0x15E, ElectricZone 0x17B, grabs, tackle 0x171, spears)
* G95 (minor, M11): Stealth and detection are per player: stealth-breaking levers, sensor poles, alert zones, cargo sensing, smoke and noise
* G97 (minor, M11): The guest gets no hit feedback on mirrors (no hit marker, pain voice or stagger); only the nearest 6 are posed
* G98 (minor, M11): Bullet replay leftovers: replay noise alerts her MULEs, rounds stop on frozen mirrors, no muzzle flash, cargo and BT hits unproven
* G100 (minor, M11): Knocked-out or tied MULEs carried as cargo are not drawn or shared
* G103 (minor, M12): The host's BTs do not sense the guest; the partner cannot rescue or react
* G111 (minor, M13): War-section gimmicks run separately per world (airplanes, shell launchers, fixed guns, mortars, napalm, towers); wave soldiers spawn 20-60 m apart
* G113 (minor, M13): DC rematches and Frange VR combat are not synced (except the Higgs rematch puppet)
* G96 (polish, M11): Single-MULE take anomalies (walk-away to a fixed spot near 1650, 1092; slow notice from behind)
* G114 (polish, M13): The guest has no boss UI and cannot land a killing blow

**Gadgets & bots**

* G75 (major, M10): Buddy bots and delivery bots (DC) are not synced: each world runs its own copy of every saved bot
* G76 (major, M10): Floating carriers: deploying, pulling, riding downhill and hitching to vehicles are not synced
* G77 (minor, M10): Cargo catapult launches and landed pods (category 15) exist only in the launcher's world
* G78 (minor, M10): Catapult, jump ramp, chiral bridge, 30 m and 45 m bridges and the safe house are shared by category rule only and never built in a run
* G79 (minor, M10): Structure-sync leftovers: no refund for refused builds, one print at a time, ladder pick-up arbitration, evictions and decay unproven, contributor names
* G86 (minor, M14): Odradek scan marks are not shared (only the wave is)
* G102 (minor, M12): Held gadgets missing from the receiver's inventory are not drawn; the maser gun is unclassified
* G128 (polish, M14): Gadget looks: exo battery and broken state, stabilizer glide, hologram device

**Infrastructure**

* G26 (major, M3): Story library has no seeds for Episodes 3-14 or cargo-heavy points
* G27 (major, M3): No cargo test path: dev_give refuses cargo, and no delivery, order or locker scenario exists
* G30 (major, M3): No end-to-end playthrough plan; run evidence is pruned after 3 days
* G05 (minor, M1): The host's real-use gate rules never run in a game (hidden runs drop everything)
* G28 (minor, M3): No census actions for bots, carriers, world cargo and collectibles; cargo actor ids differ between worlds
* G29 (minor, M3): story_order resolves a main Order No. to a 25xxx record instead of the in-progress one

**Mission cargo**

* G50 (major, M6): The guest spawns with a duplicate of everything the host carries, mission cargo included, at every load
* G51 (major, M6): The Episode 1 Order 2 corpse (body bag to the incinerator) is duplicated, never drawn on the partner, and can resolve or fail alone
* G52 (major, M6): Bombs and hazardous cargo (the nuke in mission 00270, BombBarrel and Danger cargo) are duplicated with their own timers
* G53 (minor, M6): Living cargo and carried NPCs (LivingThing contents, Mama in 00430, the artist in 00240) are not drawn and are duplicated
* G54 (minor, M6): The partner's cargo is drawn approximately; real terminal cargo never seen; Delicate (case 13) never drawn
* G55 (minor, M6): Cargo condition, contents rules and wear are judged separately per world and never shown on the partner

**Player state**

* G31 (blocker, M4): Guest death in the open world: the Seam has no co-op handling, and her KnotSpace blocks the host's follow saves
* G32 (major, M4): Guest Game Over, Retry and Continue (including mission Game Overs) are invisible to the session and may soft-lock or load a stale state
* G33 (major, M4): Holds block the guest's input for up to 10 min while her world keeps running (host Knot Space or Game Over, unfollowed host cutscenes)
* G34 (major, M4): Host Retry and repatriation: the guest is sent to the newest autosave, not the host's checkpoint, and the real path is unmeasured
* G35 (major, M4): A faint (knocked out by MULEs) moves the player about 2 km away with no follow and no notice
* G39 (major, M4): Starting from New Game and the Prologue is unproven
* G62 (major, M8): The guest's loadout and gains reset to a copy of the host's Sam at every load
* G38 (minor, M4): Voidouts are a blast on the other screen only; craters are never shared
* G63 (minor, M8): Resource duplication: the guest pays from a refilled copy of the host's materials, crystals and PCC
* G64 (minor, M8): BB state: the mirror may stress the host's BB; story BB states and the pod look are not shared
* G65 (minor, M8): Private room: what the partner sees, room exit, and room gains thrown away
* G66 (polish, M8): F9 Player-tab Heal, Teleport and time of day work on the host's real save

**Session**

* G01 (blocker, M1): Guest's game-server writes are only logged, not dropped (mission progress, order, rankings, wasted cargo, recycle, strand, highway devote, profile)
* G06 (blocker, M2): Never played on two real PCs over Steam with two accounts
* G02 (major, M1): A guest with 'Share structures' off gets no online gate at all
* G07 (major, M2): Steam send rate and buffer never configured; no global bandwidth budget
* G08 (major, M2): Network impairment tested for vehicles only
* G09 (major, M2): After a host crash or relaunch the guest can never reconnect (a new secret on every Host)
* G13 (major, M2): Crash evidence is lost: log truncated on relaunch, no minidump, emergency stop only unit-tested
* G14 (major, M2): CPU, frame-time and memory cost of all sync systems unmeasured
* G16 (major, M2): The PlayStation pad (your DualSense Edge) bypasses the mod's input blocks, and the F9 menu is keyboard-only
* G21 (major, M2): Off-by-default and probe-only features need a ship/kill decision before real players
* G03 (minor, M1): Steam achievements and stats on the guest's account from the host's story (follow loads, sandbox completions, boss fights)
* G04 (minor, M1): The guest's game pulls its own online world (others' Net structures, signs, lost cargo) with her account
* G10 (minor, M2): A Steam transport fault or resolve timeout kills the link for the rest of the run
* G11 (minor, M2): In-game reasons for a link rejection are missing, and update coordination is weak
* G12 (minor, M2): Partner leave and drop notices are thin; no in-world Leave
* G15 (minor, M2): Link diagnostics: no loss, jitter or bandwidth; 'connecting' never escalates
* G17 (minor, M2): Platform, overlay and install matrix untested (Steam overlay, fullscreen, HDR, GPUs, AV, non-ASCII paths, Win10, Proton, Epic store)
* G18 (minor, M2): Edge cases: several Steam accounts on the host PC, the host's read racing the game's own save rename, the title-ready time rule
* G19 (minor, M2): No cross-feature desync digest or one-button resync
* G20 (minor, M2): Late join into special host states (section, boss, cutscene, vehicle, private room)
* G22 (minor, M2): Players cannot switch sync systems or co-op rules: the launcher regenerates session.ini on every launch
* G23 (minor, M2): Host save backups have no restore path
* G24 (polish, M14): The join code is the only credential, UDP mode is unencrypted, and the raw log shows the peer IP and SteamID

**Story & missions**

* G40 (major, M5): The host's accepted and in-progress orders are never relayed or shown to the guest
* G41 (major, M5): The guest can accept and complete orders alone in her sandbox (lock off by default, main orders only, unproven)
* G42 (major, M5): Story follow depends on the host's next save; a mission start never arms it and nothing prompts a save
* G45 (major, M5): Mission steps run separately in each world; a guest ahead of the host fires arrival scripts alone; a loaded mission runs twice
* G46 (major, M5): Order timers and outcomes are separate per world and invisible to the partner
* G48 (major, M5): Only 51 of 611 cutscene networks are followable; radio calls, telops, BB flashbacks and in-field dialogue never reach the guest
* G43 (minor, M5): After 120 s the story-follow cap loads into boss fights, the result screen, terminals, rides, radio calls, the private room or a fight
* G44 (minor, M5): Standard orders, connection stars, prepper joins and chiral network coverage do not arm story follow
* G47 (minor, M5): Followed cutscenes drive the guest's own copy of the mission graph (next orders, granted items, writes)
* G49 (minor, M5): Build orders: world_anim=645 fires the mission event in both worlds; material drops into construction areas are not shared
* G112 (minor, M13): Scripted story content beyond the follow: TarBelt and Annihilation (m590), Heartman's hourglass (m510), the DC factory (m800-820), the ending (m660, Order 70, Episode 14)

**UI & social**

* G59 (major, M7): The partner is not on the map or compass, there is no off-screen indicator, and route pins are not shared
* G60 (major, M7): No pings, quick-chat or text chat
* G36 (minor, M4): No partner status: health, blood, stamina, BB, cargo condition, battery, down
* G122 (minor, M14): Partner activity is not shown (menu, terminal, paused, map); tags stay over the weapon selector; photo mode untested
* G124 (minor, M14): No partner subtitles by default, Fragile is silent, and the mod UI is English-only with no CJK glyphs
* G126 (minor, M14): Difficulty and settings are not matched between the two games
* G127 (minor, M14): Rankings, DC racing, firing range and Bridge Link have no co-op meaning
* G25 (polish, M14): Steam invite, Join Game and rich presence code exists with no callers
* G74 (polish, M9): No co-op credit or result summary after deliveries
* G123 (polish, M14): No likes between players; the guest's likes are silently dropped
* G125 (polish, M14): No voice chat between players
* G129 (polish, M14): The partner's chosen character can be a second copy of a story NPC present in gameplay

**Vehicles**

* G71 (major, M9): Cargo in shared vehicles is per world (props only); loading and unloading are not shared
* G82 (major, M10): Garage lifecycle: storing, the stock, fabricate, repair, recycle and the lift are unproven or unsynced
* G99 (major, M11): MULE trucks: rams on the guest, MULE exits, player-stolen MULE trucks, chases
* G83 (minor, M10): A shared vehicle's battery is not copied between worlds
* G84 (minor, M10): Long-trip leftovers: driving out of streaming range, persistence across a real save and reload, native lamps and sounds
* G85 (minor, M10): Other players' online vehicles are dropped from both worlds while vehicle sync is on

**World**

* G57 (major, M7): Fast travel is not followed in either direction
* G58 (major, M7): No landing spot in open regions or next to the host's vehicle; no arrival point for Frange 700 or nightmares 1100/1200/1400
* G80 (major, M10): Auto-paver roads are not shared (a road built by the host is missing for the guest; her devotes are lost)
* G61 (minor, M7): Players far apart run unsynced worlds with no 'too far' indication
* G81 (minor, M10): Signs (the game's player-to-player messages) are not shared
* G115 (minor, M14): Time of day is not synced
* G116 (minor, M14): Scripted mission weather may not be in the WX rows (for example weather_after_whale_battle)
* G117 (minor, M14): Collectibles and pickups (memory chips, crystals, cryptobiotes, material caches, supplies) are consumed per world
* G121 (minor, M14): Facility lifts, gates and doors react only to the local Sam
* G118 (polish, M14): Music: scripted songs, BGM phases, combat music and the DC music player are per world
* G119 (polish, M14): Wildlife is simulated separately in each world
* G120 (polish, M14): The partner leaves no snow trench or footprints, always looks clean and dry, and Sam's particles float on invisible bones

## Dropped or corrected during verification

* PS-01/PS-03/PS-25 'drowning' as a death source: refuted. In DS deep water knocks Sam over and carries cargo away but does not kill him [from general game knowledge]. Kept the gap, dropped the claim.
* STORY-19 'area 1400 is Heartman's lab': wrong game fact. 1400 is nightmare 4 (the 20610 arena, scene_rules.hpp:113-117). The Heartman part is kept in G112 as open-world, per-world logic.
* COMBAT-18 'weapon 92 rounds not shown on the other screen': already fixed in round 21 (wide attack ids, shot_wire.hpp:43-49). The rest of the gap is kept in G98.
* SESS-03 'save transfers get larger late in the game': refuted. A real 100% save is about 1.7 MB (save_xfer.hpp:52). The bandwidth part is merged into G07.
* BOSS-11 'kGsCatcherNoDamage rename debt': already paid (kGsPlayerDied, boss_rules.hpp:461-466).
* World-sync.md:573 'no inventory-add path' (EQ-22, CARGO-14, UI-29 runtime questions): stale. CreateAndAddBaggageToPlayer (0x142CD1440 / 0x142CD6A60) is used by dev_give. Recorded as a doc fix, not a gap.
* PS-03 'the guest gets no banner when the host is down': refuted. SectionHold shows the Knot Space and Game Over banners (scene_rules.hpp:1398-1405). Only the reverse direction and the hold side-effect remain (G33, G36).
* UI-31 'the guest cannot tell a host quit-to-title, and a version mismatch is not shown in game': refuted for those two cases (coop_session.cpp:2138-2203). The rest is merged into G12.
* STORY-15 'the guest keeps playing during an uncatalogued host cutscene': refuted, she is held. Merged into G48 and G33.
* STORY-27 'riding blocks the follow': refuted, it only delays it with a banner. The arrival-point part is merged into G58.
* STORY-26 'Frange follow broken': downgraded. It lands at the host's fresh on-foot pose and lacks only a fallback point (G58).
* ENEMY-07 'stealth broken in normal play': narrowed. The levers act only on debug-forced single takes. Kept as a minor item in G95.
* PS-07 'broken': reclassified as a balance choice (G63, decision).
* SESS-32 'Ep 2 corpse delivery': mislabel. The corpse delivery is Episode 1 Order 2 (ep1-order02).
* PS-23 and UI-15 'a real Bridge Link list entry and strand contract with the partner': out of scope, because they are server-backed. Only a session-only overlay row is kept in G127, and contributor names in G79.
* Out of scope by the user's earlier decision and not re-opened as gaps: Higgs phase 4 (his shots at the guest) and the puppet life line. Listed under decisions instead.
* MULE truck side seats (removed in round 31 at your request): not re-raised.
