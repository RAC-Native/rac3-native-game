@echo off
rem The game's guided setup on Windows: checks your system, checks your disc image, translates the game's code from it and
rem builds the game. The work is done by tools\setup.py; the tools it needs (Python, clang, CMake, ...: tools\setup.json,
rem windows_packages) come from a private MSYS2 that engine\tools\rac_setup\windows\toolchain.ps1 downloads into .toolchain\ on
rem the first run. From an MSYS2 CLANG64 shell, that shell's own tools are used instead.
rem The same file in every game: its original is rac-engine's tools/rac_setup/game_files/setup.cmd.
rem Usage: setup.cmd [--iso <path-to-your-iso>] [--force] [-j N]
rem Double-clicking it works too (it asks for the disc image), and so does dropping the disc image on it.
setlocal
set "DIR=%~dp0"
set "WAIT="
set "DROPPED="
rem (double-clicked, or a disc image dropped on it: the window stays open at the end)
rem (the arguments are never copied into a variable: a path with & or ) in it would end the command there)
if "%~1"=="" set "WAIT=1"
if not "%~1"=="" if exist "%~1" (
    set "DROPPED=1"
    set "WAIT=1"
)

if /i "%MSYSTEM%"=="CLANG64" goto own_tools
if /i "%MSYSTEM%"=="UCRT64" goto own_tools

powershell -NoProfile -ExecutionPolicy Bypass -File "%DIR%tools\windows\engine.ps1"
if errorlevel 1 (
    set "RESULT=1"
    goto done
)
rem (the folder with a dot after its last \, which would take the closing quote for a letter)
powershell -NoProfile -ExecutionPolicy Bypass -File "%DIR%engine\tools\rac_setup\windows\toolchain.ps1" -Root "%DIR%."
if errorlevel 1 (
    set "RESULT=1"
    goto done
)
set "PATH=%DIR%.toolchain\msys64\clang64\bin;%PATH%"
rem (one block, read whole before it runs: an update replaces this file meanwhile, and cmd would read on in the new
rem one from the old one's offset; a goto finds its label by name, in the new file)
(
    if defined DROPPED (
        "%DIR%.toolchain\msys64\clang64\bin\python.exe" "%DIR%tools\setup.py" --iso "%~1"
    ) else (
        "%DIR%.toolchain\msys64\clang64\bin\python.exe" "%DIR%tools\setup.py" %*
    )
    goto setup_ran
)

:own_tools
set "RESULT=1"
where python >nul 2>nul
if errorlevel 1 (
    echo The setup needs Python 3.8 or newer. In this shell:
    echo     pacman -S --needed mingw-w64-clang-x86_64-python
    goto done
)
(
    if defined DROPPED (
        python "%DIR%tools\setup.py" --iso "%~1"
    ) else (
        python "%DIR%tools\setup.py" %*
    )
    goto setup_ran
)

:setup_ran
set "RESULT=%errorlevel%"

:done
if not "%RESULT%"=="0" set "WAIT=1"
if defined WAIT pause
exit /b %RESULT%
