@echo off
rem Build snlive.exe (MSVC x64): Mistereo rendered live with Direct3D 11.
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist out mkdir out
cl /nologo /O2 /W3 /MT /utf-8 snlive.c /Fo:out\snlive.obj /Fe:out\snlive.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
echo built out\snlive.exe
