@echo off
rem Starts the game on Windows: double-click it (or run it from any folder), with the disc image the setup was given
rem (assets\iso). Never set up, the setup runs first. It is started from the repository's root.
setlocal
cd /d "%~dp0"
rem (one block, read whole before it runs: the setup may update this file meanwhile)
if not exist "build\rac3-native.exe" (
    call "%~dp0setup.cmd"
    exit /b
)
if not exist "assets\setup-state.json" (
    call "%~dp0setup.cmd"
    exit /b
)
rem (a setup closed before its last step: the program is there, its assets are not)
if not exist "assets\generated\mrp.pack" (
    call "%~dp0setup.cmd"
    exit /b
)
"build\rac3-native.exe" %*
set "RESULT=%errorlevel%"
rem (the window stays open on a failure: it says why)
if not "%RESULT%"=="0" pause
exit /b %RESULT%
