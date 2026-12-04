# The host-held save session (M1)

"The host holds the save, the guest never has the save." The host's game plays on the host's own saves; the guest's
game runs on a private folder, waits on its own title screen, whose menu then reads only "Waiting for <host> to start
the game" and Quit Game, until the host picks Continue, Load or New Game on its title, then loads the copy of the host's save that the link brings. Design:
milestone M1, decisions D1-1..D1-9 at their defaults (the host plays on its real saves; a backup of them before each
session, 5 kept; a New Game guest waits for the host's first save; the guest follows the host to the title; a 60 s
link-loss timeout; guest settings kept in the co-op folder only; late join = the host's newest save plus a one-time
"Teleport to host"; guest online features unchanged and unverified; guest slots wiped at the next session start).

Switch: session.ini `host_save=1`. Join always writes it (round 33: **the guest never has a save**); Host and the
Local test write it with launcher Debug > **Host holds the save** (default on; off = the old mode for the host, each
player on their own save, which the existing scenarios and the v0.14 vehicle copies still use). The mod reads a guest
file without `host_save` as `host_save=1` (a host's default stays off). Everything below is off without it.

**Round 33, the rule: the guest never has a save.** The guest's game plays only on the host's save. `coop-guest`
(`stranded_together\sandbox\coop-guest`) is a dummy folder: the copies of the host's save the mod writes there
(`manualsave5` / `6`, `incoming\`) and every other slot are wiped at each session start; only the guest's own profile,
settings, key bindings and graphics (`settings.cfg`) are kept there. Every Join runs on it, the mod refuses any guest
without the save redirect (section 3), and the guest's game refuses its own manual and auto saves (section 3.1), so
nothing the guest's game does can reach a real save.

**Status (2026-11-19, after the hidden runs):** launcher, DllMain rule, transfer protocol, link channel 4 (stage 1) and the
game side (stage 2) are in, and every M1 scenario passes hidden (section 9): the waiting screen, the gate (New Game and
Continue refused at the title), the host's title Continue, in-world Load, Retry (detection only, see 9), New Game
(first save stood in for, see 9), quit to title (the guest follows), a 20 s and a 75 s link loss, late join with the
teleport offer, the version refusal and the DllMain refusal. The hidden runs found and fixed four bugs (section 9).

**2026-11-20, the guest's title in the game's own menu:** the play test of v0.18.0 never showed the waiting screen (the
launcher's Local test wrote no `host_save`). The guest's title now shows the session in the game's own title menu
(section 5 "The guest's title screen"): proven hidden, also on the launcher's own Local test files (section 9).

**2026-11-20 (later), native only:** the play test of v0.19.0 still saw the full-screen ImGui panel for the whole wait
(it covered the boot logos, 1.3-19.9 s, and the title page only came after them). Now the guest never shows that panel
while the game's own title menu works: it skips the four boot logos by the splash page's own skip-all branch (the title
page is up ~6 s after the start instead of ~20 s), then shows "Waiting for <host> to start the game" and Quit Game on
the game's own title; its load of the host's save starts 3 s after that page is up instead of 25 s after the first
tick. The panel is only the fallback when the native title fails its byte checks, or at run time (no input block) while
the title page is up without the label for 2 s or no title page came 45 s after the start.

## 1. For players

* **Host:** play as in single player. Co-op progress is saved into your own save by the game. The launcher backs up
  your saves before each co-op session (`stranded_together\backups`, newest 5). Your screen says "Partner joining:
  sending your save", "Your partner joins at your first save" (New Game) and "<partner> is in your world".
* **Guest:** your game never opens your own saves. Its title screen is the game's own, but the menu has only two
  lines: **Waiting for <host> to start the game** and **Quit Game**. The first line follows the session: "Connecting to
  <host>...", "Waiting while <host> loads the game", "Waiting for <host>'s first save" (a New Game), "Receiving
  <host>'s save: 45%", "Loading <host>'s save...", "Reconnecting to <host>...", "Game versions differ: update both
  games" (the two builds are in the log). Selecting it does nothing; Quit Game closes the game as always.
  Continue, Load Game, Options, Update Overview and Open Source Licenses are hidden while you wait. The boot logos are
  skipped (a black screen with the game's spinner for a moment, then the title). Only when the game's menu cannot be
  used (another game build) a full-screen panel with the same information and **Leave** stands in from the start (only
  pad A, Enter and Space reach the game behind it, for notices).
* **The guest's progress is not kept:** the guest plays a disposable copy of the host's world (orders, deliveries,
  grade, likes, equipment, materials, structures, story flags: gone at the host's next load and at the session's end).
  The guest spawns as a copy of the host's Sam at save time. Settings and controls changed during co-op stay in the
  co-op folder for the next co-op session. The guest's real saves are never touched. The guest has no save of its own
  (round 33): its game does not save (the pause menu's Save is greyed out as in a flashback, its autosaves are dropped
  by the game), and only the host's saves count.
* **Events:** the host loads another save (title or pause menu): the guest loads it too. Retry after a Game Over: the
  guest loads the host's newest autosave of the current world, or the save that world was loaded from when none was
  written yet (it stands in for the retry point and can differ slightly). The host quits to
  the title: the guest goes back to its title and waits (if the game's QuitGame cannot get it there, it stays in the
  world with "<host> is at the title screen"). A lost link: "Connection to <host> lost. Reconnecting..." in the world;
  after 60 s the guest goes back to the waiting screen and loads the host's newest save when the link is back. Joining
  while the host already plays: the host's newest save, then **Teleport to host** is offered once (F9 menu header).
* **Versions:** both games must be the same game version (build string, save version and flags). Otherwise both
  screens say "Game versions differ: <host> vs <guest>. Update both games." and nothing is loaded or written.
* **The guest never writes to the game server** (round 36, M1; docs/world-sync.md "Round 36 (M1)"): the online gate goes
  in for every host-save guest (world sync on or off) and fails every OTGC write her game builds locally, through the
  game's own no-response path. Likes, create-road, structure uploads and the materials upload are dropped before they are
  built. `link-status.json`: `"online_gate"`, `"server_writes_blocked"`.
* **Achievements and Steam stats on the guest** (M1 G03, `steam_stats.cpp`): ds.exe sets them through ISteamUserStats012
  on whatever account it runs as, so the guest's game playing the host's story would unlock the host's progress on her
  account. The guard hooks steamclient's SetAchievement / SetStat / IndicateAchievementProgress / StoreStats on a
  host-save guest and logs each (`[stats] SetAchievement <name> (...)`). `guest_stats=1` (default, until decided) passes
  them to her account; `guest_stats=0` blocks them (Steam can still unlock an achievement tied to a stat threshold when
  stats pass). Hidden runs always block.

## 2. Launcher (native/launcher/core) - stage 1

* **Host** (`RealModel::host`, `PrepareHostSave`): `host_save=1`, no sandbox. With Debug > **Back up my saves before
  co-op** (default on): `core::BackupHostSaves` copies the host's account folder (read only) to
  `stranded_together\backups\<yyyyMMdd-HHmmss>\DeathStrandingDC\<account>\` (`.partial` until complete, `backup.json`
  inside with a `seq`, the newest 5 by `seq` kept: never by the local-time name, never the backup just made).
  `NonSlotManifest(SaveTreeManifest(real))` before and after the game: `launcher.log` `host_save=checked nonslot_changed=N`.
* **Guest** (`RealModel::join`, `PrepareCoopGuest`; round 33: every Join, the Debug option does not apply):
  `core::SeedSessionGuest` prepares `stranded_together\sandbox\coop-guest\saves` (slots and `incoming\` wiped each
  session, another account's folder deleted, the guest's own `profile\` and settings copied when missing,
  `<game>\settings.cfg` copied to `coop-guest\settings.cfg` once when missing (read only; the game folder is never
  written), the redirect probe last), then `host_save=1`, `sandbox_saves=coop-guest`, `sandbox_foreign_saves=1`,
  `appdir_settings=1` (the graphics from that copy); the real tree hashed before and compared after the game.
  `launcher.log` adds `settings_cfg=copied|kept` to the guest's seed line.
  Refused before anything is deleted when the folder, a folder above it or anything below `saves\` is a link (a
  junction from `DeathStrandingDC\<account>` to the real account folder would otherwise wipe the real slots; unit test
  with real junctions).
* **The writer's rule** (`core::MakeSessionIniText`): a guest with `host_save=1` needs `sandbox_saves=coop-guest` (or
  `local-guest`, below) and `sandbox_foreign_saves=1` in the same file; `host_save` for echo / solo is refused. A guest
  without `host_save` gets `host_save=0` written (the local test's old mode; the mod reads a guest file without the key
  as `host_save=1`).
* **The local two-player test** (Debug > Test saves; v0.19, `core::MakeLocalTestInis`): with the option on (default)
  both games carry `host_save=1`, so the local test plays this session exactly as Host / Join do. The host game plays
  its `local-host` sandbox copy of the test save (never the real saves, so no backup and no non-slot check); the guest
  game runs on `local-guest`, prepared like `coop-guest` before every start (`SeedSessionGuest(..., local-guest)`: its
  slots and `incoming\` wiped, your profile copied when missing). v0.18.0 wrote no `host_save` in the local test: the
  user's play test had no waiting screen, no shared vehicles (the v0.14 see-through copies stood in), no riding and no
  hits, and nothing on screen said so. Every launcher path now: Host `host_save` = the option (backup only on the real
  saves); Join = always `host_save=1` on coop-guest (round 33); the local test = the option (on local-host /
  local-guest); Host with "Also for Host, Join, Solo test" = the option (on the test copy without a backup);
  `--write-session host|local-test` = the option, `--write-session join` = always (as Join). A host with the option
  off and a partner who joins: the guest waits for a save that never comes (the Host page says so).

### When the features are off

The session and everything on it (the waiting screen, the save transfer, the shared vehicles, riding together, vehicle
hits) need `host_save=1`. A game that has them off says so instead of quietly playing the old mode:

* the mod logs `[coop] host_save=0 (host|guest): the host-held save session is OFF, and with it ...`;
* with `host_save=0` for a host or a guest, an amber overlay banner `Co-op features OFF: host_save=0 (the launcher's
  Debug > Host holds the save is off): no waiting screen, no shared vehicles, no riding together, no vehicle hits (the
  partner's vehicles are the old copies)` at the title, while loading and for the first minute of each stay in the
  world (`coop::NoticeTick`; `[coop] notice shown|hidden`), and the menu header keeps `OFF: ...`; the overlay is
  installed for it even with `debug_menu=0` and `name_tags=0`;
* a session that is on but has a feature off (a byte check, `vehicle_sync`, `ride_together=0`,
  `partner_vehicle_damage=0`) keeps its own one-minute notices (`SetVehicleNotice`);
* every case: `link-status.json` `"features_off"` (`player_sync.cpp FeaturesOff`), which the launcher shows on the
  Play page, the In game page and the local test card;
* round 32 D, `story_warn=1` (default) with `host_save=0` and `cutscene_sync=1`: each game sends its story on SCN1
  (STORYTAG, kind 6, cap 0x10; on a change and every 5 s) and compares the partner's (fresh within 15 s) with its own.
  When they differ: an amber banner `Your story differs from <name>'s (episode E vs E', N vs N' missions done)` for a
  minute after each change, the menu header's status `OFF: ...; your stories differ` while they do, and the log
  `[story] differs from <name> (theirs: episode E, main M, sub S done, done crc 0x..; ours: ...)` once per pair,
  `[story] same as <name>'s again (episode E, M + S done)`, `[story] story tag sent to the partner (...)` once per link.
  Cosmetic only: no hold, no input block, no pause or skip mirror, no load.

## 3. The mod's DllMain rule (native/mod/sandbox.hpp, automation.cpp) - stage 1

`role=guest` and no save redirect requested, whatever `host_save` says (round 33: the guest never has a save; before,
only with `host_save=1`): `sandbox::Decide` answers `Mode::refuse_host_save`; ds.exe ends in DllMain with exit code
`0x53540006` and `<mod>\sandbox-refused.txt` (`role=guest with host_save=N but no save redirect
(sandbox_saves=coop-guest): the guest never has a save and never runs a co-op session on its own saves`; the text
always names `host_save`, which the launcher and the supervisor look for). A ds.exe started by the hidden-test
supervisor gets this same refusal (the supervisor's own "no automation=1" refusal no longer comes first for it), which
`guest-refuse-unredirected` checks. `automation::Init` checks again later (`[sandbox] saves=NOT redirected although
this is a guest (role=guest host_save=N): ending ds.exe before it can touch your saves`), and `coop::Install` last (a
guest without the redirect ends there with the same exit code: `[coop] host_save=0|1 guest WITHOUT the save redirect:
ending ds.exe before it can touch your saves`; the session is never just switched off). A guest with `host_save=0` on
a redirect (the local test's old mode on `local-guest`, a hidden run's automation redirect) runs as before.
`host_save` absent on a guest = `host_save=1` (`sandbox::EffectiveHostSave` in `LoadConfig`, logged `[config]
host_save absent on a guest: host_save=1 (the guest never has a save; it plays on the host's save)`); every reader of
`cfg.host_save` sees the effective value; a host's default is unchanged (off). Every reader of
session.ini (DllMain's `EarlyInit`, `automation::Init`, `LoadConfig`) strips a UTF-8 BOM from the first line
(`automation::detail::StripBom`), so a file saved "UTF-8 with BOM" with `role=guest` first reads the same everywhere.

### 3.1 The guest never has a save: its game's own saves are refused (round 33, save_guard.cpp)

On a host-held save guest (`role=guest`, `host_save=1`) with `guest_save_refuse=1` (the default;
`sandbox::GuestSaveRefused`), `saveguard::InstallGuestRefuse` (dllmain, after the ride's save guard, independent of
it) detours the game's save reasons query `0x1433FEA20` and ORs its bit `0x40` into every answer: the game's own
"no save here" reason (the flashbacks' NoSaveArea). The game's own paths then refuse, unchanged:

* the save processor `0x14341C350` drops a pending auto (type 4) or manual (type 1) request (its mask for those types,
  `0x1B1FBFFC` at `0x14341C76C`, holds `0x40`; the game's own `FUN_143402D50` clears the request): no capture, no
  write, no stuck save icon;
* the menus' save availability queries (mask `0x1B3FBFFC`) grey the pause menu's Save out, as in a flashback;
* the post `0x143411590` does not test `0x40`: a scripted autosave is still posted, then dropped by the processor.

Not refused: quick saves (type 2; the processor's type-2 mask `0x7058000` has no `0x40`, and no other bit of it is proven
safe to raise yet), both the post-load quick save and one the player asks for: it lands in the guest's dummy folder
(`sandbox\coop-guest\saves`, never its real saves) and can be the newest save there until the host's next save is loaded
over it (a Game Over's "continue" may then load it); `[save] guest: the game's quick save is not refused (type 2: the no-save
bit does not cover it); it lands in this guest's dummy save folder only` (once per 60 s; not for the post-load one). Not
touched: the kind-5 requests (mask `0x13058010`), the session's loads of the host's save, and the mod's own file writes of the host's
checkpoint (`manualsave5` / `6` in `coop-guest`: file writes, not game saves). The reasons are only ever ORed, never
cleared. A host, a solo game and a `host_save=0` guest: nothing is installed. The mod's emergency stop lets every save
through again. `guest_save_refuse=0`: the guest's game saves into its dummy folder as before (the save guard's hidden
guest scenarios `two-games-ride-save-*` set it, since they need the guest's own autosaves).

Byte checks (the refusal is off on a mismatch, one line): the query's prologue at `0x1433FEA20`, the processor's call to
it at `0x14341C480` (`E8 9B 25 FE FF 80 BF C0 00 00 00 09`) and the processor's refusal masks at `0x14341C73F`. Logs:

* `[save] guest save refusal ON: the game's reasons query 0x1433FEA20 hooked (3 byte checks ok): the game refuses its
  own manual and auto saves on this guest by its no-save rule (bit 0x40, as in the flashbacks); the host holds the save`
* `[save] guest: the game's save refused: the host holds the save (type N)` (N = 1 manual, 4 auto; once per type per
  60 s; only when the processor drops a request the game would otherwise have run)
* `[save] guest save refusal OFF: this game build differs (<site> byte check failed at 0x...): the game's own saves on
  this guest go to its dummy folder` / `[save] guest save refusal OFF: the hook failed (<MinHook status>): the game's
  own saves on this guest go to its dummy folder`
* `[save] guest save refusal off: guest_save_refuse=0 (the game's own saves on this guest go to its dummy folder)`
* `[config] guest_save_refuse=1 (the game's own saves on this guest are refused: the host holds the save)` /
  `[config] guest_save_refuse=0 (the game saves into the dummy folder)`

Tests: unit tests for `sandbox::EffectiveHostSave`, `GuestSaveRefused` and `Decide` (st_testenv_tests). The in-game
refusal has no hidden scenario yet.

## 4. STX1, the save transfer (native/mod/save_xfer.*) - stage 1

Reliable ordered link channel 4. Every message: `u8 0x53 | u8 1 | u8 kind | u8 flags 0 | u32 xfer_id`, then:

| Kind | Direction | Body | Bytes |
|---|---|---|---|
| 1 STATE | host->guest (and guest->host, see below) | u8 phase (0 title, 1 loading, 2 world, 3 quitting), u32 load_counter, u8[32] current_save_sha, u32 offer_xfer_id, char[24] game_build, u32 savegame_version, u32 save_flags, u8 new_game_pending | 8+74 |
| 2 GSTATE | guest->host | u8 phase (0 waiting, 1 receiving, 2 loading, 3 world, 4 refused), u32 loaded_load_counter, u8[32] loaded_sha, u32 have_bytes, u16 refuse_reason (the RESULT codes, and 7 story_mismatch: GSTATE only, round 32 D) | 8+43 |
| 3 OFFER | host->guest | u32 load_counter, u8 slot_type, i8 slot_index, char[24] slot_name, u32 size, u8[32] sha256, u8 approx, u8 reason (0 title-continue, 1 title-load, 2 new-game-first-save, 3 in-world-load, 4 retry, 5 late-join, 6 story-follow), game_build, savegame_version, save_flags | 8+100 |
| 4 WANT | guest->host | u32 next_offset, u8[32] sha256 | 8+36 |
| 5 CHUNK | host->guest | u32 offset, u16 len (1..1000), data | 8+6+len |
| 6 END | host->guest | u32 size, u8[32] sha256 | 8+36 |
| 7 RESULT | guest->host | u8 ok, u16 code (0 ok, 1 sha mismatch, 2 parse, 3 version, 4 disk, 5 load refused, 6 load failed) | 8+3 |
| 8 ABORT | either | u16 code (1 superseded, 2 cancelled, 3 read failed, 4 protocol, 5 session end) | 8+2 |
| 9 STORY | host->guest | u32 load_counter (the offer's), u32 world_counter (the host's world), u8 episode (0..15, 0xFF unknown), u16 main_done, u16 sub_done, u32 done_crc (round 32 D: sent right before a reason 6 OFFER, the same xfer id) | 8+17 |

The design said 8+80 / 8+44 for STATE / GSTATE; its fields add up to 74 / 43, which is what is sent. **Stage 2
addition:** the guest also sends a STATE (phase 0, everything else zero) carrying only its own game version, at once
on each link session and every 5 s: GSTATE has no version field, and the host needs the guest's build to say "Game
versions differ: <host> vs <guest>" and to stop offering.

`Sender` (host) and `Receiver` (guest) are pure state machines (unit-tested, `st_save_xfer_tests`). The Receiver loads
one save at a time: a save that completes while the game still loads the previous one waits (`TakeComplete` refuses
until that load's `LoadDone`), so each RESULT names the transfer the game really loaded. On a new link generation
the guest calls `Receiver::NewSession()`: the running transfer is forgotten (its part's bytes stay, so the same file
resumes), a running load and the loaded save are kept; a restarted host's offers (load counter and xfer id from 1
again) are taken instead of being dropped as older. Host reads go through `ReadSaveFileReadOnly` / `ReadSaveSnapshot`
(GENERIC_READ and full sharing only, asserted; the handle closed right after each read, never held across a wait).
Full sharing does not protect the game's own save: it writes `checkpoint.dattemp` and replaces `checkpoint.dat` with
one `MoveFileExW(..., REPLACE_EXISTING | COPY_ALLOWED | WRITE_THROUGH)` (0x141A01ED0 -> 0x14192AEA0 -> 0x14192B170, no
retry; on failure the temp is deleted and that save is lost), which fails with access denied while any handle to the
target is open. So the reader opens nothing while a `checkpoint.dattemp` is next to the slot (status `busy`, retried),
and the host waits for a slot without one. The window that is left is the few milliseconds of one read. Guest writes go through `WriteGuestSaveFile` / `SandboxPartStore` (only below
`automation::SavesScratchRoot()`, only `incoming\<sha>.part` and `DeathStrandingDC\<account>\manualsave<N>\checkpoint.dat`,
temp file + `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)` + read-back SHA).

`ValidateCheckpoint` reads each of the three 8-byte size fields as decimal digits ended by a NUL; the bytes after the NUL
are not checked: the game leaves its buffer's leftovers there in the saves it writes itself (run 20261119-074751: a
fresh autosave began `410\0p\x05\0\0`; the seed saves happen to be zero-padded).

## 5. The game side (native/mod/coop_session.*) - stage 2

`coop::Install` runs on the bootstrap thread right after `LoadConfig`, before the overlay waits for the game's
d3d12, so the guest's title is gated before it can ever be shown. It byte-checks every address (section 6), installs
the hooks (MinHook) and starts one worker thread. `coop::Tick` runs on the game thread from `sync::Tick`.

**Threads.** Hooks and `Tick` (game thread) only record what happened and make the game calls; the worker thread owns
the `Sender` / `Receiver`, all file I/O (the host's read-only snapshot, the guest's part file and slot write) and the
link's channel 4 (`link::PopSave` / `SendSave`, flow control `SaveQueued() < 32`). One SRW lock guards what both see.

**Host detection** (detours, game thread, SEH around the game calls):

* `0x142624A70` title load (app, type, index): Continue arrives as (0xF, -1) -> reason title-continue, else title-load.
  The slot is named before the game's function runs, but the load is offered only when it returns non-zero (0 = the
  game refused it: the host stays at its title, `the title load returned 0: ... nothing is offered`).
* `0x142624C80` converted load (quicksave newest): reason title-load.
* `0x1426393E0` new world (New Game): `new_game_pending`; the worker notes every slot's write time and polls them read
  only (`GetFileAttributesEx`, opens nothing) at 1 Hz; the first new save, once it has not changed for 2 s, is offered
  (reason new-game-first-save).
* `0x14362D750` in-world load request: index >= -1 -> in-world Load (pause menu); index -2 -> Retry (the newest
  autosave, `approx=1`), **except** the game's own follow-up of a load: a request while the session global is 0, or
  within 10 s of a detected load before a new local player has been stable for 5 s (the -2 rule; the smoke run saw the
  follow-up 0.7 s after the title load).
* Each detected load gets the next `load_counter`; the slot is named with the game's slot-cache resolver
  `0x143635630` (string released with `0x14190AD20`).
* The host's phase (STATE): world = the session global `[0x147BE6318]` set and a local player stable for 5 s with no load
  pending; loading = a load pending or a session without a stable player; title = no session and no load pending
  (polled each tick: "back at the title").

**Host read** (worker): the account folder `%USERPROFILE%\AppData\Local\KojimaProductions\DeathStrandingDC\<SteamID & 0xFFFFFFFF>`.
The id is the one the game itself runs as, asked from the game's own steam_api64 on the game thread
(`steam::QuerySelfId`: SteamUser021 GetSteamID; works with transport=udp, where the Steam transport never starts;
`[coop] the game runs as Steam account N`). Until Steam answers: the one account folder there is; with several, nothing
is offered (`nothing is sent rather than another account's save`, log and host banner "Your save could not be sent to
..."): another account's save never leaves the PC. The guest writes into the same account the same way (else the
one folder the launcher seeded). Then: waits until the slot's write time is 2 s old and no `checkpoint.dattemp` is
there; `ReadSaveSnapshot` (two reads
400 ms apart, equal SHA-256, up to 3 tries); the write time must be unchanged after the read; `ValidateCheckpoint`; then
`Sender::Offer`. The link sends up to 16 reliable packets per tick while the host is not in the world
(`link::SetSaveBurst`), 4 in the world.

**Late join / rejoin** (worker, D1-7): when the guest's GSTATE says it waits (or is in an older world) while the host
is in the world and nothing is being sent, the host offers its newest save, reason late-join, at most once per 30 s.
"Newest" is always of the host's CURRENT world (`rules::NewestCandidates`): the host's mod records the slot each
title Continue / Load, in-world Load or New Game first save came from and when; only slots written since that load
count (newest first), and when none was written yet, that slot itself (`nothing written since this world's load: its
own slot, manualsave0`). An older world's newer-looking autosave is never offered for the world the host plays now
(the same for Retry's approx autosave: run `20261119-085501` puts the guest at the host's spot, not 2.2 m away). On a new link session an offer that was never answered (title Continue / Load / late
join) while the host is already in the world is cancelled as stale (the newest save follows); any other running
offer is announced again and the guest resumes it. The link keeps its session (and its generation) when the peer is back
within its reconnect window, so a link that is connected again after being down is handled the same way ("the link is
back (link session #N kept): handled as a new session"); without this, run 20261119-080005 delivered the stale Continue
offer to the late guest (and no teleport offer). "The newest save" (Retry, late join, offer now) tries the three newest
slots in turn when one cannot be read or validated.

**The guest's hard gate** (detours): `0x14327B1A0` (the title menu's start flow), `0x14324F4B0` (the load page's
decision), `0x142624A70` (title load, second layer), `0x142624C80` (converted load), `0x1426393E0` (new world) return
without acting ("[coop] gate: BLOCKED ...") unless the mod's own `allow` flag is set, which is set only around the mod's
own title-load call on the game thread.

**The guest's waiting screen, fallback only** (overlay, `overlay::SetCoopView`): used only when the native title below is
off (its byte checks failed, the direct load calls are unavailable, or the hidden tests' `coop_test_title_off=1` / op
`8 3`); its last line gives the reason ("(The game's own title menu is not used: ...)"). Then a full-screen opaque panel,
from coop::Install on, while the guest's session global is 0 and no title load of ours has been accepted; the game's
input is blocked as for the open menu
(`input::SetWaitBlock`: keyboard hook, window subclass, raw input, cursor, XInput) except pad A, Enter and Space; the
Leave button posts WM_CLOSE from the overlay itself (it works even when the game thread's tick is dead). The menu (F9)
still opens over it.

**The guest's title screen** (`native/mod/title_wait.*`): while the guest waits at its title, the game's own title menu
carries the session's state. Everything is done with the data writes and calls the game's title menu makes itself,
from MinHook post-hooks on its two per-frame updates, on the game's own menu thread (the game thread: the coop tick and
the hooks log the same thread id), after the original:

* `DSUITitleMenuDataSource::Update` (vt[5] `0x143273060`; vtable `0x143E94C98` checked on `this`): the data source is a
  table from key (crc32c of the binding's name) to value, which the view's bindings read. Through the game's own
  find-or-create `0x141B257D0(ds+0x20, ds+0x28, &key, 0)` and string assign `0x14191CBC0`, with its compare-then-write
  pattern (value, valid = 1, `ds+0x60` dirty): bool `0x7339FA72` ("has a save": CONTINUE and LOAD GAME) and bool
  `0x1A8722BC` (the "Load Game (Death Stranding Save Data)" item) := false; string `0x06F2B2AF` (NEW GAME's label,
  `txt_new_game` / `txt_new_game_bg`) := the label (`rules::TitleLabel`, at most 46 characters; the host's name only as
  printable ASCII up to 16 characters, else "the host": the game font may lack the glyphs). The game rewrites these only
  on its own flags (`ds+0x88`, the title state's `+0x81`), and the post-hook writes again in the same call.
* `DSUITitleMenuFunction::Update(this, dt)` (vt[14] `0x143278AB0`; vtable `0x143E94BE8` checked): the items with no
  Visible binding are hidden with the game's `SetVisible 0x141B56850(tag, 0)` (as the game hides its own panels), found
  by element name: `this+0x50` (resource) `+0x70` (lst_title_menu_list's resource, its name checked) `+0x180`
  ChildElements, each item's name at `+0x20`; the tag by `FindTagByResource 0x141B1DE10(menu system, item, 0)` (as Init
  and Update do), kept only when it is a child of the list's tag (`this+0xE0`: `+0x20` count, `+0x28` children).
  Hidden: everything but itm_new_game, itm_exit_game_menu and the three the bools hide (`rules::TitleItemHidden`:
  itm_config_menu, itm_update_info, itm_credit_menu; an item a later build adds too). Every read goes through
  ReadProcessMemory; a layout that does not match leaves the items alone (the label still works).
* `OnNewGame 0x1432799F0`, `OnContinueGame 0x1432778F0` and `OnSelectLoadSlot 0x14327B010` return at once while the
  guest waits (`[title] the label (NEW GAME) pressed on the waiting title: ignored #n`): no "start a new game?" dialog,
  no gate block. `OnExitGame 0x143277AD0` is untouched: Quit Game quits (no confirmation; run 20261120-031529: the
  guest's game exited with code 0 about 4 s after A).
* No full-screen panel and no input block on this path at all (BuildView: `waiting` and `block_input` only when the
  native title is not installed): from its first frame the guest sees the game's own screens (`[coop] guest: no
  waiting panel: ...` at install, never `[overlay] co-op waiting screen shown`). Nothing can start a game before the
  title page (the splash page has no start handler; pad A / START during the boot did nothing, run
  20261120-095126), and on the title page the handlers above ignore the label; the gate (above) tests only
  `Guarding()` (role guest, active, not allowed), never the overlay, and stays the hard layer. The game's own notices
  (dialogs the title page opens itself: TMF::Update title phase 3, the save-data checks 5/6/7) can be answered with the
  game's own OK. From the end of the transfer ("Loading <host>'s save...") the label stays through the guest's own
  title load until the world is there (the page fades out under it). The version difference is the label "Game
  versions differ: update both games"; both builds are in the log (`[coop] guest: Game versions differ: host '...' vs
  ours '...'`), no ImGui banner at the title. The in-world banners are unchanged.
* **The boot logos skipped** (guest only, `guest_skip_logos=1`, the default; `0` lets them play): the page before the
  title page is `DSUISplashScreenMenuFunction` (vtable `0x143E94988`, Update vt[14] `0x143278770(this, float dt)`;
  OnPageOn `0x143279AC0` sets `*(u16*)(this+0xA0) = 0x100`: state 0, next 1). Its Update's state 0 holds the game's own
  "skip the whole splash" branch (`0x1432787CC`): `if (platform->vt[0x158/8]()) { SetFocus 0x141B4E7D0(this+0xA8,
  this+0xA8, 0); 0x141B1EB60(*(u64*)0x1457965F8); return; }`, the platform object `*(u64*)0x14577D3F0` whose slot
  answers `xor al,al; ret` on PC, so it is never taken by the game itself. OnFinishDecimaLogo (`0x143277BC0`) ends the
  splash with the same call. A MinHook pre-hook on the splash's Update takes that branch at its very first update
  (vtable checked, state 0 and next state 1, the settings-reset dialog flag `0x145558F78` clear: a pending
  settings dialog keeps the logos and the game's own flow), once per game, SEH-wrapped, on the game's menu thread, and
  returns without the original; anything else calls the original. `[title] boot logos skipped (the splash page's own
  skip-all path)`, then `[title] the first title page is up 0.1 s after the boot logos were skipped` (all runs:
  0.1 s; the skip at ~5.5-6.1 s after the start, the waiting label at ~5.7-6.2 s, before it ~19.9 s). There is no "press
  any button" screen in this game; the logos (SIE 6-9 s, Kojima Productions 10-12 s, 505 Games 14 s, Decima 17-18 s,
  the title at ~19.5 s, run 20261120-084913) cannot be skipped by pad A, B or START (run 20261120-085041). The host's
  logos always play.
* Back to the game's menu (the session stops, the guest is in the world, hidden-test op `8 3`): at the menu's next
  update the bools and the label are written back, `ds+0x88 = 1` (the game asks "has a save" again), the title state's
  `+0x81 = 1` (`*(*(u64*)0x147C00128 + 0x2D0)`: the game rewrites all 8 labels from its localized texts), and the items
  this page hid are made visible (only those still children of its list). A new title page (after QuitGame) is new
  objects: nothing of the old page is touched.
* Never a cached tag by its address alone: the items are hidden only while each tag is still a child of the page's list
  (read fresh from the vtable-checked menu every update), and when the menu had no update for over 1 s at the same
  addresses (a new page may sit in the old one's memory) its items are resolved again (`[title] the title menu had no
  update for N s at the same address: its items are resolved again (k of n kept, still in the list)`); only tags still
  in the list keep their "hidden by us" mark. The data source's entries are looked up by key on every write.
* Not with the hidden-run virtual-pad fallback (it presses CONTINUE on the game's menu) and never on the host: the
  host's title is the game's own.

**When the tick dies** (`coop::EmergencyStop`): the gate, the waiting screen and its input block live on only through
`coop::Tick`. When the per-frame tick faults (dllmain `GuardedEmergencyStop`) or Bootstrap stops before the frame pump
is hooked (game functions not found, MinHook, the pump hook), the session is switched OFF: the gate opens, the worker
idles, the waiting screen and the input block go, the game's own title menu comes back (title_wait), an amber banner says "Co-op save session stopped: <reason>", one
`[coop] host-held save session STOPPED` line.

**The guest's receive and load:** the Receiver writes `incoming\<sha>.part`; at END the SHA-256 and `ValidateCheckpoint`;
the worker writes `manualsave5`, the next one `manualsave6`, alternating (never the slot just loaded, never an autosave);
then the game thread: at the title only once the title menu is up (`rules::GuestTitleLoadReady`): with the native
title, the relabelled title page on screen (`title_wait::Showing`) for 3 s without a break (`rules::NativeTitleReady`,
`kNativeTitleSettleMs`; its first updates keep the page's black cover, and a player pressing CONTINUE that soon is
normal); otherwise, and as the backstop when no title page is ever seen, the time rule `rules::TitleReady` (25 s after
the mod's first tick, ~30 s after the start, past the boot logos, and the session global 0 for 8 s without a break,
past the world's teardown after QuitGame). Until then the save waits (`the title load waits until the title menu has
been up for a while`); then `[coop] guest: the title is ready for the load (the game's own title page is up | the time
rule)`. With no title page 45 s after the first tick one line says so (`[title] no title page 45 s after the start`) and
the panel comes back without the input block (reason "no title page yet"); likewise while the title page is up but the
label is not in it for 2 s (`title_wait::LabelMissing`: a fault in the data-source write, the NEW GAME key not found):
`[title] the game's own title does not show the session: the waiting panel is back (no input block): ...`, hidden again
when the label shows. Then `0x141A00DA0(0)` slot-cache
refresh, `0x1426376E0(&app, 1, K)` exists check, 200 ms later the load: at the title `0x142624A70(&app, 1, K)` through its trampoline with the gate open for that call; in the world
`0x142636990(&app, 1, K)` (the pause menu's Load). Done when a new local player entity has been stable for 5 s
(RESULT ok), after 150 s RESULT load_failed. Fallback when the load calls fail their byte check: in hidden runs only,
a virtual pad A on CONTINUE with the gate open for 20 s (the session's slots were wiped at its start, so CONTINUE is
the save just written). Outside hidden runs the load calls are required for the guest: a failed check there turns the
session off at start-up (`save load call byte check failed`, the banner), never a waiting screen that can never load.

**Session events (guest):**

| Event | What the guest does |
|---|---|
| The host's STATE says title for 3 s while the guest is in the world | QuitGame `0x142642B20` (= `0x142635B50([session], 1, 0)`); the session global must reach 0 within 30 s ("back at the title": the waiting screen again); otherwise it stays in the world with "<host> is at the title screen" (D1-4; which one happens is decided by a hidden run) |
| The link is lost while in the world | banner "Connection to <host> lost. Reconnecting... (back to the waiting screen in N s)"; after 60 s QuitGame as above (D1-5); when the link is back the host compares and offers again if needed |
| A late-join load completes | "Teleport to host" offered for 90 s, once (menu header button, or `action coop_session 3`): the Teleport to partner action |
| A version difference (STATE / OFFER) | GSTATE refused (reason 3), RESULT version for any offer, nothing stored or written; both screens show the two builds |

**Versions** (game thread, first tick): the build string from `0x141A13610` (a Decima string; its first two words, e.g.
`dsq 179/4027081`), the SaveGame version `0x143635620` (67) and the save flags `0x1436355A0(0)`. `coop_test_build=<text>`
(hidden runs only) fakes the build for the version scenario.

### Story follow (round 32 D)

Both players stay on the host's story. `story_follow=1` (default), host_save=1 only. No save is ever forced in play.

* **The host's trigger** (`HostStoryTick`, game thread): the story probe (`story::ReadNow`, works without the dev tools:
  the episode, the main and sub orders done, `done_crc` = the CRC-32C over every completed mission id; `completed_count`)
  at 1 Hz and at each save's start. A change from the baseline arms the trigger (`[coop] host: story changed (episode E,
  N completed, done crc 0x..): the game's next save is offered to the partner (none is forced)`); further changes
  coalesce (`story changed again (K changes coalesced; ...)`), a return to the baseline disarms (`story back to the
  partner's`). The game's own next manual or auto save that started with the target story and finished ok
  (`saveguard::TakeFinished`) is queued (`story follow: your save manualsave<n>|autosave<n> has the new story`); it is
  offered once the partner is linked, in the world, no transfer runs and 20 s passed since the last story offer
  (`[coop] host: story follow offer (<slot>): load #L, world #W, episode E, N completed`). 180 s armed with no save: `story
  follow: the story changed T s ago and no save of it was written since: your partner follows at your next save (none is
  forced)` and the host banner `<partner> follows your story at your next save` for 15 s. When the partner already has
  that save (same sha256): `load #L: the partner has <slot> already (same sha256): no story follow offer`.
* **The counter split**: a real host load (`CommitHostLoad`, New Game's first save, late join, `coop_session 2`) moves both
  `g_load_counter` and `g_world_counter`; a story-follow offer only `g_load_counter` (the offer counter, STX1's
  load_counter). The host's `WorldReady` (vehicle_share / world_share) reports `g_world_counter`, and the guest's
  loaded counter after a story-follow load is STORY's `world_counter`: the shared vehicles and world items stay. What
  belongs to this game's own rebuilt world (suit_colour.cpp: her pick's base, the alignment's original byte and its
  1.5 s settle) is keyed on `coop::LocalWorldSerial()` instead: the guest's own count of host saves it loaded into the
  world (a story follow too). Its status line says `local world #N`.
* **STORY** (kind 9) goes out right after the sender's Offer() and before its OFFER on the same ordered channel, and again
  before a re-announce: `[coop] host: STORY for offer #L (xfer X): episode E, main M, sub S done, done crc 0x.., world #W`,
  the guest `[coop] guest: the host's story for offer #L (xfer X): ...`.
* **The guest's gate** (`StoryGateOpen`): the received story-follow save waits until the game has been clear for 3 s and
  the banner was up 5 s (`rules::StoryFollowBlock`: no game state, a movie, in-game cutscene or cutscene, GameOver, Faint,
  Annihilation, boss battles, StrideAreaEvent, Result, FastTravel, AreaChanging, Loading, Setup, SystemPause, InGameActing,
  Subspace, KnotSpace, the terminals, PauseMenu, HandcuffDevice (bit 5, the cuff menu), PrivateRoom (bit 3), StayPrivateRoom (bit 39), a load or setup, riding).
  At the latest after `story_follow_wait_s` (default 120, 10..900), but never into `rules::StoryCapBlock`: no game state
  (nothing is known then: never loaded), a movie, in-game cutscene or cutscene, KnotSpace, FastTravel, GameOver, Faint,
  Annihilation (they end in the game's own load or retry), AreaChanging, Loading, Setup, a load or setup. The gate is
  checked again just before the load call (200 ms after it opened, the slot cache refreshed between: StoryFollowBlock, or
  StoryCapBlock after a cap); a block then puts the save back at the gate (`[coop] guest: story follow: the load of the
  host's save #L waits again (<reason> came before the load call)`), its banner time and cap kept. The game thread takes
  the waiting save only when it is still the one it checked (the worker may replace it meanwhile). Logs: `[coop]
  guest: the host's story moved on: its save #L is loaded once your game is clear for 3 s (never in a cutscene; at the
  latest after N s)`, `story follow waits (<reason>)`, `story follow: clear again after <reason>`, `story follow: loading
  the host's save #L after T s (clear for 3 s|the wait cap; still <reason>)`. A newer host save replaces a waiting one
  (`the story-follow save #L was still waiting: the host's newer save #L' replaces it`). Banners: `Syncing story with
  <host>: once you are clear (<reason>)`, `Syncing story with <host>...`, `Syncing story with <host>: loading their save`.
* **After the load**: `[coop] guest: story follow: in the host's world #W again (save #L)`; 2 s later, once the host's
  position is known, `story follow: teleport to the host (debug action #N: Teleport to partner)` (15 s at most: `no
  position of the host within 15 s: no teleport`); the verify against STORY at 1 Hz for 20 s: `story follow verified
  (episode E, main M, sub S done, done crc 0x..)`, `story follow MISMATCH (host ..., ours ...): the host offers its next
  save` (GSTATE refused, reason 7, for 3 s: the host arms again, twice at most: `the partner's story differs after the
  story-follow load: armed again (K of 2)`), `story follow not verified (the story probe did not read for 20 s)`.
* **story_guest_lock=1** (default 0; guest, host_save=1): `native/mod/story_lock.cpp` detours the game's order start
  `0x1433B80A0` and success `0x1433B82D0` (u8 (DSMissionSystem*, u64 id, u8, u8); their callers include the story graph's
  StartMission / CompleteMission wrappers `0x1433C9C30` / `0x1433C9C80`) and refuses a main order (resource +0x44 category
  0, +0x46 kind 0..1) by returning 0 while the session runs: `[story] guest lock on: ...`, `[story] guest lock: the game's
  start|completion of main Order N (id I) refused: the host leads the story (story_guest_lock=1)` (once per id per 10 s),
  the guest banner `<host> leads the story: main orders start and complete in their game` for 8 s. Byte-checked (the two
  functions and GetMainMissionIdArray `0x1433CD980` for the list +0x618B0); a mismatch or hook failure: `[story] guest lock
  OFF: <why>`. story_jump.cpp's byte checks run at start-up first in this configuration (before the JMPs are in those
  prologues), so story_order / story_save stay on; a story_order start of a main order is then refused by the lock like
  any other. Not proven in a run (no scenario).
* **Off**: `[coop] host: story follow OFF: the story probe's byte check failed|the save watch's byte check failed`; the
  status `action story_follow 0` (`[coop] story follow: host: story follow on; world #W; ...` / `guest: story follow gate
  idle|WAITING for save #L (<reason>); loaded world #W; last verify: ...`). `story_follow 9` (hidden runs, host) fakes a
  story change: a salt in the trigger's key only (STORY carries the real story): `[coop] test: a fake story change (#K):
  ...`, then `story changed (..., TEST: faked)`.

### Section follow (round 32 E, round 33 S2)

The guest follows the host into every section and open region by the same area change: the flashbacks (WW1, WW2, Vietnam),
the Beach, Frange, the nightmares, a section's "moved" chains, the way back out and the open regions (East, Central, West).
The game's own next save there (story follow) then brings the mission state. The WW1 / WW2 / Vietnam flashbacks have no save
at all (the game's save refusal `0x40` is "the area is 500, 510 or 520": `0x142630260`, called by the reasons `0x1433FEA20`;
run 20261128-145639 had the sandbox save refused there), so for them the area change is the only way in.
`scenerules::NoSaveArea`. `section_follow=1` (default; needs `cutscene_sync=1`), `section_hold=1` (default),
`section_follow_area=1` (default; round 33 S2: `0` follows the flashbacks only, the round 32 behaviour). Details, the wire
and every log line: docs/real-partner-body.md section 46.

* **The host**: its area tracker (scene_sync.cpp, the area manager's area and pending area with DSGameState AreaChanging)
  finds a section's start and end and tells the guest (SCN1 AREA, on a change and every 2 s). A start, end or move arms
  story follow at once whatever the story (`StorySectionArm`): the game's next save there (or, after the end, the first in
  the open world) is offered without the 20 s spacing: `[coop] host: story follow: section start (the Beach, area 600): the
  game's next save there is offered at once (none is forced); the guest follows by the same area change`,
  `[coop] host: story follow offer (manualsave3, section start): load #2, ...`. None is forced. A section reached by a save
  load is that load's (its M1 offer), not followed again. A flashback's start says `the game never saves there: the guest
  follows by the same area change; the game's next save out of it is offered at once`.
* **The guest follows** (host_save=1; `AreaFollowTick` in scene_sync.cpp, the pure rules `scenerules::FollowDecide` /
  `ChooseFollowPose`, `storyjump::FollowAreaAt` / `FollowArea` / `FollowTick`): once the host's area has differed from this
  game's for 2 s with no change under way on the host (no AreaChanging, no pending area, not entering or leaving), story_area's
  jump runs without the dev tools' tier gate (the guest of a host-held save session is always sandboxed), behind the same
  world gate and byte checks: RequestAreaChange, the loading screen's Accept, the 3 s stand. It lands at the host's own
  position (1 m behind it, 1 m up, turned its way) when that pose is fresh (< 1 s), received after the host's AREA named the
  area and not a vehicle's; else at the area's arrival point (WW1, WW2, Vietnam, the Beach); else, on the way back, at this
  game's pose before its last follow; else it waits. `[scene] section follow: the host is in the Beach (area 600): this game
  follows by the same area change (area 200 -> 600, at the host's position): ...`, then `[scene] section follow: in area 600
  with the host after 9.4 s` once this game is in that area and out of its load (round 34: not loading, `game::LoadOrSetup`
  off and none of the game-state bits Loading 22, Setup 26, AreaChanging 29, WaitCloseLoadingScreen 41 (the Accept wait);
  before, the line came at the area's first read, mid-load, so its
  time said nothing about the arrival; the guest's `section: this game is in area N with the host` line waits for the same).
  Refused (the world gate: a cutscene, a load, a menu; no pose to land at) it is retried every 3 s
  (`[scene] section follow: the area change to <area> (area N) waits: <why>`, once per reason). A refusal for this game's own
  Sam (the world gate's `Sam is not free: ...`: on a vehicle, in a menu, asleep, a ground snap; `storyjump::FollowRefusedOnSam`)
  waits without a hold (review fix: the hold's input block would keep the player from clearing it). Never within 10 s of this
  game's last area change (no ping-pong through a "moved" chain), never while its own change runs, and never while a save of
  the host's is on its way to this game or loading (story follow: that load lands it in the host's area; the follow waits,
  it does not fight it).
* **The hold** (host_save=1, section_hold=1): while the follow runs the guest is not held, a banner only ("<host> is in the
  Beach: you follow them in", "<host> is back in the open world: you follow them out", "<host> is in the East: you follow
  them there"). It is held only while the follow waits (it cannot run) for a reason other than this game's own Sam, never for
  more than 10 min; while it waits for this game's Sam (a vehicle, a menu) it is a banner only, the input free. With
  `section_follow_area=0` a non-flashback section is the round 32 hold ("...: you join at their next save there", until that
  save's load puts it there; held while it is still in a section the host has left, until the host's next save). Held
  through a whole section with no save inside: a 10 s countdown after its end, then free (the host's exit save follows).
  The host's Game Over, Knot Space and staff roll hold the guest as before; Subspace and a boss battle are a banner. Never at
  the title, in a load or for more than 10 min; the host is never held.
* An area entered by the follow runs the host's mission on the host only until the host's next save there (the guest's game
  has the area, not the mission's scripted events). Unproven: Frange and the nightmares (700, 1100, 1200, 1400) have no
  arrival point, so the follow there needs the host's fresh pose on foot.
* **host_save=0**: the banner only (cosmetic: no hold, no input block, no loads, no area follow).
* Tests: `two-games-section-follow` (an area jump stands in for the section: it enters WW1 without its mission): the guest
  follows in and back out by the area change, a host save in WW1 is refused, the exit save's story follow.
  `two-games-section-follow-beach`: the same into the Beach and back, then the exit save's story follow.
  `two-games-region-follow`: Central -> East and back, at the host's position.

### Cutscenes together (round 33 S3)

The guest plays the host's cutscene in its own game, the same cutscene at the same moment, instead of waiting behind it.
`cut_follow=1` (default; needs `host_save=1` and `cutscene_sync=1`; `0`: the guest waits behind the host's cutscene with the
banner, the round 32 hold). Details, the wire and every log line: docs/real-partner-body.md section 47.

* **The host** (`cut_follow.cpp`): two detours, byte-checked at start-up (a mismatch turns the host's side off, logged):
  DSNotifyStartSequence `0x1433CA200` and the sequence network's Start `0x1424E8520`. A network start (an idle network
  started, the mission's way), the mission's own play fact set (the host's play fact watch, below) or story_cut's play fact
  names the network; every start is stamped when it happens. When the
  host's own cutscene then begins, the host sends SCN1 CUTPLAN {its cut number, how it started (the play fact or an idle
  start), its area, the network's GUID, the play fact's GUID, its Sam's position} to a guest whose SCN1 HELLO takes it, for
  the start that names it (`scenerules::PickPlanStart`, review fix): only a catalogued demo scene's root network (the demo
  list's network column, `storycat::FindDemoNet`; any other network, an ambient or gameplay one, is never sent); a play fact
  start up to 10 s before the begin wins over idle starts; an idle start counts only up to 2 s before it (2 s after) and only
  while its network still runs; two different catalogued networks started at the begin, or the host's Sam not read: no plan.
  `[scene] cut follow: host started network <guid> (play fact <guid>|idle start) cut #N: CUTPLAN sent; demo scene
  cs02_s00850 (row 16); root ...; ...`, or `[scene] cut follow: host cutscene #N (root ...): no CUTPLAN: <why> (...)`.
* **The guest** (role guest of a running session), on CUTPLAN: a network that is not a catalogued demo scene's is held at
  once. When it is in the world in the host's area and plays no cutscene of its own (an area change, the section follow, a
  load of the host's save: it waits), it reads its own registry first (`storyjump::FollowCutsceneHere`, read only; review
  fix: nothing moves Sam for a plan it cannot take). The network here and startable: it starts the same network the same
  way (`storyjump::FollowCutscene`, no dev-tools tier gate, story_jump's world gate and byte checks): a network in its wait
  loop gets the host's play fact (put back 1 s after the network leaves its wait node; a fact in the guest's sandboxed
  save, allowed); an idle network gets DSNotifyStartSequence and its Start. `[scene] cut follow: this game starts the same
  network <guid> (<how>): <result>`. Here but not startable (it runs, it has played, its wait loop without a play fact):
  held. Not here: when its scene is in this world (`storyjump::FollowCutsceneScene`) and Sam is outside its radius (at least
  40 m), Sam is teleported once to the ground at the scene's origin (snap to ground; never to the host's in-cutscene Sam)
  for it to stream in: `[scene] cut follow: teleported to the ground at the scene of the host's cutscene (...): ok`; its scene
  not in this world: held. Not startable within 3 s (of the plan, or of the teleport): the guest waits behind the host's
  cutscene as before (the banner, the hold), `[scene] cut follow: held: <reason>`. A followed run's watch (its play fact
  back, its end) goes on even when the next plan replaces it or is held.
* **Together**: both games then play the same root sequence and are linked (`[scene] linked (guid ...)`; a followed
  cutscene links within 30 s, not 5 s): only the host skips (its skip skips the guest's copy, round 32 C), either player's
  pause pauses both. A guest more than 30 frames behind the host's frame is logged only (at most every 10 s): `[scene] cut
  follow: N frames behind the host (frame F0, host F1): no catch-up (no frame seek is known)`. Review fix: the sequence
  seek-all `0x1424AE820` is no frame seek (decompiled: it runs each event track's `+0x80` at a frame and recurses into the
  child sequences; nothing writes the playhead `+0x378`; the game calls it only from its two skip paths), so it is not called.
* **The end**: the guest stays where its cutscene leaves it; the host's next save (story follow) and the teleport to the host
  bring it back. `[scene] cut follow: the followed cutscene is over here (host cut #N; at most F frames behind the host; K OTGC
  write requests while it ran); this game stays where it ended` (the online gate's count when it is in; else `OTGC write
  requests not counted (the online gate is not in)`). Unverified: whether the guest's copy of the mission's graph builds a
  game-server write (mission progress) or a Steam stat; the hidden runs' supervisor fails a run on `game_server_writes`,
  so `two-games-cutscene-follow` / `two-games-section-follow-beach` must show 0 on the guest before this is trusted.
* **The boss fights' cutscenes are never followed** (round 35 puppet phase 2; every boss mode): a CUTPLAN whose catalogue row
  belongs to mission 615, 20615 or 20610 (the Higgs fights: `cs07_00800`, `cs07_00850`, `cs07_00900`; `scenerules::BossFightCutMission`
  reads the play name's mission, unit-tested) is refused on the guest after the cut follow gate: `[scene] cut follow: held:
  refused: <name> is mission <id>'s boss-fight cutscene (never followed on the guest) (...)`, and `storyjump::FollowCutscene`
  refuses it too (`[story] cut follow refused: ...`). She waits behind the host's cutscene as before (the banner, the hold); her
  world never plays the fight's mission content (docs/enemy-sync.md section 33 "Phase 2"). Test: `two-games-boss-puppet-intro`
  (the host plays row 36 `cs07_00800`; the guest's hold is required, her cut follow start / teleport never).
* **The mission's own play facts** (most story cutscenes: the mission sets the network's play fact, with no network Start, so
  the detours never see it): the host reads, 4 times a second, the play fact of every registered instance of a catalogued demo
  network that has one (`storyjump::HostWatchPlayFacts`, read only: the resource GUID first, then the FactDatabase bool get).
  A 0 -> 1 while the network waits in its loop (started, busy) is the mission's start: `[story] play fact watch: NAME (row
  R): the mission set its play fact F (0 -> 1); its network leaves its wait loop`, reported as a play fact start (the plan
  above). An instance first seen with its fact already true has played (recorded, no start). The fact set and dropped again
  within 250 ms would be missed: that cutscene is then not followed (`no CUTPLAN`), and the guest waits behind it as before.
  The test: `story_cut 1 row 1` sets the play fact as a mission does, not reported (`two-games-cutscene-follow-mission`).
* An older build (no `kCapCutPlan` in its HELLO) is never sent CUTPLAN; one that gets it anyway counts it as a bad SCN1
  message. **host_save=0**: off.
* Tests: `two-games-cutscene-follow` (story point 13: the host's `story_cut 5 16` then `story_cut 1 16` with the guest
  teleported to it; the guest starts the same network by its play fact; linked; the host's skip ends both; `story_cut 3`).

### The section intro (round 34)

A section's intro (WW1's on arrival) plays in both games, each its own copy: it has no CUTPLAN and its root GUID reads 0, so
the GUID link above and the skip mirror's `RemoteSkipApplies` refuse it, and the host's one-shot SKIP comes while the guest is
still loading (runs 20261128-211912 / -212618: hers begins about 8-14 s after the host's). `section_intro_link=1` (default;
the guest's side only, needs `host_save=1` and `section_follow=1`; `0`: the round 33 behaviour) links them:

* **The anchors** (`scenerules::StepIntroTrack`, each tick on the guest): the host's arrival is its SCN1 AREA naming a section
  the guest saw it enter live (a fresh AREA without that section number before; a stale or a first AREA is no arrival); this
  game's arrival is its first tick in that area out of its load (as the section follow line above) after it was elsewhere or
  loading. `[scene] section intro: the host arrived in WW1 (section #N)`, `[scene] section intro: this game arrived in WW1
  (area 500, out of its load) 8.3 s after the host`.
* **The link** (`scenerules::IntroLinked`): the same section; each game's cutscene began within 3 s before / 10 s after its own
  arrival; the two begins at most 60 s apart; the host's GUID 0 matches only a 0 here (a bound story cutscene at her arrival
  is never the copy), a non-zero one an equal GUID or a 0 (the intro binds later: the host's about 4.5 s in, run 212618). The
  guest then counts the pair
  linked like the GUID link (its own skip refused: the skip stays the host's; only the guest computes this link, so the host's
  side of the pause mirror for it is unproven): `[scene] linked (section intro, WW1,
  begins 1.2 s apart: the host's cut #N, ours #M; host guid G, ours G)`. A cutscene that is not part of a section arrival is
  never linked this way.
* **The host's SKIP kept** (`scenerules::IntroSkipKeep`): a SKIP the GUID rule refuses, for the host's current cutscene, that
  is its section intro, while this game follows into that section (the follow waits or runs) or is in it: kept, at most 60 s:
  `[scene] section intro: the host skipped its intro (cut #N, WW1, section #S; its cutscene began 2.0 s after its arrival):
  kept for this game's copy (this game's copy has not begun|this game's arrival is not seen yet|this game's copy plays)`.
  Else the plain refusal with the reason: `[scene] host skipped (cut #N, guid G): ignored here (<why>; ours kind K guid G;
  section intro: <why>)`.
* **Applied** (`scenerules::IntroSkipDue`, each tick): it waits for this game's arrival, then for its copy, then 3 s into it
  (the pause must be able to open), never in a load or over a skip already under way (`[scene] section intro: the host's skip
  (cut #N) waits (<why>)`, once per reason); then the skip mirror's path (open the pause, OnSkip 300 ms later, the 3 s check):
  `[scene] section intro: the host's skip (cut #N) applies to this game's copy (cut #M, 3.0 s in, 12.4 s after the SKIP):
  skipping here too (opening the pause first)`. Dropped: no copy within 60 s (or `60 s passed before it could run (this
  game's cutscene had begun)`), a copy that is not linked to the host's intro,
  the host left its section, a new link session (`[scene] section intro: the host's skip (cut #N) dropped (<why>)`); the pause
  failed: `... NOT applied here (<why>; this game's cut #M, 3.0 s in)`; replaced by a newer SKIP: `... replaced by its newer one`.
* **The 3 s check**: a skip that worked leaves the cutscene state on for about 34 s (run 212618), so the check also counts the
  skip path's own seek-all (`0x1424AE820` called from `0x143574EA5`, about 140 ms after OnSkip; the seek-all detour is the
  probes': hidden runs and `dev_tools=1` only): `[scene] host skipped: skipped here too (the skip path's seek-all ran; the
  cutscene state is still on: ...)`, and for the other watches `...: the cutscene still plays here after 3 s (...), but the
  skip ran (the skip path's seek-all)`.
* `[config] section_intro_link=N`; on the guest `[scene] section intro link on: the host's skip of a section's intro also ends
  this game's copy (section_intro_link=1)` / `... off: host_save=0|section follow is off (...)` / `... off (...)`.
* Unproven: that both copies are the same sequence (no root GUID is read for it); that 3 s into the copy is always enough for
  the pause to open; the 3 s check's seek-all proof outside hidden runs. Test: `two-games-section-intro-skip` (story point 13,
  WW1; only the host skips its intro).

### The guest down in a section (round 35 S0)

Fragile never has a save of her own, so the Seam's way back (a load of her own save) never comes. In run
`20261129-110523-two-games-boss-share-vietnam` she fell out of Vietnam and went down (gs bit 42 PlayerDied, then KnotSpace).
Her section follow then waited forever on its Sam gate (`game::PlacementGate` refuses KnotSpace|bit42), and so did the host's
story-follow save, which the Seam holds (`StoryCapBlock` "KnotSpace": a state that ends in the game's own load). Round 35 S0
adds three guards. They apply to a guest of a host_save=1 session with section follow on, `section_rescue=1` (the default; 0
turns all three off), in a linear section (`scenerules::LinearArea`; kept while she is down). The pure rules are in
`native/mod/rescue_rules.hpp` (`st_rescue_rules_tests`); the game side is in `scene_sync.cpp` `RescueTick`.

* **The fall rescue.** Her z is sampled every tick (`FallStep`: falling is descending at 6 m/s or more; a hitch under 250 ms is
  kept, and a step over 50 m is a teleport that restarts the track). While she falls, a static-layer ray under her runs at
  4 Hz. After 2.5 s of falling (about 30 m), or after 0.8 s when she is already 30 m below the host or over no ground within
  300 m, she is placed at the host's newest position (PlaceOn mode 1, at most 1 s old, in her area, the host on foot), or at
  the game's own safe position (`game::Unstuck`) when there is none. Never while she is carried, and at most once every 5 s.
* **The death guard.** While she falls, and for 3 s after a rescue, ride_together's health setter hook (0x1427400F0,
  byte-checked; installed with `ride_together=1`) drops a write that would take her health below 1 (`DeathGuardBlocks`).
  Combat outside a fall stays lethal (`enemy_hits_lethal_section`). Her death state entry 0x1428FD570 is not hooked: it
  sets bit 42 with no god check and writes many state fields, so skipping it is not safe. A death that does not pass through
  the health setter is left to the fall rescue.
* **The down timeout.** After 20 s down (KnotSpace or bit 42) in a section, her game is moved on (`DownStep`):
  * With a story-follow save of the host's waiting at its gate, or arriving, the coop gate loads it even in the Seam
    (`coop::SetStoryDownForce`, `StoryLoadWhileDown`: only when "KnotSpace" is the gate's only reason; a cutscene, a load, an
    area change or a game over still hold it).
  * Otherwise, with the host fresh in another area she can follow into, her section follow is forced past its Sam gate
    (`storyjump::FollowAreaForced`: the world gate without its PlacementGate step). She lands at the host's position when he
    is on foot in that area, else at the area's arrival point. It is tried again every 10 s while she stays down and no area
    change of hers runs.
  * With the host in her own section, nothing is forced and one line says she waits for his next save or her own input.
* Config: `section_rescue` (session.ini; testenv scenarios may pin it). Logs: docs/hidden-testing.md "Round 35 S0".
* Unproven (no hidden run yet): an area change or a save load started from the Seam; `game::Unstuck`'s safe position inside a
  section; the static layer holding every section's ground.

## 6. Byte checks (coop_session.cpp `kSites`)

| Address | What | Bytes checked | Needed by |
|---|---|---|---|
| 0x142642A00 | ContinueLastSave (its operands name the session `0x147BE6318` and app `0x147BE6330` globals, checked) | `48 83 3D 10 39 5A 05 00 75 11 41 B0 FF 48 8D 0D 1C 39 5A 05 B2 0F E9 55 20 FE FF C3` | both |
| 0x141A13610 | game build string | `40 53 48 83 EC 50 65 48 8B 04 25 58 00 00 00 8B 0D` | both |
| 0x143635620 | SaveGame version | `B0 43 C3` | both |
| 0x1436355A0 | save flags | `48 89 5C 24 08 57 48 83 EC 20 0F B6 D9 33 FF E8` | both |
| 0x142624A70 | title load | `40 56 41 54 41 57 48 81 EC 90 00 00 00 48 8B 05` | host detection; guest load call |
| 0x142624C80 | converted load | `40 56 48 81 EC 80 00 00 00 48 8B 05 A0 C3 93 02` | host detection; guest gate |
| 0x1426393E0 | new world (New Game) | `48 89 5C 24 18 48 89 6C 24 20 56 57 41 54 41 56 41 57 48 83 EC 30 80 B9` | host detection; guest gate |
| 0x14362D750 | in-world load request | `48 89 5C 24 20 88 54 24 10 55 57 41 54 41 55 41 56 48 83 EC 30` | host detection |
| 0x143635630 | slot name resolver | `40 55 53 56 57 41 55 41 56 41 57 48 8D 6C 24 F9 48 81 EC A0 00 00 00` | host detection |
| 0x14190AD20 | Decima string release | `40 53 48 83 EC 20 48 8B 19 48 8D 05` | host detection |
| 0x14327B1A0 | title menu start flow (OnStartGameFlowImpl) | `40 53 48 83 EC 20 48 8B D9 E8 F2 73 D9 FF BA 12 75 ED 63` | guest gate |
| 0x14324F4B0 | load page decision | `40 53 48 83 EC 20 48 8B D9 48 8B 89 B8 00 00 00` | guest gate |
| 0x141A00DA0 | slot cache refresh | `4C 8B DC 55 49 8D AB 28 FE FF FF 48 81 EC D0 02 00 00` | guest refresh |
| 0x1426376E0 | slot exists | `48 83 EC 68 48 8B 05 45 99 92 02 48 33 C4` | guest load call |
| 0x142636990 | pause-menu Load | `48 89 5C 24 10 48 89 6C 24 18 56 48 83 EC 40 41 0F B6 F0 0F B6 EA` | guest load call; host test op 5 |
| 0x142642B20 | QuitGame (its operand names the session global, checked) | `48 8B 0D F1 37 5A 05 45 33 C0 41 8D 50 01 E9 1D 30 FF FF` | guest follows to the title; test op 6 |
| 0x14362B4A0 | a checkpoint exists (session+0x2A0) | `48 8B 81 C8 00 00 00 48 85 C0 74 19 80 78 24 00 75 10 66 83` | test op 7 only |

The session needs "both" plus host detection (host) or the gate, the refresh and (outside hidden runs) the load calls
(guest). A failure there turns the session off for the run: `[coop] host-held save session OFF (...): this game build
differs (... byte check failed)` and a banner "Co-op save session off: ..." for a minute (then in the F9 menu header).
The guest's load calls in hidden runs, QuitGame and the test guard are optional (fallback / stay in the world / test op
refused). The Steam calls of `steam::QuerySelfId` are steam_api64 exports by name (GetProcAddress), not game addresses. The smoke run: `17 byte checks, all ok`
on both games (the test guard was added after it).

**The guest's title screen** (title_wait.cpp `kSites`, 13 checks, plus the vtable slots DS vt[5] = `0x143273060`,
TMF vt[13] = `0x143278430` and vt[14] = `0x143278AB0`, and the two globals through the instructions that name them). A
mismatch leaves it off (`[title] byte check FAILED: ...`, `[title] the guest's title in the game's own menu is OFF
(...): the full-screen waiting panel is used`; the panel's last line says so too); the session itself is not affected.
The boot-logo skip has its own checks (`kSkipSites`, 6, plus the splash vtable's slot 14 = `0x143278770` and the RIP
operands: `0x1432787CC` -> `0x14577D3F0`, `0x1432787F2` -> `0x1457965F8`, `0x14327887B` -> `0x145558F78`); a mismatch
leaves only the skip off (`[title] boot-logo skip OFF: this game build differs (...); the logos play`), the native
title is unaffected. Armed: `[title] boot-logo skip armed: 6 byte checks ok`.

| Address | What (boot-logo skip) | Bytes checked |
|---|---|---|
| 0x143278770 | DSUISplashScreenMenuFunction::Update (vt[14]) | `48 89 5C 24 10 57 48 83 EC 30 C5 F8 29 74 24 20 48 8B D9 C5 F8 28 F1 E8 14 9E D9 FF C5 CA 58 83` |
| 0x1432787CC | its skip-all branch (platform check, SetFocus(+0xA8), menu system, jmp to "page finished") | `48 8B 0D 1D 4C 50 02 48 8B 01 FF 90 58 01 00 00 84 C0 74 28 48 8B 8B A8 00 00 00 45 33 C0 48 8B D1 E8 DE 5F 8D FE 48 8B 0D FF DD 51 02 48 8B 5C 24 48 48 83 C4 30 5F E9 58 63 8A FE` |
| 0x14327887B | state 1 reads the settings-reset dialog flag | `80 3D F6 06 2E 02 00` |
| 0x143277BC0 | OnFinishDecimaLogo (the same end call) | `C7 81 F8 00 00 00 00 00 00 00 48 8B 0D 27 EA 51 02 E9 8A 6F 8A FE` |
| 0x141B1EB60 | menu system: the current page finished | `48 89 5C 24 08 57 48 83 EC 30 48 8B F9 48 8D 0D 4C F8 D6 02 E8 77 27 ED` |
| 0x141B4E7D0 | SetFocus | `48 8B 0D 21 7E C4 03 45 0F B6 C8 45 33 C0 48 8B 89 B8 00 00 00 E9 16 27` |

| Address | What | Bytes checked |
|---|---|---|
| 0x143273060 | DSUITitleMenuDataSource::Update | `48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D AC 24 A0 FC FF FF` |
| 0x143278AB0 | DSUITitleMenuFunction::Update | `48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 40 C5 F8 29 74 24 30` |
| 0x143278430 | DSUITitleMenuFunction::Init (the field map) | `48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 48 8B D9 E8 54 A1 D9 FF` |
| 0x143278469 | in Init: names the menu system `0x1457965F8` (checked) | `48 8B 0D 88 E1 51 02 48 8B 55 30 E8` |
| 0x141B257D0 | data source find-or-create | `48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 49 8B F0 48 8B FA 48 8B E9` |
| 0x14191CBC0 | Decima String assign from char* | `40 53 48 83 EC 20 48 8B D9 49 C7 C0 FF FF FF FF 49 FF C0 42 80 3C 02 00` |
| 0x141B56850 | Tag SetVisible | `3A 91 B0 00 00 00 74 1F 48 8B 05 99 FD C3 03 4C 8B 80 B8 00 00 00` |
| 0x141B1DE10 | FindTagByResource | `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B E9 49` |
| 0x1432778F0 | OnContinueGame | `40 53 48 83 EC 20 48 8B 91 08 01 00 00 48 8B D9 E8 6B CF 00 00` |
| 0x1432799F0 | OnNewGame | `40 53 48 83 EC 20 48 8B D9 E8 A2 8B D9 FF BA 03 00 00 00 B9 01 00 00 00` |
| 0x14327B010 | OnSelectLoadSlot | `48 83 EC 28 48 8B 91 18 01 00 00 E8 50 98 00 00 E8 3B 05 FD FF C6 40 30` |
| 0x143277AD0 | OnExitGame (not hooked: Quit Game must quit) | `48 83 EC 28 66 C7 05 7B E8 96 04 01 01 E8 BE AA D9 FF` |
| 0x1430125B9 | in GetUIGlobals: names the UI globals `0x147C00128` (checked; `+0x2D0` = the title state) | `48 8B 05 68 DB BE 04 48 85 C0 75 1B` |

## 7. Logs, debug action, overlay

Every step is one `[coop]` line: install and byte checks, each detected load (`host: title Continue (type 0xF, index
-1) -> manualsave0 (load #1)`), the follow-up rule, the read (`bytes, sha256, two equal reads in N s`), each offer
(xfer, slot, reason, bytes, sha), WANT / resumes, the transfer's end (chunks, bytes, seconds), the partner's RESULT
(with chunks, bytes, seconds, resumes, restarts, link retransmits for that offer), the guest's receive (`received N bytes
in N s (KB/s), sha256 equal ... dropped chunks, resumes, sha retries`), its write, refresh, load call and "in the world
after N s", gate blocks (the first 20, then every 50th), phases, link loss and return, QuitGame, version differences.
The guest's title: `[title]` lines (hooks in, or OFF with the reason; `lst_title_menu_list (title page #n): 8 items
(...); 3 to hide`; `native waiting title ON (title page #n)`; each new label, the transfer's percentage at most once a
second; presses ignored; `the game's own title menu is back`). `coop_session 0` on the guest adds `[coop] status:
native title installed; wanted 1, label in the menu 1, menu update 0.0 s ago, items hidden 3, presses ignored 0, faults 0;
boot logos skipped` (or `skip armed`, `not skipped`, `skip faulted`, `played`).

Debug action **Coop session** (`action coop_session <op> [a b]`): 0 status; 1 `<ms>` drop every received datagram for
ms (hidden runs only: the link-loss and late-join scenarios use it on both games); 2 offer the newest save of the
current world now (host);
3 accept the teleport offer (guest); 4 log the slots (host); 5 `<type> <index>` the pause menu's Load on the host
(hidden runs); 6 QuitGame on this game (hidden runs); 7 the checkpoint retry request as the Game Over screen's caller
`0x142DCAC60` makes it: `0x14362D750(session+0x2A0, 4, -2, 2, 5, -1, 1)` while `0x14362B4A0` says a checkpoint exists
(host, hidden runs; the -1 argument is a guess, the caller passes its own); `7 1` only asks whether a checkpoint exists
(always ok, for polling); `7 2` makes the request even without one (the game itself ignores a -2 / reason 5 request
without a checkpoint, so only the host's detection sees it); 8 `<0|1|2|3>` (guest, hidden runs) 3: the game's own title
menu comes back (title_wait restores it), no panel, no input block, so the gate alone holds the title; 1 / 2 hide the
fallback panel / lift its input block too (with the native title there is no panel: "the native waiting title is on");
0: all as before; 9 `<type> <index>` a slot stands in for a New Game's first save: it is dropped from the New Game
baseline, so the read-only 1 Hz poll offers it (host, hidden runs; nothing is written).

The overlay draws the co-op screens only with its swapchain-creation hooks (like the name tags); with a host-save
session the overlay is installed even with `debug_menu=0`.

## 8. Hidden tests (tools/testenv/scenarios)

All with `Start-TestRun.ps1 -Scenario <name> -SeedSaves complete-100 -GuestSeed profile-only` (the guest's scratch has
no slot; the host's has the 100% save; the `launcher` scenarios without `-GuestSeed`: the launcher's local-guest folder
is profile-only already), foreground, one at a time:

| Scenario | Proves |
|---|---|
| `two-games-hostsave-title` | the guest's title in the game's own menu, never the ImGui panel (`T0-guest-boot` black, `nolog [overlay] co-op waiting screen shown`), the boot logos skipped: only the label and Quit Game (`T1`), DOWN selects Quit Game (`T2`), A on the label ignored (no dialog, no gate block), a 12 s link loss ("Reconnecting to the host...", `T3b`), the transfer's percentage (`T4`) and "Loading the host's save..." (`T5`), then the world; the host's title the game's own (`T1-host-title`) |
| `two-games-launcher-local-title` | the same on the launcher's own Local test files (`launcherini local-test`, no `-GuestSeed`): the session ON from the launcher's `host_save=1`; the guest filmed from its first frame (`L0-guest-boot-00..07`, ~0.7 s apart, pad A / START between them: black, then the title, never the panel), the boot logos skipped, the title page's first frame (`L0-guest-title-first`), the native label and Quit Game (`L1`), A on the label ignored (`L1b`), no world, no player and no gate block before the host's Continue, transfer (`L2`), "Loading" (`L3`), the load 3 s after the page (`the title is ready for the load (the game's own title page is up)`), world (`L4`); the host's title and logos unchanged (no `[title]` line) |
| `two-games-hostsave-title-fallback` | `@guest ini coop_test_title_off=1` (hidden runs only): the native title not installed, so the old full-screen panel from the start with its reason line (`FB1-guest-panel`), the logos play, the load by the time rule (`the title is ready for the load (the time rule)`), the world |
| `two-games-hostsave-continue` | the guest's native title; A on the label ignored; with the game's own menu back for the test (`8 3`: every item and the "New Game" label restored, `02a`) the whole New Game path (OK, difficulty, OK, text size) ends at the gate (`gate: BLOCKED ... New Game`); the host's Continue over channel 4; the guest's title load from that state; both at the same spot (snapshots) |
| `two-games-hostsave-reload` | the host's in-world Load of autosave18 (`coop_session 5 4 18`) followed in the guest's world (manualsave6); then the host's QuitGame and the guest following it to the title (D1-4); its new title page (#2) hides CONTINUE / LOAD GAME although the guest now has manualsave5/6; A on the label ignored; Quit Game (DOWN, then `@guest quit pad`) ends the guest's game with exit code 0 |
| `two-games-hostsave-retry` | the -2 Retry request (`coop_session 7 2`: no checkpoint exists in a freshly loaded world, see 9), the approx newest-autosave offer, the guest's in-world load |
| `two-games-hostsave-newgame` | the host's New Game (one DOWN, OK, difficulty, OK, text size), the guest's "you join at their first save" state for 35 s, then autosave18 standing in for the first save (`coop_session 9 4 18`): offered (reason 2) and loaded at the guest's title |
| `two-games-hostsave-linkloss` | a 20 s outage (banner, no reload), then a 75 s outage (back to the waiting screen after 60 s, the newest save on return) |
| `two-games-hostsave-late` | the host in the world before the link exists; the stale Continue offer cancelled; late join with the newest save; the teleport offer accepted |
| `two-games-hostsave-version` | `@guest ini coop_test_build=...`: both sides report the difference (the guest's title label, the host's banner with both builds; the guest's builds in its log), RESULT version, nothing written |
| `two-games-story-follow` (`-SeedSaves story-pack`) | round 32 D: the fake story change and the sandbox `story_save 1`: the reason 6 offer `load #2, world #1`, STORY before it, the guest's gate (clear for 3 s), the load, `in the host's world #1 again (save #2)`, verified, the teleport; no `a new world` on the host |
| `two-games-story-follow-gate` (`-SeedSaves story-pack`) | round 32 D: the guest's cuff menu (the pad's START) open when the save arrives: `story follow waits (HandcuffDevice\|PauseMenu\|SystemPause)`, nothing loaded for 10 s, the menu closed (A for the OK of a notice over the map, then START), `clear again`, the load after 3 s clear (not the wait cap), verified |
| `guest-refuse-unredirected` | the supervisor's `guest unredirected` directive: the guest's session.ini has `host_save=1` and no redirect; exit `0x53540006` and `sandbox-refused.txt` within 15 s (summary `guest_refused_as_expected`) |

Checks on every run (supervisor): real tree unchanged, 0 cloud uploads, restore complete; the guest's scratch diff
should hold only `incoming\`, `manualsave5/6`, its own autosaves and `profile.dat`.

## 9. Hidden runs (2026-11-19) and what is not verified

**2026-11-20, the guest's title screen** (all `pass`: game and guest exit 0, real saves unchanged, restored, 0 cloud
uploads, no violation):

| Run | Scenario | Result |
|---|---|---|
| 20261120-031041 | two-games-hostsave-title | first build: label, items hidden, A ignored, transfer, load, world |
| 20261120-031529 | two-games-hostsave-reload | title page #2 after QuitGame (CONTINUE / LOAD GAME stay hidden with manualsave5/6), A ignored, Quit Game: guest exit 0 about 4 s after A |
| 20261120-031830 | two-games-hostsave-version | the label "Game versions differ: update both games", the banner with both builds |
| 20261120-032248 | two-games-hostsave-title | + "Reconnecting to the host..." during a 12 s link loss, "Waiting for ..." again after it |
| 20261120-032439 | two-games-hostsave-continue | found: after `8 3` the restored NEW GAME label was empty (the saved label had been taken before the game wrote its own); fixed with the title state's `+0x81` (the game rewrites its labels) |
| 20261120-032712 | two-games-hostsave-continue | final build: the restore shows every item and "New Game" (`02a`), the New Game path ends at the gate, Continue, world |
| 20261120-032917 | two-games-launcher-local-title | final build, on the launcher's Local test files (`host_save=1`, `second_instance=1`, `my_character=fragile_suit`): native title, transfer, "Loading" straight after the transfer, world |

**2026-11-20 (later), native only** (all `pass`: game and guest exit 0, real saves unchanged, restored, 0 cloud
uploads, no violation):

| Run | Scenario | Result |
|---|---|---|
| 20261120-095126 | two-games-launcher-local-title | the launcher's Local test files: guest black from its first frame (no panel), logos skipped at 6.06 s, title page 6.14 s, "Waiting for the host to start the game" 6.19 s; pad A / START during the boot and A on the label: nothing; transfer, load 0.0 s after the save was written (the page had been up for 13 s), world |
| 20261120-095318 | two-games-hostsave-title | title page 5.86 s; label, Quit Game, A ignored, Reconnecting, transfer, load, world; no panel |
| 20261120-095458 | two-games-hostsave-continue | no panel; A ignored; `8 3`: the New Game path ends at the gate (`gate: BLOCKED ... New Game`); Continue; load; same spot |
| 20261120-095720 | two-games-hostsave-title-fallback | `coop_test_title_off=1`: the panel with the reason line, the logos play, the load by the time rule (31.4 s), world, the panel hidden |
| 20261120-095852 | two-games-hostsave-reload | title page #1 at 5.6 s; in-world reload; QuitGame back to the title (page #2, the label) |
| 20261120-100132 | two-games-hostsave-late | late join: the save written at 64.7 s, the load at once (the page up since 5.8 s), world |
| 20261120-100337 | two-games-launcher-local-test | regression on the Local test files: no panel (W1 the native title), transfer, vehicles, riding accepted |

Not verified for the title: a real mouse on the menu (the handlers are the same for a click); a non-English game
language (the label is our English text; the restored labels are the game's own); a host name other than "the host"
(the partner's name arrives with the pose frames, which the host sends only in the world, so at the title the label
says "the host"); the emergency stop's restore (the `8 3` restore uses the same path); a game notice (offline mode)
over the native title (none appeared in these runs).

All with `-SeedSaves complete-100 -GuestSeed profile-only` (the refusal without `-GuestSeed`), foreground, one at a time.
Every run: result pass, both games exit 0 (the refused guest: 0x53540006), real tree unchanged, restored, no violation,
0 cloud uploads; the host's scratch changed only by the game (profile.dat; its own autosave4 in the link-loss run); the
guest's scratch only by manualsave5/6, its own autosave0 and profile.dat (plus the empty slot folders the game creates).

| Scenario | Final run | Transfer | Position (host / guest snapshot) |
|---|---|---|---|
| continue | `20261119-081556` | 1,762,768 B in 4.2 s (408 KB/s, burst), RESULT 14.0 s after the offer; gate blocks 1 (New Game) | equal (-1100.18, 273.92, 352.49) |
| reload | `20261119-072416` | #1 439 KB/s; #2 (autosave18, in the world) 1,778,586 B in 4.2 s, RESULT 10.6 s; gate blocks 1 (Continue); QuitGame reached the title in 0.6 s | equal after both loads |
| retry | `20261119-073512` | autosave1 (approx) 1,767,433 B, RESULT 10.7 s | the host does not move (no checkpoint), the guest at autosave1: 2.2 m apart |
| newgame | `20261119-074529` | autosave18 as the first save, 191 KB/s (the host is "in the world" in the intro: no burst), RESULT 18.6 s | the guest at autosave18; the host in the intro |
| linkloss | `20261119-081221` | 20 s: banner, link back, no reload; 75 s: QuitGame after 60 s (title in 0.6 s), then late join of autosave4 (written by the host's game in the run), 191 KB/s | 0.64 m (the host moved after its autosave; teleport offered) |
| late | `20261119-080310` | the stale Continue offer cancelled on reconnect; manualsave0 for late join, 192 KB/s; teleport accepted | equal after the teleport |
| version | `20261119-080515` | RESULT version, 0 bytes sent, nothing written; both screens show the two builds | - |
| guest-refuse-unredirected | `20261119-080645` | the guest exits 0x53540006 after 0.09 s; `sandbox-refused.txt` names host_save | - |

Not-M1 regressions on the same build: `two-games-vehicle-state` (`20261119-080713`), `two-games` (`20261119-080949`),
`sandbox-alive -SandboxSession` (`20261119-081108`, ended by the supervisor as designed): pass.

**After the review fixes** (the account the game runs as, the current world's newest save, one load at a time, the
receiver's new link session, the title-ready wait, the offer after the title load returns, the reader's `.dattemp`
rule, the load calls required, the emergency stop, the BOM; same flags, foreground, one at a time), every run pass,
exit 0 / 0 (the refused guest 0x53540006), saves unchanged, restored, no violation, 0 cloud uploads:

| Scenario | Run | What the fixes changed in it |
|---|---|---|
| guest-refuse-unredirected | `20261119-085010` | as before (exit 0x53540006 after 0.09 s) |
| continue | `20261119-085035` | `the game runs as Steam account N` on both (transport udp); equal snapshots |
| late | `20261119-085258` | late join: `nothing written since this world's load: its own slot, manualsave0`; equal after the teleport |
| retry | `20261119-085501` | the approx offer is the world's own slot (manualsave0), not an older autosave: host and guest now at the same spot |
| linkloss | `20261119-085659` | rejoin: `the newest save of this world is autosave4`; title load 22 s after QuitGame reached the title |
| reload | `20261119-090027` | as before |
| newgame | `20261119-090241` | the baseline from the game's own account folder |
| version | `20261119-090457` | as before |
| two-games (old mode) | `20261119-090615` | regression: pass |

**Bugs the runs found (fixed):**

* A profile-only guest's title has NEW GAME selected; A opens "Starting a new game ... overwriting" with **Cancel**
  selected, then a difficulty page, a second confirmation (Cancel selected) and Change Text Size before the start flow
  (runs 20261119-071338, -071826). The old scenario's presses never reached the gate. The scenarios now walk it.
* The game writes its own saves with leftovers after the NUL of each size field: every in-session autosave of the host
  failed `ValidateCheckpoint` (`bad_size_field`), so a late join or a rejoin after a lost link offered nothing (run
  20261119-074751). Fixed in `SizeField`; unit test added.
* A link back after an outage keeps its link session: the coop layer never saw a new session, so the stale Continue
  offer went to a late guest (run 20261119-080005). Fixed (section 5).
* A newest save that cannot be read is now skipped for the next newest.
* Testenv: the guest's scratch diff used the host's "before" manifest (a profile-only guest showed every stripped slot as
  removed); the supervisor now writes `saves-guest-scratch-before.txt`.

**Infeasible in a hidden run, and what is proven instead:**

* **Retry with a real checkpoint.** Every load request except (-2, reason 5) clears the checkpoint record
  (0x14362D750: `memset(session+0x2A0+0xC8, 0, 0x200)`), so a freshly loaded world has none until play passes a
  checkpoint; runs 20261119-072858 and -073105 polled 0x14362B4A0 for over 3 minutes (standing and walking): absent.
  0x14362D750 with (-2, 5) checks 0x14362B4A0 itself and returns without acting, so `7 2` is safe: it proves the
  detection (`host: Retry ... -> the newest autosave`), the approx offer and the guest's in-world load; the host stays
  where it is. Where a real retry puts the host (versus the newest autosave) is still unmeasured.
* **A New Game's first save.** The intro stops at HDR Settings (START / A did not pass it in 150 s, run
  20261119-074037) and its opening runs far longer than a run. Proven instead: the New Game detection, the "you join at
  their first save" state on both screens, the baseline, and the poll -> offer -> guest load path with an existing slot
  standing in (`9 4 18`).

**Still not verified:** the virtual-pad fallback (every byte check passed, so it never ran); a host read colliding with
the game's own rename of the same slot (the game's MoveFileExW fails while our handle is open, proven on scratch files;
the reader now skips a slot with a `checkpoint.dattemp` and holds its handle only for one read, but a save that starts
during those milliseconds can still lose its rename; no collision seen); the title-ready wait is time, not a signal
from the game (a guest whose title takes longer than ~30 s to come up, or a notice left open, is not covered); an
emergency stop and the several-accounts refusal (unit logic only, no hidden run makes the tick fault or seeds two
accounts); the guest's online features (D1-8); the host's real Retry spawn versus the newest autosave; a real New
Game's first autosave. Leave closes the game with WM_CLOSE. (Before 2026-11-20, behind the full-screen panel, A on
CONTINUE, a guest back at its title with manualsave5/6, was refused by the gate and the title stayed black behind the
panel, run 20261119-072416; the native title now hides CONTINUE and ignores A.) The waiting screen's host line ("The host is in the game") is the last state
heard while the link is down.
