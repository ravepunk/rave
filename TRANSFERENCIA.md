# rave — Transferência técnica

Documento de passagem do projeto **rave**, um overlay externo em C++ para o cliente
Roblox do Windows. Escrito para quem vai continuar o trabalho sem ter participado
das sessões anteriores.

A parte mais importante deste documento não é o que funciona. É **o que foi medido
e como**, porque o valor do projeto está nos números verificados, não no código —
e há vários lugares onde uma suposição razoável se revelou errada, com o custo de
uma sessão inteira para descobrir. Esses estão marcados.

---

## 1. O que é o projeto

Um processo separado, sem injeção, que lê memória do cliente Roblox e desenha por
cima dele.

```
rave.exe              730 KB   subsistema Console, aceita --report e --probe
rave-launcher.exe     132 KB   subsistema Windows, pede elevação, esconde o console
```

O launcher existe por dois motivos. O primeiro é o console: `rave.exe` é Console
para poder imprimir diagnóstico, e o launcher o inicia com `CREATE_NO_WINDOW`. O
segundo é a elevação: o `OpenProcess` com `PROCESS_VM_OPERATION` é negado a um token
de usuário padrão, **e a falha é silenciosa** — o overlay abre, não acha alvo e não
desenha nada. O manifesto do launcher pede `requireAdministrator` para transformar
isso num prompt do UAC.

**Usermode, sem componente de kernel.** Toda leitura passa por chamadas de sistema
da ntdll, resolvidas por stubs montados em tempo de execução (ver seção 4).

### Tamanho

| Medida | Valor |
|---|---|
| Arquivos-fonte | 48 |
| Linhas de C++/ASM | 47 466 |
| Offsets na tabela | 395 em 148 namespaces |
| Offsets não resolvidos | 24 (zerados, guardados com `if constexpr`) |
| Baterias de teste | 6, ~115 verificações |
| Ferramentas de sonda | 22 |

---

## 2. Estado atual — o que funciona

| Feature | Estado | Como foi verificado |
|---|---|---|
| ESP (caixas, barra de vida, nomes, distância, snap lines) | Funciona | Uso em partida |
| Chams (corpo preenchido + contorno, cor configurável) | Funciona | Hull convexo validado por teste |
| Aimbot (3 modos de alvo, 3 ossos, FOV, smoothness) | Funciona | Uso em partida |
| Visible check (linha de visão contra geometria do mundo) | Funciona | 168 ossos medidos, ESP distingue |
| Status bar (FPS, cronômetro, PlaceVersion) | Funciona | Medição ao vivo |
| Menu (estilo serotonin, 4 abas) | Funciona | — |
| Ignore dead (healthcheck) | Funciona | 9 jogadores medidos, 100/100 |
| Team check | Estrutura pronta, inerte em FFA | Ver seção 7 |
| Streamproof | **Não funciona** | Ver seção 8 |

---

## 3. Offsets — a parte mais frágil do projeto

A tabela em `source/framework/offsets.hpp` é gerada por `tools/gen_offsets.ps1` a
partir de um dump, para a versão **`version-a6be0dc9d0dd480e`**.

**Três offsets do dump estão errados neste cliente.** Cada um custou uma sessão
para descobrir, e cada um falha de um jeito diferente:

| Offset | Valor no dump | Valor correto | Como se manifesta |
|---|---|---|---|
| `Workspace.World` | `0x400` | **`0x750`** | Retorna zero |
| `World.Primitives` | `0x2c8` | **`Workspace + 0x348`** | Retorna um valor que não é ponteiro |
| `Camera.Position` | `0x0` | **`0xE4`** | Ver abaixo |

### O erro de câmera que passou despercebido por semanas

Quando `Camera::Position` está zerado, o código derivava a posição da câmera a
partir da view matrix (`-R^T · t`). **Essa derivação está errada por 96 studs.**

Ninguém notou porque o único consumidor era um cull de plano próximo de 2.5 studs,
onde 96 studs de erro não muda nada visível. Ficou aparente só quando o visible
check passou a depender da posição da câmera.

Verificação que resolveu, e que vale repetir para qualquer campo de posição:
comparar a distância medida com uma referência conhecida. A câmera em terceira
pessoa fica ~17 studs do `HumanoidRootPart`:

```
Camera + 0xE4  ->  (-194.7, 9.4, -46.6)   distância ao personagem 17.1   correto
Camera + 0xEC  ->  (-46.6, 1.0, 0.0)      distância 147.8                lixo
view matrix    ->  (-115.7, -34.1, 16.3)  distância 96.5                 errado
```

