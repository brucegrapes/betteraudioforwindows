@echo off
rem Builds dist\SurroundSwitch.exe and copies the dashboard into dist\ui.
rem Needs Visual Studio 2019+ with the C++ tools and Windows SDK 10.0.20348 or newer.
setlocal
cd /d "%~dp0"
tasklist /fi "imagename eq SurroundSwitch.exe" 2>nul | find /i "SurroundSwitch.exe" >nul && (
  echo SurroundSwitch is running. Quit it from the tray icon ^(Exit^), then build again.
  exit /b 1
)
call tools\vsenv.cmd || exit /b 1
if not exist build mkdir build
if not exist dist mkdir dist
cl /nologo /std:c++17 /EHsc /O2 /fp:fast /W3 /MT /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS ^
   src\main.cpp src\engine.cpp src\server.cpp ^
   /Fe:dist\SurroundSwitch.exe /Fo:build\ ^
   /link /SUBSYSTEM:WINDOWS ole32.lib mmdevapi.lib avrt.lib ws2_32.lib bcrypt.lib user32.lib shell32.lib advapi32.lib gdi32.lib uuid.lib || exit /b 1
if not exist dist\ui mkdir dist\ui
copy /y ui\*.* dist\ui\ >nul
echo Built dist\SurroundSwitch.exe
