# Two-PC friend test (M15 G134, M2 G06)

The first real session on two PCs with two Steam accounts: you host on your real save, your friend joins. This is the
script for it, in the order to run it, with what each step proves and what counts as a pass. It takes about two hours
including Collect logs.

**Status (round 49): prepared, not run yet.** Every proof so far is a hidden two-game run on one PC over UDP loopback, plus
the one-PC proofs of the Steam path (see "What one PC could not prove" below). Nothing here has run between two PCs.

Your friend's own guide is `stranded_together\FRIEND-GUIDE.txt` in the zip (install, join, what to try, Collect logs,
uninstall, in plain words). This file is yours: it adds the order, the pass criteria and what to look at in the logs.

## Before the session

Both players:

* The same release zip (`StrandedTogether-<version>.zip`), installed as FRIEND-GUIDE.txt section 2 says: the exe, the dll
  and the `stranded_together` folder next to `ds.exe`. Start the launcher once: the Play page must be green (game found,
  game version tested, mod files match package.json). About shows the version: write it down on both PCs.
* Steam running and logged in, each on their own account, and Steam friends with each other.
* A way to talk outside the game (Discord or a Steam voice call): the mod has no voice chat of its own.
* A clock you can both read (write times as hh:mm on your own PC's clock; the logs use it too).

The host (you):

* Your real save is the one played. The launcher backs it up before each Host (Debug option "Back up my saves before
  co-op", on by default; `stranded_together\backups`, newest 5). Check Tools > Save backups after the first Host: a
  "Before co-op" row with the time must be there. That is your undo (docs/coop-session.md "Undo a session").
* Start from a save in the open world near a MULE camp and a delivery terminal, with a vehicle in the garage.

## What to write down

One line per step on each PC (a text file is fine):

| Field | Example |
|---|---|
| Step and time (hh:mm) | 4. Ride, 21:14 |
| Result | pass / fail / odd |
| What you saw | "Fragile's truck seat jittered for 2 s" |
| Launcher's In game line | "Connected, Steam relay, 48 ms; Loss 0.2 %, jitter 3 ms, up 12.0 KB/s, down 2.1 KB/s" |
| Network | home cable / home Wi-Fi / mobile hotspot |

The In game line comes from the launcher's In game page (keep the launcher open on both PCs; it reads link-status.json
twice a second).

## The steps

Run them in this order. A failed step does not stop the test unless it says so: write it down and go on.

### 1. Install (the friend)

* **Do:** the friend installs from the zip with FRIEND-GUIDE.txt only, without your help. Time it.
* **Pass:** the launcher's Play page is green; no question you had to answer.
* **Proves:** the package and the guide work on a PC that never had a developer tool (the CRT is linked in statically).
* **Watch for:** SmartScreen ("More info > Run anyway" is in the guide), an antivirus quarantining `winhttp.dll` or the
  exe, a game folder outside `steamapps\common`, a folder name with non-ASCII letters. None of these was tested.

### 2. Host and Join over Steam: relay first, then direct

* **Do (relay):** the friend sets Steam > Settings > the "Steam Networking" option (allow direct connections / IP
  sharing) to Disabled, if her Steam client has that option, so the first connect goes through Steam's relay. You press
  Host game and send the code (Steam chat or Discord, never in public). She pastes it on Play > Join ("The code looks
  right."), presses Join game. Her title shows only "Waiting for <you> to start the game" and Quit Game. You pick
  Continue.
* **Pass:** connected within 30 s of your Continue; both In game pages say Connected and **Steam relay**; your log has
  `[link] guest pinned: steam:...nnnn`; both logs have `[net] steam=config; ... result=ok`.
* **Do (direct):** after step 3, both quit (step 9a path), she sets the option back to its default, you Host again (the
  same code: the launcher keeps it), she joins again.
* **Pass:** connected; the In game page says **Steam direct** (Steam may still choose the relay behind some routers:
  write down which one you got; relay is a pass too).
* **Proves:** the Steam Messages leg between two accounts (G06, G131), the pinning of her account (G24), the send-rate
  config on a real route (G07), relay vs direct.
* **Watch for:** "Still connecting" over a minute (the launcher shows a checklist), a refusal reason on her title line or
  in her info log ("Can't join: different Stranded Together versions (update both)", "... the join code does not match the
  host's game", "... the host already has a partner"), Steam's own Join Game
  from your friends-list entry (also try it once: it must put the code into her launcher's Join page).

### 3. The save transfer (time it)

* **Do:** she times from your Continue to "Receiving <you>'s save" on her title, to her title reaching 100 %, to her
  being in the world next to you as Fragile.
* **Pass:** the save received in **under 30 s** (her log: `[coop] guest: received N bytes in X s (... KB/s), sha256
  equal, checkpoint.dat valid`); she is in the world next to you; nametags show the names only.
* **Proves:** the reliable channel over a real route (M2's 30 s gate). One-PC numbers for comparison: 9 s on loopback,
  25.2-28.0 s at a 200-320 ms round trip with 3 % loss (the window allows about 32 KB per round trip, so a round trip
  above about 300 ms goes over 30 s).
* **Watch for:** `send_fail` or `send_limit` above 0 in the `[link] stats` lines (Steam's send buffer), a transfer
  that restarts (`resumes` above 0), the host's game stuttering while it sends.

### 4. Story follow

* **Do:** you deliver an order at a terminal (or accept a new one) and let the game save (or quick-save). She stays
  near you.
* **Pass:** her game loads your new save by itself within about a minute (the follow save, docs/coop-session.md "Order
  changes and the host's follow save"); her order list matches yours after it; she lands next to you.
* **Proves:** the story follow over a real route (M5). One-PC: 17.9 s unimpaired, 20.2 s at the impairment profile.
* **Watch for:** her game following too early (before your save) or never; a cutscene playing on one screen only.

### 5. Riding together

* **Do:** you take a vehicle out of the garage and drive; she holds the ride key (X on a pad, F on the keyboard) for
  0.6 s beside it, rides along for a few minutes over rough ground, gets off. Swap: she drives her own vehicle, you ride.
* **Pass:** the ride is accepted on both screens; the passenger sits in the seat (not floating, not left behind); both
  get off cleanly.
* **Proves:** vehicle sync and the ride (M10) at a real round trip.
* **Watch for:** the vehicle snapping or jittering on the passenger's screen, her Sam moving while seated.

### 6. An enemy camp

* **Do:** go into a MULE camp together. Fight (you both shoot, she knocks MULEs out, she may kill: lethal hits are on by
  default), then leave together. Then she alone walks close to a camp while you stay 100 m away.
* **Pass:** the same MULEs in the same places on both screens; a MULE she fights reacts to her; no camp in her world
  that stays alerted while yours is calm; her kills count in your world (the MULE dead on both screens).
* **Proves:** enemy ownership and the hits relay (M11) at a real round trip. One-PC under impairment: 2 owner changes,
  at most 1 a minute, no flip-flop.
* **Watch for:** a camp flipping owners (her log `[enemy] camp ... change #n, k in the last minute` with `FLIP-FLOP`),
  MULEs frozen as statues, MULEs that know where she is without seeing her (the stealth levers are on: see "Proposed
  defaults" below).

### 7. Delivery together and the hand-over

* **Do:** both carry cargo to a terminal; you deliver your order there.
* **Pass:** your delivery completes in your world; her game follows your next save.
* **Not testable by hand yet:** handing a piece of your order cargo to her (G69) and her delivering it for you (G67) have
  no in-game trigger: her pick-up of your piece is the debug op `world_cargo 2`, which has no button in the F9 menu (hidden
  runs send it). They are
  proven in hidden runs only (two-games-handover, two-games-delivery, two-games-handover-net). Skip them.

### 8. Link pull and reconnect

* **Do:** she pulls her network cable or turns Wi-Fi off for **20 s**, then back on. Later, once more for **75 s**.
* **Pass:** 20 s: "Connection to <you> lost. Reconnecting..." in her world, then the link back within a few seconds of
  the network coming back, no load. 75 s: after 60 s her game goes back to the waiting title; when the network is back
  it reconnects and loads your newest save by itself (the late-join offer), and she lands in the world.
* **Proves:** reconnect and late join over Steam (M2 G08 / G10). One-PC: the link back 0.2-0.4 s after a pull ended.
* **Watch for:** "Waiting for Steam" on her In game page (the transport restarting: fine if it comes back within a
  minute), a reconnect that needs her to quit.

### 9. Both quit paths

* **a. She quits:** she closes her game completely (pause menu > quit to the title, then Quit Game). You keep playing. Then she joins
  again with the same code. **Pass:** your game goes on alone; her rejoin connects and loads your newest save.
* **b. You quit to the title:** pause menu > Quit to title. **Pass:** her game goes back to its waiting title ("Waiting
  for <you> ..."); when you Continue again she follows.
* **c. You quit the game:** close your game normally. **Pass:** she sees the connection lost, then the waiting title.
  You press Host again (the same code) and Continue: she reconnects without restarting her game.
* **Proves:** the session's ends and the kept host code (G09).

### 10. A host game crash and rejoin

* **Do:** while both are in the world, you end `ds.exe` in Task Manager (Details > ds.exe > End task): a stand-in for a
  crash. Open the launcher, press Host game (the same code), Continue.
* **Pass:** she reconnects **without relaunching her game** and loads your newest save (M2's exit criterion "Host game
  killed and relaunched").
* **Note:** a Task Manager kill writes no crash report, so the launcher's crash card does not appear here. If the game
  really crashes during the test, the next launcher start shows the card: press Collect logs there.

### 11. Play freely for 30 minutes

* **Pass:** no reconnect in 30 minutes on a good network (M2 G06's gate); write down anything odd with the time.

### 12. A second network (optional, if you have time)

* **Do:** she switches to a mobile hotspot and you repeat steps 2 (connect), 3 (time the transfer) and 8 (20 s pull).
* **Proves:** a different NAT and a worse route (M2's exit criterion "the same checklist passes on a second network").

### 13. Collect logs on BOTH PCs and send both zips

* **Do:** both quit the game, then launcher > **Tools > Collect logs**. Each gets
  `stranded-together-logs-host-<date>-<time>.zip` / `...-guest-...zip` on the Desktop (Documents without a Desktop) and an
  Explorer window on it. If the launcher does not start: `stranded_together\Collect-Logs.bat` makes the same zip. Leave
  "Include crash dumps" off unless a real crash happened and you want the dump.
* **Send:** she sends her zip to you directly (Discord DM, e-mail); never post it in public. Add both your notes.
* **Pass:** both zips exist and hold `mod/stranded_together.log` (and `.prev` logs from earlier runs), `mod/launcher.log`,
  `summary.txt`, `manifest.txt` (every file `matches`); no full SteamID, join code, IP address, e-mail or Windows user name
  in any file (the launcher redacts them; open summary.txt and check).

## Reading the results (for you)

In each zip, `mod/stranded_together.log` (its last 8 MB) starts with the `[session]` header (build, role, session.ini's
keys masked, Windows, GPU, RAM) and, once linked, `[session] peer:` (the partner's build: it must say `same`).

| What | Where | Good |
|---|---|---|
| Steam send config | `[net] steam=config; ...` | `result=ok`, no `(refused)` |
| Route and quality | `[link] stats 10s: connected over steam, rtt .., jitter .., loss ..; steam route relay\|direct, pending .., send_fail N (limit N)` every 10 s | send_fail and limit 0, loss under 1 % on a good network |
| Pinning | host `[link] guest pinned: steam:...nnnn` | once a hosting session |
| Save transfer | guest `[coop] guest: received N bytes in X s`; host `[coop] host: xfer N sent completely ... in X s` | X under 30 |
| Guest's server writes | guest: no `[gate] OTGC WRITE request` line; link-status.json `server_writes_blocked` | 0 writes |
| Guest's Steam stats | guest `[stats] SetAchievement ...` / `SetStat ...` lines | logged (guest_stats=1 passes them: see below) |
| Restarts | `[link] steam transport ... restarting it in N s` | none, or back within a minute |
| Rejections | `[link] rejected: <reason>` / `rejection told in the game's info log` | none |
| Camp changes | `[enemy] camp ... change #n, k in the last minute` | no `FLIP-FLOP` |
| Faults | `EXCEPTION in the per-frame sync`, `session STOPPED` | none |
| Host saves | host `launcher.log` `host_save=checked nonslot_changed=N` | 0 |

The guest's `saves.txt` lists her sandbox's slots (names and sizes only); her own real saves are never opened.

## What one PC could not prove (give these steps extra attention)

From M15 G130 / G131 / G132 and M2 (docs/coop-roadmap.md):

* **The Steam route between two accounts** (steps 2, 3, 8): two processes on one Steam account have one identity, so the
  hidden runs use UDP loopback. Proven on one PC: ref-ddt's transport tests (st_steam_transport_tests), and in the real
  game our transports through our own SteamID on the Messages leg (the Steam selftest). Not proven: relay vs direct, NAT,
  real loss and jitter on a Steam route, the send-rate config's effect, `send_fail` / LimitExceeded under a real save
  burst.
* **Reconnect after a host relaunch over Steam** (steps 9c, 10): the kept code is unit-tested; the reconnect itself only
  over UDP.
* **The transport restart** (G10, "Waiting for Steam"): unit-tested; a hidden run cannot make steamclient fail.
* **Pinning and invites** (step 2): a second account refused, the rich presence on a friend's list, Join Game with her
  game closed and with it running.
* **A real version mismatch** (G11): both hidden games always run one build. If you want to see it: one of you installs
  the previous release, the Join tab must refuse the code with both versions named.
* **A real crash's minidump** (G13): only the guarded tick fault and a test dump ran in a game. The crash card appears
  only after a real dump or a newer error.txt.
* **A fresh PC** (step 1): SmartScreen on a downloaded zip, antivirus, a PC without developer tools, Windows 10.
* **A real impairment on Steam**: the impairment profile ran on the UDP link only; Steam's own lag and loss settings
  were not used.

Not built yet (do not file these as bugs from this test): a pad (DualSense) on the guest can still move Sam during a
cutscene hold and the F9 menu is keyboard-only (M2 G16); no "Leave co-op" in the F9 menu and thin leave notices on the
host (G12); no tick timing or soak (G14); HDR, overlay and platform matrix (G17); several Steam accounts on the host PC
(G18); no "out of sync" digest (G19); late join into a boss, cutscene or vehicle lands her at your save's place (G20);
no launcher switches for the sync systems (G22).

## Proposed defaults for off-by-default keys (M2 G21, a proposal only)

**Nothing below is changed: every default stays as it is until you decide.** The launcher writes none of these keys,
so its Host, Join and Local test files run the mod's defaults. "Ship on" means: flip the default after one targeted
hidden run proves it; "keep off" means: leave it as an opt-in key in session.ini; "remove" means: delete the key and its
code before or after 1.0.

### Features that are off by default

| Key | Default | What it does | Proposed | Why |
|---|---|---|---|---|
| `shots_friendly_fire` | 0 | the partner's replayed bullets can hurt your Sam | keep off | co-op friendly fire is a taste question; nobody asked for it |
| `shots_bt_drop` | 0 | drops the BT reaction to a partner's replayed round (detours on the hit processor and the BT reaction) | ship on | protective; needs one run against a BT first (review 16) |
| `bt_crystals` | 0 | a catcher's crystals given to the partner (never on a real-save guest) | keep off | her crystals vanish at the next load; with resource_ledger her spend comes from your stock anyway |
| `bt_sky` | 0 | the tarred sky with the partner's catcher | ship on | presentation only; one catcher run with a screenshot |
| `boss_puppet_life_line` | 0 | his Higgs' health on the co-op banner for her | remove | a custom banner: against the native-UI rule; you said she needs no UI for it |
| `boss_puppet_fight_hits` | 0 | her hits on the puppet armed in his fistfight too | needs the user's choice | the comment says it is your choice; proven parts stay as they are |
| `boss_shared_classes` (+`higgs`) | `cliff` | Higgs as one shared boss (the "Higgs mirror") | remove the higgs option | the puppet Higgs (default since 0.50.0) replaced it; built, never proven |
| `vehicle_real_native` | 0 | the follower vehicle's lamps and engine sounds the game's own | keep off | unproven; the v0.14 writes work |
| `mission_hold` | 0 | her mission steps of an order you lead refused until your game took them | keep off | races your NODE message (a step both take together is refused for good) |
| `frange_follow` | 0 | she follows you into Frange (the firing range) | keep off | not proven stuck-free |
| `difficulty_follow` | 0 | her difficulty set to yours | needs the user's choice | decision 17 |
| `partner_activity_notice` | 0 | one info-log line when the partner has been in a menu for 30 s | needs the user's choice | open since round 48 |
| `mule_theft` | 0 | a MULE's grab at her steals one of your pieces she carries into his post | needs the user's choice | it changes your real save outside the sanctioned effects |
| `enemy_host_hide` | 0 | a mirror the host hid is hidden here too | keep off | never run |
| `enemy_melee_face` | 0 | redirect bit 64: a MULE's melee state aimed at her body when it picks her | keep off | a round 28 experiment, never adopted |
| `enemy_hits_lethal_stagger` | 0 | with lethal off, her lethal round becomes a stagger | keep (opt-out) | only acts with enemy_hits_lethal=0 (your decision: lethal on) |
| `fragile_suit_colour` | 0 | Fragile's suit tinted in the partner's suit colour (fallback without textures) | keep off | the edited textures replaced it |
| `exo_rig_extra` | 0 | optional rig parts on the partner's suit | keep off | looks only |
| `partner_voice` | 0 | an invisible echo as a voice source next to a holo / marker body | keep off | debug bodies only; the real body's voice is voice_sync (on) |
| `overlay_banners` | 0 | the old co-op banner box | remove | the native-UI rule: notices are info-log lines |
| `startup_hint` | 0 | the "F9: debug menu" toast | keep off | the Local test keeps it; real sessions do not need it |
| `bt_markers` | 0 | the partner's BT trouble drawn as world-space markers | remove | custom world UI: against the native-UI rule |
| `story_movie` | 0 | the story_movie dev tool | remove | it hangs the game's main thread (run 20261128-121454) |

### Probe-only and test-only keys

Logging probes and hidden-run switches. None changes the game when off; most are ignored outside a hidden run or a
sandboxed save.

| Key | Default | What it does | Proposed |
|---|---|---|---|
| `audio_probe`, `bt_probe`, `boss_probe`, `boss_probe_zero_amount`, `odradek_probe`, `enemy_phit_probe`, `vehicle_truck_probe` | 0 | read-only research probes and their debug actions | keep off (developer only) |
| `gate_test_late`, `coop_test_title_off`, `bt_test_real_save`, `boss_buff_test_partner`, `test_net_*` | 0 | hidden-run test switches (ignored outside one) | keep (tests use them) |
| `story_lab`, `dev_tools`, `pose_hook`, `verbose` | 0 | developer tiers (sandboxed saves only for the tools) | keep off |
| `log_redact` | 1 | 0 writes SteamIDs and IPs to the log as they are | keep on |

### On by default but open (needs the user's choice; listed, not proposed)

* The stealth levers (decision 12; docs/enemy-sync.md 14.19): `enemy_take_know` (K1), `enemy_take_face` (F1),
  `enemy_take_camp` (C1), `enemy_take_role` (R2), with `enemy_ticket_return`, `enemy_single_rule`,
  `enemy_single_hold_vehicle` and the read-only `enemy_m2_probes`. On at your request; with them a MULE she takes alone
  attacks her even when it should not know about her.
* `guest_stats=1` (decision 9): her Steam achievements and stats from your story pass to her account; 0 blocks them.
* Pause both games (decision 13), the guest offline (decision 8): no key exists yet.
