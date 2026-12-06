# Runs every check that does not need Roblox, a network, or the Cloudflare account.
#
# The C++ policy tests use assert, so they are compiled without NDEBUG. The Node
# tests need nothing installed.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\test-all.ps1

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$tools = Join-Path $repoRoot 'tools'
$vcvars = $null
$failures = @()

function Invoke-Step {
    param(
        [string] $Name,
        [scriptblock] $Action
    )

    Write-Host ''
    Write-Host "=== $Name ===" -ForegroundColor Cyan

    & $Action
    if ($LASTEXITCODE -ne 0) {
        $script:failures += $Name
        Write-Host "FAILED: $Name (exit $LASTEXITCODE)" -ForegroundColor Red
    }
}

function Get-VcVars {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { return $null }

    $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $install) { return $null }

    $path = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
    if (Test-Path $path) { return $path }

    return $null
}

function Build-Cpp {
    param(
        [string] $Output,
        [string[]] $Sources,
        [string[]] $Libs = @()
    )

    $quoted = ($Sources | ForEach-Object { '"{0}"' -f (Join-Path $repoRoot $_) }) -join ' '
    $libArgs = ($Libs | ForEach-Object { $_ }) -join ' '
    $exe = Join-Path $repoRoot $Output

    $script = @"
@echo off
call "$vcvars" >nul 2>&1
if errorlevel 1 exit /b 1
cl /nologo /std:c++20 /EHsc /utf-8 /W3 /Fo"$(Join-Path $repoRoot 'tools')\\" /Fe:"$exe" $quoted $libArgs
exit /b %errorlevel%
"@

    $scriptPath = Join-Path $env:TEMP ('rave-test-' + [guid]::NewGuid().ToString('N') + '.cmd')
    Set-Content -Path $scriptPath -Value $script -Encoding ASCII

    & cmd.exe /c $scriptPath | Out-Null
    $code = $LASTEXITCODE
    Remove-Item $scriptPath -Force -ErrorAction SilentlyContinue

    # cl.exe leaves an object beside the source when /Fo is not used for it.
    Get-ChildItem -Path (Join-Path $repoRoot 'tools') -Filter '*.obj' -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -gt (Get-Date).AddMinutes(-2) } |
        Remove-Item -Force -ErrorAction SilentlyContinue

    return $code
}

$vcvars = Get-VcVars

if (-not $vcvars) {
    Write-Host 'Visual Studio C++ tools not found; skipping the C++ checks.' -ForegroundColor Yellow
} else {
    Invoke-Step 'build license regression' {
        $code = Build-Cpp -Output 'tools\launcher-license-regression.exe' -Sources @('tools\launcher-license-regression.cpp')
        $global:LASTEXITCODE = $code
    }

    Invoke-Step 'license policy' {
        & (Join-Path $tools 'launcher-license-regression.exe')
    }

    Invoke-Step 'build hwid probe' {
        $code = Build-Cpp -Output 'tools\hwid-probe.exe' -Sources @('tools\hwid-probe.cpp', 'launcher\hwid.cpp') -Libs @('advapi32.lib')
        $global:LASTEXITCODE = $code
    }

    Invoke-Step 'hwid' {
        & (Join-Path $tools 'hwid-probe.exe')
    }

    Invoke-Step 'build license http regression' {
        $code = Build-Cpp -Output 'tools\license-http-regression.exe' -Sources @('tools\license-http-regression.cpp', 'launcher\license_http.cpp') -Libs @('winhttp.lib')
        $global:LASTEXITCODE = $code
    }

    Invoke-Step 'license http response handling' {
        & (Join-Path $tools 'license-http-regression.exe')
    }

    Invoke-Step 'build launcher gate regression' {
        $code = Build-Cpp -Output 'tools\launcher-gate-regression.exe' -Sources @('tools\launcher-gate-regression.cpp')
        $global:LASTEXITCODE = $code
    }

    Invoke-Step 'launcher gate' {
        & (Join-Path $tools 'launcher-gate-regression.exe')
    }

    Invoke-Step 'build launcher' {
        & powershell -ExecutionPolicy Bypass -File (Join-Path $tools 'build-launcher.ps1') | Out-Null
    }
}

Invoke-Step 'worker policy' {
    # This test deliberately triggers a database failure and the worker logs it,
    # so stderr carries an expected line. PowerShell turns a native command's
    # stderr into a terminating error under $ErrorActionPreference = 'Stop', which
    # would report a passing test as a failure. The redirection has to happen
    # inside the cmd invocation, where it is a shell redirect rather than a
    # PowerShell error record.
    & cmd.exe /c "node `"$(Join-Path $repoRoot 'auth\worker\test\worker.test.mjs')`" 2>nul"
}

Invoke-Step 'issuer and worker agreement' {
    & node (Join-Path $repoRoot 'auth\worker\test\issuer-agreement.test.mjs')
}

# Talks to the deployed Worker and writes real rows, so it needs `wrangler login`
# to have been done. Skipped rather than failed when there is no credential, so
# the suite stays usable offline.
$wranglerConfig = Join-Path $env:APPDATA 'xdg.config\.wrangler\config\default.toml'

if (Test-Path $wranglerConfig) {
    Invoke-Step 'live service smoke' {
        & node (Join-Path $repoRoot 'auth\worker\test\live-smoke.mjs')
    }

    # Exercises the provider against the deployed service: builds the request,
    # reads the reply, and confirms an unreachable host and an impossible deadline
    # both fail closed rather than authorize.
    if ($vcvars) {
        Invoke-Step 'build live provider probe' {
            $code = Build-Cpp -Output 'tools\license-live-probe.exe' -Sources @('tools\license-live-probe.cpp', 'launcher\license_http.cpp') -Libs @('winhttp.lib')
            $global:LASTEXITCODE = $code
        }

        Invoke-Step 'live provider' {
            & (Join-Path $tools 'license-live-probe.exe')
        }
    }
} else {
    Write-Host ''
    Write-Host 'Skipping the live checks: wrangler is not logged in.' -ForegroundColor Yellow
}

# The launcher regressions that need a desktop are run only if their binaries
# already exist, since building them needs the launcher sources and a display.
foreach ($name in @('launcher-process-regression', 'launcher-desktop-regression')) {
    $exe = Join-Path $tools "$name.exe"

    if (Test-Path $exe) {
        Invoke-Step $name { & $exe }
    }
}

Write-Host ''
if ($failures.Count -eq 0) {
    Write-Host 'PASS: all checks' -ForegroundColor Green
} else {
    Write-Host "FAILED: $($failures -join ', ')" -ForegroundColor Red
    exit 1
}
