@echo off
rem Prepares demo\*.flac from the instrument tracks of the recording (see demo\MUSIC.txt). Needs ffmpeg.
rem   tools\make_demo_audio.cmd <folder with the 20 stems>      score.txt is not touched.
setlocal
if "%~1"=="" echo Give the folder with the stems. & exit /b 2
set "STEMS=%~f1"
cd /d "%~dp0.."
where ffmpeg >nul 2>nul || (echo ffmpeg was not found. It packs the sounds as FLAC. & exit /b 1)
call tools\vsenv.cmd || exit /b 1
if not exist build\demo-wav mkdir build\demo-wav
if not exist demo mkdir demo
cl /nologo /std:c++17 /EHsc /O2 /fp:fast /W3 /D_CRT_SECURE_NO_WARNINGS tools\make_demo_audio.cpp /Fe:build\make_demo_audio.exe /Fo:build\ || exit /b 1
build\make_demo_audio.exe "%STEMS%" build\demo-wav || exit /b 1
for %%F in (build\demo-wav\*.wav) do (
  ffmpeg -v error -y -i "%%F" -map_metadata -1 -fflags +bitexact -flags:a +bitexact -c:a flac -compression_level 12 -metadata_header_padding 0 "demo\%%~nF.flac" || exit /b 1
)
echo Packed the sounds into demo\*.flac
