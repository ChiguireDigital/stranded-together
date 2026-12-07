<#
.SYNOPSIS
  Checks a release zip the way a friend uses it: a clean install, the launcher's own checks, Collect logs, Uninstall.bat,
  and (with -OldZip) the update from the previous release through that release's own updater. Never the real game folder.

.DESCRIPTION
  Round 49 (M15 G130; docs/packaging.md "Checking a package"). Everything happens in a scratch "game folder" under -Work:
  a copy of the game folder's own top-level files (ds.exe, steam_api64.dll and the game's other DLLs; never the user's
  StrandedTogether.exe, winhttp.dll or error.txt), plus a stand-in data folder and settings.cfg. Its SHA-256 manifest is
  taken before anything is installed; after each uninstall the folder must equal it exactly.

  Install part:
    1. the zip extracted into the scratch folder (as Explorer's Extract All): the exe and the dll next to ds.exe, the
       stranded_together files there;
    2. StrandedTogether.exe --selftest (exit 0; it also reports the game files and the mod against package.json),
       --write-session local-test, --collect-logs, and stranded_together\Collect-Logs.ps1 in Windows PowerShell 5.1;
    3. stranded_together\Uninstall.bat -Yes: the folder equals the manifest;
    4. a host's save backups (stranded_together\backups) are kept, a switched-off mod (winhttp.dll.disabled) goes;
    5. another program's winhttp.dll is kept;
    6. Uninstall.bat refuses while a StrandedTogether.exe runs from the folder (a stand-in process), then removes it.
  Update part (-OldZip, a release older than -Zip):
    the old release installed, a loopback feed (python -m http.server on 127.0.0.1, GitHub's JSON shape with the new
    zip's size and SHA-256), the OLD StrandedTogether.exe started with --update-feed ... --update-now on a private
    desktop (CreateDesktop; nothing shows on your screen): its launcher.log must show update=checked / start / installed
    / handed_over and the new launcher's update=finished; every file then matches the new package.json, no .old /
    .st-new / .st-old is left; the launcher's settings keep texture extraction off (it never reads the game's archives
    or writes a textures folder). Then Uninstall.bat: the folder equals the manifest.

  The launchers it starts are closed by path afterwards. Results: <Work>\results.txt; -Work is deleted after a pass unless
  -Keep. Exit code: the number of failed checks.

.EXAMPLE
  .\tools\Test-Package.ps1 -Zip dist\StrandedTogether-1.0.0.zip -OldZip dist\StrandedTogether-0.51.0.zip
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Zip,
    [string]$OldZip,
    # The installed game (read only: its top-level files are copied). Default: found through Steam.
    [string]$GameDir,
    [string]$Work,
    [int]$Port = 18765,
    [switch]$Keep
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2
$Zip = (Resolve-Path -LiteralPath $Zip).Path
if ($OldZip) { $OldZip = (Resolve-Path -LiteralPath $OldZip).Path }
if (-not $Work) { $Work = Join-Path ([IO.Path]::GetTempPath()) ("st-package-test-" + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
$Work = [IO.Path]::GetFullPath($Work)

function Find-GameDir {
    $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if (-not $steam) { throw 'Steam not found; pass -GameDir' }
    $libs = @($steam)
    $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
    if (Test-Path $vdf) { foreach ($m in [regex]::Matches((Get-Content -Raw $vdf), '"path"\s+"([^"]+)"')) { $libs += $m.Groups[1].Value -replace '\\\\', '\' } }
    foreach ($l in $libs) {
        $d = Join-Path $l 'steamapps\common\DEATH STRANDING DIRECTORS CUT'
        if (Test-Path (Join-Path $d 'ds.exe')) { return (Resolve-Path $d).Path }
    }
    throw 'DEATH STRANDING DIRECTORS CUT not found; pass -GameDir'
}
if (-not $GameDir) { $GameDir = Find-GameDir }

function Read-ZipPackage([string]$Path) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $z = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        $r = New-Object IO.StreamReader($z.GetEntry('stranded_together/package.json').Open())
        try { return ($r.ReadToEnd() | ConvertFrom-Json) } finally { $r.Dispose() }
    } finally { $z.Dispose() }
}
$newPkgZip = Read-ZipPackage $Zip

$script:results = @()
function Check([bool]$Ok, [string]$What) {
    $line = "$(if ($Ok) { 'PASS' } else { 'FAIL' }) $What"
    $script:results += $line
    Write-Host $line
}
function Get-Manifest([string]$Dir) {
    @(Get-ChildItem -LiteralPath $Dir -Recurse -Force | Sort-Object FullName | ForEach-Object {
            $rel = $_.FullName.Substring($Dir.Length + 1)
            if ($_.PSIsContainer) { "D $rel" } else { "F $rel $((Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash) $($_.Length)" }
        })
}
function New-ScratchGame([string]$Dir) {
    New-Item -ItemType Directory -Force $Dir | Out-Null
    foreach ($f in Get-ChildItem -LiteralPath $GameDir -File) {
        if ($f.Name -in @('StrandedTogether.exe', 'winhttp.dll', 'winhttp.dll.disabled', 'error.txt')) { continue }
        Copy-Item -LiteralPath $f.FullName -Destination $Dir
    }
    New-Item -ItemType Directory -Force (Join-Path $Dir 'data') | Out-Null
    Set-Content -LiteralPath (Join-Path $Dir 'data\stand-in.bin') -Value 'game data stand-in' -Encoding ascii
    Set-Content -LiteralPath (Join-Path $Dir 'settings.cfg') -Value 'stand-in settings' -Encoding ascii
}
function Invoke-Exe([string]$Exe, [string[]]$ArgList, [string]$Name) {
    $out = Join-Path $Work "$Name.txt"
    $p = Start-Process -FilePath $Exe -ArgumentList $ArgList -WorkingDirectory (Split-Path -Parent $Exe) -Wait -PassThru -NoNewWindow `
        -RedirectStandardOutput $out -RedirectStandardError "$out.err"
    return [pscustomobject]@{ Code = $p.ExitCode; Out = (Get-Content -Raw -LiteralPath $out -ErrorAction SilentlyContinue) }
}
function Invoke-Uninstall([string]$Game, [string]$Name) {
    $bat = Join-Path $Game 'stranded_together\Uninstall.bat'
    $log = Join-Path $Work "$Name.txt"
    & cmd.exe /c "`"$bat`" -Yes < nul > `"$log`" 2>&1"
    return [pscustomobject]@{ Code = $LASTEXITCODE; Out = (Get-Content -Raw -LiteralPath $log) }
}
function Test-Same([string[]]$Before, [string]$Game) { return @(Compare-Object $Before (Get-Manifest $Game)).Count -eq 0 }

if (Test-Path -LiteralPath $Work) { Remove-Item -LiteralPath $Work -Recurse -Force }
New-Item -ItemType Directory -Force $Work | Out-Null
Write-Host "package $($newPkgZip.version) ($($newPkgZip.build_id)); game files from $GameDir; work $Work"

# ==== Install part ======================================================================================================
$game = Join-Path $Work 'game'
New-ScratchGame $game
$before = Get-Manifest $game
Set-Content -LiteralPath (Join-Path $Work 'manifest-before.txt') -Value $before
$exe = Join-Path $game 'StrandedTogether.exe'

Expand-Archive -LiteralPath $Zip -DestinationPath $game -Force
Check ((Test-Path $exe) -and (Test-Path (Join-Path $game 'winhttp.dll'))) 'install: StrandedTogether.exe and winhttp.dll next to ds.exe'
$missing = @(foreach ($row in @($newPkgZip.files)) {
        $f = Join-Path $game ([string]$row.path -replace '/', '\')
        if (-not (Test-Path -LiteralPath $f) -or (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash -ne [string]$row.sha256) { $row.path }
    })
Check ($missing.Count -eq 0) "install: every file of package.json in place and matching ($(@($newPkgZip.files).Count) files)"
foreach ($n in 'FRIEND-GUIDE.txt', 'Collect-Logs.bat', 'Uninstall.bat') { Check (Test-Path (Join-Path $game "stranded_together\$n")) "install: stranded_together\$n" }
$r = Invoke-Exe $exe @('--selftest') 'selftest'
Check ($r.Code -eq 0 -and $r.Out -match 'ours, matches package\.json') "launcher --selftest: exit $($r.Code), the mod matches package.json"
$ini = Join-Path $Work 'ini'
$r = Invoke-Exe $exe @('--write-session', 'local-test', '--out', "`"$ini`"", '--game-dir', "`"$game`"") 'write-session'
Check ($r.Code -eq 0 -and (Test-Path (Join-Path $ini 'host.ini')) -and (Test-Path (Join-Path $ini 'guest.ini'))) "launcher --write-session local-test: exit $($r.Code)"
$logs = Join-Path $Work 'logs'
New-Item -ItemType Directory -Force $logs | Out-Null
# review M15: a kept host secret in launcher-settings.json must not reach either zip
$fakeSecret = 'K7RD3WQ9MP2XVB6TZHN4'
$settingsJson = Join-Path $game 'stranded_together\launcher-settings.json'
$settingsKept = if (Test-Path -LiteralPath $settingsJson) { [IO.File]::ReadAllBytes($settingsJson) } else { $null }
Set-Content -LiteralPath $settingsJson -Encoding ascii -Value ('{"host_secret": "' + $fakeSecret + '", "test_save": "C:/Steam/DeathStrandingDC/38123456/manualsave0"}')
# review M15: the 32-bit Steam account number (the SteamID3) must not reach either zip either
$fakeAccount = '38123456'
$modLog = Join-Path $game 'stranded_together\stranded_together.log'
$modLogKept = if (Test-Path -LiteralPath $modLog) { [IO.File]::ReadAllBytes($modLog) } else { $null }
Set-Content -LiteralPath $modLog -Encoding ascii -Value @("[coop] the game runs as Steam account $fakeAccount`: its save folder is DeathStrandingDC\$fakeAccount", "save at D:/x/DeathStrandingDC/$fakeAccount/manualsave1 (account $fakeAccount): ok")
$r = Invoke-Exe $exe @('--collect-logs', '--out', "`"$logs`"", '--game-dir', "`"$game`"") 'collect-logs'
Check ($r.Code -eq 0 -and @(Get-ChildItem -LiteralPath $logs -Filter 'stranded-together-logs-*.zip').Count -eq 1) "launcher --collect-logs: exit $($r.Code), one zip"
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $game 'stranded_together\Collect-Logs.ps1') -OutputDirectory $logs -NoExplorer | Out-Null
Check (@(Get-ChildItem -LiteralPath $logs -Filter 'stranded-together-logs-*.zip').Count -ge 2) 'Collect-Logs.ps1 in Windows PowerShell 5.1: a zip'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$leaks = @(foreach ($z in Get-ChildItem -LiteralPath $logs -Filter 'stranded-together-logs-*.zip') {
        $arc = [IO.Compression.ZipFile]::OpenRead($z.FullName)
        try {
            foreach ($e in $arc.Entries) {
                $sr = New-Object IO.StreamReader($e.Open())
                try { $txt = $sr.ReadToEnd(); if ($txt.Contains($fakeSecret) -or $txt.Contains($fakeAccount)) { "$($z.Name):$($e.FullName)" } } finally { $sr.Dispose() }
            }
        } finally { $arc.Dispose() }
    })
Check ($leaks.Count -eq 0) "collect logs: the kept host secret and the Steam account number are redacted in both zips $($leaks -join ', ')"
if ($null -ne $settingsKept) { [IO.File]::WriteAllBytes($settingsJson, $settingsKept) } else { Remove-Item -LiteralPath $settingsJson -Force }
if ($null -ne $modLogKept) { [IO.File]::WriteAllBytes($modLog, $modLogKept) } else { Remove-Item -LiteralPath $modLog -Force }

$u = Invoke-Uninstall $game 'uninstall-1'
Check ($u.Code -eq 0 -and (Test-Same $before $game)) "Uninstall.bat: exit $($u.Code), the folder equals the manifest before install"

Expand-Archive -LiteralPath $Zip -DestinationPath $game -Force
New-Item -ItemType Directory -Force (Join-Path $game 'stranded_together\backups\20261206-120000\DeathStrandingDC') | Out-Null
Set-Content -LiteralPath (Join-Path $game 'stranded_together\backups\20261206-120000\backup.json') -Value '{"seq":1}' -Encoding ascii
Set-Content -LiteralPath (Join-Path $game 'stranded_together\stranded_together.log') -Value 'a log' -Encoding ascii
Rename-Item -LiteralPath (Join-Path $game 'winhttp.dll') -NewName 'winhttp.dll.disabled'   # Debug > Disable mod
$u = Invoke-Uninstall $game 'uninstall-2'
$left = @(Get-ChildItem -LiteralPath (Join-Path $game 'stranded_together') -Force -ErrorAction SilentlyContinue | ForEach-Object Name)
Check ($u.Code -eq 0 -and ($left -join ',') -eq 'backups' -and -not (Test-Path (Join-Path $game 'winhttp.dll.disabled')) -and -not (Test-Path $exe) -and
    $u.Out -match 'backups are kept') "Uninstall.bat with save backups: only stranded_together\backups left ($($left -join ',')), the disabled mod gone"
Remove-Item -LiteralPath (Join-Path $game 'stranded_together') -Recurse -Force
Check (Test-Same $before $game) 'the backups deleted by hand: the folder equals the manifest'

$foreign = Get-ChildItem -LiteralPath $game -Filter '*.dll' | Where-Object { $_.Name -ne 'steam_api64.dll' } | Select-Object -First 1
Expand-Archive -LiteralPath $Zip -DestinationPath $game -Force
Copy-Item -LiteralPath $foreign.FullName -Destination (Join-Path $game 'winhttp.dll') -Force   # another program's winhttp.dll
$u = Invoke-Uninstall $game 'uninstall-3'
Check ($u.Code -eq 0 -and (Test-Path (Join-Path $game 'winhttp.dll')) -and $u.Out -match 'not Stranded Together') "Uninstall.bat keeps another program's winhttp.dll ($($foreign.Name))"
Remove-Item -LiteralPath (Join-Path $game 'winhttp.dll')
Check (Test-Same $before $game) 'then the folder equals the manifest'

Expand-Archive -LiteralPath $Zip -DestinationPath $game -Force
Move-Item -LiteralPath $exe -Destination "$exe.real"
Copy-Item -LiteralPath "$env:SystemRoot\System32\PING.EXE" -Destination $exe   # a process named StrandedTogether from the folder
$stand = Start-Process -FilePath $exe -ArgumentList '-n', '30', '127.0.0.1' -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 500
$u = Invoke-Uninstall $game 'uninstall-4'
if (-not $stand.HasExited) { Stop-Process -Id $stand.Id -Force; $stand.WaitForExit() }
Start-Sleep -Milliseconds 300
Remove-Item -LiteralPath $exe -Force
Move-Item -LiteralPath "$exe.real" -Destination $exe
Check ($u.Code -eq 2 -and (Test-Path (Join-Path $game 'stranded_together\package.json'))) "Uninstall.bat refuses while StrandedTogether.exe runs from the folder (exit $($u.Code)), nothing removed"
$u = Invoke-Uninstall $game 'uninstall-5'
Check ($u.Code -eq 0 -and (Test-Same $before $game)) 'Uninstall.bat once it closed: the folder equals the manifest'

# ==== Update part =======================================================================================================
if ($OldZip) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class StPackageTestDesk {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct STARTUPINFO {
        public int cb; public string lpReserved; public string lpDesktop; public string lpTitle;
        public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
        public short wShowWindow, cbReserved2; public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }
    [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern IntPtr CreateDesktopW(string name, IntPtr dev, IntPtr dm, uint flags, uint access, IntPtr sa);
    [DllImport("user32.dll")] public static extern bool CloseDesktop(IntPtr h);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CreateProcessW(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags, IntPtr env,
                                      string cwd, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    // The process (and the launcher it starts: a child inherits its desktop) runs on `desktop`, never on the user's.
    public static int Start(string desktop, string exe, string args, string cwd) {
        var si = new STARTUPINFO(); si.cb = Marshal.SizeOf(si); si.lpDesktop = "WinSta0\\" + desktop;
        PROCESS_INFORMATION pi;
        var cmd = new StringBuilder("\"" + exe + "\" " + args);
        if (!CreateProcessW(exe, cmd, IntPtr.Zero, IntPtr.Zero, false, 0, IntPtr.Zero, cwd, ref si, out pi))
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        return pi.dwProcessId;
    }
}
'@
    $oldPkgZip = Read-ZipPackage $OldZip
    $ug = Join-Path $Work 'update-game'
    $feed = Join-Path $Work 'feed'
    New-ScratchGame $ug
    New-Item -ItemType Directory -Force $feed | Out-Null
    $ubefore = Get-Manifest $ug
    Expand-Archive -LiteralPath $OldZip -DestinationPath $ug -Force
    $tex = Join-Path $Work 'textures'
    # review M15: the launcher reads a settings file only with its product tag; without it auto_extract and dir were dropped
    @{ product = 'stranded-together-launcher-settings'; v = 1; textures = @{ auto_extract = $false; dir = $tex } } | ConvertTo-Json -Depth 4 |
        Set-Content -LiteralPath (Join-Path $ug 'stranded_together\launcher-settings.json') -Encoding ascii
    $ver = [string]$newPkgZip.version
    $zipName = "StrandedTogether-$ver.zip"
    Copy-Item -LiteralPath $Zip -Destination (Join-Path $feed $zipName)
    $base = "http://127.0.0.1:$Port"
    $release = @(@{ tag_name = "v$ver"; name = "Stranded Together $ver (local test)"; draft = $false; prerelease = $false
            html_url = "$base/release"; body = 'local update test'
            assets = @(@{ name = $zipName; browser_download_url = "$base/$zipName"; size = (Get-Item -LiteralPath $Zip).Length
                    digest = 'sha256:' + (Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash.ToLowerInvariant() }) })
    ConvertTo-Json -InputObject $release -Depth 6 | Set-Content -LiteralPath (Join-Path $feed 'releases.json') -Encoding ascii
    $server = Start-Process -FilePath python -ArgumentList '-I', '-m', 'http.server', "$Port", '--bind', '127.0.0.1', '--directory', "`"$feed`"" `
        -PassThru -WindowStyle Hidden -RedirectStandardError (Join-Path $Work 'http-server.txt')
    Start-Sleep -Seconds 2
    $desk = "StPackageTest_$PID"
    $h = [StPackageTestDesk]::CreateDesktopW($desk, [IntPtr]::Zero, [IntPtr]::Zero, 0, 0x10000000, [IntPtr]::Zero)
    if ($h -eq [IntPtr]::Zero) { throw 'CreateDesktopW failed' }
    $uexe = Join-Path $ug 'StrandedTogether.exe'
    $ulog = Join-Path $ug 'stranded_together\launcher.log'
    try {
        $null = [StPackageTestDesk]::Start($desk, $uexe, "--update-feed $base/releases.json --update-now", $ug)
        $deadline = (Get-Date).AddSeconds(120)
        while ((Get-Date) -lt $deadline) {
            Start-Sleep -Seconds 1
            if ((Test-Path $ulog) -and (Select-String -LiteralPath $ulog -Pattern 'update=finished' -Quiet)) { break }
        }
        Start-Sleep -Seconds 3
    } finally {
        Get-Process -Name StrandedTogether -ErrorAction SilentlyContinue | Where-Object { try { $_.Path -like "$ug\*" } catch { $false } } |
            ForEach-Object { Stop-Process -Id $_.Id -Force }
        Start-Sleep -Seconds 1
        [void][StPackageTestDesk]::CloseDesktop($h)
        if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force }
    }
    $text = if (Test-Path $ulog) { Get-Content -Raw -LiteralPath $ulog } else { '' }
    Set-Content -LiteralPath (Join-Path $Work 'update-launcher.log') -Value $text
    $steps = @('update=checked', 'update=start', 'update=installed', 'update=handed_over', 'update=finished')
    $seen = @($steps | Where-Object { $text -match [regex]::Escape($_) })
    Check ($seen.Count -eq $steps.Count) "update $($oldPkgZip.version) -> ${ver}: launcher.log has $($seen -join ', ')"
    $now = Get-Content -Raw (Join-Path $ug 'stranded_together\package.json') | ConvertFrom-Json
    $bad = @(foreach ($row in @($now.files)) {
            $f = Join-Path $ug ([string]$row.path -replace '/', '\')
            if (-not (Test-Path -LiteralPath $f) -or (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash -ne [string]$row.sha256) { $row.path }
        })
    Check ([string]$now.build_id -eq [string]$newPkgZip.build_id -and $bad.Count -eq 0) "after the update: package.json $($now.build_id), every file matches"
    $left = @(Get-ChildItem -LiteralPath $ug -Recurse -Force -File | Where-Object { $_.Name -like '*.old' -or $_.Name -like '*.st-new' -or $_.Name -like '*.st-old' -or $_.Name -eq 'update.zip' })
    Check ($left.Count -eq 0 -and -not (Test-Path $tex)) "no update leftovers ($($left.Count)) and no textures folder"
    $u = Invoke-Uninstall $ug 'uninstall-update'
    Check ($u.Code -eq 0 -and (Test-Same $ubefore $ug)) 'Uninstall.bat after the update: the folder equals the manifest before'
}

Set-Content -LiteralPath (Join-Path $Work 'results.txt') -Value $script:results
$fails = @($script:results | Where-Object { $_ -like 'FAIL*' }).Count
Write-Host ""
Write-Host "$($script:results.Count - $fails)/$($script:results.Count) checks passed"
if ($fails -eq 0 -and -not $Keep) { Remove-Item -LiteralPath $Work -Recurse -Force; Write-Host "(work folder removed)" }
else { Write-Host "work folder kept: $Work" }
exit $fails
