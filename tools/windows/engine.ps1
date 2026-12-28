# engine\ on a first setup on Windows, before there is a Python to run tools\engine_fetch.py with: setup.cmd's next step,
# engine\tools\rac_setup\windows\toolchain.ps1, is in it. With engine\ there already it does nothing (tools\engine_fetch.py then
# brings it to the release the game pins).
# The same file in every game: its original is rac-engine's tools/rac_setup/game_files/tools/windows/engine.ps1.
# (ASCII only: PowerShell 5 reads a script without a byte order mark in the system's code page.)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'  # (Invoke-WebRequest's progress bar makes it very slow on PowerShell 5)

$Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Engine = Join-Path $Root 'engine'
$Script = Join-Path $Engine 'tools\rac_setup\windows\toolchain.ps1'
$Build = Join-Path $Root 'build'

function Fail($msg) { Write-Host "  ERROR  $msg" -ForegroundColor Red; exit 1 }

if ([IO.File]::Exists($Script)) { exit 0 }

if ((Get-Command git -ErrorAction SilentlyContinue) -and (Test-Path -LiteralPath (Join-Path $Root '.git'))) {
    Write-Host '  Fetching the engine (git submodule update)'
    $ErrorActionPreference = 'Continue'  # (git's progress is on stderr, which PowerShell 5 takes for errors)
    & git -C $Root submodule update --init --recursive
    $ErrorActionPreference = 'Stop'
    if ([IO.File]::Exists($Script)) { exit 0 }
}

$pin = [regex]::Match([IO.File]::ReadAllText((Join-Path $Root 'CMakeLists.txt')),
                      '(?m)^\s*set\(RAC_GAME_ENGINE_VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\s*\)')
if (-not $pin.Success) { Fail 'CMakeLists.txt names no release of the engine (RAC_GAME_ENGINE_VERSION).' }
$version = $pin.Groups[1].Value
$url = if ($env:RAC_SETUP_ENGINE_ZIP) { $env:RAC_SETUP_ENGINE_ZIP.Replace('{}', $version) }  # (the tests')
       else { "https://github.com/RAC-Native/rac-engine/archive/refs/tags/v$version.zip" }
$zip = Join-Path $Build 'engine-download.zip'
$unpack = Join-Path $Build 'engine-unpack.tmp'
Write-Host "  Downloading the engine (rac-engine v$version)"
$wrong = $null  # (the archive holds another version: said without the words about the internet)
try {
    [IO.Directory]::CreateDirectory($Build) | Out-Null
    if ([IO.Directory]::Exists($unpack)) { [IO.Directory]::Delete($unpack, $true) }
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zip
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $unpack)
    $top = @([IO.Directory]::GetDirectories($unpack))
    if ($top.Count -ne 1 -or -not [IO.File]::Exists((Join-Path $top[0] 'tools\rac_setup\windows\toolchain.ps1'))) {
        throw 'it does not look like the engine'
    }
    $have = [regex]::Match([IO.File]::ReadAllText((Join-Path $top[0] 'CMakeLists.txt')),
                           '(?m)^\s*project\(rac-engine\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)').Groups[1].Value
    if ($have -ne $version) {
        $wrong = "This version of the game pins rac-engine v$version, but the archive downloaded holds $(if ($have) { "v$have" } else { 'no version' }): $url"
        if ($env:RAC_SETUP_ENGINE_ZIP) { $wrong += ' (RAC_SETUP_ENGINE_ZIP gives that address: unset it, or correct it.)' }
        throw $wrong
    }
    [IO.File]::WriteAllText((Join-Path $top[0] '.setup-engine-commit'), "v$version`n")
    if ([IO.Directory]::Exists($Engine)) {
        if (@([IO.Directory]::GetFileSystemEntries($Engine)).Count -eq 0) { [IO.Directory]::Delete($Engine) }
        else {
            $old = Join-Path $Build 'engine-previous'
            if ([IO.Directory]::Exists($old)) { [IO.Directory]::Delete($old, $true) }
            [IO.Directory]::Move($Engine, $old)
        }
    }
    [IO.Directory]::Move($top[0], $Engine)
} catch {
    if ($wrong) { Fail $wrong }
    Fail "The engine could not be downloaded ($_). Check the internet connection, then run the setup again."
} finally {
    if ([IO.File]::Exists($zip)) { [IO.File]::Delete($zip) }
    if ([IO.Directory]::Exists($unpack)) { [IO.Directory]::Delete($unpack, $true) }
}
exit 0
