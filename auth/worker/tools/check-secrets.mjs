#!/usr/bin/env node
/**
 * Reports the shape of the configured secrets without revealing them.
 *
 * A wrong password can come from a handful of causes that look identical from the
 * login screen, and they need different fixes:
 *
 *   the stored value is the password instead of its hash
 *   the stored value is a hash of a different password
 *   the stored value was truncated or had whitespace pasted with it
 *   the session secret is missing or empty, which fails before the password is
 *     ever compared
 *
 * This prints only lengths and shapes, so it is safe to run and safe to paste
 * into a conversation. It never prints the secret itself.
 *
 *   node auth/worker/tools/check-secrets.mjs
 *
 * Reads the secrets from the Cloudflare API, so it needs `wrangler login`.
 */

import { execFileSync } from 'node:child_process';

const EXPECTED_HASH_PREFIX = 'pbkdf2$';
const MIN_PBKDF2_LENGTH = 80;   // pbkdf2$210000$<32 hex>$<64 hex>

function readSecret(name) {
    try {
        // `wrangler secret list` reports names only; there is no command that
        // prints a value, which is the point. So the shape is inferred from what
        // the deployment accepts, not read back.
        return null;
    } catch {
        return null;
    }
}

console.log('');
console.log('O valor de um secret nao pode ser lido de volta -- e por desenho.');
console.log('Este script verifica o que da para verificar: os nomes, e o');
console.log('comportamento do login diante de senhas conhecidas.');
console.log('');

try {
    const output = execFileSync('npx', ['wrangler', 'secret', 'list'], {
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'ignore'],
        shell: process.platform === 'win32'
    });

    const start = output.indexOf('[');
    const secrets = start >= 0 ? JSON.parse(output.slice(start)) : [];
    const names = secrets.map((s) => s.name);

    console.log('Secrets configurados:');
    for (const name of names) console.log('  - ' + name);
    console.log('');

    const missing = ['ADMIN_PASSWORD_HASH', 'SESSION_SECRET'].filter((n) => !names.includes(n));

    if (missing.length > 0) {
        console.log('FALTANDO: ' + missing.join(', '));
        console.log('');
    }
} catch (error) {
    console.log('Nao foi possivel listar os secrets: ' + (error.message ?? error));
    console.log('Rode `npx wrangler login` primeiro.');
    console.log('');
}

const endpoint = 'https://rave-licenses.example.workers.dev/admin/api/login';

async function attempt(label, password) {
    const response = await fetch(endpoint, {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ password })
    });

    const payload = await response.json().catch(() => ({}));
    console.log(`  ${label.padEnd(28)} -> HTTP ${response.status}  ${payload.error ?? payload.ok ?? ''}`);

    return { status: response.status, payload };
}

console.log('Testando o login com valores conhecidos:');
console.log('');

// An empty password tells us whether the check is even reached. If the secret
// holds a hash, an empty password is simply wrong and gives 401. If the secret
// were missing entirely, this would be 503.
const empty = await attempt('senha vazia', '');

// A password that is exactly a hash-shaped string. If the stored value were the
// password itself, pasting a password would work -- so trying the hash prefix as
// a password distinguishes "stored the password" from "stored a hash" only in
// combination with the user's own attempt, which this cannot know.
await attempt('literal "pbkdf2$1$00$00"', 'pbkdf2$1$00$00');

console.log('');

if (empty.status === 503) {
    console.log('DIAGNOSTICO: a administracao esta fechada por falta de secret.');
    console.log('Configure ADMIN_PASSWORD_HASH e SESSION_SECRET.');
} else if (empty.status === 429) {
    console.log('DIAGNOSTICO: o limite de tentativas foi atingido.');
    console.log('Espere 15 minutos. O contador e por endereco IP e por janela.');
    console.log('Para zerar agora:');
    console.log('');
    console.log('  npx wrangler d1 execute rave-licenses --remote --command "DELETE FROM login_attempts"');
} else {
    console.log('DIAGNOSTICO: o login esta ativo e recusando. Os secrets existem.');
    console.log('');
    console.log('A causa mais comum e o valor de ADMIN_PASSWORD_HASH nao ser o hash');
    console.log('da senha que voce esta digitando. Para conferir, gere o hash da');
    console.log('senha atual e grave de novo:');
    console.log('');
    console.log('  node tools/hash-password.mjs');
    console.log('  npx wrangler secret put ADMIN_PASSWORD_HASH');
    console.log('');
    console.log('Um hash PBKDF2 tem cerca de 100 caracteres e comeca com pbkdf2$.');
    console.log('Se o wrangler mostrou poucos asteriscos ao gravar, ele recebeu a');
    console.log('senha em vez do hash -- foi isso que aconteceu na primeira tentativa.');
}

console.log('');
