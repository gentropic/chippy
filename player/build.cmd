@echo off
rem Build with MSVC (x64). Output: out\chippy.exe (the player, GUI) and out\chippyc.exe (the same
rem program as a console app: waits and prints, for cmd scripts; starts chippy.exe if needed). Set OUT for another folder.
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not defined OUT set OUT=out
if not exist %OUT% mkdir %OUT%
rem The live modes (Direct3D 11) are linked in: Mr Variogram's fit from ..\variogram\live\vglive.c (VG_EMBED) and Mistereo's
rem stereonet tool from ..\stereonet\live\snlive.c (SN_EMBED), and Chip's analyser scope from ..\chip\analyser\scope.c (SCOPE_EMBED,
rem its own floating window); none brings a WinMain of its own.
set LIVE=..\variogram\live\vglive.c ..\stereonet\live\snlive.c ..\chip\analyser\scope.c
if not exist %OUT%\gui mkdir %OUT%\gui
if not exist %OUT%\con mkdir %OUT%\con
cl /nologo /O2 /W3 /MT /utf-8 /DVG_EMBED /DSN_EMBED /DSCOPE_EMBED chippy.c %LIVE% /Fo:%OUT%\gui\ /Fe:%OUT%\chippy.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
cl /nologo /O2 /W3 /MT /utf-8 /DVG_EMBED /DSN_EMBED /DSCOPE_EMBED /DCHIPPY_CONSOLE chippy.c %LIVE% /Fo:%OUT%\con\ /Fe:%OUT%\chippyc.exe /link /SUBSYSTEM:CONSOLE /ENTRY:WinMainCRTStartup || exit /b 1
echo built %OUT%\chippy.exe and %OUT%\chippyc.exe
