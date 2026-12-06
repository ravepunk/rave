# Integração de keys

O launcher separa a interface da política de acesso em `license.hpp` e valida keys pelo Worker publicado em `https://rave-licenses.example.workers.dev/v1/licenses/validate`. `unconfigured_provider` existe apenas como fallback para builds sem endpoint.

O executável de produção constrói `access_model(provider, false)`. A key é enviada por HTTPS com o identificador da máquina. Uma recusa ou falha de conexão impede a abertura. O modo de desenvolvimento existe nos testes, mas não é selecionado pelo launcher.

Ao validar pelo botão principal ou pressionar Enter no campo, o launcher valida e, se autorizado, salva a key no Gerenciador de Credenciais e inicia o `rave.exe` da mesma pasta. A janela fecha após o Windows confirmar a criação do processo. Se salvar a credencial ou criar o processo falhar, a janela permanece aberta com o erro para permitir nova tentativa. A key não é gravada em arquivos de configuração em texto aberto.

## Estado atual

A licença está ativa. O launcher exige uma key autorizada pelo serviço, e não há caminho alternativo.

| Peça | Estado |
| --- | --- |
| `license.hpp` — política, contrato | pronto |
| `hwid.hpp/.cpp` — MachineGuid do registro | pronto, medido nesta máquina |
| `license_http.hpp/.cpp` — provider real | pronto, verificado contra o serviço |
| `auth/worker/` — Worker, schema D1, testes | publicado |
| `auth/issuer/issue.mjs` — emissor de keys | pronto |
| `development_access = false` | **ligado** |
| Checagem dentro do `rave.exe` | valida online a key salva antes de iniciar |

`development_access` é `false` e o `RAVE_TEST_KEYS` não é mais consultado em tempo de execução — a classe `local_test_provider` continua em `license.hpp` porque a regressão de política a usa, mas o `rave-launcher.exe` não a referencia.

**Consequência prática:** se o Worker cair, ninguém abre, inclusive o operador. O caminho de recuperação é o banco, não uma variável de ambiente. Isso foi escolhido deliberadamente; se algum dia for preciso um acesso de emergência, ele deve ser um fato no D1 (uma key gravada) e não uma condição no código.

O `rave.exe` valida a credencial salva no servidor a cada execução, antes dos diagnósticos e da inicialização do overlay. Sem autorização, abre o launcher da mesma pasta e encerra. Nenhum argumento do launcher libera o acesso sozinho.

A key fica no Gerenciador de Credenciais do Windows, alvo `rave/license/v1`, protegida pelo Windows para a conta atual e persistente entre sessões. O launcher recupera e valida essa key automaticamente nas próximas execuções. Copiar os executáveis para outro PC não copia a credencial, e o servidor continua recusando um HWID diferente. Não existe autorização offline: expiração, revogação ou indisponibilidade do serviço impedem iniciar. Uma recusa definitiva limpa a credencial; uma falha de rede a preserva para tentar novamente.

## Contrato em C++

Implemente `licensing::provider::validate(std::string_view key, std::string_view hwid)` e devolva um `licensing::result`. Compile o projeto com `/utf-8`, pois as mensagens estão em UTF-8.

O segundo parâmetro é o fingerprint da máquina, lido por `hwid::machine_guid()`. Ele viaja com a key porque a política é uma máquina por key e o servidor não tem como aplicá-la sem saber quem está perguntando. Uma string vazia significa que o fingerprint não pôde ser lido: o provider decide se recusa ou valida sem vínculo, e não pode tratar isso como correspondência.

| Resultado | Significado | Abre em produção |
| --- | --- | --- |
| `not_configured` | Integração ainda ausente | Não |
| `invalid_key` | Key inválida ou revogada | Não |
| `expired` | Licença expirada | Não |
| `network_error` | Falha de conexão, tempo limite ou resposta inválida | Não |
| `authorized` | O serviço confirmou uma licença válida | Sim |

O modelo remove espaços ASCII das bordas, preserva letras e caracteres internos, rejeita valores vazios, caracteres nulos e keys acima de 256 bytes após a normalização. Não impõe um formato de fornecedor. Qualquer nova tentativa com falha revoga a autorização anterior no modelo. Exceções do provider se tornam `network_error`.

O modelo não armazena nem registra keys. O campo `expires_at` serve para exibição e deve usar UTC no formato ISO 8601; ele é limpo em resultados sem autorização. O provider deve verificar expiração antes de devolver `authorized`. A classe atual não mantém uma sessão remota nem um relógio de expiração automática.

## Normalização é um contrato entre três partes

O launcher, o Worker e o emissor normalizam a key antes de usá-la, e precisam concordar exatamente. Se divergirem em um caractere, uma key que você imprimiu fica gravada sob um hash e procurada sob outro, e o sintoma é uma key que está no banco ser reportada como desconhecida.

