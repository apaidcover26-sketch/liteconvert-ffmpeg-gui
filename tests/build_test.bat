@echo off
setlocal
cd /d "%~dp0.."

where cl >nul 2>nul && goto :build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo MSVC C++ toolset not found. & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

:build
if not exist build\test mkdir build\test
cl /nologo /O2 /MT /EHsc /std:c++20 /utf-8 /W3 tests\selftest.cpp /Fo:build\test\ /Fe:build\selftest.exe /link /SUBSYSTEM:CONSOLE || exit /b 1
echo BUILD OK
