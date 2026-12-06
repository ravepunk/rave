# Installs a Desktop shortcut for roblox-ext, so the overlay can be launched by
# double-clicking instead of opening a shell.
#
# Why a shortcut rather than running the build output in place:
#
#   1. A stable LocalAppData install keeps the Desktop shortcut independent of
#      the build tree. Each copied file is checked against the build's SHA256.
#
#   2. A plain .exe double-click gives no visibility into why nothing happened:
#      the console window closes with the process. The shortcut launches through
#      a console that stays open on error, so the diagnostics printed by
#      --probe are readable.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\install-shortcut.ps1
#   powershell -ExecutionPolicy Bypass -File tools\install-shortcut.ps1 -Uninstall
#   powershell -ExecutionPolicy Bypass -File tools\install-shortcut.ps1 -Configuration Debug
#   powershell -ExecutionPolicy Bypass -File tools\install-shortcut.ps1 -ProbeFirst

[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string] $Configuration = 'Release',

    # Remove the shortcut and the installed copy, then exit.
    [switch] $Uninstall,

    # Also drop a second shortcut that runs the diagnostic probe.
    [switch] $ProbeFirst
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot

$installDir = Join-Path $env:LOCALAPPDATA 'rave'
$installedExe = Join-Path $installDir 'rave.exe'
$installedLauncher = Join-Path $installDir 'rave-launcher.exe'
$buildExe = Join-Path $repoRoot "roblox-ext\x64\$Configuration\rave.exe"
$buildLauncher = Join-Path $repoRoot 'launcher\rave-launcher.exe'

$desktop = [Environment]::GetFolderPath('Desktop')

# The two shortcuts must not look alike: they were previously "rave"
# and "rave (diagnostico)", which sit next to each other and differ by
# a parenthetical. Clicking the wrong one launches the probe, which opens a
# console, attaches, prints for 20 seconds and exits without ever creating a
# window -- indistinguishable from a broken overlay. The diagnostic one is now
# prefixed and the main one carries no suffix.
$shortcutPath = Join-Path $desktop 'rave.lnk'
$probeShortcutPath = Join-Path $desktop '[diagnostico] rave.lnk'

function Remove-Shortcuts {
    foreach ($path in @($shortcutPath, $probeShortcutPath)) {
        if (Test-Path $path) {
            Remove-Item $path -Force
            Write-Host "removed shortcut: $path"
        }
    }
}

if ($Uninstall) {
    Remove-Shortcuts

    if (Test-Path $installDir) {
        Remove-Item $installDir -Recurse -Force
        Write-Host "removed install directory: $installDir"
    }

    Write-Host 'uninstalled'
    exit 0
}

if (-not (Test-Path $buildExe)) {
    throw @"
build output not found: $buildExe

Build it first:
  powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Configuration $Configuration
"@
}

if (-not (Test-Path $buildLauncher)) {
    throw @"
launcher not found: $buildLauncher

Build it first:
  powershell -ExecutionPolicy Bypass -File tools\build-launcher.ps1
"@
}

# --- install --------------------------------------------------------------

if (-not (Test-Path $installDir)) {
    New-Item -ItemType Directory -Path $installDir -Force | Out-Null
}

# A running instance holds the file open, so anything already there has to go
# first; otherwise the copy fails with a sharing violation. The launcher is
# stopped too: it blocks on the child, so killing only the child leaves it
# waiting.
foreach ($name in @('rave-launcher', 'rave')) {
    Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object {
        Write-Host "stopping running instance: $name (pid $($_.Id))"
        Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
    }
}

Start-Sleep -Milliseconds 400

$copies = @(
    @{ From = $buildExe;      To = $installedExe },
    @{ From = $buildLauncher; To = $installedLauncher },
    @{ From = (Join-Path $repoRoot 'roblox-ext/source/overlay/assets/Inter-LICENSE.txt'); To = (Join-Path $installDir 'Inter-LICENSE.txt') }
)

foreach ($copy in $copies) {
    Copy-Item $copy.From $copy.To -Force

    # A clip is worse than a failure here: it would run with the wrong binary and
    # report the wrong diagnostics, which is impossible to notice at a glance.
    $sourceHash = (Get-FileHash $copy.From -Algorithm SHA256).Hash
    $targetHash = (Get-FileHash $copy.To -Algorithm SHA256).Hash

    if ($sourceHash -ne $targetHash) {
        throw "copy verification failed for $($copy.To): $sourceHash != $targetHash"
    }

    Write-Host "installed : $($copy.To)"
    Write-Host "            $([math]::Round((Get-Item $copy.To).Length / 1KB)) KB, sha256 $($targetHash.Substring(0, 16))"
}

# --- shortcuts ------------------------------------------------------------

# Strip any Roblox process left over from a previous session that has no game
# loaded: it makes the overlay attach and then sit idle, which reads as a hang.
$stale = Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue |
         Where-Object { [string]::IsNullOrWhiteSpace($_.MainWindowTitle) }

if ($stale) {
    Write-Host ''
    Write-Warning "RobloxPlayerBeta is running with no game loaded (pid $($stale.Id -join ', '))."
    Write-Warning 'The overlay will attach and then show nothing until a game is loaded.'
}

$shell = New-Object -ComObject WScript.Shell

function New-Shortcut {
    param(
        [string] $Path,
        [string] $Target,
        [string] $Arguments,
        [string] $Description
    )

    $link = $shell.CreateShortcut($Path)
    $link.TargetPath = $Target
    $link.Arguments = $Arguments
    $link.WorkingDirectory = $installDir
    $link.Description = $Description
    $link.IconLocation = "$Target,0"
    $link.Save()

    Write-Host "shortcut  : $Path"
}

# The main shortcut points at the launcher, not the overlay: the launcher is a
# Windows subsystem binary, so no console window appears alongside the overlay.
New-Shortcut -Path $shortcutPath -Target $installedLauncher -Arguments '' `
    -Description 'rave launcher. Open, then click Iniciar em desenvolvimento.'

if ($ProbeFirst) {
    # The probe shortcut points at the real binary on purpose. It is a Console
    # subsystem executable, so running it opens a terminal that shows the
    # diagnostics and stays until the probe finishes. Launching the probe through
    # the hidden-console launcher would print to a console nobody can see.
    New-Shortcut -Path $probeShortcutPath -Target $installedExe -Arguments '--probe 20' `
        -Description 'rave diagnostic probe. Opens a console, attaches, prints state, exits.'
}

Write-Host ''
Write-Host 'Double-click "rave" on the Desktop to launch.'
Write-Host ''
Write-Host 'Before launching, Roblox must be running with a game loaded. To check:'
Write-Host '  Get-Process RobloxPlayerBeta | Select-Object Id, MainWindowTitle'
Write-Host 'An empty MainWindowTitle means no game is loaded and the overlay will find nothing.'
Write-Host ''
Write-Host "For diagnostics with visible output, run the binary directly:"
Write-Host "  & '$installedExe' --probe 20"
