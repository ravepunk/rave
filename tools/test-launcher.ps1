[CmdletBinding()]
param([switch] $SkipBuild)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $SkipBuild) { & (Join-Path $PSScriptRoot 'build-launcher.ps1') }
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$installation = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $installation) { throw 'Visual Studio C++ Build Tools not found' }
$vcvars = Join-Path $installation 'VC/Auxiliary/Build/vcvars64.bat'
$imgui = Join-Path $repoRoot 'roblox-ext/source/overlay/dependencies/imgui'
$objectDir = Join-Path $repoRoot 'launcher/build'
$imageObjects = @('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets', 'imgui_impl_dx11', 'imgui_impl_win32') |
    ForEach-Object { '"{0}"' -f (Join-Path $objectDir ($_ + '.obj')) }
$tests = @('launcher-license-regression', 'launcher-process-regression', 'license-cache-regression', 'license-startup-regression', 'launcher-capture', 'launcher-desktop-regression')
$commands = @('@echo off', ('call "{0}" >nul 2>&1' -f $vcvars), 'if errorlevel 1 exit /b 1')
foreach ($test in $tests) {
    $source = Join-Path $repoRoot "tools/$test.cpp"
    if (-not (Test-Path -LiteralPath $source)) { throw "test source missing: $source" }
    $output = Join-Path $repoRoot "tools/$test.exe"
    $object = Join-Path $objectDir "$test.obj"
    $objects = if ($test -in @('launcher-capture', 'launcher-desktop-regression')) { $imageObjects -join ' ' } else { '' }
    if ($test -eq 'launcher-desktop-regression' -and (Test-Path (Join-Path $objectDir 'hwid.obj'))) {
        $objects += ' "{0}"' -f (Join-Path $objectDir 'hwid.obj')
        $objects += ' "{0}"' -f (Join-Path $objectDir 'license_http.obj')
    }
    $commands += 'cl /nologo /std:c++20 /utf-8 /MD /EHsc /W4 /DUNICODE /D_UNICODE /I"{0}" /Fo"{1}" /Fe"{2}" "{3}" {4} /link shell32.lib advapi32.lib user32.lib gdi32.lib imm32.lib dwmapi.lib d3d11.lib dxgi.lib d3dcompiler.lib winhttp.lib' -f $imgui, $object, $output, $source, $objects
    $commands += 'if errorlevel 1 exit /b 1'
    $commands += '"{0}"' -f $output
    $commands += 'if errorlevel 1 exit /b 1'
}
$commands += 'exit /b 0'
$scriptPath = Join-Path $env:TEMP ('rave-test-launcher-' + [guid]::NewGuid().ToString('N') + '.cmd')
try {
    Set-Content -LiteralPath $scriptPath -Value $commands -Encoding ASCII
    Push-Location $repoRoot
    try { & cmd.exe /c $scriptPath; $code = $LASTEXITCODE } finally { Pop-Location }
    if ($code -ne 0) { throw "Launcher tests failed with exit code $code" }
    Write-Host 'PASS: launcher license, process, interface and desktop lifecycle suites'
} finally {
    Remove-Item -LiteralPath $scriptPath -Force -ErrorAction SilentlyContinue
}
