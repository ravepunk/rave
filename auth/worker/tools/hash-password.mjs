#!/usr/bin/env node
/**
 * Turns a password into the value stored in the ADMIN_PASSWORD_HASH secret.
 *
 *   node auth/worker/tools/hash-password.mjs
 *   node auth/worker/tools/hash-password.mjs --password "..."   # not recommended
 *
 * Run without arguments and it prompts, so the password does not land in the
 * shell history, in a process listing, or in whatever transcript is recording
 * this session. The --password form exists for scripting and says so in the
 * output.
 *
 * The resulting value is safe to place in `wrangler secret put`: it is a PBKDF2
 * hash, not the password, and the salt is unique per run. Re-running with the
 * same password produces a different value, and both work.
 */

import { createInterface } from 'node:readline';
import { parseArgs } from 'node:util';

const PBKDF2_ITERATIONS = 100000;

function toHex(buffer) {
    return [...new Uint8Array(buffer)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

async function hashPassword(password, iterations = PBKDF2_ITERATIONS) {
    const salt = crypto.getRandomValues(new Uint8Array(16));

    const material = await crypto.subtle.importKey('raw', new TextEncoder().encode(password), 'PBKDF2', false, ['deriveBits']);
    const derived = await crypto.subtle.deriveBits(
        { name: 'PBKDF2', salt, iterations, hash: 'SHA-256' },
        material,
        256
    );

    return `pbkdf2$${iterations}$${toHex(salt)}$${toHex(derived)}`;
}

/** Reads a line without echoing it to the terminal. */
function promptHidden(question) {
    return new Promise((resolve) => {
        const rl = createInterface({ input: process.stdin, output: process.stdout, terminal: true });

        // The readline interface echoes by default. Writing the prompt ourselves
        // and intercepting the output is the portable way to suppress that
        // without depending on a native module.
        const originalWrite = rl._writeToOutput?.bind(rl);
        rl._writeToOutput = function (text) {
            if (text.includes(question)) return originalWrite?.(text);
            if (text === '\r\n' || text === '\n') return originalWrite?.(text);
            return undefined;
        };

        rl.question(question, (answer) => {
            rl.close();
            process.stdout.write('\n');
            resolve(answer);
        });
    });
}

const { values } = parseArgs({
    options: {
        password: { type: 'string' },
        iterations: { type: 'string' }
    }
});

let password = values.password;
let warned = false;

if (password === undefined) {
    password = await promptHidden('Senha: ');

    if (!password) {
        console.error('Nenhuma senha informada.');
        process.exit(2);
    }

    const again = await promptHidden('Repita a senha: ');

    if (again !== password) {
        console.error('As senhas não conferem.');
        process.exit(2);
    }
} else {
    warned = true;
}

if (password.length < 12) {
    // Not enforced, only stated. A short password is still a decision the
    // operator is allowed to make; refusing would only push them to write it
    // somewhere worse.
    console.error('');
    console.error('AVISO: a senha tem menos de 12 caracteres.');
    console.error('       Ela é a única coisa entre a internet e o seu licenciamento.');
    console.error('');
}

const iterations = values.iterations ? Number.parseInt(values.iterations, 10) : PBKDF2_ITERATIONS;

if (!Number.isFinite(iterations) || iterations < 1000) {
    console.error('iterations precisa ser um número a partir de 1000.');
    process.exit(2);
}

const hash = await hashPassword(password, iterations);

// The value is printed on one line with nothing around it, so it can be pasted
// straight into `wrangler secret put`. An earlier run of this tool was used after
// pasting the password itself by mistake, which the login could not report: a
// wrong value and a wrong password look identical from the browser. The length is
// stated so the mismatch is visible at paste time.
console.log('');
console.log('Hash gerado.');
console.log('');
console.log('Este e o valor que vai no secret -- nao a senha. Ele tem ' + hash.length + ' caracteres');
console.log('e comeca com pbkdf2$. Se o que voce colar for mais curto que isso,');
console.log('provavelmente e a senha, e o login vai recusar.');
console.log('');
console.log('Copie a linha abaixo e cole quando o wrangler pedir o valor:');
console.log('');
console.log(hash);
console.log('');
console.log('  cd auth/worker');
console.log('  npx wrangler secret put ADMIN_PASSWORD_HASH');
console.log('');

if (warned) {
    console.log('A senha veio da linha de comando, então ela está no histórico do shell.');
    console.log('Rode sem --password para digitá-la sem deixar rastro.');
    console.log('');
}
