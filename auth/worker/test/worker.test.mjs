/**
 * Policy tests for the license worker, with a fake D1.
 *
 * The rules worth testing are the ones that decide money and access: is a key
 * accepted, does a second machine get refused, does revocation take effect
 * immediately, does a re-activation extend the licence, and does a database
 * failure avoid being reported as a bad key.
 *
 * The fake database implements only the four statements the worker issues. That
 * is deliberate: it cannot silently accept a query the real D1 would reject,
 * because an unknown statement throws.
 *
 * Run with node, no dependencies:
 *   node auth/worker/test/worker.test.mjs
 */

import worker from '../src/index.js';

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

// --- fake D1 -----------------------------------------------------------------

function createFakeDb(seed = {}) {
    const keys = new Map(seed.keys ?? []);
    const activations = new Map();   // "hash|hwid" -> row
    const denials = [];
    let failNext = null;
    let firstReadBarrier = null;

    for (const row of seed.activations ?? []) {
        activations.set(`${row.key_hash}|${row.hwid}`, { ...row, launch_count: row.launch_count ?? 1 });
    }

    const db = {
        failures: { armed: false },
        keys,
        activations,
        denials,

        raceFirstReads() {
            let release;
            const ready = new Promise(resolve => { release = resolve; });
            firstReadBarrier = { remaining: 2, ready, release };
        },

        failOnceOn(pattern) {
            failNext = pattern;
        },

        prepare(sql) {
            const normalized = sql.replace(/\s+/g, ' ').trim();

            if (failNext && normalized.includes(failNext)) {
                failNext = null;
                throw new Error('simulated database failure');
            }

            return {
                _params: [],
                bind(...params) {
                    this._params = params;
                    return this;
                },
                async first() {
                    const p = this._params;

                    if (normalized.startsWith('SELECT key_id, tier, duration_days, revoked')) {
                        const row = keys.get(p[0]);
                        return row ? { ...row } : null;
                    }

                    if (normalized.startsWith('SELECT hwid, expires_at, first_seen FROM activations')) {
                        let snapshot = null;
                        for (const row of activations.values()) {
                            if (row.key_hash === p[0]) { snapshot = { ...row }; break; }
                        }
                        const barrier = firstReadBarrier;
                        if (barrier) {
                            if (--barrier.remaining === 0) { firstReadBarrier = null; barrier.release(); }
                            await barrier.ready;
                        }
                        return snapshot;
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
                        const [key_hash, hwid, first_seen, expires_at, last_seen, , client_version] = p;
                        const id = `${key_hash}|${hwid}`;
                        if ([...activations.values()].some(row => row.key_hash === key_hash)) throw new Error('UNIQUE constraint failed');
                        activations.set(id, {
                            key_hash, hwid, first_seen, expires_at, last_seen,
                            launch_count: 1, client_version
                        });
                        return { success: true };
                    }

                    if (normalized.startsWith('UPDATE activations')) {
                        const [last_seen, client_version, key_hash, hwid] = p;
                        const row = activations.get(`${key_hash}|${hwid}`);
                        if (row) {
                            row.last_seen = last_seen;
                            row.launch_count += 1;
                            row.client_version = client_version;
                        }
                        return { success: true };
                    }

                    if (normalized.startsWith('INSERT INTO denials')) {
                        const [key_hash, hwid, reason, seen_at, client_version] = p;
                        denials.push({ key_hash, hwid, reason, seen_at, client_version });
                        return { success: true };
                    }

                    throw new Error(`unhandled run(): ${normalized}`);
                }
            };
        }
    };

    return db;
}

async function sha256Hex(value) {
    const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(value));
    return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

async function call(db, body, method = 'POST', path = '/v1/licenses/validate') {
    const request = new Request(`https://licenses.example${path}`, {
        method,
        headers: { 'content-type': 'application/json' },
        body: method === 'POST' ? JSON.stringify(body) : undefined
    });

    const response = await worker.fetch(request, { DB: db }, {});
    return { response, payload: await response.json() };
}

const HWID_A = '0f1e2d3c4b5a69788796a5b4c3d2e1f0';
const HWID_B = 'aabbccdd11223344556677889900aabb';

// --- tests -------------------------------------------------------------------

const KEY = 'rave-test-key-0001';
const keyHash = await sha256Hex(KEY);

function seeded(overrides = {}) {
    return createFakeDb({
        keys: [[keyHash, {
            key_id: 'key-0001',
            tier: 'standard',
            duration_days: 30,
            revoked: 0,
            revoked_at: null,
            ...overrides
        }]]
    });
}

