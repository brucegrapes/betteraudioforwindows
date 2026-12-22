@echo off
rem Sets up the 64-bit MSVC build environment. Finds the newest Visual Studio with the C++ tools
rem through vswhere; falls back to the VS 2019 Community path. Called by the build scripts.
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
  for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not defined VCVARS set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  echo Visual Studio C++ build tools not found. Install "Desktop development with C++".
  exit /b 1
)
call "%VCVARS%" >nul 2>nul
where cl >nul 2>nul || (echo MSVC compiler not available after vcvars64. & exit /b 1)
exit /b 0
