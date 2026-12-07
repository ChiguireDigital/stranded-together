@echo off
rem Stranded Together: remove the co-op mod from the game folder (StrandedTogether.exe, winhttp.dll, stranded_together).
rem Quit the game and close the launcher first. Your saves are not touched; the host's save backups
rem (stranded_together\backups) are kept unless you run Uninstall.bat -RemoveBackups.
setlocal
set "PSModulePath="
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Uninstall.ps1" %*
set "ST_RC=%ERRORLEVEL%"
echo.
pause
if not "%ST_RC%"=="0" exit /b %ST_RC%
rem Last: this script, Uninstall.ps1 and the stranded_together folder when nothing else is left in it (kept backups stay;
rem "(call )" makes that case exit 0 too).
cd /d "%~dp0.."
(goto) 2>nul & del /f /q "%~dp0Uninstall.ps1" & del /f /q "%~f0" & (rmdir "%~dp0" 2>nul || (call ))