### Duas armadilhas de medição

**1. Um zero pode ser um artefato da sua própria sonda.** Numa sessão eu concluí
que `Humanoid.Health` lia zero para todos os jogadores e que o health bar estava
quebrado. O offset correto sempre foi `0x184`; eu tinha usado `0x18c` na sonda — um
offset que não existe. Antes de declarar um offset errado, conferir se a sonda está
usando o mesmo valor que o código.

**2. Ancorar o layout com campos conhecidos.** Para não repetir o erro acima,
`JumpPower` (`0x19C`, valor 50.0) e `Walkspeed` (`0x1C8`, valor 16.0) foram usados
como âncoras. Valores que se sabe quais são. O layout do Humanoid, confirmado:

```
+0x17C   100.0    HealthDisplayDistance
+0x184   100.0    Health              <- o campo
+0x19C    50.0    JumpPower           <- âncora
+0x1A0   100.0    MaxHealth
+0x1A4    89.0    MaxSlopeAngle       <- não é vida
+0x1C8    16.0    Walkspeed           <- âncora
```

---

## 4. Acesso à memória

`NtReadVirtualMemory` e `NtWriteVirtualMemory` **não são chamadas por nome**. Os
stubs são montados assim:

1. Em `syscalls.asm`, os stubs são emitidos como **bytes crus** (`db`). O MASM x64
   rejeita todo operando qualificado com `rip` (`A2006`), então não há outra forma
   de codificar `jmp [rip+0]` naquele montador.
2. Em tempo de execução, o SSN de cada função é lido da própria ntdll — o stub é
   copiado para uma região `PAGE_EXECUTE_READWRITE` perto da ntdll, e os
   placeholders são corrigidos.

Layout do stub, 32 bytes:

```
+0   4C 8B D1              mov r10, rcx
+3   B8 xx xx xx xx        mov eax, ssn        (u32 em +4)
+8   FF 25 00 00 00 00     jmp [rip+0]         (i32 em +10)
+14  48 8B 05 00 00 00 00  mov rax, [rip+0]    (i32 em +17)
+21  FF E0                 jmp rax
+23  9x CC                 preenchimento
```

SSNs verificados nesta máquina: `NtReadVirtualMemory 0x3F`, `NtWriteVirtualMemory
0x3A`, `NtAllocateVirtualMemory 0x18`, `NtProtectVirtualMemory 0x50`,
`NtQueryVirtualMemory 0x23`.

O `try_write` existe mas nenhum caminho ativo o chama. O overlay só lê.

---

## 5. Overlay — as decisões que não são óbvias

### Estilo da janela

```cpp
WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE   // = 0x8080028
```

**`WS_EX_TRANSPARENT` sozinho não faz clique atravessar.** O comportamento
documentado — excluir a janela do hit test — só vale para janela *layered*. Sem
`WS_EX_LAYERED` a flag é inerte e a janela engole todo clique da tela.

Isso foi medido com `tools/style_probe.cpp`, uma janela sem pipeline gráfico
nenhum, para que nada mais pudesse ser a causa:

| Estilo | Cliques |
|---|---|
| `TRANSPARENT` | bloqueados |
| `LAYERED + TRANSPARENT` | **passam** |
| `LAYERED` sozinho | bloqueados |
| `LAYERED + TRANSPARENT + TOPMOST + NOACTIVATE` | **passam** |

### O ImGui nunca recebe estado de mouse

Medido numa janela em tela cheia, layered, transparent, sem foco:

```
WM_MOUSEMOVE   : 0
WM_MOUSEWHEEL  : 0
```

**Zero.** Nenhuma mensagem de mouse chega ao overlay. Por isso o cursor e os botões
são alimentados por `GetCursorPos` e `GetAsyncKeyState` dentro de `begin_frame`, e
não pelo backend do ImGui.

O backend Win32 tem esta linha, que explica tudo:

```cpp
HWND focused_window = ::GetForegroundWindow();
const bool is_app_focused = (focused_window == bd->hWnd);
if (is_app_focused) { ...lê o cursor... }
```

