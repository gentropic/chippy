@echo off
rem Build Chip's analyser scope with MSVC (x64): out\scope.exe. munsell.lut (munsell_lut.py) goes next to it or one level up.
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist out mkdir out
cl /nologo /O2 /W3 /MT /utf-8 scope.c /Fo:out\ /Fe:out\scope.exe /link /SUBSYSTEM:WINDOWS shell32.lib || exit /b 1
echo built out\scope.exe