// A fresh key activates on the first machine and reports the date the clock will
// run out on.
{
    const db = seeded();
    const { response, payload } = await call(db, { key: KEY, hwid: HWID_A, client_version: 'rev1' });

    equal('first activation status', payload.status, 'authorized');
    equal('first activation http', response.status, 200);
    equal('tier is passed through', payload.tier, 'standard');
    check('expiry is returned', typeof payload.expires_at === 'string' && payload.expires_at.length > 0);

    const stored = db.activations.get(`${keyHash}|${HWID_A}`);
    check('activation row written', !!stored);
    check('expiry is exactly 30 days out', stored.expires_at.startsWith('20'));
    const days = (Date.parse(stored.expires_at) - Date.parse(stored.first_seen)) / 86400000;
    equal('duration is 30 days', Math.round(days), 30);
}

// The second machine is the case the design exists for. It must be refused and
// the attempt must be recorded.
{
    const db = seeded();
    await call(db, { key: KEY, hwid: HWID_A });
    const { payload } = await call(db, { key: KEY, hwid: HWID_B });

    equal('second machine refused', payload.status, 'invalid_key');
    check('second machine did not create an activation', !db.activations.has(`${keyHash}|${HWID_B}`));
    equal('refusal recorded', db.denials.length, 1);
    equal('refusal reason', db.denials[0].reason, 'bound_to_another_machine');
    equal('refusal names the machine that asked', db.denials[0].hwid, HWID_B);
}

// Both calls finish their initial lookup before either insert; only one may win.
{
    const db = seeded();
    db.raceFirstReads();
    const outcomes = await Promise.all([
        call(db, { key: KEY, hwid: HWID_A }),
        call(db, { key: KEY, hwid: HWID_B })
    ]);
    equal('concurrent activation authorizes only one machine', outcomes.filter(x => x.payload.status === 'authorized').length, 1);
    equal('concurrent activation refuses the other machine', outcomes.filter(x => x.payload.status === 'invalid_key').length, 1);
    equal('concurrent activation stores one binding', db.activations.size, 1);
    equal('concurrent refusal is recorded', db.denials[0]?.reason, 'bound_to_another_machine');
    const winner = [...db.activations.values()][0].hwid;
    equal('winning machine remains authorized', (await call(db, { key: KEY, hwid: winner })).payload.status, 'authorized');
    equal('losing machine stays refused', (await call(db, { key: KEY, hwid: winner === HWID_A ? HWID_B : HWID_A })).payload.status, 'invalid_key');
}

// Simultaneous requests from the same machine may both use its single binding.
{
    const db = seeded();
    db.raceFirstReads();
    const outcomes = await Promise.all([call(db, { key: KEY, hwid: HWID_A }), call(db, { key: KEY, hwid: HWID_A })]);
    equal('same machine concurrent requests both authorize', outcomes.filter(x => x.payload.status === 'authorized').length, 2);
    equal('same machine concurrent requests store one binding', db.activations.size, 1);
}

// Re-activation on the bound machine must not move the expiry date, or a licence
// could be extended forever by launching again.
{
    const db = seeded();

    const first = await call(db, { key: KEY, hwid: HWID_A });
    const expiry = db.activations.get(`${keyHash}|${HWID_A}`).expires_at;

    // Backdate so a second activation would be visibly different if it recomputed.
    db.activations.get(`${keyHash}|${HWID_A}`).first_seen = '2020-01-01T00:00:00.000Z';

    const second = await call(db, { key: KEY, hwid: HWID_A });

    equal('re-activation allowed', second.payload.status, 'authorized');
    equal('expiry did not move', db.activations.get(`${keyHash}|${HWID_A}`).expires_at, expiry);
    equal('launch counter incremented', db.activations.get(`${keyHash}|${HWID_A}`).launch_count, 2);
}

// Revocation is the reason a server exists, and it has to take effect on the very
// next launch with no cache in the way.
{
    const db = seeded();
    await call(db, { key: KEY, hwid: HWID_A });

    db.keys.get(keyHash).revoked = 1;
    db.keys.get(keyHash).revoked_at = new Date().toISOString();

    const { payload } = await call(db, { key: KEY, hwid: HWID_A });
    equal('revoked key refused', payload.status, 'invalid_key');
    check('revoked response has no expiry', payload.expires_at === undefined);
    equal('revocation recorded', db.denials.at(-1).reason, 'revoked');
}

