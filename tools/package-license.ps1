# Builds the archive that goes to a recipient.
#
# The layout is deliberately flat: everything sits beside the installer, because
# the installer looks for the files next to itself. A recipient extracts the
# archive, runs rave-setup.exe, and does not have to choose a folder or find
# anything.
#
# Two checks run before the archive is written, and both exist because of failures
# this project has already had:
#
#   The binaries are rebuilt first. A package assembled from whatever happened to
#   be on disk is how a recipient ends up testing a build that is two changes old.
#
#   The installed copy is compared by hash, not by timestamp or size. A copy over
#   a running rave.exe fails in a way that reads as success, which has already
#   cost two rounds of testing here.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\package-license.ps1 -Recipient nome
#   powershell -ExecutionPolicy Bypass -File tools\package-license.ps1 -Recipient nome -Key ABCDE-FGHJK-MNPQR-STUVW

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $Recipient,

    # Included in the readme when given. Left out by default: a key pasted into a
    # text file inside an archive survives in every copy of that archive, and in
    # whatever the recipient uploads it to.
    [string] $Key,

    [int] $Revision = 1,

    [switch] $SkipBuild
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$slug = ($Recipient -replace '[^A-Za-z0-9\-_]', '-').ToLowerInvariant()
$packageName = "rave-$slug-rev$Revision"
$distRoot = Join-Path $repoRoot 'dist'
$stage = Join-Path $distRoot $packageName

$launcher = Join-Path $repoRoot 'launcher\rave-launcher.exe'
$overlay = Join-Path $repoRoot 'roblox-ext\x64\Release\rave.exe'
$installer = Join-Path $repoRoot 'installer\rave-setup.exe'
$fontLicence = Join-Path $repoRoot 'roblox-ext\source\overlay\assets\Inter-LICENSE.txt'

function Step([string] $text) { Write-Host "  $text" }

Write-Host ''
Write-Host "Empacotando para: $Recipient (rev $Revision)" -ForegroundColor Cyan
Write-Host ''

# --- build ------------------------------------------------------------------

if (-not $SkipBuild) {
    Write-Host 'Compilando...' -ForegroundColor Cyan

    $msbuild = Join-Path ${env:ProgramFiles} 'Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe'
    if (-not (Test-Path $msbuild)) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (Test-Path $vswhere) {
            $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if ($install) { $msbuild = Join-Path $install 'MSBuild\Current\Bin\MSBuild.exe' }
        }
    }

    if (-not (Test-Path $msbuild)) {
        throw 'MSBuild not found; pass -SkipBuild to package what is already built'
    }

    & $msbuild (Join-Path $repoRoot 'roblox-ext\roblox-ext.vcxproj') /p:Configuration=Release /p:Platform=x64 /v:minimal /nologo | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "the overlay build failed with exit code $LASTEXITCODE" }
    Step 'overlay compilado'

    & powershell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build-launcher.ps1') | Out-Null
    Step 'launcher compilado'

    & powershell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build-installer.ps1') | Out-Null
    Step 'instalador compilado'
} else {
    Write-Host 'Usando os binarios existentes (-SkipBuild).' -ForegroundColor Yellow
}

foreach ($file in @($launcher, $overlay, $installer)) {
    if (-not (Test-Path $file)) { throw "missing: $file" }
}

Write-Host ''
Write-Host 'Montando o pacote...' -ForegroundColor Cyan

if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path $stage -Force | Out-Null

# --- the readme -------------------------------------------------------------

# Written here rather than kept as a template file so the text lives beside the
# logic that fills it in. A template would be one more file to keep in step with
# what the installer actually does.
$keySection = if ($Key) {
    @"
SUA KEY
-------

    $Key

Cole ela no campo do launcher. Ela e valida em uma unica maquina: a primeira
que a usar. Se voce trocar de computador, avise que eu libero.

Nao compartilhe esta key. Se outra pessoa usar, a sua para de funcionar.
"@
} else {
    @"
SUA KEY
-------

    (voce vai receber a key por outra mensagem)

Cole ela no campo do launcher. Ela e valida em uma unica maquina: a primeira
que a usar. Se voce trocar de computador, avise que eu libero.

Nao compartilhe esta key. Se outra pessoa usar, a sua para de funcionar.
"@
}

$readme = @"
rave
====

$keySection


COMO INSTALAR
-------------

1. Extraia esta pasta inteira para algum lugar. Nao execute nada de dentro do
   arquivo zip.

2. Execute rave-setup.exe.

   Ele copia os arquivos e cria um atalho na sua Area de Trabalho.
   Nao precisa de administrador para instalar.

3. Abra o rave pelo atalho.

   O Windows vai pedir permissao de administrador na primeira vez e vai mostrar
   o aviso do SmartScreen, porque o programa nao tem assinatura digital.

   No SmartScreen: "Mais informacoes" e depois "Executar assim mesmo".

   A permissao de administrador e necessaria: o rave le a memoria do Roblox,
   e o Windows nao permite isso sem ela.


COMO USAR
---------

1. Abra o Roblox primeiro e entre em algum jogo.

2. Abra o rave pelo atalho.

3. Cole a sua key e clique em Validar.

4. O botao de iniciar desbloqueia. Clique nele.

5. Aperte INSERT no jogo para abrir e fechar o menu.

