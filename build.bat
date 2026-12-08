@echo off
setlocal
cd /d "%~dp0"

rem Find MSVC: use the current environment if cl is already available, otherwise locate it with vswhere
where cl >nul 2>nul && goto :build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere.exe not found. Install Visual Studio or Build Tools with the C++ workload. & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo MSVC C++ toolset not found. & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

:build
if not exist build mkdir build
rc /nologo /fo build\app.res src\app.rc || exit /b 1
cl /nologo /O2 /GL /MT /EHsc /std:c++20 /utf-8 /W3 /DNDEBUG src\main.cpp build\app.res /Fo:build\ /Fe:build\LiteConvert.exe /link /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF || exit /b 1
del /q build\*.obj build\app.res 2>nul
echo BUILD OK
