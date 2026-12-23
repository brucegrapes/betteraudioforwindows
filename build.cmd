@echo off
rem Builds dist\BetterAudioForWindows.exe and copies the dashboard into dist\ui.
rem Needs Visual Studio 2019+ with the C++ tools and Windows SDK 10.0.20348 or newer.
setlocal
cd /d "%~dp0"
for %%E in (BetterAudioForWindows.exe SurroundSwitch.exe) do (
  tasklist /fi "imagename eq %%E" 2>nul | find /i "%%E" >nul && (
    echo %%~nE is running. Quit it from the tray icon ^(Exit^), then build again.
    exit /b 1
  )
)
call tools\vsenv.cmd || exit /b 1
if not exist build mkdir build
if not exist dist mkdir dist
rc /nologo /fo build\app.res src\app.rc || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /fp:fast /W3 /MT /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS ^
   src\main.cpp src\engine.cpp src\server.cpp build\app.res ^
   /Fe:dist\BetterAudioForWindows.exe /Fo:build\ ^
   /link /SUBSYSTEM:WINDOWS ole32.lib mmdevapi.lib avrt.lib ws2_32.lib bcrypt.lib user32.lib shell32.lib advapi32.lib gdi32.lib uuid.lib || exit /b 1
if not exist dist\ui mkdir dist\ui
copy /y ui\*.* dist\ui\ >nul
if not exist dist\demo mkdir dist\demo
copy /y demo\*.* dist\demo\ >nul
rem the old icon was replaced by logo-mark.png
if exist dist\ui\icon.svg del dist\ui\icon.svg
rem 0.1.x was built as SurroundSwitch.exe; settings in dist\data carry over to the new exe
if exist dist\SurroundSwitch.exe del dist\SurroundSwitch.exe && echo Removed the old dist\SurroundSwitch.exe
echo Built dist\BetterAudioForWindows.exe