O rave precisa de internet na primeira validacao de cada sessao. Se ele nao
conseguir falar com o servidor, nao abre - isso e esperado.


SE ALGO DER ERRADO
------------------

"Senha incorreta" ou "key nao reconhecida"
    Confira se copiou a key inteira, sem espaco no comeco ou no fim.

"Esta key ja esta ativa em outra maquina"
    Ela foi usada em outro computador. Avise que eu libero.

"Servico indisponivel" ou "demorou demais"
    O servidor de keys nao respondeu. Tente de novo em alguns minutos.

O menu nao abre com INSERT
    O Roblox precisa estar em foco. O rave se esconde quando voce troca de
    janela, de proposito.

Antivirus
    O rave le a memoria de outro processo, que e o que um antivirus chama de
    comportamento suspeito. Ele pode reclamar ou colocar em quarentena. Se
    acontecer, adicione a pasta a lista de excecoes.


DESINSTALAR
-----------

Apague o atalho da Area de Trabalho e a pasta:

    $env:LOCALAPPDATA\rave

Nao ha mais nada instalado. Nem registro, nem servico, nem inicializacao
automatica.


AVISO
-----

Ferramenta de uso pessoal, distribuida como esta, sem garantia. Usar overlay em
jogo online pode violar os termos de servico do jogo. O risco e seu.
"@

Set-Content -Path (Join-Path $stage 'LEIA-ME.txt') -Value $readme -Encoding UTF8
Step 'LEIA-ME.txt'

# --- the files --------------------------------------------------------------

Copy-Item $installer $stage
Copy-Item $launcher $stage
Copy-Item $overlay $stage

if (Test-Path $fontLicence) { Copy-Item $fontLicence $stage }

foreach ($name in @('rave-setup.exe', 'rave-launcher.exe', 'rave.exe', 'LEIA-ME.txt', 'Inter-LICENSE.txt')) {
    $path = Join-Path $stage $name
    if (Test-Path $path) {
        Step ("{0,-22} {1,8:N0} KB" -f $name, ((Get-Item $path).Length / 1KB))
    }
}

# --- verify before shipping -------------------------------------------------

Write-Host ''
Write-Host 'Conferindo o pacote...' -ForegroundColor Cyan

$problems = @()

foreach ($pair in @(
    @($launcher, (Join-Path $stage 'rave-launcher.exe')),
    @($overlay, (Join-Path $stage 'rave.exe')),
    @($installer, (Join-Path $stage 'rave-setup.exe'))
)) {
    $sourceHash = (Get-FileHash $pair[0] -Algorithm SHA256).Hash
    $stagedHash = (Get-FileHash $pair[1] -Algorithm SHA256).Hash

    if ($sourceHash -ne $stagedHash) {
        $problems += "$(Split-Path $pair[1] -Leaf) no pacote difere do compilado"
    }
}

# The key must be the only place either secret could appear. The binaries contain
# the endpoint, which is unavoidable -- every client has to know where to
# validate -- but they must not contain a working key.
$stagedBinaries = Get-ChildItem $stage -Filter *.exe
foreach ($binary in $stagedBinaries) {
    $bytes = [System.IO.File]::ReadAllBytes($binary.FullName)
    $ascii = -join ($bytes | ForEach-Object { if ($_ -ge 32 -and $_ -lt 127) { [char]$_ } else { '.' } })

    foreach ($forbidden in @('RAVE_TEST_KEYS', 'ADMIN_PASSWORD_HASH', 'SESSION_SECRET', 'pbkdf2$')) {
        if ($ascii -match [regex]::Escape($forbidden)) {
            $problems += "$($binary.Name) contem '$forbidden'"
        }
    }
}

# And it must contain the endpoint, or the package cannot validate anything.
$launcherBytes = [System.IO.File]::ReadAllBytes((Join-Path $stage 'rave-launcher.exe'))
$launcherAscii = -join ($launcherBytes | ForEach-Object { if ($_ -ge 32 -and $_ -lt 127) { [char]$_ } else { '.' } })

if ($launcherAscii -notmatch 'rave-licenses\.') {
    $problems += 'rave-launcher.exe nao contem o endereco do servico'
}

if ($problems.Count -gt 0) {
    Write-Host ''
    foreach ($problem in $problems) { Write-Host "  FALHA: $problem" -ForegroundColor Red }
    throw "o pacote tem $($problems.Count) problema(s); nada foi gerado"
}

Step 'hashes conferem'
Step 'nenhum secret nos binarios'
Step 'endereco do servico presente'

# --- archive ----------------------------------------------------------------

Write-Host ''
Write-Host 'Gerando o arquivo...' -ForegroundColor Cyan

$zip = Join-Path $distRoot "$packageName.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }

Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal

$zipSize = [math]::Round((Get-Item $zip).Length / 1KB)

Write-Host ''
Write-Host "Pronto: $zip ($zipSize KB)" -ForegroundColor Green
Write-Host ''
Write-Host 'A key nao vai no pacote por padrao.' -ForegroundColor Yellow
Write-Host 'Mande por mensagem separada, depois que ele instalar.'
Write-Host ''
Write-Host 'Lembrete: se voce testar a key no seu PC antes de mandar, use'
Write-Host '"Liberar maquina" no painel, senao ela trava na sua maquina.'
Write-Host ''
