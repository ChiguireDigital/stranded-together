# Publishing v1.0.0 (M15 G136)

Version 1.0.0 is the first full release. Everything for it is prepared: the release notes, the package, and a dry run
of `tools\release.ps1 -Version 1.0.0`. **Nothing is committed, tagged, pushed or published yet: you do that.** The
general release process is in [releasing.md](releasing.md); this page is the 1.0 checklist and the exact command.

## 1. Before you publish

1. **Commit everything on `main`.** The work since v0.51.0 (M1 to M15) is not committed yet: about 230 changed and 280
   new files. `release.ps1` refuses any changed or untracked file (`git status --porcelain --untracked-files=all`
   must be empty; ignored folders such as `dist\`, `build-*\` and `testenv-saves\` do not count). Decide on each
   untracked file before you commit, in particular:
   * `tools\devdash\*` (in progress by another task; commit, stash or leave out on purpose),
   * `docs\nexus-description.bbcode` and `docs\playthrough-plan.md` (your notes: commit or move them out),
   * never `.claude\settings.local.json` or anything with a token or a password.

   Keep the files' line endings (most are CRLF). `CMakeLists.txt` must stay CRLF: a file written with LF makes git
   print an "LF will be replaced by CRLF" warning in the bump step's check and the release stops there (nothing is
   published; fix and rerun).
2. **`main` must not be behind `origin/main`.** The release pushes `main` and the tag together (`git push --atomic`),
   so your unpushed commits go out with it.
3. **gh signed in:** `gh auth status` shows you signed in to github.com with push access to
   `TrollTaylor/stranded-together`.
4. **git credentials for the push.** The remote is `https://github.com/TrollTaylor/stranded-together.git` and this PC's
   git uses Git Credential Manager (`credential.helper=manager` in Git's system config). If that helper cannot push (no
   stored login, or a prompt you cannot answer), let gh supply the credential **for this PowerShell window only** (no
   config file is changed):

   ```powershell
   $env:GIT_CONFIG_COUNT   = '2'
   $env:GIT_CONFIG_KEY_0   = 'credential.helper'; $env:GIT_CONFIG_VALUE_0 = ''                        # clear the helper list
   $env:GIT_CONFIG_KEY_1   = 'credential.helper'; $env:GIT_CONFIG_VALUE_1 = '!gh auth git-credential' # then use gh
   ```

   The entries count as `git -c` options, which come after every config file; the empty value clears the helpers
   collected so far, so gh is the only one. Close the window (or `Remove-Item Env:GIT_CONFIG_*`) afterwards.
5. **The notes:** `dist\notes-next.md` (git-ignored, CRLF, ASCII). Read it once; edit it if you want. It must not start
   with `## Changes since` (release.ps1 writes that heading itself). The launcher's update card shows its first two
   lines to players on 0.51.0, so keep those two short.
6. **Optional, recommended: the two-PC test first.** A published release cannot be taken back from launchers that
   already updated. The dry run's zip (section 5) is the same code; both of you can install it by hand and run
   [friend-test.md](friend-test.md) before you publish (both PCs must use the same zip: the link compares build ids).
7. **Optional: a dry run after your commit** (no commit, tag, push or upload; about 20 minutes):

   ```powershell
   .\tools\release.ps1 -Version 1.0.0 -DryRun -Notes (Get-Content -Raw dist\notes-next.md)
   ```

## 2. The command

From the repository root, in PowerShell 7 or Windows PowerShell 5.1:

```powershell
cd C:\Projects\stranded-together
.\tools\release.ps1 -Version 1.0.0 -Notes (Get-Content -Raw dist\notes-next.md)
```

## 3. What it does

| Step | |
|---|---|
| preflight | On `main`, the tree clean, `git fetch --tags origin` and not behind, `gh auth status`, cmake / ctest found. |
| version | 0.51.0 -> 1.0.0; the tag `v1.0.0` must exist neither here, on origin, nor as a GitHub release. |
| bump | `CMakeLists.txt`: `project(stranded_together VERSION 1.0.0 ...)`, that one line only. |
| commit | `git commit -m "Release v1.0.0" -- CMakeLists.txt` (before the build, so the build id `1.0.0+<hash>-<wire>` and `package.json`'s `source_commit` name this commit). |
| build | `build-release\` deleted, configured afresh, every target built in Release. |
| test | `ctest -C Release --output-on-failure`: every test, the hidden-desktop testenv ones included. |
| package | `tools\package.ps1`: `dist\StrandedTogether-1.0.0.zip` (the exe and the dll at the root, the rest under `stranded_together\`), the G130 audit, the launcher's own zip check; then `package.json` must say 1.0.0, the release commit and `source_dirty: false`. |
| notes | `dist\release-notes-1.0.0.md`: `## Changes since v0.51.0`, your notes, "Install or update", the zip's SHA-256. |
| tag | `git tag -a v1.0.0 -m "Stranded Together 1.0.0"` on the release commit. |
| push | `git push --atomic origin refs/heads/main:refs/heads/main refs/tags/v1.0.0:refs/tags/v1.0.0`. |
| release | `gh release create v1.0.0 dist\StrandedTogether-1.0.0.zip --repo TrollTaylor/stranded-together --verify-tag --title "Stranded Together 1.0.0" --notes-file dist\release-notes-1.0.0.md`, then `gh release view` checks the one zip of the right size, not a draft. |

A failure before the push undoes the commit and the bump (nothing leaves the PC). After the push but before the GitHub
release, the script prints the `gh release create` command to finish by hand.

## 4. After publishing

* The release page lists `StrandedTogether-1.0.0.zip` and the notes; the launcher of everyone on 0.51.x (or older) shows
  "Update available: version 1.0.0" with the notes' first two lines, and **Update now** installs it.
* Both players need 1.0.0. A 0.51 launcher calls a 1.0 code invalid (the `#1.0.0` at its end); a 1.0 launcher refuses a
  0.51 code ("comes from an older Stranded Together") and a code of another version with both versions named.
* Check the update once on a second install (or `st_launcher_update_tests --live-feed 0.51.0`, which reads the real
  feed and prints what a 0.51.0 launcher is offered).
* Then the two-PC session: [friend-test.md](friend-test.md), and both players' **Tools > Collect logs** zips.

## 5. The dry run (round 49)

`release.ps1 -Version 1.0.0 -DryRun -Notes (Get-Content -Raw dist\notes-next.md)` **passed on the first run**
(2026-12-06); nothing needed fixing in the scripts or the code.

Your checkout has uncommitted work, which preflight refuses, so the dry run ran in a throwaway clone: `git clone` of
this repository into `build-dry\st` (git-ignored), every file of the working tree as `git add -A` sees it (1255 files:
tracked, changed and untracked, not ignored) copied in and committed there as one local commit, then the unmodified
`tools\release.ps1` run from that clone. That is the state your commit will have. The clone was never pushed (its
`origin` was this folder) and is deleted; your checkout, its index and `CMakeLists.txt` (0.51.0) were only read.

| Step | Result |
|---|---|
| preflight | clean tree, `main` 1 commit ahead of its origin, `gh` signed in (it read GitHub: no `v1.0.0` release yet) |
| version / bump | 0.51.0 -> 1.0.0, one line of `CMakeLists.txt`; build id `1.0.0+4e81675-87` (the snapshot commit) |
| build | a fresh `build-release`, every target: no compiler warning; the two known LNK4104 notes on the proxy's exports |
| test | `ctest -C Release`: **111/111 passed** (every test, the testenv probe and e2e included; 118 s) |
| package | the G130 audit "10 files, exactly the package's list; no builder account in any file, no dev-only path in the text files"; `verify-zip: ok, version 1.0.0`; `StrandedTogether-1.0.0.zip` 5,131,556 bytes, SHA-256 `05B231F1488C2C90F8F47A653FD72909903431A991A17EF4BB4D75D4201E67F6` |
| notes | `## Changes since v0.51.0`, the notes, "Install or update", the SHA-256 |
| tag / push / release | skipped; the three commands printed |
| end | "CMakeLists.txt was put back: the checkout is as it was"; the clone's `git status` empty, its project line 0.51.0 |

**The zip once more against G130's audit** (a separate scan of every entry): the exe and the dll at the root;
`stranded_together\` package.json, README.txt, THIRD_PARTY_NOTICES.txt, FRIEND-GUIDE.txt, Collect-Logs.bat/.ps1,
Uninstall.bat/.ps1; `package.json` version 1.0.0. No devdash, testenv run, seed, save or log file; no Windows user name
or profile path. What the binaries do contain, all harmless and the same kind as in 0.51.0: source paths
`C:\Projects\stranded-together\...` (from the compiler), the debug actions' help texts naming `tools/testenv/...`, the
redaction self-check's example SteamID 76561197960287930 and documentation address 203.0.113.7, the launcher's example
paths (`C:\Users\Sam\...`), its LAN example 192.168.1.20, and the repository URL.

**The package checked the way a friend uses it:** `tools\Test-Package.ps1 -Zip <the dry-run zip> -OldZip
dist\StrandedTogether-0.51.0.zip`: **20/20 checks**, on a scratch copy of the game folder's own files (deleted after):
install, `--selftest`, `--write-session local-test`, `--collect-logs`, Collect-Logs.ps1 under PowerShell 5.1, Uninstall
(also with save backups, a disabled mod, another program's `winhttp.dll`, and refused while the launcher runs), and
**the released 0.51.0 launcher updating itself to 1.0.0** through its own updater from a loopback feed
(update=checked / start / installed / handed_over / finished, every file matching, no leftovers).

**Version 1.0.0 everywhere**, all from the one `project(... VERSION ...)` line the release bumps: the build id in both
binaries and in the link HELLO (`1.0.0+<hash>-<wire>`), `package.json` `version` and `build_id`, the launcher's "Version"
line (sidebar and About), the join code's `#1.0.0` (`VersionOfBuild`), and the updater, which compares SemVer, so 1.0.0 is newer than
0.51.x (`st_launcher_update_tests` 221/221, with `IsVersionNewer("1.0.0", "0.51.0+3f0a51-87")` and a GitHub feed of
v1.0.0, v0.51.0 and v0.50.0 offering 1.0.0 to a 0.51.0 launcher and nothing to a 1.0.0 one).

The dry run's zip and notes are kept in `dist\dry-run-1.0.0\` (git-ignored) for an optional two-PC test before you
publish. **Never upload that zip**: its `package.json` says `source_dirty: true` and its build id names the snapshot
commit, not the release commit. The real release builds its own.
