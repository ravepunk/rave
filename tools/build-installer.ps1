# Builds the installer that ships to a recipient.
#
# It is a separate translation unit with /SUBSYSTEM:WINDOWS, which is why it is
# not part of the main project: a project builds one subsystem for all targets.
#
# The output goes to the package root, where it sits next to the files it will
# copy -- the installer looks for them beside itself, so a recipient who extracts
# the archive and runs installer.exe gets everything without choosing a folder.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\build-installer.ps1

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$source = Join-Path $repoRoot 'installer\installer.cpp'
$output = Join-Path $repoRoot 'installer\rave-setup.exe'

if (-not (Test-Path $source)) {
    throw "installer source not found: $source"
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found at $vswhere; install the Visual Studio C++ build tools"
}

$install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $install) {
    throw 'no Visual Studio installation with the C++ x64 tools was found'
}

$vcvars = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}

# The installer requests no elevation: the destination is the recipient's own
# %LOCALAPPDATA%, and the launcher carries its own requireAdministrator manifest
# for the part that needs it. An elevation prompt here would train the recipient
# to approve one for no reason.
$script = @"
@echo off
call "$vcvars" >nul 2>&1
if errorlevel 1 exit /b 1
cl /nologo /std:c++20 /utf-8 /EHsc /MD /O2 /DNDEBUG /DUNICODE /D_UNICODE /W3 /Fo"$(Join-Path $repoRoot 'installer')\\" /Fe:"$output" "$source" /link /SUBSYSTEM:WINDOWS shell32.lib ole32.lib user32.lib uuid.lib
exit /b %errorlevel%
"@

$scriptPath = Join-Path $env:TEMP ('rave-build-installer-' + [guid]::NewGuid().ToString('N') + '.cmd')
Set-Content -Path $scriptPath -Value $script -Encoding ASCII

& cmd.exe /c $scriptPath
$code = $LASTEXITCODE

Remove-Item $scriptPath -Force -ErrorAction SilentlyContinue

foreach ($leftover in @(
    (Join-Path $repoRoot 'installer\installer.obj'),
    (Join-Path $repoRoot 'installer\rave-setup.ilk'),
    (Join-Path $repoRoot 'installer\rave-setup.lib'),
    (Join-Path $repoRoot 'installer\rave-setup.exp'),
    (Join-Path $repoRoot 'installer\installer.pdb')
)) {
    if (Test-Path $leftover) { Remove-Item $leftover -Force -ErrorAction SilentlyContinue }
}

if ($code -ne 0) {
    throw "installer build failed with exit code $code"
}

if (-not (Test-Path $output)) {
    throw "build reported success but $output does not exist"
}

Write-Host "built: $output"
Write-Host "size : $([math]::Round((Get-Item $output).Length / 1KB)) KB"
