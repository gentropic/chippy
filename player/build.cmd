@echo off
rem Build with MSVC (x64). Output: out\chippy.exe (the player, GUI) and out\chippyc.exe (the same
rem program as a console app: waits and prints, for cmd scripts; starts chippy.exe if needed).
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist out mkdir out
rem The live modes (Direct3D 11) are linked in: Mr Variogram's fit from ..\variogram\live\vglive.c (VG_EMBED) and Mistereo's
rem stereonet tool from ..\stereonet\live\snlive.c (SN_EMBED); neither brings a window or WinMain of its own.
set LIVE=..\variogram\live\vglive.c ..\stereonet\live\snlive.c
if not exist out\gui mkdir out\gui
if not exist out\con mkdir out\con
cl /nologo /O2 /W3 /MT /utf-8 /DVG_EMBED /DSN_EMBED chippy.c %LIVE% /Fo:out\gui\ /Fe:out\chippy.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
cl /nologo /O2 /W3 /MT /utf-8 /DVG_EMBED /DSN_EMBED /DCHIPPY_CONSOLE chippy.c %LIVE% /Fo:out\con\ /Fe:out\chippyc.exe /link /SUBSYSTEM:CONSOLE /ENTRY:WinMainCRTStartup || exit /b 1
echo built out\chippy.exe and out\chippyc.exe
