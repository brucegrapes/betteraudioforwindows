@echo off
rem Builds and runs the offline DSP checks (no audio devices are touched).
setlocal
cd /d "%~dp0"
call tools\vsenv.cmd || exit /b 1
if not exist build mkdir build
cl /nologo /std:c++17 /EHsc /O2 /fp:fast /W3 /D_CRT_SECURE_NO_WARNINGS tests\dsp_test.cpp /Fe:build\dsp_test.exe /Fo:build\ || exit /b 1
build\dsp_test.exe
