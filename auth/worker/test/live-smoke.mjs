/**
 * Exercises the deployed license service.
 *
 * The unit tests use a fake database, which proves the policy but not that the
 * deployed Worker has a working D1 binding, the right schema, or the URL anyone
 * expects. This talks to the real thing.
 *
 * It writes real rows and then removes them, so it needs an admin path: it runs
 * the wrangler CLI to insert and delete. That means it is a smoke test you run
 * deliberately, not part of the routine suite.
 *
 *   node auth/worker/test/live-smoke.mjs
 *   node auth/worker/test/live-smoke.mjs https://custom.example/v1/licenses/validate
 *
 * Requires `npx wrangler login` to have been done already.
 */

import { spawnSync } from 'node:child_process';
import { randomBytes, createHash } from 'node:crypto';
import { writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const DEFAULT_URL = 'https://rave-licenses.example.workers.dev/v1/licenses/validate';
const URL_UNDER_TEST = process.argv[2] ?? DEFAULT_URL;
const DATABASE = 'rave-licenses';

const here = dirname(fileURLToPath(import.meta.url));
const workerDir = join(here, '..');

let failures = 0;
let checks = 0;

function check(name, condition, detail) {
    checks++;
    if (!condition) {
        failures++;
        console.log(`FAIL: ${name}${detail ? ' -- ' + detail : ''}`);
    }
}

function equal(name, actual, expected) {
    check(name, actual === expected, `expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`);
}

async function validate(body) {
    const response = await fetch(URL_UNDER_TEST, {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify(body)
    });

    return { status: response.status, payload: await response.json() };
}

// Runs SQL against the deployed database through wrangler.
//
// Four approaches were tried and each failed for a concrete reason, which is why
// this looks roundabout:
//
//   --file=<path>        imports the script and returns only an import summary,
//                        so the rows a SELECT would return are lost
//   --command="<sql>"    returns the rows, but Node cannot spawn the npx .cmd shim
//                        without a shell (EINVAL), and with shell: true cmd.exe
//                        re-parses the line so parentheses stop being data
//   --command "@@<file>" wrangler has no @@ substitution in this version; the text
//                        reaches the server as SQL and is rejected
//   stdin                wrangler requires --command or --file and does not read
//                        stdin at all
//
// So the statement is written into a .cmd file and that file is executed. cmd.exe
// reads the whole command from disk, so nothing is escaped, re-quoted or
// re-parsed on the way in. --command is used rather than --file because only
// --command returns result rows.
//
// The statement never appears on a command line, which also keeps license rows
// out of any process listing.
function sql(statement) {
    const file = join(tmpdir(), `rave-smoke-${randomBytes(6).toString('hex')}.cmd`);

    // The SQL is placed inside double quotes for cmd. It contains no double quotes
    // of its own: every statement built by this file uses single quotes for string
    // literals, and the values interpolated into them are hex hashes, UUIDs and
    // ISO timestamps.
    const body = [
        '@echo off',
        `cd /d "${workerDir}"`,
        `npx wrangler d1 execute ${DATABASE} --remote --json --command "${statement.replace(/"/g, '""')}"`,
        'exit /b %errorlevel%'
    ].join('\r\n');

    writeFileSync(file, body, 'utf8');

    try {
        const result = spawnSync('cmd.exe', ['/c', file], { encoding: 'utf8' });
        const output = result.stdout ?? '';

        // wrangler prints a banner before the JSON array; take from the first bracket.
        const start = output.indexOf('[');
        if (start < 0) {
            if (result.status !== 0) {
                throw new Error(`wrangler failed: ${output.trim() || result.stderr?.trim() || 'no output'}`);
            }
            return [];
        }

        return JSON.parse(output.slice(start));
    } finally {
        rmSync(file, { force: true });
    }
}

function hashKey(value) {
    return createHash('sha256').update(value.trim(), 'utf8').digest('hex');
}

const key = 'SMOKE-' + randomBytes(4).toString('hex').toUpperCase();
const keyHash = hashKey(key);
const keyId = 'key-smoke-' + randomBytes(3).toString('hex');
const HWID_A = '0f1e2d3c4b5a69788796a5b4c3d2e1f0';
const HWID_B = 'aabbccdd11223344556677889900aabb';

console.log(`service: ${URL_UNDER_TEST}`);
console.log(`key    : ${key}`);
console.log('');

try {
    // The key does not exist yet, so this must be refused.
    const unknown = await validate({ key, hwid: HWID_A, client_version: 'smoke' });
    equal('unknown key is refused', unknown.payload.status, 'invalid_key');
    equal('refusal is HTTP 200', unknown.status, 200);

    // Issue it for real.
    const createdAt = new Date().toISOString();
    sql(`INSERT INTO keys (key_hash, key_id, tier, duration_days, note, created_at) ` +
        `VALUES ('${keyHash}', '${keyId}', 'smoke', 7, 'live smoke test', '${createdAt}')`);

    const first = await validate({ key, hwid: HWID_A, client_version: 'smoke' });
    equal('first activation authorizes', first.payload.status, 'authorized');
    equal('tier is echoed', first.payload.tier, 'smoke');
    check('an expiry is returned', typeof first.payload.expires_at === 'string' && first.payload.expires_at.length > 0);

    const firstExpiry = first.payload.expires_at;

    // The database must have recorded exactly what the response claimed.
    const stored = sql(`SELECT expires_at, hwid FROM activations WHERE key_hash = '${keyHash}'`);
    check('activation row exists', stored[0]?.results?.length === 1);
    equal('stored expiry matches the response', stored[0]?.results?.[0]?.expires_at, firstExpiry);
    equal('stored fingerprint matches the request', stored[0]?.results?.[0]?.hwid, HWID_A);

    // A different machine must be refused, and the attempt recorded.
    const other = await validate({ key, hwid: HWID_B, client_version: 'smoke' });
    equal('second machine is refused', other.payload.status, 'invalid_key');
    check('the refusal names the machine', other.payload.message.includes('outra máquina'));

    const denials = sql(`SELECT reason FROM denials WHERE key_hash = '${keyHash}' ORDER BY id DESC LIMIT 1`);
    equal('the refusal was recorded', denials[0]?.results?.[0]?.reason, 'bound_to_another_machine');

    // Re-activation on the bound machine must not move the date.
    const again = await validate({ key, hwid: HWID_A, client_version: 'smoke' });
    equal('re-activation authorizes', again.payload.status, 'authorized');
    equal('re-activation did not extend the licence', again.payload.expires_at, firstExpiry);

    // Edges are trimmed before hashing, on both sides.
    const padded = await validate({ key: `  ${key}\t`, hwid: HWID_A, client_version: 'smoke' });
    equal('padded key still authorizes', padded.payload.status, 'authorized');

    // Revocation must take effect on the next request, with no cache in between.
    sql(`UPDATE keys SET revoked = 1, revoked_at = '${new Date().toISOString()}' WHERE key_hash = '${keyHash}'`);
    const revoked = await validate({ key, hwid: HWID_A, client_version: 'smoke' });
    equal('revoked key is refused', revoked.payload.status, 'invalid_key');

    // A machine the server cannot identify must not be accepted without binding.
    const noHwid = await validate({ key, hwid: '', client_version: 'smoke' });
    equal('missing fingerprint is refused', noHwid.payload.status, 'invalid_key');

    // Only the validate path exists.
    const wrongPath = await fetch(new URL('/v1/admin', URL_UNDER_TEST).href, { method: 'POST' });
    equal('no admin surface over HTTP', wrongPath.status, 404);
} finally {
    // Remove everything this run created, even if an assertion failed partway.
    try {
        sql(`DELETE FROM activations WHERE key_hash = '${keyHash}'`);
        sql(`DELETE FROM denials WHERE key_hash = '${keyHash}'`);
        sql(`DELETE FROM keys WHERE key_hash = '${keyHash}'`);
        console.log('\ncleanup: test rows removed');
    } catch (error) {
        console.log(`\nWARNING: cleanup failed, check the database for ${keyId}`);
        console.log(String(error.message ?? error));
    }
}

console.log(failures === 0
    ? `\nPASS: ${checks} checks against the deployed service`
    : `\nFAILED: ${failures} of ${checks} checks`);

process.exit(failures === 0 ? 0 : 1);
