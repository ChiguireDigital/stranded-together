# Development

Developer material moved out of the README in round 49 (M15 G135). Player-facing feature details that used to be in the
README are in [features.md](features.md).

## How it works

| Piece | Where | Notes |
|---|---|---|
| Loader | `native/mod/dllmain.cpp` → `winhttp.dll` | ds.exe imports winhttp; the proxy forwards all 92 exports to System32 and starts the mod on its own thread. Does nothing unless `stranded_together\session.ini` exists. |
| Engine bindings | `native/mod/game_api.*` | Local player, Get/SetWorldTransform, EntityResource::CreateEntity, Entity::Remove — found by RE, located by signature. See [reverse-engineering.md](reverse-engineering.md). |
| Frame hook | `dllmain.cpp` | MinHook on the game's `SteamAPI_RunCallbacks` wrapper (main loop). |
| Sync | `native/mod/player_sync.*` | Sends local pose, interpolates the partner (position lerp + rotation slerp), spawns the partner from the local player's own EntityResource. |
| Link | `native/mod/link.*` + `native/net/*` | DDT's link v2 (HMAC-authenticated handshake, keepalive, RTT) over Steam or UDP. |
| Steam | `native/mod/steam_owner.*`, `steam_transport.cpp` | Gets `SteamNetworkingMessages002` from steamclient through the game's old steam_api (same trick as DDT on MGSV). |
| Launcher | `native/launcher/*` → `StrandedTogether.exe` | DDT's launcher, rebranded: Host / Join / Solo test, Debug page, checks the install against `package.json`, writes a one-shot `session.ini`, starts DS through Steam, updates itself from GitHub Releases. See [launcher.md](launcher.md). |

The session model (the host's save, the guest's sandbox copy, the save transfer, story / section / cutscene follow) is in
[coop-session.md](coop-session.md); world, enemy and partner-body sync in [world-sync.md](world-sync.md),
[enemy-sync.md](enemy-sync.md) and [real-partner-body.md](real-partner-body.md); the plan and status of every gap in
[coop-roadmap.md](coop-roadmap.md).

## Build

Visual Studio 2022 Build Tools (or newer) and CMake 3.20+.

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

Outputs: `build/Release/winhttp.dll` (the mod), `build/Release/StrandedTogether.exe`
(launcher), `build/Release/st_fakepeer.exe` (test partner).

Release zip: `.\tools\package.ps1` builds and writes `dist\StrandedTogether-<version>.zip`
(see [packaging.md](packaging.md)); `.\tools\deploy.ps1 -Package` installs it into
the game folder for a test. A release (version bump, clean build, all tests, zip, tag, GitHub
release that the launchers offer): `.\tools\release.ps1 -DryRun`, then `.\tools\release.ps1`
(see [releasing.md](releasing.md)).

## Testing

See [testing.md](testing.md) and, for the real game on a hidden desktop, [hidden-testing.md](hidden-testing.md)
(`tools\testenv\Run-Batch.ps1`). The two-PC test with a friend: [friend-test.md](friend-test.md).

1. **Solo, no network** — `tools\deploy.ps1 -Session echo`, start DS from Steam, load a save.
   A second Sam should follow your path 2 s behind you, 1.5 m to the side.
2. **One PC, real network path** — `tools\deploy.ps1 -Session udp-host`, start DS, then run
   `build\Release\st_fakepeer.exe --role guest --local 27556 --remote 27555`.
   The fake partner circles you.
3. **Two PCs over Steam** — both put `StrandedTogether.exe` + `winhttp.dll` in the game folder;
   one clicks Host and sends the code, the other pastes it under Join.

In game: **F6** logs both positions to `stranded_together\stranded_together.log`, **F7**
respawns the partner. `tools\deploy.ps1 -Uninstall` removes the DLL again.

The README's screenshots come from the hidden scenario `two-games-readme-shot` (see hidden-testing.md, "README
screenshot").

## The launcher's Debug page

- **Options:** **Debug tools only (solo)** starts the game with just the in-game debug menu and logging (no partner, no network), or the **Echo test**; echo delay and offset, send rate, interpolation delay, waking the partner clone, verbose logging, the **in-game debug menu** on/off with its key (**F9** by default, F1–F12), **Lock the mouse to the focused game window (Local test)** (default on, Local test only), and **Partner body**: **Real character (experimental)** (default) or **Hologram**: how your partner is drawn on your screen, and with Hologram your partner sees you as a hologram too (a hologram game does not send your character). These options go into every game started from the launcher.
- **Files and log:** open the mod folder or log, a live tail of `stranded_together.log` with **Copy log**, **Copy error.txt** (the game's crash report), **Disable mod / Enable mod** (renames `winhttp.dll` ↔ `winhttp.dll.disabled`) and **Clear session** (deletes `session.ini`).
- **Debug → Test saves → Local two-player test** (two games on one PC) plays the host-held save session: the guest window waits for the host and loads the host's save, the vehicles are shared, you can ride together. Both games run on copies of the test save, never on your own saves. The mouse stays inside the game window you play in: **F10** jumps to the other game's window (F11 when your menu key is F10), **Alt+Tab** or the Win key leave, **F9** opens the debug menu in the game in front.

## Dev tools

Tick **Dev tools** on the Debug page and the in-game debug menu (F9) gets a **Dev tools** tab (mouse or pad, on the host and
the guest): spawn any of the game's 14 vehicles (roadster, truck, trike and their variants) in front of you, remove the last
one or the nearest, repair and recharge a vehicle; refill health, stamina and battery; god mode and infinite ammo; teleport
to your partner, to your newest map marker (or one you pick) or to any delivery point, city, prepper, camp, post box or
distribution center of the current region (you land beside it, facing it, not inside it; if no spot beside it works you
are put back where you started); time of day; timefall on (light or heavy) or clear skies; bring back every MULE and
terrorist, remove them, or reset the BTs; new boots and chiral crystals; **Give** weapons, throwables, tools, equipment and
supplies (one group a press, up to 30 kg; weapons and gear only, never vehicles, upgrades or story items).

Anything that changes what a save keeps (vehicles, weather, enemies, items) works only on a test save, such as the Local
test: a game on your real save refuses it and says why. In a co-op session a vehicle you spawn is the host's, shared with
both games; the guest's spawn is asked of the host's game. God mode does not stop a fatal fall. Every tool is also a debug
action for the hidden tests ([debug-actions.md](debug-actions.md), "Dev tools").

The tab's **Story** section shows where the story stands (episode, the orders in progress, how many are done) and lists the
test save's manual saves as **story points**: pick one and **Load story point** jumps there with the game's own Load Game
(test saves only; in a co-op session the host loads and the guest follows). `tools\testenv\Story-Library.ps1` collects saves
at known story points into one test-save folder (`testenv-saves\story-pack`) to pick for the Local test. There is no mission
skip: the game's orders are scripted and a forced start can soft-lock the story ([dev-tools.md](dev-tools.md)).

**Story jump tools** (test saves only, for testing story sync): **Save here** makes a new story point, **Area** jumps to
another area (WW1, WW2, Vietnam, the Beach) and back, **Orders** go to or start an order, **Cutscenes** lists the demo
scenes loaded nearby, **Go to scene** takes Sam to one and **Play** starts it the way its mission does, and **Movies** plays
one of the game's movies ([dev-tools.md](dev-tools.md), "Story jump tools").
