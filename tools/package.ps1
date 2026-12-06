# Packages a distributable build of rave.
#
# Produces a directory containing only what a recipient needs to run the overlay:
#
#   rave.exe             the overlay, console subsystem, accepts --report
#   rave-launcher.exe    GUI launcher, starts rave.exe with no console window
#   README.txt           how to run it, and what does not work
#
# Nothing else is copied. The source tree, the project files, the tools directory
# and the backup directory all stay behind: a recipient of this package cannot
# rebuild the project, and the build tag inside the binary identifies which copy
# they hold.
#
# This is attribution, not protection. A determined recipient can extract
# anything from a binary. What the tag does is make the origin of a leaked copy
# unambiguous -- see framework/build_tag.hpp.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\package.ps1
#   powershell -ExecutionPolicy Bypass -File tools\package.ps1 -Recipient friend-02 -Revision 2

[CmdletBinding()]
param(
    # Written into build_tag.hpp before building, so the packaged binary carries
    # the recipient rather than a hand-edited constant.
    [string] $Recipient = 'friend-01',

    [int] $Revision = 1,

    [ValidateSet('alpha', 'beta')]
    [string] $Channel = 'alpha',

    # Package an existing build without recompiling. Use only when the binary in
    # x64\Release already carries the intended tag.
    [switch] $SkipBuild
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot

$tagHeader = Join-Path $repoRoot 'roblox-ext\source\framework\build_tag.hpp'
$releaseExe = Join-Path $repoRoot 'roblox-ext\x64\Release\rave.exe'
$launcherExe = Join-Path $repoRoot 'launcher\rave-launcher.exe'

$outRoot = Join-Path $repoRoot 'dist'
$outDir = Join-Path $outRoot "rave-$Channel-$Recipient-rev$Revision"

if (-not $SkipBuild) {
    if (-not (Test-Path $tagHeader)) {
        throw "build tag header not found: $tagHeader"
    }

    # Rewrite the three values that identify the build. A regex replace rather
    # than a full file write, so the surrounding comments survive.
    $tag = Get-Content $tagHeader -Raw

    $tag = $tag -replace "constexpr const char\* channel = `"[^`"]*`";", "constexpr const char* channel = `"$Channel`";"
    $tag = $tag -replace "constexpr const char\* recipient = `"[^`"]*`";", "constexpr const char* recipient = `"$Recipient`";"
    $tag = $tag -replace 'constexpr int revision = \d+;', "constexpr int revision = $Revision;"

    [System.IO.File]::WriteAllText( $tagHeader, $tag, [System.Text.UTF8Encoding]::new( $false ) )

    Write-Host "tag set   : $Channel / $Recipient / rev$Revision"
    Write-Host ''

    # Rebuild both binaries against the new tag. A full rebuild is required: the
    # tag is a header constant, and an incremental build may not recompile every
    # translation unit that includes it, which would ship a binary whose report
    # disagrees with what was requested.
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'

    if (-not (Test-Path $vswhere)) {
        throw "vswhere.exe not found; install the Visual Studio C++ build tools"
    }

    $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $install) {
        throw 'no Visual Studio installation with the C++ x64 tools was found'
    }

    $msbuild = Join-Path $install 'MSBuild\Current\Bin\MSBuild.exe'

    & $msbuild (Join-Path $repoRoot 'roblox-ext\roblox-ext.vcxproj') `
        /p:Configuration=Release /p:Platform=x64 /p:ReBuild=true /m /v:minimal /nologo

    if ($LASTEXITCODE -ne 0) {
        throw "overlay build failed with exit code $LASTEXITCODE"
    }

    & (Join-Path $PSScriptRoot 'build-launcher.ps1')
    if ($LASTEXITCODE -ne 0) {
        throw "launcher build failed with exit code $LASTEXITCODE"
    }

    Write-Host ''
}

foreach ($binary in @($releaseExe, $launcherExe)) {
    if (-not (Test-Path $binary)) {
        throw "binary not found: $binary"
    }
}

# --- assemble -------------------------------------------------------------

if (Test-Path $outDir) {
    Remove-Item $outDir -Recurse -Force
}

New-Item -ItemType Directory -Path $outDir -Force | Out-Null

Copy-Item $releaseExe  (Join-Path $outDir 'rave.exe') -Force
Copy-Item $launcherExe (Join-Path $outDir 'rave-launcher.exe') -Force
Copy-Item (Join-Path $repoRoot 'roblox-ext/source/overlay/assets/Inter-LICENSE.txt') (Join-Path $outDir 'Inter-LICENSE.txt') -Force

$readme = @"
rave $Channel -- build for $Recipient, revision $Revision

HOW TO RUN
  1. Open Roblox and load into a game. Wait until your character is standing in
     the world, not sitting on the menu screen.
  2. Double-click rave-launcher.exe. Windows will ask for administrator rights:
     accept. The launcher needs them and requests them itself, so there is
     nothing to configure.
  3. Click "Iniciar em desenvolvimento" in the launcher. This build does not
     require a key yet. The launcher closes after starting the application
     successfully; if startup fails, it stays open and shows the error.
  4. Press INSERT to open the menu. Press END to close the program.

  If no window appears and the game keeps running, the overlay is not attached.
  Run this in a terminal to see why:
      rave.exe --report 8     attach, wait 8 seconds, print the full state
      rave.exe --probe 10     attach and print a live summary for 10 seconds

  Those two run rave.exe directly, so a console appears. That is deliberate:
  rave-launcher.exe hides the console, and with it the diagnostic output.

WHY IT NEEDS ADMINISTRATOR
  rave.exe opens the Roblox process with PROCESS_VM_OPERATION. A standard user
  token is denied that, and the failure is silent: the overlay starts, finds no
  target, and draws nothing. Running as administrator is what makes it work, and
  rave-launcher.exe already asks for it, so accepting the prompt is enough.

WHAT WORKS
  Visuals   boxes, corner boxes, health bar, names, distance, snap lines
  Chams     filled body with outline, per-colour, depth sorted
  Aim       closest to mouse / closest to player / lowest health
            head / root / nearest bone, FOV, smoothing, bone offset
  Visibility  line of sight tested against the world's collision geometry.
            Entities behind cover can be drawn in a second colour or hidden,
            and the aimbot can refuse to lock onto them.
  Menu      INSERT, styled, editable accent

WHAT DOES NOT WORK
  Capture exclusion is available in Settings > Streamproof (OBS / Discord).
  The status confirms whether Windows accepted WDA_EXCLUDEFROMCAPTURE.
  Compatibility depends on capture mode. Verify the recording/stream preview;
  successful Windows API read-back alone does not test OBS or Discord.

IF IT DOES NOT ATTACH
  The overlay needs Roblox to have a game loaded. With the client sitting on the
  menu screen, or with a leftover RobloxPlayerBeta.exe in the tray and no
  window, the DataModel is not populated and the overlay will report
  "attach: waiting".

  Run this to see what it found:
      rave.exe --report 8

  The first lines show the target pid, whether the handle opened, and whether
  the client version matches the offset table.

BUILD TAG
  $(if ($true) { $Channel }) / $Recipient / rev$Revision

  The binary carries this tag in its diagnostics output and in the menu. It is
  there so a copy can be traced to the build it came from.
"@

Set-Content -Path (Join-Path $outDir 'README.txt') -Value $readme -Encoding UTF8

# --- report ---------------------------------------------------------------

Write-Host "packaged: $outDir"
Write-Host ''

Get-ChildItem $outDir | ForEach-Object {
    $hash = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.Substring(0, 16)
    Write-Host ("  {0,-20} {1,6} KB   sha256 {2}" -f $_.Name, [math]::Round($_.Length / 1KB), $hash)
}

Write-Host ''
Write-Host 'send this directory. it contains no source, no project files and no backup.'
