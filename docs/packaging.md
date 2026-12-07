# Building a release zip

Players install Stranded Together the way they install Diamond Dogs Together:
extract one zip into the game folder and run the launcher from there. The
same zip, attached to a GitHub release, is what the launcher's updater
downloads and installs; `tools\release.ps1` makes the release
([releasing.md](releasing.md)).

## The zip

`tools\package.ps1` makes `dist\StrandedTogether-<version>.zip`. Its root is
the DEATH STRANDING DIRECTOR'S CUT folder (the one with `ds.exe`):

```
StrandedTogether.exe                        the launcher (Play, In game, Tools, Debug, About)
winhttp.dll                                 the mod (winhttp proxy; idle without session.ini)
stranded_together\package.json             what the launcher checks (below)
stranded_together\README.txt               install, play, debug, uninstall (tools/launcher/package-readme.txt)
stranded_together\THIRD_PARTY_NOTICES.txt  MinHook (BSD 2-clause) and Dear ImGui (MIT) licences
stranded_together\FRIEND-GUIDE.txt         the plain-language guide for the player who joins (tools/launcher/FRIEND-GUIDE.txt)
stranded_together\Collect-Logs.bat / .ps1  the redacted logs zip without the launcher (round 49, G132)
stranded_together\Uninstall.bat / .ps1     removes the mod from the game folder (round 49, G130)
```

