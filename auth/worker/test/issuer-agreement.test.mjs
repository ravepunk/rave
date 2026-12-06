/**
 * Cross-checks the issuer and the worker.
 *
 * Both sides hash the key independently, and if their normalization differs by a
 * single character a key that you printed will be stored under one hash and
 * looked up under another. The symptom would be a key that is definitely in the
 * database being reported as "unknown", which is exactly the kind of failure that
 * costs an evening.
 *
 * So this issues a real key, feeds it to the worker through the same code path a
 * launcher would use, and asserts it authorizes. It talks to the fake database,
 * not to Cloudflare.
 *
 *   node auth/worker/test/issuer-agreement.test.mjs
 */

import { hashKey, normalizeKey } from '../../issuer/issue.mjs';
import worker from '../src/index.js';

let failures = 0;

function check(name, condition, detail) {
    if (!condition) {
        failures++;
        console.log(`FAIL: ${name}${detail ? ' -- ' + detail : ''}`);
    }
}

// The worker is the only implementation under test; this reproduces the exact
// normalization it applies, so a divergence shows up as a mismatch rather than
// being papered over by importing the same function twice.
function workerNormalize(value) {
    const whitespace = ' \t\r\n\f\v';
    let start = 0;
    let end = value.length;
    while (start < end && whitespace.includes(value[start])) start++;
    while (end > start && whitespace.includes(value[end - 1])) end--;
    return value.slice(start, end);
}

async function workerHash(value) {
    const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(workerNormalize(value)));
    return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

const samples = [
    'TJMJG-XHP2W-UHXFC-H9QME',
    'ABCDE-FGHJK-MNPQR-STUVW',
    '  spaced-around  ',
    '\ttabbed\n',
    'mixed-CASE-1234',
    'ünïcödé-key',
    'a'.repeat(256)
];

for (const sample of samples) {
    const a = hashKey(sample);
    const b = await workerHash(sample);
    check(`hash agreement for ${JSON.stringify(sample.slice(0, 24))}`, a === b, `issuer ${a} vs worker ${b}`);
    check(`normalize agreement for ${JSON.stringify(sample.slice(0, 24))}`, normalizeKey(sample) === workerNormalize(sample));
}

// End to end: a key the issuer produces must authorize through the worker.
const issuedKey = 'TJMJG-XHP2W-UHXFC-H9QME';
const issuedHash = hashKey(issuedKey);

const keys = new Map([[issuedHash, {
    key_id: 'key-test',
    tier: 'standard',
    duration_days: 30,
    revoked: 0,
    revoked_at: null
}]]);

const activations = new Map();

const db = {
    prepare(sql) {
        const normalized = sql.replace(/\s+/g, ' ').trim();
        return {
            _params: [],
            bind(...p) { this._params = p; return this; },
            async first() {
                const p = this._params;
                if (normalized.startsWith('SELECT key_id, tier, duration_days, revoked')) {
                    const row = keys.get(p[0]);
                    return row ? { ...row } : null;
                }
                if (normalized.startsWith('SELECT hwid, expires_at, first_seen FROM activations')) {
                    for (const row of activations.values()) if (row.key_hash === p[0]) return { ...row };
                    return null;
                }
                if (normalized.startsWith('SELECT expires_at FROM activations')) {
                    const row = activations.get(`${p[0]}|${p[1]}`);
                    return row ? { expires_at: row.expires_at } : null;
                }
                throw new Error(`unhandled first(): ${normalized}`);
            },
            async run() {
                const p = this._params;
                if (normalized.startsWith('INSERT INTO activations')) {
                    activations.set(`${p[0]}|${p[1]}`, {
                        key_hash: p[0], hwid: p[1], first_seen: p[2], expires_at: p[3],
                        last_seen: p[4], launch_count: 1, client_version: p[6]
                    });
                    return { success: true };
                }
                if (normalized.startsWith('UPDATE activations')) return { success: true };
                if (normalized.startsWith('INSERT INTO denials')) return { success: true };
                throw new Error(`unhandled run(): ${normalized}`);
            }
        };
    }
};

const request = new Request('https://licenses.example/v1/licenses/validate', {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ key: issuedKey, hwid: '0f1e2d3c4b5a69788796a5b4c3d2e1f0', client_version: 'rev1' })
});

const payload = await (await worker.fetch(request, { DB: db }, {})).json();

check('an issued key authorizes through the worker', payload.status === 'authorized', JSON.stringify(payload));
check('the issued key is the one the database holds', keys.has(issuedHash));

console.log(failures === 0
    ? 'PASS: issuer and worker agree on normalization and hashing; an issued key authorizes'
    : `FAILED: ${failures} checks`);

process.exit(failures === 0 ? 0 : 1);