O overlay é `WS_EX_NOACTIVATE` — **nunca** satisfaz esse teste. `io.MousePos` ficaria
em `(-FLT_MAX, -FLT_MAX)` para sempre: o menu desenha e nenhum widget responde. Esse
era exatamente o sintoma relatado ("o INSERT abre o menu mas os botões não
funcionam").

### O scroll não tem solução limpa

`RIDEV_INPUTSINK` **observa** a roda sem foco, mas não a consome: Raw Input entrega
uma cópia a cada janela registrada, e o Roblox recebe a dele igualmente. Resultado:
o menu rolava **e** a câmera girava.

Bloquear de verdade exige um hook `WH_MOUSE_LL` — interceptação em todo o sistema,
visível para qualquer ferramenta que enumere hooks.

**Decisão tomada:** remover o scroll e usar uma barra de rolagem lateral própria,
desenhada no tema. Sem hook, sem conflito. A barra está em `ui_widgets.hpp`, é
chamada automaticamente por `end_child`, e um painel cujo conteúdo cabe não a
desenha.

---

## 6. Visible check — o subsistema mais complexo

Line of sight real: um raio da câmera até o osso, testado contra a geometria de
colisão do mundo.

### Onde a geometria está

```
Workspace + 0x348   spatial hash de primitivas colidíveis
                    8192 slots, 1278 válidas, 238 colidíveis e > 2 studs
World + 0x088       geometria estática, só 7 colidíveis (terreno, não paredes)
```

Os três containers em `0x348`, `0x350` e `0x358` contêm **o mesmo conjunto** em
ordens diferentes — 1351 a 1760 endereços compartilhados, contagens de colidível
quase idênticas (282/282/283). Basta um.

### Arquitetura

Uma varredura completa custa **11 ms**, quase toda desserializando primitivas. Isso
é inviável por frame. Então:

- Uma **thread** varre a cada 500 ms e publica um vetor plano de caixas orientadas
- O raycast roda contra esse vetor, em memória local

| Medida | Valor |
|---|---|
| Refresh da geometria | 8 ms, em thread |
| Raycast por osso | 0,014 ms |
| Projeção para 16 jogadores | 0,2 ms por frame |

O custo está todo na varredura, e ela não roda por frame.

### Três filtros, cada um descoberto medindo

Sem eles, **todo osso de todo jogador aparecia bloqueado**. Cada filtro remove uma
classe de falso oclusor:

| Filtro | O que descarta | Sintoma sem ele |
|---|---|---|
| Extensão mínima por eixo (0.05) | plano de `size(0,0,2.1)` na origem | Todo raio atravessava um plano sem volume |
| Extensão máxima (512) | terreno de `2044×252×2044` | **A câmera estava dentro do terreno** — todo raio começava dentro |
| Exclusão do próprio corpo | as partes do jogador testado | A cabeça era bloqueada pelo próprio torso |

O segundo é o mais instrutivo: o slab de terreno contém a câmera, então o teste de
slab sempre reportava interseção, para qualquer direção.

### Como validar

O teste definitivo foi o **personagem local**. Em terceira pessoa a câmera está
atrás dele:

```
[self]  16 ossos  VISIVEL    hits=0     <- correto
outro   16 ossos  bloqueado  hits=2     <- atrás de parede
```

Antes dos filtros, o `[self]` acusava bloqueado. Se ele acusar bloqueado de novo,
algo regrediu.

**Limitação conhecida:** não há como distinguir transparência. Vidro e cerca fina
são colidíveis e contam como oclusores. Filtrar por `Primitive.Material` resolveria.

---

## 7. Team check — está pronto e é inerte em FFA

Regra definida pelo operador: **servidor sem times = todos no mesmo lado.**

```
Players contém Team?  →  sim: lê Player.Team (+0x300), um id por instância
                      →  não: servidor sem times, id compartilhado
```

`team_id = 0` significa **não resolvido**, e é distinto do id compartilhado — assim
um jogador cuja leitura falhou nunca é contado como aliado por acidente.

### O que foi medido

Três sondas, resultado consistente:

| Sonda | Resultado |
|---|---|
| `Team` sob o Players | nenhum |
| Campos do Player apontando para Instance | só o Character (`+0x2C0`) |
| 8 bytes × `0x100`–`0x1000` × 14 jogadores | nenhum ponteiro compartilhado |

Os "compartilhados" que apareceram (`0xF`, `0x3F800000`, `0xFFFFFFFFFFFFFFFF`) são
constantes de configuração copiadas em cada Player. Não são ponteiros.

`Player.Team = 0x300` **existe na tabela** e a varredura passou por ele. Lê zero,
que é o esperado em FFA.

### A consequência que precisa estar clara

**Ligar o Team check num servidor FFA deixa o aimbot sem nenhum alvo.** Não é bug —
é a regra, aplicada corretamente. Por isso o padrão é desligado, e o menu mostra
`teams detected: N` com aviso explícito.

Num servidor com times a lógica já funciona sem alteração. O teste simula dois
times e verifica que um jogador **cujo time não pôde ser lido continua sendo alvo** —
preferível mirar num aliado a deixar de mirar num inimigo por falha de leitura.

### Whitelist

Mencionada como trabalho futuro. A estrutura (`team_id`, `teammate` em `entity_t`)
já está pronta para receber.

---

## 8. Streamproof — não funciona, e não tem como funcionar

`SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)` falha com
`ERROR_NOT_ENOUGH_MEMORY` (8) em **qualquer** janela com `WS_EX_LAYERED`.

E `WS_EX_LAYERED` é o que faz o clique atravessar (seção 5).

**Os dois não coexistem numa janela.** Foi feita a escolha: mouse ganha. O
`apply_streamproof` registra a decisão e o relatório diz `unavailable` em vez de
oferecer um botão morto.

Adicionalmente: o **ShadowPlay da NVIDIA** não é coberto por nenhuma configuração. O
stack da NVIDIA trata `WDA_EXCLUDEFROMCAPTURE` como conteúdo protegido e grava preto.

---

## 9. Aimbot

### Movimento relativo, não absoluto

A versão original usava `MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK`, que
**teleporta** o cursor. Um jogo em primeira pessoa não lê a posição do cursor — lê o
**delta** do Raw Input. Teleportar produz um delta enorme, a câmera gira
violentamente num frame, a projeção muda, o osso se move, e o ciclo repete.

O sintoma relatado foi "parece camlock, não um mouse". A correção foi
`MOUSEEVENTF_MOVE` relativo, que produz o mesmo delta que uma mão produziria.

**Detalhe medido:** o Windows aplica **aceleração do ponteiro** ao movimento
injetado. Pedindo `100,50` o cursor moveu `122,62`. Isso é bom — a assinatura é
idêntica à humana — mas significa que a convergência é mais rápida que o
`smoothness` sugere.

### Smoothness: menor é mais forte

```
rate  = 60 / smoothness
alpha = 1 - exp(-rate * delta)
```

O campo é o **número de passos** sobre os quais o movimento é distribuído. `1` é
snap direto; `30` é um deslize lento. Padrão `8`.

A fórmula anterior era `alpha = 1 - exp(-smoothing * delta)`, com sentido
**invertido** em relação ao rótulo, e teto de 30 que ainda deixava 62% da distância
por frame — por isso parecia fraco mesmo no máximo.

Um detalhe que faz diferença na sensação: quando o passo arredonda para zero
pixels, o cursor fica **1 pixel antes do osso para sempre**. Fechar o último pixel
explicitamente é o que faz a mira parecer travada.

### Local do cursor

`GetCursorPos`, não `ImGui::GetMousePos()`. Com o menu fechado o overlay é
`WS_EX_TRANSPARENT | WS_EX_NOACTIVATE` e nunca recebe `WM_MOUSEMOVE` — o `MousePos`
do ImGui fica congelado no valor de quando o menu esteve aberto pela última vez.

---

## 10. Chams

Corpo preenchido com contorno, projetando a caixa orientada de cada parte.

O detalhe que faz funcionar: **usa o hull convexo dos 8 cantos projetados, não a
ordem natural deles.** Na ordem natural, uma caixa vista de ângulo vira um laço
cruzado e o `AddConvexPolyFilled` desenha com costuras por dentro. Andrew monotone
chain resolve — validado em 13 casos, incluindo os degenerados (colinear, pontos
idênticos, dois pontos).

`sort_by_depth` existe porque sem ele a ordem de pintura é a da lista de filhos, que
muda conforme o boneco gira — o torso aparecia por cima dos braços em certos ângulos.

**Limitações reais:** não há oclusão (é overlay 2D, sem depth buffer contra o do
jogo), e o preenchimento é a caixa da parte, não a malha. Num personagem blocky
coincide; com acessório de malha pintada, cobre levemente a mais.

---

## 11. Status bar

FPS, cronômetro de sessão e `PlaceVersion`, todos medidos.

**Ping e região não existem.** Medido:

- Nenhum campo de latência no DataModel ou Workspace (varredura de 1 a 2000, só
  constantes repetidas entre amostras)
- `DataModel+0x5A0`, que a tabela chama de `ServerIP`, aponta para config de rede. Os
  únicos IPs roteáveis dentro são quatro `1.1.1.1` seguidos — a lista de DNS da
  Cloudflare
- Nenhum dos 70+ serviços menciona rede, ping, servidor ou região

Os dois aparecem como `--` em cinza, e os checkboxes estão desabilitados com a nota
"no latency or region field exists in the client". **Nunca preenchidos com número
fabricado** — uma barra de status que reporta ping inventado é pior que uma que não
reporta nenhum.

### O bug de layout que apareceu

A medição e o desenho calculavam a largura por caminhos diferentes: o desenho somava
`item_gap * 2` por cima de um `item.width` que já incluía o ícone. Cada item
empurrava o cursor ~20 px além do que o fundo reservava, e o último (`v1232`) saía
pela borda arredondada.

Correção: uma função `compute_layout()` que formata os textos **e** calcula as
larguras uma vez, consumida por ambos. O teste percorre todas as 63 combinações de
itens × 6 tamanhos de versão = **378 casos**.

---

## 12. Filtros de health e team

Ambos **gated em `*_valid`**, e isso é o ponto:

- **Morto** só é pulado quando a vida foi lida com sucesso. Uma leitura que falha
  **não** marca o jogador como morto — senão uma falha transitória faria o aimbot
  parar de funcionar silenciosamente.
- **Time** só compara quando ambos os lados têm id resolvido.

O teste cobre explicitamente "servidor onde nada lê mantém tudo" e "um jogador sem
time resolvido continua sendo alvo".

---

## 13. Build e validação

### Ambiente

| Item | Valor |
|---|---|
| MSBuild | `C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe` |
| Toolset | v145 |
| SDK | 10.0.26100.0 |
| Scripts `.ps1` | precisam de `-ExecutionPolicy Bypass` |

```powershell
$msb = "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe"
& $msb roblox-ext\roblox-ext.vcxproj /p:Configuration=Release /p:Platform=x64 /p:ReBuild=true
```

### Baterias

Seis arquivos `.mjs`, ~115 verificações, todas portando lógica do C++ para que
possam rodar sem compilar:

| Bateria | Cobre |
|---|---|
| `logic_check.mjs` | offsets, cadeia de ponteiros, geometria |
| `aimbot_check.mjs` | seleção de alvo, smoothness (direção e monotonicidade) |
| `chams_check.mjs` | hull convexo, incluindo degenerados |
| `statusbar_check.mjs` | formatação de duração, 378 combinações de largura |
| `scrollbar_check.mjs` | invariantes da barra (polegar nunca sai do trilho) |
| `filter_check.mjs` | health e team, com os casos de leitura falha |

Mais verificação de encerramento: `tools/shutdown_check.exe <exe>` — mede ~30-90 ms,
código de saída 0.

### Ferramentas de sonda

22 em `tools/`. As que valem manter, porque foram escritas para isolar algo que eu
não conseguia ver:

| Ferramenta | Para que serve |
|---|---|
| `style_probe.cpp` | Janela sem pipeline gráfico — provou que `LAYERED` é o que faz clique atravessar |
| `click_probe.cpp` | Mesmo, para input |
| `primitives_probe.cpp` | Cadeia de ponteiros até a geometria |
| `containers_probe.cpp` | Caracteriza os spatial hashes |
| `team_scan.cpp` | Procura times por três abordagens independentes |
| `server_probe.cpp` | Ping e região (concluiu: não existem) |

### Notas de ambiente

- **Sondas e `--report` precisam rodar de fora da árvore do projeto.** Copiar o exe
  para `%TEMP%` antes.
- O harness de desenvolvimento bloqueia enumeração de processos e `SendInput` de
  teclado. Mouse funciona.

---

## 14. Pensamentos — o que eu faria diferente

### O erro que mais custou

**Tratar "a função retorna o valor certo" como prova de que o comportamento está
certo.** Fiz isso três vezes com `WM_NCHITTEST`, e cada vez instalei uma correção que
não tinha como validar. Cinco rodadas em hipóteses erradas.

O `style_probe` resolveu porque **removeu tudo**: sem D3D, sem DComp, sem ImGui, uma
janela crua. E ainda assim o clique não passava. Isso apontou para o único lugar que
eu não havia questionado.

**Quando não é possível reproduzir um sintoma, o caminho que funciona é dar ao
operador uma ferramenta que mede, não uma correção deduzida.**

### Medir, não deduzir

Vários offsets deste projeto estavam errados no dump, e cada um se manifesta de
forma diferente:

- Retorna zero (`Workspace.World`)
- Retorna lixo que parece ponteiro (`World.Primitives`)
- Retorna um valor plausível mas errado (`Camera.Position`, 96 studs fora)

O terceiro é o pior, porque não falha — só produz resultados sutilmente errados. A
única defesa é comparar contra uma referência conhecida.

E uma armadilha simétrica: **um zero pode ser artefato da própria sonda.** Concluí
que a vida lia zero quando o erro era meu, no offset da sonda.

### Testes que só confirmam

Várias baterias minhas validavam a fórmula contra si mesma — independência de frame
rate, por exemplo, que a fórmula errada do smoothness também satisfazia.

Os testes que pegaram bugs reais foram os que verificam **a propriedade que o
controle promete**: monotonicidade da distância em relação ao valor, o polegar nunca
fora do trilho, o cursor de desenho nunca além do fundo. Vale escrever o teste a
partir da promessa, não da implementação.

### Código que existe mas nunca executa

O `team_check` ficou com campo, checkbox e lógica por duas sessões sem nunca ler
nada. Doía mais que a ausência: quem lê o fonte acha que funciona.

**Removido.** A opção foi reconstruída agora com a leitura real.

### Onde eu não confiaria

1. **A tabela de offsets.** Três erros confirmados em 395 entradas. Qualquer campo
   que produza resultado estranho deve ser medido de novo, não assumido.

2. **A derivação de câmera pela view matrix.** Está removida, mas se alguém a
   reintroduzir como "otimização", o erro de 96 studs volta silenciosamente.

3. **O `Visible only` do aimbot em servidores com muita geometria.** O raycast é
   barato, mas a **varredura** de 8 ms roda a cada 500 ms. Num mapa com muito mais
   partes, o refresh pode crescer.

### Próximos passos, em ordem de valor

1. **Whitelist de aliados.** A estrutura está pronta. É o que dá sentido ao team
   check num servidor FFA.
2. **Regenerar a tabela de offsets** para a versão atual do cliente, e corrigir os
   três offsets errados na origem (`gen_offsets.ps1`), para que um novo dump não
   reintroduza o problema.
3. **Filtrar oclusores por material** no visible check, para vidro e cerca fina
   deixarem de contar como parede.
4. **Medir `BodyColors`** se aparecer um servidor com times, para permitir o team
   check por cor como alternativa ao `Player.Team`.
5. **Persistir configuração.** Hoje nada sobrevive ao fechamento — a posição da
   status bar, as cores, os filtros, tudo volta ao padrão.

### O que eu não faria

Escrever proteção anti-cópia. O binário carrega uma tag de build
(`framework/build_tag.hpp`) que identifica o destinatário no relatório e no menu,
gravada nos bytes — confirmei lendo o executável. Isso é **atribuição**: torna
inequívoca a origem de uma cópia que apareça. Não impede nada, e nada que eu
escrevesse impediria.

---

## 15. Referências

| Caminho | O que é |
|---|---|
| `roblox-ext/source/` | código-fonte |
| `roblox-ext/source/framework/offsets.hpp` | tabela de offsets (gerada) |
| `roblox-ext/source/framework/roblox/visibility.cpp` | visible check, três filtros |
| `roblox-ext/source/features/aimbot.cpp` | movimento relativo, smoothness |
| `roblox-ext/source/overlay/ui_widgets.hpp` | barra de rolagem, widgets |
| `_backup/pre-visiblecheck-20261205-232612/` | retorno ao estado anterior ao visible check |
| `dist/rave-alpha-friend-01-rev1/` | pacote de distribuição |
| `tools/` | sondas e baterias |

---

## 16. Se você vai continuar

Três coisas, na ordem em que eu as diria numa conversa:

**Meça antes de mudar.** Os offsets deste cliente divergem do dump em pelo menos três
pontos, e um deles falha de forma invisível. Se um valor parecer estranho, a
probabilidade maior é que o offset esteja errado, não que o jogo esteja estranho.

**Escreva o teste a partir da promessa.** "Menos é mais forte", "o polegar não sai do
trilho", "o desenho cabe no fundo". Foi o que pegou os bugs reais.

**Quando não conseguir reproduzir, faça uma ferramenta.** Um probe que isola uma
variável vale mais que cinco hipóteses plausíveis, e o operador pode rodá-lo quando
eu não posso.