// An expired activation is refused even though the key itself is fine, and the
// refusal must not leak the date.
{
    const db = seeded();
    await call(db, { key: KEY, hwid: HWID_A });
    db.activations.get(`${keyHash}|${HWID_A}`).expires_at = '2020-01-01T00:00:00.000Z';

    const { payload } = await call(db, { key: KEY, hwid: HWID_A });
    equal('expired refused', payload.status, 'expired');
    check('expired response does not carry the date', payload.expires_at === undefined);
    equal('expiry recorded', db.denials.at(-1).reason, 'expired');
}

// An unknown key is refused without touching the activation table.
{
    const db = seeded();
    const { payload } = await call(db, { key: 'not-a-real-key', hwid: HWID_A });

    equal('unknown key refused', payload.status, 'invalid_key');
    equal('unknown key recorded', db.denials.at(-1).reason, 'unknown_key');
    equal('no activation created', db.activations.size, 0);
}

// Normalization must match the client or a key the launcher accepts is hashed
// differently here and reported as unknown.
{
    const db = seeded();
    const padded = await call(db, { key: `  \t${KEY}\r\n `, hwid: HWID_A });
    equal('edges trimmed before hashing', padded.payload.status, 'authorized');

    const db2 = seeded();
    const cased = await call(db2, { key: KEY.toUpperCase(), hwid: HWID_A });
    equal('case preserved, so a different case is a different key', cased.payload.status, 'invalid_key');
}

// Requests that cannot be bound to a machine are refused rather than accepted
// without binding.
{
    const db = seeded();
    const missing = await call(db, { key: KEY, hwid: '', client_version: 'rev1' });
    equal('missing hwid refused', missing.payload.status, 'invalid_key');
    equal('no activation created without a hwid', db.activations.size, 0);

    const blank = await call(db, { key: KEY, hwid: '   ' });
    equal('blank hwid refused', blank.payload.status, 'invalid_key');
}

// Malformed input is refused, not crashed on.
{
    const db = seeded();
    equal('empty key refused', (await call(db, { key: '', hwid: HWID_A })).payload.status, 'invalid_key');
    equal('missing key refused', (await call(db, { hwid: HWID_A })).payload.status, 'invalid_key');
    equal('numeric key refused', (await call(db, { key: 123, hwid: HWID_A })).payload.status, 'invalid_key');
    equal('null hwid refused', (await call(db, { key: KEY, hwid: null })).payload.status, 'invalid_key');

    const oversized = await call(db, { key: 'x'.repeat(300), hwid: HWID_A });
    equal('oversized key refused', oversized.payload.status, 'invalid_key');

    const atLimit = await call(db, { key: 'y'.repeat(256), hwid: HWID_A });
    equal('key at the limit is not rejected for length', atLimit.payload.status, 'invalid_key');
    check('the 256-byte key was looked up, not length-rejected',
        db.denials.at(-1).reason === 'unknown_key');

    // A body that is not JSON must not throw out of the handler.
    const badRequest = new Request('https://licenses.example/v1/licenses/validate', {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: '{not json'
    });
    const badResponse = await worker.fetch(badRequest, { DB: db }, {});
    equal('malformed body refused', (await badResponse.json()).status, 'invalid_key');
}

// A database failure is the service being unwell, not the key being bad, and the
// two must not look alike to the user.
{
    const db = seeded();
    db.failOnceOn('SELECT key_id');
    const { response, payload } = await call(db, { key: KEY, hwid: HWID_A });

    equal('database failure is not reported as a bad key', payload.status, 'network_error');
    equal('database failure is a 5xx', response.status, 503);
}

// Anything that is not the validate endpoint is absent, not merely forbidden.
{
    const db = seeded();
    const wrongPath = await call(db, { key: KEY, hwid: HWID_A }, 'POST', '/v1/admin/keys');
    equal('unknown path is 404', wrongPath.response.status, 404);

    const get = await call(db, null, 'GET', '/v1/licenses/validate');
    equal('GET is refused', get.response.status, 404);
}

// The response must not be cacheable, or a revocation could be outlived by a cache.
{
    const db = seeded();
    const { response } = await call(db, { key: KEY, hwid: HWID_A });
    equal('responses are not cached', response.headers.get('cache-control'), 'no-store');
}

// A key issued with no time must not activate.
{
    const db = seeded({ duration_days: 0 });
    const { payload } = await call(db, { key: KEY, hwid: HWID_A });
    equal('zero duration does not authorize', payload.status, 'expired');
}

console.log(failures === 0
    ? `PASS: ${checks} checks -- activation, machine binding, revocation, expiry, normalization, malformed input, database failure`
    : `FAILED: ${failures} of ${checks} checks`);

process.exit(failures === 0 ? 0 : 1);
