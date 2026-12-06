# rave

Overlay externo para Roblox, com acesso controlado por key.

Processo externo que lê a memória do cliente e desenha por cima da janela. Não
injeta, não modifica o processo alvo, não escreve nada nele.

> Uso pessoal. Ler e desenhar sobre um jogo online pode violar os termos de
> serviço dele. O risco é de quem usa.

## O que tem aqui

```
roblox-ext/        o overlay: leitura de memória, entidades, ESP, aimbot
launcher/          interface de acesso, valida a key, inicia o overlay
installer/         instalador que vai para o destinatário
auth/              serviço de licenciamento: Cloudflare Worker, painel, emissor
tools/             build, empacotamento e as baterias de teste
```

## Compilar

Precisa de Visual Studio com as ferramentas C++ x64 (toolset v145) e do SDK
10.0.26100.0.

```powershell
# o overlay e o launcher
powershell -ExecutionPolicy Bypass -File tools\build-launcher.ps1

# o overlay sozinho, pelo MSBuild
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
    roblox-ext\roblox-ext.vcxproj /p:Configuration=Release /p:Platform=x64
```

O CMake não é usado; a solução é o `.vcxproj` e os scripts em `tools\`.

## Testar

```powershell
powershell -ExecutionPolicy Bypass -File tools\test-all.ps1
```

Roda tudo que não precisa do Roblox aberto: política de licença, leitura do
fingerprint da máquina, tratamento de resposta HTTP, política do Worker, a
concordância entre emissor e Worker, e as regressões do launcher.

Os testes que falam com o serviço publicado são pulados quando não há login do
`wrangler`, para a bateria continuar útil sem rede.

## O serviço de licenciamento

Está em `auth/`. Um Cloudflare Worker com banco D1, mais um painel de
administração e um emissor de keys que roda na máquina do operador.

Uma máquina por key. A validade começa na primeira ativação, não na emissão.
Revogação imediata, sem cache.

Detalhes em [`auth/README.md`](auth/README.md), e o contrato que o cliente
implementa em [`launcher/KEY-INTEGRATION.md`](launcher/KEY-INTEGRATION.md).

## Empacotar para alguém

```powershell
powershell -ExecutionPolicy Bypass -File tools\package-license.ps1 -Recipient nome
```

Gera um zip em `dist\` com o instalador, os dois executáveis e um LEIA-ME. O
script confere os hashes e recusa gerar o pacote se encontrar um segredo dentro
de um binário.

## Estado

O que está pronto e o que falta, sem otimismo:

| | |
| --- | --- |
| Overlay | Funciona. ESP, chams, aimbot, visible check por geometria |
| Launcher | Exige key autorizada. Sem bypass por variável de ambiente |
| Serviço | No ar, com painel |
| `rave.exe` | **Não checa licença.** Quem executá-lo direto ignora o launcher |
| Offsets | Fixos no binário. Uma atualização do Roblox exige recompilar |

O item em aberto mais relevante é o terceiro e o quarto: a checagem dentro do
`rave.exe` e offsets atualizáveis. Ambos estão descritos em
[`TRANSFERENCIA.md`](TRANSFERENCIA.md).

## Aviso sobre os offsets

`roblox-ext/source/framework/offsets.hpp` é gerado a partir de um dump do
cliente e vale para **uma versão específica**. O dump usado está identificado no
cabeçalho do arquivo.

Quando o Roblox atualiza, offsets quebram e o overlay lê lixo. Os que quebram com
mais frequência estão comentados no código com a data em que foram verificados.
Nenhum offset deve ser aceito por leitura plausível: ou vem do dump, ou foi
confirmado contra o processo vivo.