A regra é: remover espaços ASCII (` \t\r\n\f\v`) das bordas, preservar tudo o mais, e então aplicar SHA-256 sobre os bytes exatos.

`auth/worker/test/issuer-agreement.test.mjs` testa isso em sete amostras, incluindo acentos, maiúsculas mistas e uma key de 256 bytes, e confirma que uma key emitida de verdade autoriza através do Worker.

## API

```http
POST /v1/licenses/validate
Content-Type: application/json

{"key":"<key digitada>","hwid":"<machine guid>","product":"rave","client_version":"<versão>"}
```

Resposta autorizada:

```json
{
  "status": "authorized",
  "tier": "standard",
  "expires_at": "2027-01-01T00:00:00.000Z"
}
```

Resposta negativa, sempre com HTTP 200 e um campo `status`. Um 4xx de transporte seria indistinguível de um erro de proxy numa rede que inspeciona tráfego:

```json
{ "status": "invalid_key", "message": "Key não reconhecida." }
```

Os valores possíveis de `status` são os da tabela acima. `expires_at` acompanha apenas respostas autorizadas; uma negação nunca carrega a data, para que um cliente modificado não leia um prazo válido de dentro de uma recusa.

O Worker responde `no-store` em tudo. Uma resposta autorizada em cache sobrevivendo a uma revogação é exatamente a falha que o serviço existe para impedir.

## Decisões que o serviço toma

**Uma máquina por key.** A primeira ativação grava o par (key, hwid) e calcula `expires_at = primeira_ativação + duration_days`. Qualquer outra máquina é recusada e a tentativa é registrada em `denials`. A recusa é o dado interessante: é como uma key compartilhada aparece.

**A expiração começa na ativação, não na emissão.** Por isso a data não existe no momento de emitir a key e precisa ser calculada pelo servidor. A consequência é que a validade não é verificável offline: o cliente tem que perguntar ao servidor a cada execução, e se o servidor não responder o programa não abre.

**Re-ativação não estende.** `expires_at` é escrito na primeira ativação e nunca recalculado, então lançar de novo não move o prazo.

**Revogação vale na execução seguinte.** O Worker não mantém cache, então não existe janela em que uma key revogada ainda funcione.

**O banco guarda hashes, não keys.** A coluna é `key_hash`, SHA-256 em hex minúsculo. Uma key que não foi anotada no momento da emissão não pode ser recuperada do banco — nem por você, nem por quem tomar o banco. É o ponto do desenho e também a única forma de perder uma key. `issue.mjs hash --key "..."` converte a key que um usuário colou no valor que o banco guarda, para o caso de suporte.

## O que este serviço não faz

Ele não torna o cliente incrackável. A resposta é um booleano em JSON e quem consegue modificar um binário consegue ignorar a leitura dele. O que o servidor entrega é revogação, vínculo com a máquina e registro de quem perguntou — que é o que o desenho precisa. Tratar isso como impedimento a um atacante determinado seria enganoso.

Launcher e `rave.exe` verificam a licença independentemente. A proteção local continua sujeita à modificação do binário e do identificador por quem controla a máquina.

## Verificação local

Sem rede, sem keys reais e sem abrir o programa:

```text
cl /nologo /std:c++20 /EHsc /utf-8 tools\launcher-license-regression.cpp /Fetools\launcher-license-regression.exe
tools\launcher-license-regression.exe

cl /nologo /std:c++20 /EHsc /utf-8 tools\hwid-probe.cpp launcher\hwid.cpp /Fetools\hwid-probe.exe advapi32.lib
tools\hwid-probe.exe

cl /nologo /std:c++20 /EHsc /utf-8 tools\license-http-regression.cpp launcher\license_http.cpp /Fetools\license-http-regression.exe winhttp.lib
tools\license-http-regression.exe

node auth\worker\test\worker.test.mjs
node auth\worker\test\issuer-agreement.test.mjs
```

Compile a regressão sem `NDEBUG`, pois ela usa `assert`.

Contra o serviço publicado:

```text
node auth\worker\test\live-smoke.mjs
tools\license-live-probe.exe
```

`test-all.ps1` roda tudo, e pula os dois últimos quando não há login do wrangler.

## Duas armadilhas encontradas ao verificar

**`WinHttpSetTimeouts` não limita a chamada inteira.** Os quatro valores são por fase — resolver, conectar, enviar, e receber entre leituras. Medido contra o serviço: uma chamada leva ~330 ms, e definir todos os timeouts para 72 ms **não** a interrompeu, porque cada fase terminou dentro do próprio limite. Como a chamada roda na thread da interface, um servidor que demora trava a janela. O provider agora mede um prazo no relógio e o checa entre as fases e a cada leitura.

**WinHTTP arredonda timeouts pequenos.** Um valor de 1 ms foi aceito e reportado de volta como 1, mas a requisição completou. Testar um deadline com uma margem irreal não prova nada; o probe mede a ida e volta primeiro e então usa um quarto dela.

