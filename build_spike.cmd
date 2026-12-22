@echo off
rem Builds build\spike.exe, the audio diagnostics tool (tone / sessions / capture).
setlocal
cd /d "%~dp0"
call tools\vsenv.cmd || exit /b 1
if not exist build mkdir build
cl /nologo /std:c++17 /EHsc /O2 /W3 /DUNICODE /D_UNICODE tests\spike.cpp /Fe:build\spike.exe /Fo:build\ ole32.lib mmdevapi.lib uuid.lib
