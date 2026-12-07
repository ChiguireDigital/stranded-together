@echo off
rem Stranded Together: collect the co-op logs into one redacted zip on your Desktop (Documents when there is none).
rem Use this when the launcher does not start; the launcher's Tools page has the same Collect logs button.
rem Collect-Logs.bat -IncludeDumps also packs the newest crash dumps (they may contain identifiers).
setlocal
set "PSModulePath="
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Collect-Logs.ps1" %*
echo.
pause
