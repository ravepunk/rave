# Build roblox-ext (x64 Release) without an interactive Visual Studio session.
#
# Requires: Visual Studio 2022 Build Tools (or VS 2022) with the
#   - "Desktop development with C++" workload          (MSVC v143 toolset)
#   - "MSVC v143 - VS 2022 C++ x64/x86 build tools"    (cl.exe, link.exe)
#   - "C++ MASM build tools"                            (ml64.exe, for syscalls.asm)
#   - "Windows 11 SDK (10.0.22621.0)" or newer          (d3d11.h, dcomp.h, dxgi1_2.h)
#
# Usage:  pwsh -File tools/build.ps1
#         pwsh -File tools/build.ps1 -Configuration Debug
#
# The MSBuild path is discovered through vswhere, which ships with the VS
# Installer. If vswhere is missing, install the Build Tools first.

[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string] $Configuration = 'Release'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$project  = Join-Path $repoRoot 'roblox-ext\roblox-ext.vcxproj'

if (-not (Test-Path $project)) {
    throw "project not found: $project"
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw @"
vswhere.exe not found at $vswhere

Install the toolchain first:
  winget install --id Microsoft.VisualStudio.2022.BuildTools --override "--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --add Microsoft.VisualStudio.Component.VC.Tools.x86.x64 --add Microsoft.VisualStudio.Component.VC.ASM --includeRecommended"
"@
}

$install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $install) {
    throw "no Visual Studio installation with the C++ x64 tools was found"
}

$msbuild = Join-Path $install 'MSBuild\Current\Bin\MSBuild.exe'
if (-not (Test-Path $msbuild)) {
    throw "MSBuild.exe not found at $msbuild"
}

# ml64.exe must be reachable for the MASM step. The build customisation in the
# vcxproj imports masm.props/masm.targets; if the ASM component is absent the
# import fails with a much less obvious error than this one.
$vcTools = Join-Path $install 'VC\Tools\MSVC'
$ml64 = Get-ChildItem -Path $vcTools -Recurse -Filter ml64.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match '\\x64\\' } |
        Select-Object -First 1

if (-not $ml64) {
    throw @"
ml64.exe not found under $vcTools

The MASM component is required because syscalls.asm is assembled as part of the
build. Add it with:
  winget install --id Microsoft.VisualStudio.2022.BuildTools --override "--quiet --wait --add Microsoft.VisualStudio.Component.VC.ASM"
"@
}

Write-Host "MSBuild : $msbuild"
Write-Host "ml64    : $($ml64.FullName)"

& $msbuild $project `
    /p:Configuration=$Configuration `
    /p:Platform=x64 `
    /m `
    /v:minimal `
    /nologo

if ($LASTEXITCODE -ne 0) {
    throw "build failed with exit code $LASTEXITCODE"
}

$output = Join-Path $repoRoot "roblox-ext\x64\$Configuration\roblox-ext.exe"
if (Test-Path $output) {
    Write-Host "built: $output"
} else {
    Write-Warning "build reported success but $output does not exist"
}

# The launcher is a separate subsystem (Windows GUI) so it cannot live in the
# same project. Building it here keeps a single command producing both binaries.
$launcherScript = Join-Path $PSScriptRoot 'build-launcher.ps1'
if (Test-Path $launcherScript) {
    Write-Host ''
    & $launcherScript
}
