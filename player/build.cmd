@echo off
rem Build with MSVC (x64). Output: out\chippy.exe (the player, GUI) and out\chippyc.exe (the same
rem program as a console app: waits and prints, for cmd scripts; starts chippy.exe if needed).
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist out mkdir out
cl /nologo /O2 /W3 /MT chippy.c /Fo:out\chippy.obj /Fe:out\chippy.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
cl /nologo /O2 /W3 /MT /DCHIPPY_CONSOLE chippy.c /Fo:out\chippyc.obj /Fe:out\chippyc.exe /link /SUBSYSTEM:CONSOLE /ENTRY:WinMainCRTStartup || exit /b 1
echo built out\chippy.exe and out\chippyc.exe