Everything but the exe and the dll is under `stranded_together\`: every
released launcher's updater refuses a zip with any other entry (a root-level
`FRIEND-GUIDE.txt` would make 0.51.0 and older refuse the update to 1.0.0),
so the guide sits next to `README.txt`, which points at it.

**FRIEND-GUIDE.txt** (round 49, M15 G130) is for the other player, a
non-developer: what is needed (DEATH STRANDING DIRECTOR'S CUT on Steam,
Windows 10/11, Steam running, Steam friends, the same Stranded Together
version), install (and "say No if Windows asks to replace winhttp.dll the
first time": another mod uses it), SmartScreen, Join with the host's code
(the version check, the waiting title, the save transfer), what to try in a
first session, Collect logs (and Collect-Logs.bat when the launcher does not
start) and what the zip holds, known limits, update, uninstall. ASCII + CRLF;
`@VERSION@` becomes the package version.

**Uninstall.bat** (`Uninstall.ps1`, Windows PowerShell 5.1, ASCII, CRLF):
refused while `ds.exe` or `StrandedTogether.exe` runs from the folder (exit
2), asks for Y (`-Yes` for tests), then removes `StrandedTogether.exe`
(`.old`, `.st-new`, `.st-old`), `winhttp.dll` / `winhttp.dll.disabled` only
when they are ours (the launcher's byte check; another program's is kept and
named), and everything in `stranded_together\` except the host's save
backups (`backups\`, kept unless `-RemoveBackups`; the script says where).
The `.bat` then deletes the two scripts and the folder when it is empty
(`(goto) 2>nul & del ...`). Nothing outside the game folder is touched (the
saves, `Documents\Stranded Together\Textures`).

The same files are staged in `dist\StrandedTogether-<version>\`. `dist\` gets
its own `.gitignore` (`*`) the first time, so nothing there is committed.

## Making one

```powershell
.\tools\package.ps1                                 # configure build-package\ (first time), build, test, stage, zip
.\tools\package.ps1 -BuildDir build -NoBuild        # package the binaries an existing build folder already has
```

| Option | Default | |
|---|---|---|
| `-BuildDir` | `build-package` | CMake build folder; configured with `-G "Visual Studio 17 2022" -A x64` if it has no cache. |
| `-Config` | `Release` | |
| `-NoBuild` | off | Package `<BuildDir>\<Config>\winhttp.dll` and `StrandedTogether.exe` as they are (a warning names a binary that is older than its sources). |
| `-SkipTests` | off | Otherwise `st_launcher_core_tests.exe` and `st_launcher_update_tests.exe` must pass. |
| `-OutputRoot` | `dist` | |

The script refuses a `winhttp.dll` that is not the Stranded Together proxy,
takes the version (`X.Y.Z`) and build id (`ST_BUILD_ID`, `X.Y.Z+<git short
hash>` once the repository has commits) from the build folder's
`generated\launcher\st_launcher_version.h`, and after zipping reopens the zip
and compares every entry with `package.json`, then runs the launcher's own
check of the zip (`st_launcher_update_tests --verify-zip <zip> <version>`,
the `VerifyUpdateZip` that Update now runs before installing) when that
program is in the build folder.

**The audit** (round 49, M15 G130), before zipping: the stage holds exactly
the package's list (nothing else, so no log, session file, save, seed or test
file can slip in); every `.txt` / `.bat` / `.ps1` is ASCII (the licence
texts aside); no file, the binaries included (Latin-1 and UTF-16 views),
contains the builder's Windows user name or profile folder (so no path of
this PC's saves, logs or Documents either; the public GitHub owner in the
update URL is taken out first); no text file names `build-testenv`,
`testenv-saves`, `tools\testenv` or `tools\devdash`. The binaries name the
hidden-test tools on purpose (the mod's automation guard tells a stray
`automation=1` to run `tools\testenv\Restore-TestRun.ps1`; the launcher's
`--help`), and carry the checkout's path in Dear ImGui's assert strings and
the PDB path (`C:\Projects\...`, no user name). Checked once with a planted
profile path and a planted `tools\testenv` in the guide: both refused. It works in PowerShell 7 and Windows
PowerShell 5.1.

What the updater requires of the zip (so keep it when changing this script):
only `StrandedTogether.exe`, `winhttp.dll` and files under
`stranded_together/`; `stranded_together/package.json` with `product`, `v: 1`
and the release's `version`; every other entry listed once in `files[]` with
its SHA-256 (and `size`); nothing the launcher or the mod writes at run time
(`session.ini`, `launcher-settings.json`, logs). The asset name on GitHub must
be exactly `StrandedTogether-<version>.zip`.

Both binaries always come from one build folder: the launcher compares
`build_id` with its own and reports a mismatch otherwise. Two players need the
same zip (the link handshake compares build ids too).

## package.json

```json
{
  "product": "stranded-together-package",
  "v": 1,
  "version": "0.1.0",
  "build_id": "0.1.0+abc1234",
  "built_utc": "2026-11-16T14:28:10Z",
  "config": "Release",
  "source_commit": "<40 hex>" | null,
  "source_dirty": false | null,
  "game": { "app_id": 1850570, "ds_exe_sha256": "...", "steam_api64_sha256": "..." },
  "files": [
    { "path": "winhttp.dll", "sha256": "<64 hex>", "size": 525824 },
    { "path": "StrandedTogether.exe", "sha256": "<64 hex>", "size": 1532928 },
    { "path": "stranded_together/README.txt", "sha256": "...", "size": 2767 },
    { "path": "stranded_together/THIRD_PARTY_NOTICES.txt", "sha256": "...", "size": 6150 }
  ]
}
```

`source_commit` is `git rev-parse HEAD` (null without commits), `source_dirty`
whether `git status --porcelain` listed anything. `game` repeats the tested
`ds.exe` / `steam_api64.dll` hashes from `native/launcher/core/core_install.hpp`
(information only; the launcher uses its own constants).

The launcher (`core::ReadPackage`, `core::CheckMod`) needs `product`, `v: 1`,
`version` and exactly one `winhttp.dll` row; then:

| In the game folder | Launcher |
|---|---|
| `winhttp.dll` hash = the row, the exe = its row, `build_id` = the launcher's | "Mod 0.1.0" |
| ours, but a hash or the build id differs, or package.json is damaged | warning "The mod files don't match"; play still allowed |
| ours, no package.json | "Mod: development build" |
| another program's winhttp.dll | co-op blocked; the file is never touched |
| only `winhttp.dll.disabled` (ours) | "The mod is switched off" + Enable mod |
| nothing | "Install the co-op mod first" |

## Installing it for a test

```powershell
.\tools\deploy.ps1 -Package                                   # the newest dist\StrandedTogether-*\ folder
.\tools\deploy.ps1 -Package -PackagePath dist\StrandedTogether-0.1.0.zip
.\tools\deploy.ps1 -Uninstall                                 # our DLL(s), the exe, session.ini, package.json; logs stay
```

`-Package` checks every file against `package.json`, refuses while `ds.exe`
runs from the folder and never overwrites another program's `winhttp.dll`.
A plain developer deploy (`deploy.ps1` without `-Package`) copies
`build\Release\winhttp.dll` and `StrandedTogether.exe` and removes an old
`package.json`, so the launcher shows "development build".

## Checking a package (tools\Test-Package.ps1)

```powershell
.\tools\Test-Package.ps1 -Zip dist\StrandedTogether-1.0.0.zip -OldZip dist\StrandedTogether-0.51.0.zip
```

Never the real game folder: a scratch copy of the game folder's own
top-level files (`ds.exe`, `steam_api64.dll` and the game's DLLs; never the
installed mod or `error.txt`) plus a stand-in `data\` and `settings.cfg`,
with a SHA-256 manifest taken first. Install part: the zip extracted (every
package.json file in place), `--selftest` (exit 0, "ours, matches
package.json"), `--write-session local-test`, `--collect-logs`,
`Collect-Logs.ps1` under Windows PowerShell 5.1, `Uninstall.bat -Yes` (the
folder equals the manifest), kept save backups, a switched-off mod, a
foreign `winhttp.dll` kept, the refusal while a `StrandedTogether.exe` runs
from the folder. Update part (`-OldZip`): the older release installed, a
loopback feed (`python -m http.server` on 127.0.0.1, GitHub's JSON with the
new zip's size and digest), the OLD launcher started with `--update-feed ...
--update-now` on a private desktop (nothing on your screen; the new launcher
it starts inherits that desktop; texture extraction off in its settings),
its `launcher.log` steps through the new launcher's `update=finished`, every
file matching the new package.json, no leftovers, then `Uninstall.bat` and
the manifest again. Exit code = failed checks; the work folder goes after a
pass (`-Keep` keeps it).

The real game with a package: `Start-TestRun.ps1 -PackageDir <extracted
zip>` (docs/hidden-testing.md) deploys the package's `winhttp.dll` and has
its `StrandedTogether.exe` write the Local test's files; scenario
`two-games-package-local-test`.

## Checked so far

**Round 49 (M15 G130):** `package.ps1 -BuildDir build -NoBuild -OutputRoot
<scratch>` (0.51.0+3f0a51-87; never into `dist\`, which holds the released
0.51.0 zip of the same version number): 10 entries, the audit passed, the
launcher's `--verify-zip` ok. `Test-Package.ps1 -Zip <it> -OldZip
dist\StrandedTogether-0.50.0.zip`: 20/20. 0.50.0's updater is 0.51.0's
(`git diff v0.50.0 v0.51.0 -- native/launcher/core/core_update.cpp` is
empty), so this is the path a 0.51.0 player takes to 1.0.0, and it shows
that a released updater accepts the new `stranded_together/` files. Hidden
`20261206-194359-two-games-package-local-test` PASS: the package's DLL
(d9f50943...) in the real game, both games' `[session] mod 0.51.0+3f0a51-87`
= package.json's build_id, CONNECTED, the save to the guest, both in the
world, partner bodies real; saves unchanged, 0 game-server writes, Steam
stats guard on. Not checked: a PC without the developer's tools (the
binaries link the CRT statically, `CMAKE_MSVC_RUNTIME_LIBRARY`
MultiThreaded, so no VC++ runtime is needed), SmartScreen on a downloaded
zip (Mark of the Web; the guide says what to click), antivirus, non-ASCII
game paths.

**Round 49 (M15 G136):** the v1.0.0 dry run (`release.ps1 -Version 1.0.0
-DryRun`, docs/release-1.0.md): 1.0.0+4e81675-87, 10 entries, the audit
passed, `--verify-zip` ok, 5,131,556 bytes. `Test-Package.ps1 -Zip <it>
-OldZip dist\StrandedTogether-0.51.0.zip`: 20/20, the released 0.51.0
launcher updating itself to 1.0.0.

**Earlier:**

A zip made from `build-launcher` was extracted into a scratch folder with a
stand-in `ds.exe`: `StrandedTogether.exe --selftest` reported "ours, matches
package.json"; `--write-session solo` wrote a `session.ini` that the mod's own
`LoadConfig` (built into a harness) read with every key known and then renamed
to `session.last.ini`. `deploy.ps1 -Package` (from the zip, in Windows
PowerShell 5.1), its refusal of a foreign `winhttp.dll`, and `-Uninstall` ran
against scratch folders. Not yet tried on a real game install.
