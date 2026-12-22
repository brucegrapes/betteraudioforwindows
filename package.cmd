@echo off
rem Zips the build in dist as a portable release. Settings and logs in dist\data are never included.
setlocal
cd /d "%~dp0"
if not exist dist\BetterAudioForWindows.exe (echo Run build.cmd first.& exit /b 1)
powershell -NoProfile -ExecutionPolicy Bypass -File tools\package.ps1 || exit /b 1
