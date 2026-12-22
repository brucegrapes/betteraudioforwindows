@echo off
rem Builds the audio diagnostics tools: build\spike.exe (tone / sessions / capture)
rem and build\tone.exe (per-channel tones, silent Steam devices only).
setlocal
cd /d "%~dp0"
call tools\vsenv.cmd || exit /b 1
if not exist build mkdir build
cl /nologo /std:c++17 /EHsc /O2 /W3 /DUNICODE /D_UNICODE tests\spike.cpp /Fe:build\spike.exe /Fo:build\ ole32.lib mmdevapi.lib uuid.lib || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /W3 tests\tone.cpp /Fe:build\tone.exe /Fo:build\ ole32.lib user32.lib
