[CmdletBinding()]
param([string] $ResultPath, [switch] $SelfTest)

$ErrorActionPreference = 'Stop'
$worker = Split-Path -Parent $PSScriptRoot

function New-PasswordHash([string] $Password) {
    $salt = [Security.Cryptography.RandomNumberGenerator]::GetBytes(16)
    $derived = [Security.Cryptography.Rfc2898DeriveBytes]::Pbkdf2(
        $Password, $salt, 100000, [Security.Cryptography.HashAlgorithmName]::SHA256, 32)
    'pbkdf2$100000$' + [Convert]::ToHexString($salt).ToLowerInvariant() + '$' + [Convert]::ToHexString($derived).ToLowerInvariant()
}

function Save-Result([string] $State, [string] $Message) {
    if ($ResultPath) {
        @{state=$State; message=$Message; time=[DateTime]::UtcNow.ToString('o')} |
            ConvertTo-Json | Set-Content -LiteralPath $ResultPath -Encoding utf8
    }
}

if ($SelfTest) {
    $hash = New-PasswordHash 'fixture-only-not-a-real-password'
    if ($hash -notmatch '^pbkdf2\$100000\$[0-9a-f]{32}\$[0-9a-f]{64}$') { throw 'Invalid generated hash' }
    $fixture = @{password='fixture-only-not-a-real-password'; hash=$hash} | ConvertTo-Json -Compress
    Push-Location $worker
    try {
        $fixture | & node --input-type=module -e 'import {verifyPassword} from "./src/auth.js";let s="";for await(const c of process.stdin)s+=c;const x=JSON.parse(s);if(!await verifyPassword(x.password,x.hash)||await verifyPassword("wrong-fixture",x.hash))process.exit(1);console.log("PASS: generated hash agrees with application verifier; no remote changes");'
        if ($LASTEXITCODE -ne 0) { throw 'Hash agreement test failed' }
    } finally { Pop-Location }
    exit 0
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[Windows.Forms.Application]::EnableVisualStyles()
$form = [Windows.Forms.Form]::new()
$form.Text = 'rave - configurar senha do painel'
$form.ClientSize = [Drawing.Size]::new(440, 250)
$form.StartPosition = 'CenterScreen'
$form.FormBorderStyle = 'FixedDialog'
$form.MaximizeBox = $false
$form.MinimizeBox = $false
$form.TopMost = $true
$label = [Windows.Forms.Label]::new()
$label.SetBounds(20, 16, 400, 40)
$label.Text = "Digite a senha do painel duas vezes.`nSomente o hash será enviado à Cloudflare."
$firstLabel = [Windows.Forms.Label]::new(); $firstLabel.Text='Senha'; $firstLabel.SetBounds(20,65,150,20)
$first = [Windows.Forms.TextBox]::new(); $first.SetBounds(20,87,400,25); $first.UseSystemPasswordChar=$true; $first.MaxLength=1024
$secondLabel = [Windows.Forms.Label]::new(); $secondLabel.Text='Repita a senha'; $secondLabel.SetBounds(20,122,200,20)
$second = [Windows.Forms.TextBox]::new(); $second.SetBounds(20,144,400,25); $second.UseSystemPasswordChar=$true; $second.MaxLength=1024
$save = [Windows.Forms.Button]::new(); $save.Text='Gravar e verificar'; $save.SetBounds(250,195,170,32)
$cancel = [Windows.Forms.Button]::new(); $cancel.Text='Cancelar'; $cancel.SetBounds(135,195,100,32); $cancel.DialogResult='Cancel'
$save.Add_Click({
    if ([string]::IsNullOrEmpty($first.Text) -or $first.Text -cne $second.Text) {
        [void][Windows.Forms.MessageBox]::Show($form,'Preencha as duas senhas com o mesmo valor.','rave')
        return
    }
    $form.DialogResult = 'OK'
    $form.Close()
})
$form.AcceptButton=$save; $form.CancelButton=$cancel
$form.Controls.AddRange(@($label,$firstLabel,$first,$secondLabel,$second,$save,$cancel))
Save-Result 'waiting' 'Aguardando senha na janela local.'
if ($form.ShowDialog() -ne 'OK') {
    $first.Clear(); $second.Clear(); $form.Dispose()
    Save-Result 'cancelled' 'Operação cancelada; nenhum secret foi alterado.'
    exit 2
}
$password = $first.Text
$first.Clear(); $second.Clear(); $form.Dispose()
try {
    Save-Result 'uploading' 'Gerando hash e atualizando ADMIN_PASSWORD_HASH.'
    $hash = New-PasswordHash $password
    if ($hash -notmatch '^pbkdf2\$100000\$[0-9a-f]{32}\$[0-9a-f]{64}$') { throw 'Falha ao gerar o hash.' }
    Push-Location $worker
    try {
        # The hash travels through stdin, never argv or a temporary credential file.
        $uploadOutput = $hash | & node ./node_modules/wrangler/bin/wrangler.js secret put ADMIN_PASSWORD_HASH 2>&1
        if ($LASTEXITCODE -ne 0) { throw 'A Cloudflare não confirmou a atualização do secret.' }
    } finally { Pop-Location; $hash=$null; $uploadOutput=$null }
    Save-Result 'checking' 'Secret atualizado. Verificando login remoto.'
    $body = @{password=$password} | ConvertTo-Json -Compress
    $response = Invoke-WebRequest -Uri 'https://rave-licenses.example.workers.dev/admin/api/login' `
        -Method Post -ContentType 'application/json' -Body $body -SkipHttpErrorCheck -TimeoutSec 30
    $status = [int]$response.StatusCode
    if ($status -eq 200 -and ($response.Content | ConvertFrom-Json).ok -eq $true) {
        Save-Result 'success' 'ADMIN_PASSWORD_HASH atualizado e login remoto confirmado (HTTP 200).'
        [void][Windows.Forms.MessageBox]::Show('Senha configurada e login verificado. Abra o painel e use a senha que acabou de digitar.','rave')
    } else {
        Save-Result 'login_failed' "Secret atualizado; o login remoto respondeu HTTP $status."
        [void][Windows.Forms.MessageBox]::Show("O hash foi gravado, mas o login respondeu HTTP $status. A verificação precisa continuar.",'rave')
        exit 3
    }
} catch {
    Save-Result 'error' 'Não foi possível concluir a configuração. Nenhuma credencial foi registrada no relatório.'
    [void][Windows.Forms.MessageBox]::Show('Não foi possível concluir a configuração. O erro foi registrado sem credenciais.','rave')
    exit 1
} finally {
    $password=$null; $body=$null; $response=$null; $hash=$null
}
