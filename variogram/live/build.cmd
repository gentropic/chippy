@echo off
rem Build vglive.exe (MSVC x64): Mr Variogram rendered live with Direct3D 11.
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist out mkdir out
cl /nologo /O2 /W3 /MT vglive.c /Fo:out\vglive.obj /Fe:out\vglive.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
echo built out\vglive.exe
