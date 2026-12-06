# auth — licenciamento do rave

Uma máquina por key. A licença começa a contar na primeira ativação. Revogação imediata. O servidor é a única fonte de verdade sobre validade.

## Está no ar

```
https://rave-licenses.example.workers.dev/v1/licenses/validate
```

Conta Cloudflare `<sua-conta>@exemplo.com`, banco D1 `rave-licenses` na região ENAM.

Verificado contra o serviço publicado, não só contra o D1 falso:

| Teste | Resultado |
| --- | --- |
| key desconhecida | `invalid_key` |
| primeira ativação | `authorized`, prazo de 30 dias calculado |
| segunda máquina | `invalid_key`, e a tentativa vai para `denials` |
| mesma máquina de novo | `authorized`, **mesma data** — não estende |
| key com espaços nas bordas | `authorized` — normalização confere |
| key revogada | `invalid_key` na requisição seguinte, sem cache |
| `POST /v1/admin` e `GET` | 404 |

## Estrutura

```
auth/
  worker/           Cloudflare Worker + banco D1
    src/index.js    POST /v1/licenses/validate
    schema.sql      tabelas keys, activations, denials
    wrangler.toml   binding do banco
    test/           testes de política, com D1 falso
  issuer/
    issue.mjs       emissor de keys, roda na sua máquina
```

O lado C++ vive em `launcher/`: `license.hpp` é a política, `hwid.hpp` lê a máquina, e `KEY-INTEGRATION.md` descreve o contrato.

## Montar do zero

Precisa de uma conta Cloudflare e do `wrangler` (já instalado localmente em `auth/worker`).

```bash
cd auth/worker
npx wrangler login
npx wrangler d1 create rave-licenses
```

O comando imprime um `database_id`. Cole em `wrangler.toml`.

**O binding tem que se chamar `DB`.** O `wrangler d1 create` sugere `rave_licenses`, mas o binding é o nome que aparece como `env.<nome>` no código, e o Worker lê `env.DB`. Seguir a sugestão deixaria toda consulta lendo `undefined`.

```bash
npx wrangler d1 execute rave-licenses --remote --file=schema.sql
npx wrangler deploy
```

O primeiro `deploy` falha se a conta ainda não tiver um subdomínio `workers.dev` registrado, e manda uma URL de onboarding. Registrar é gratuito no plano free.

Em Windows, use `npm.cmd` e `npx.cmd` em vez de `npm`/`npx`: a execution policy bloqueia os shims `.ps1` do Node.

Também foram necessários os scripts de instalação do `esbuild` e do `workerd`, que o npm 11 bloqueia por padrão:

```bash
npm.cmd install-scripts approve esbuild
npm.cmd install-scripts approve workerd
```

## Emitir uma key

```bash
node auth/issuer/issue.mjs new --days 30 --note "friend-01"
```

A saída traz a key e o comando SQL pronto para gravá-la. A key é mostrada **uma vez** e não fica guardada em lugar nenhum: só o hash dela vai para o banco. Uma key que não foi anotada não pode ser recuperada depois — nem por você, nem por quem tomar o banco. É o ponto do desenho, e também a única forma de perder uma key.

O resto da administração é SQL direto, não uma API HTTP. Não existe superfície de administração exposta na rede para ser esquecida ou mal configurada:

```bash
node auth/issuer/issue.mjs list
node auth/issuer/issue.mjs revoke --key-id key-3d0ed729e1b2
node auth/issuer/issue.mjs hash --key "<key que o usuário colou>"
```

`hash` é a ferramenta de suporte: converte a key que o usuário mandou no valor que o banco guarda, para achar a linha sem nunca armazenar o texto original.

## Testar

```bash
node auth/worker/test/worker.test.mjs
node auth/worker/test/issuer-agreement.test.mjs
```

Nenhum dos dois toca a rede ou o Cloudflare. O primeiro usa um D1 falso que implementa só as quatro consultas que o Worker emite — uma consulta desconhecida lança, então o teste não pode aceitar em silêncio algo que o D1 real recusaria.

O segundo existe por um motivo específico: o launcher, o Worker e o emissor normalizam a key de forma independente. Se divergirem em um caractere, uma key que você imprimiu fica gravada sob um hash e procurada sob outro, e o sintoma é uma key que está no banco ser reportada como desconhecida. O teste verifica as sete amostras nos dois lados e confirma que uma key emitida autoriza de ponta a ponta.

## Decisões, e por quê

**O banco guarda hash, não a key.** Uma tabela com keys em texto claro é uma tabela cujo conteúdo é uma licença válida para todo mundo que estiver nela, e o serviço nunca precisa do texto: ele hasheia o que o cliente mandou e procura.

SHA-256 puro, não um hash de senha. Essas keys são strings aleatórias de alta entropia, não senhas escolhidas por gente — não há dicionário para atacar e um KDF lento só adicionaria latência a cada abertura.

**A expiração começa na ativação, não na emissão.** Isso significa que a data não existe quando a key é emitida: ela é calculada no primeiro uso. A consequência é que a validade não é verificável offline — o cliente pergunta ao servidor a cada execução, e se o servidor não responder o programa não abre. Foi uma escolha explícita, e é a troca central deste desenho.

**Re-ativação não estende o prazo.** `expires_at` é escrito uma vez e nunca recalculado. Sem isso, abrir o programa de novo empurraria a data e a licença duraria para sempre.

**Uma recusa é registrada, não só devolvida.** A tabela `denials` guarda toda tentativa recusada, incluindo de máquina diferente. É o único lugar onde uma key compartilhada aparece.

**Falha de banco não é key inválida.** O Worker devolve `network_error` e HTTP 503 quando o D1 não responde, para não dizer a um cliente pagante que a key dele é ruim quando o problema é o serviço.

**A resposta é `no-store`.** Uma resposta autorizada em cache sobrevivendo a uma revogação é exatamente a falha que o serviço existe para impedir.

**HTTP 200 mesmo nas recusas, com um campo `status`.** Um 4xx de transporte seria indistinguível de um erro de proxy numa rede que inspeciona tráfego.

## Limite honesto deste desenho

Isto não torna o cliente incrackável. A resposta é um booleano em JSON e quem consegue modificar um binário consegue ignorar a leitura dele. O que o servidor entrega é revogação, vínculo com a máquina e registro de quem perguntou.

E a tela do launcher, sozinha, não impede executar `rave.exe` diretamente. Os dois precisam checar — o que ainda não está feito no `rave.exe`.

## O que falta

**A checagem dentro do `rave.exe`** — hoje a licença vale no launcher, e quem executar o `rave.exe` direto ignora tudo. É o último buraco.

O resto está fechado: o serviço está no ar, o provider HTTP está escrito e verificado contra ele, o launcher exige uma key autorizada, e não há variável de ambiente que abra o programa.

## Aviso operacional

`development_access` é `false` e não há bypass. **Se o Worker cair, ninguém abre o programa, incluindo você.**

O caminho de recuperação é o banco: grave uma key em `keys` e use. Não existe variável de ambiente nem flag de linha de comando que contorne a checagem — isso foi escolhido de propósito, porque um bypass no binário é um bypass que qualquer um encontra com `strings`.

Se quiser um acesso de emergência um dia, o lugar certo é uma linha no D1, não uma condição no código.
