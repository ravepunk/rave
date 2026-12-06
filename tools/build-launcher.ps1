# Builds the standalone ImGui / DirectX 11 desktop launcher.
#
# The launcher is a separate translation unit with a different subsystem
# (/SUBSYSTEM:WINDOWS instead of Console), which is why it is not part of the
# main .vcxproj: a project builds one subsystem for all of its targets.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\build-launcher.ps1

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$source = Join-Path $repoRoot 'launcher\launcher.cpp'
$hwidSource = Join-Path $repoRoot 'launcher\hwid.cpp'
$httpSource = Join-Path $repoRoot 'launcher\license_http.cpp'
$manifest = Join-Path $repoRoot 'launcher\rave-launcher.manifest'
$output = Join-Path $repoRoot 'launcher\rave-launcher.exe'
$objectDir = Join-Path $repoRoot 'launcher\build'
$imgui = Join-Path $repoRoot 'roblox-ext\source\overlay\dependencies\imgui'
$framework = Join-Path $repoRoot 'roblox-ext\source'
New-Item -ItemType Directory -Path $objectDir -Force | Out-Null
$sources = @($source, $hwidSource, $httpSource) + @('imgui.cpp', 'imgui_draw.cpp', 'imgui_tables.cpp', 'imgui_widgets.cpp', 'imgui_impl_win32.cpp', 'imgui_impl_dx11.cpp' | ForEach-Object { Join-Path $imgui $_ })
$sourceArguments = ($sources | ForEach-Object { '"{0}"' -f $_ }) -join ' '

if (-not (Test-Path $source)) {
    throw "launcher source not found: $source"
}

if (-not (Test-Path $hwidSource)) {
    throw "hwid source not found: $hwidSource"
}

if (-not (Test-Path $httpSource)) {
    throw "license http source not found: $httpSource"
}

if (-not (Test-Path $manifest)) {
    throw "launcher manifest not found: $manifest"
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found at $vswhere; install the Visual Studio C++ build tools"
}

$install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $install) {
    throw 'no Visual Studio installation with the C++ x64 tools was found'
}

# The launcher needs an environment with INCLUDE and LIB set. Passing
# /std:c++20 through cl.exe directly requires that environment, which vcvars64
# establishes; invoking it and capturing the resulting variables is the portable
# way to get it without a developer prompt.
$vcvars = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}

$script = @"
@echo off
call "$vcvars" >nul 2>&1
if errorlevel 1 exit /b 1
rem /MANIFEST:EMBED with an explicit manifest file is what puts the
rem requireAdministrator request into the binary. Without it the launcher runs
rem unelevated, rave.exe inherits that, OpenProcess is denied, and the overlay
rem shows an empty screen with no error anywhere.
cl /nologo /std:c++20 /utf-8 /EHsc /MD /O2 /DNDEBUG /DUNICODE /D_UNICODE /W3 /I"$imgui" /I"$framework" /Fo"$objectDir\\" /Fe:"$output" $sourceArguments /link /SUBSYSTEM:WINDOWS shell32.lib user32.lib gdi32.lib imm32.lib dwmapi.lib d3d11.lib dxgi.lib d3dcompiler.lib advapi32.lib winhttp.lib /MANIFEST:EMBED /MANIFESTINPUT:"$manifest" /MANIFESTUAC:NO
exit /b %errorlevel%
"@

$scriptPath = Join-Path $env:TEMP ('rave-build-launcher-' + [guid]::NewGuid().ToString('N') + '.cmd')
Set-Content -Path $scriptPath -Value $script -Encoding ASCII

& cmd.exe /c $scriptPath
$code = $LASTEXITCODE

Remove-Item $scriptPath -Force -ErrorAction SilentlyContinue

# cl.exe also drops an object file next to the source; neither it nor the
# import library is needed after linking.
foreach ($leftover in @(
    (Join-Path $repoRoot 'launcher\launcher.obj'),
    (Join-Path $repoRoot 'launcher\rave-launcher.ilk'),
    (Join-Path $repoRoot 'launcher\rave-launcher.lib'),
    (Join-Path $repoRoot 'launcher\rave-launcher.exp'),
    (Join-Path $repoRoot 'launcher\launcher.pdb')
)) {
    if (Test-Path $leftover) { Remove-Item $leftover -Force -ErrorAction SilentlyContinue }
}

if ($code -ne 0) {
    throw "launcher build failed with exit code $code"
}

if (-not (Test-Path $output)) {
    throw "build reported success but $output does not exist"
}

Write-Host "built: $output"
Write-Host "size : $([math]::Round((Get-Item $output).Length / 1KB)) KB"
