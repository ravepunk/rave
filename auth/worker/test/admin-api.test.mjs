/**
 * Tests the admin endpoints end to end, with a fake database.
 *
 * The auth test covers password and session logic in isolation. This covers the
 * wiring: that the routes are mounted where the panel expects, that the
 * authentication gate actually guards each of them, that a created key is the one
 * the validator would accept, and that the destructive routes demand what they
 * say they demand.
 *
 * The property that matters most here: every admin route must refuse without a
 * session. One route left unguarded is the whole surface open.
 *
 *   node auth/worker/test/admin-api.test.mjs
 */

import worker from '../src/index.js';
import { hashPassword } from '../src/auth.js';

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

// --- fake D1 ----------------------------------------------------------------

function createFakeDb() {
    const keys = new Map();          // key_hash -> row
    const byKeyId = new Map();       // key_id -> key_hash
    const activations = new Map();   // key_hash -> row
    const denials = [];
    const attempts = new Map();      // address|window -> row

    const db = {
        keys, byKeyId, activations, denials,

        prepare(sql) {
            const q = sql.replace(/\s+/g, ' ').trim();

            return {
                _p: [],
                bind(...p) { this._p = p; return this; },
                async run() {
                    const p = this._p;

                    if (q.startsWith('INSERT INTO keys')) {
                        keys.set(p[0], { key_hash: p[0], key_id: p[1], tier: p[2], duration_days: p[3], note: p[4], created_at: p[5], revoked: 0, revoked_at: null });
                        byKeyId.set(p[1], p[0]);
                        return { meta: { changes: 1 } };
                    }

                    if (q.startsWith('UPDATE keys SET revoked')) {
                        const hash = byKeyId.get(p[2]);
                        if (!hash) return { meta: { changes: 0 } };
                        keys.get(hash).revoked = p[0];
                        keys.get(hash).revoked_at = p[1];
                        return { meta: { changes: 1 } };
                    }

                    if (q.startsWith('DELETE FROM activations')) {
                        const existed = activations.delete(p[0]);
                        return { meta: { changes: existed ? 1 : 0 } };
                    }

                    if (q.startsWith('DELETE FROM denials')) {
                        const before = denials.length;
                        for (let i = denials.length - 1; i >= 0; i--) if (denials[i].key_hash === p[0]) denials.splice(i, 1);
                        return { meta: { changes: before - denials.length } };
                    }

                    if (q.startsWith('DELETE FROM keys')) {
                        const hash = byKeyId.get(p[0]);
                        if (!hash) return { meta: { changes: 0 } };
                        keys.delete(hash);
                        byKeyId.delete(p[0]);
                        return { meta: { changes: 1 } };
                    }
                    if (q.startsWith('INSERT INTO login_attempts')) {
                        const id = `${p[0]}|${p[1]}`;
                        const row = attempts.get(id);
                        if (row) row.attempts++;
                        else attempts.set(id, { address: p[0], window_start: p[1], attempts: 1 });
                        return { meta: { changes: 1 } };
                    }

                    if (q.startsWith('DELETE FROM login_attempts')) {
                        attempts.delete(`${p[0]}|${p[1]}`);
                        return { meta: { changes: 1 } };
                    }

                    // The validator's own statements. This test also drives the
                    // public endpoint, to confirm a key the admin issues is one the
                    // validator accepts, so the fake has to serve both surfaces.
                    if (q.startsWith('INSERT INTO activations')) {
                        activations.set(p[0], { key_hash: p[0], hwid: p[1], first_seen: p[2], expires_at: p[3], last_seen: p[4], launch_count: 1, client_version: p[6] });
                        return { meta: { changes: 1 } };
                    }

                    if (q.startsWith('UPDATE activations')) {
                        const row = activations.get(`${p[2]}`);
                        if (row) { row.last_seen = p[0]; row.client_version = p[1]; row.launch_count++; }
                        return { meta: { changes: row ? 1 : 0 } };
                    }

                    if (q.startsWith('INSERT INTO denials')) {
                        denials.push({ key_hash: p[0], hwid: p[1], reason: p[2], seen_at: p[3], client_version: p[4] });
                        return { meta: { changes: 1 } };
                    }

                    throw new Error(`unhandled run: ${q}`);
                },
                async first() {
                    const p = this._p;

                    if (q.startsWith('SELECT key_id, tier, duration_days, revoked')) {
                        const row = keys.get(p[0]);
                        return row ? { ...row } : null;
                    }

                    if (q.startsWith('SELECT hwid, expires_at, first_seen FROM activations')) {
                        const row = activations.get(p[0]);
                        return row ? { ...row } : null;
                    }

                    if (q.startsWith('SELECT expires_at FROM activations')) {
                        const row = activations.get(`${p[0]}`);
                        return row && row.hwid === p[1] ? { expires_at: row.expires_at } : null;
                    }

                    if (q.startsWith('SELECT attempts FROM login_attempts')) {
                        const row = attempts.get(`${p[0]}|${p[1]}`);
                        return row ? { attempts: row.attempts } : null;
                    }

                    if (q.startsWith('SELECT key_hash FROM keys WHERE key_id')) {
                        const hash = byKeyId.get(p[0]);
                        return hash ? { key_hash: hash } : null;
                    }

                    if (q.startsWith('SELECT hwid FROM activations WHERE key_hash')) {
                        const row = activations.get(p[0]);
                        return row ? { hwid: row.hwid } : null;
                    }

                    throw new Error(`unhandled first: ${q}`);
                },
                async all() {
                    if (q.startsWith('SELECT k.key_id')) {
                        return { results: [...keys.values()].map((k) => ({ ...k, hwid: activations.get(k.key_hash)?.hwid ?? null, expires_at: activations.get(k.key_hash)?.expires_at ?? null, launch_count: activations.get(k.key_hash)?.launch_count ?? null })) };
                    }
                    if (q.startsWith('SELECT d.reason')) {
                        return { results: [] };
                    }
                    if (q.startsWith('SELECT substr(d.key_hash')) {
                        return { results: denials.slice(0, p[0]) };
                    }
                    throw new Error(`unhandled all: ${q}`);
                }
            };
        }
    };

    return db;
}

const PASSWORD = 'a-strong-test-password-1234';
const HASH = await hashPassword(PASSWORD, 1500);   // low iterations: this is a test

const env = {
    DB: createFakeDb(),
    ADMIN_PASSWORD_HASH: HASH,
    SESSION_SECRET: 'test-signing-secret-long-enough-to-be-plausible'
};

function adminRequest(path, { method = 'GET', body, cookie } = {}) {
    const headers = {};
    if (body) headers['content-type'] = 'application/json';
    if (cookie) headers.cookie = cookie;

    return new Request(`https://licenses.example${path}`, {
        method,
        headers,
        body: body ? JSON.stringify(body) : undefined
    });
}

async function call(path, options) {
    const response = await worker.fetch(adminRequest(path, options), env, {});
    const text = await response.text();
    let payload;
    try { payload = JSON.parse(text); } catch { payload = text; }

    return { response, payload, setCookie: response.headers.get('set-cookie') };
}

// --- the gate ---------------------------------------------------------------

// Every route that changes something must refuse without a session. This is the
// check that matters most: one unguarded route is the whole surface open.
{
    const guarded = [
        { path: '/admin/api/keys', method: 'GET' },
        { path: '/admin/api/keys', method: 'POST', body: { days: 30 } },
        { path: '/admin/api/revoke', method: 'POST', body: { keyId: 'key-x' } },
        { path: '/admin/api/free', method: 'POST', body: { keyId: 'key-x' } },
        { path: '/admin/api/delete', method: 'POST', body: { keyId: 'key-x', confirm: 'key-x' } },
        { path: '/admin/api/denials', method: 'GET' },
        { path: '/admin/api/logout', method: 'POST' }
    ];

    for (const route of guarded) {
        const { response } = await call(route.path, route);
        equal(`${route.method} ${route.path} without a session`, response.status, 401);
    }

    // And with a token that is not signed by this service.
    const forged = await call('/admin/api/keys', { cookie: 'rave_session=9999999999.deadbeef' });
    equal('a forged session is refused', forged.response.status, 401);

    const empty = await call('/admin/api/keys', { cookie: 'rave_session=' });
    equal('an empty session is refused', empty.response.status, 401);
}

// A create without a session must not have written anything.
{
    await call('/admin/api/keys', { method: 'POST', body: { days: 30 } });
    equal('nothing was created without a session', env.DB.keys.size, 0);
}

// --- login ------------------------------------------------------------------

let sessionCookie = null;

{
    const wrong = await call('/admin/api/login', { method: 'POST', body: { password: 'not the password' } });
    equal('a wrong password is refused', wrong.response.status, 401);
    check('a wrong password sets no cookie', !wrong.setCookie);

    const missing = await call('/admin/api/login', { method: 'POST', body: {} });
    equal('a missing password is refused', missing.response.status, 401);

    const nonString = await call('/admin/api/login', { method: 'POST', body: { password: 12345 } });
    equal('a non-string password is refused', nonString.response.status, 401);

    const good = await call('/admin/api/login', { method: 'POST', body: { password: PASSWORD } });
    equal('the right password is accepted', good.response.status, 200);
    check('a cookie is set', typeof good.setCookie === 'string' && good.setCookie.includes('rave_session='));
    check('the cookie is HttpOnly', good.setCookie.includes('HttpOnly'));
    check('the cookie is Secure', good.setCookie.includes('Secure'));
    check('the cookie is scoped to /admin', good.setCookie.includes('Path=/admin'));

    sessionCookie = good.setCookie.split(';')[0];
}

// Native KDF/runtime errors must return a controlled unavailable response,
// not an HTML Worker exception page or a false wrong-password verdict.
{
    const descriptor = Object.getOwnPropertyDescriptor(crypto.subtle, 'deriveBits');
    Object.defineProperty(crypto.subtle, 'deriveBits', {configurable: true, value: async () => {
        throw new DOMException('Hosted iteration cap', 'NotSupportedError');
    }});
    try {
        const failed = await call('/admin/api/login', {method: 'POST', body: {password: PASSWORD}});
        equal('unsupported native KDF returns 503', failed.response.status, 503);
        check('KDF failure sets no session cookie', !failed.setCookie);
        check('KDF failure does not expose password', !JSON.stringify(failed.payload).includes(PASSWORD));
    } finally {
        if (descriptor) Object.defineProperty(crypto.subtle, 'deriveBits', descriptor);
        else delete crypto.subtle.deriveBits;
    }
}

// --- session ----------------------------------------------------------------

{
    const check1 = await call('/admin/api/session', { cookie: sessionCookie });
    equal('a valid session reports itself', check1.payload.authenticated, true);

    const none = await call('/admin/api/session');
    equal('no session reports false', none.payload.authenticated, false);

    // The login is rate limited per address, so a fresh address keeps the
    // remaining tests from being throttled by the failures above.
    const fresh = new Request('https://licenses.example/admin/api/session', {
        headers: { 'cf-connecting-ip': '198.51.100.99', cookie: sessionCookie }
    });
    const response = await worker.fetch(fresh, env, {});
    equal('the session works from another address', (await response.json()).authenticated, true);
}

// --- creating a key ---------------------------------------------------------

let created = null;

{
    const bad = await call('/admin/api/keys', { method: 'POST', cookie: sessionCookie, body: { days: 0 } });
    equal('zero days is refused', bad.response.status, 400);

    const negative = await call('/admin/api/keys', { method: 'POST', cookie: sessionCookie, body: { days: -5 } });
    equal('a negative duration is refused', negative.response.status, 400);

    const huge = await call('/admin/api/keys', { method: 'POST', cookie: sessionCookie, body: { days: 99999 } });
    equal('an absurd duration is refused', huge.response.status, 400);

    const notANumber = await call('/admin/api/keys', { method: 'POST', cookie: sessionCookie, body: { days: 'muitos' } });
    equal('a non-numeric duration is refused', notANumber.response.status, 400);

    const result = await call('/admin/api/keys', { method: 'POST', cookie: sessionCookie, body: { days: 30, tier: 'standard', note: 'amigo' } });
    equal('a valid request creates a key', result.response.status, 200);
    check('the key is shown once', result.payload.shownOnce === true);
    check('the key is in the documented alphabet', /^[A-Z2-9]{5}(-[A-Z2-9]{5}){3}$/.test(result.payload.key), result.payload.key);
    check('a key id is returned', /^key-[0-9a-f]{12}$/.test(result.payload.keyId));

    created = result.payload;

    // The list must show it, and must not show the key itself.
    const list = await call('/admin/api/keys', { cookie: sessionCookie });
    equal('the key appears in the list', list.payload.keys.length, 1);
    equal('the list names it', list.payload.keys[0].key_id, created.keyId);
    check('the list does not contain the key', !JSON.stringify(list.payload).includes(created.key), 'the key leaked into the listing');

    // A long note is truncated rather than refused, and an endpoint is still
    // created.
    const longNote = await call('/admin/api/keys', { method: 'POST', cookie: sessionCookie, body: { days: 1, note: 'x'.repeat(500) } });
    equal('a long note still creates', longNote.response.status, 200);
    check('the note was truncated', longNote.payload.note.length <= 120);
}

// --- the key the admin issues is one the validator accepts ------------------

// This is the link that matters between the two surfaces: if the admin hashed
// the key differently from the validator, every key issued from the panel would
// be reported as unknown.
{
    const validateRequest = new Request('https://licenses.example/v1/licenses/validate', {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ key: created.key, hwid: '0f1e2d3c4b5a69788796a5b4c3d2e1f0', client_version: 'admin-api-test' })
    });

    const data = await worker.fetch(validateRequest, env, {});
    const payload = await data.json();

    equal('a key created by the admin authorizes', payload.status, 'authorized');
}

// --- revoke -----------------------------------------------------------------

{
    const missing = await call('/admin/api/revoke', { method: 'POST', cookie: sessionCookie, body: {} });
    equal('a revoke without a key id is refused', missing.response.status, 400);

    const unknown = await call('/admin/api/revoke', { method: 'POST', cookie: sessionCookie, body: { keyId: 'key-doesnotexist' } });
    equal('revoking an unknown key is a 404', unknown.response.status, 404);

    const ok = await call('/admin/api/revoke', { method: 'POST', cookie: sessionCookie, body: { keyId: created.keyId } });
    equal('revoking works', ok.response.status, 200);
    equal('the revoke is reported', ok.payload.revoked, true);

    // And the validator must agree immediately. A cache here would be the whole
    // point of revocation lost.
    const validateRequest = new Request('https://licenses.example/v1/licenses/validate', {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ key: created.key, hwid: '0f1e2d3c4b5a69788796a5b4c3d2e1f0' })
    });

    const payload = await (await worker.fetch(validateRequest, env, {})).json();
    equal('a revoked key is refused by the validator', payload.status, 'invalid_key');

    // Reinstating returns it to service.
    const restore = await call('/admin/api/revoke', { method: 'POST', cookie: sessionCookie, body: { keyId: created.keyId, revoked: false } });
    equal('reinstating works', restore.response.status, 200);
    equal('the key is not revoked', restore.payload.revoked, false);
}

// --- freeing the machine ----------------------------------------------------

{
    const missing = await call('/admin/api/free', { method: 'POST', cookie: sessionCookie, body: {} });
    equal('a free without a key id is refused', missing.response.status, 400);

    // The key was activated by the validation above, so there is a machine bound.
    const ok = await call('/admin/api/free', { method: 'POST', cookie: sessionCookie, body: { keyId: created.keyId } });
    equal('freeing the machine works', ok.response.status, 200);
    equal('the freed machine is reported', ok.payload.freedMachine, '0f1e2d3c4b5a69788796a5b4c3d2e1f0');

    // Freeing again has nothing to free, which is reported rather than silently
    // succeeding.
    const again = await call('/admin/api/free', { method: 'POST', cookie: sessionCookie, body: { keyId: created.keyId } });
    equal('freeing twice reports there was nothing to free', again.response.status, 404);

    // The key must still work, on a different machine now.
    const validateRequest = new Request('https://licenses.example/v1/licenses/validate', {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ key: created.key, hwid: 'aabbccdd11223344556677889900aabb' })
    });

    const payload = await (await worker.fetch(validateRequest, env, {})).json();
    equal('a freed key binds to the new machine', payload.status, 'authorized');
}

// --- delete -----------------------------------------------------------------

// Deleting requires the confirmation field to match, so a mis-sent request
// cannot destroy a key.
{
    // Counted rather than assumed: the long-note key created earlier is still
    // here, so the size is two, not one. Asserting a literal would pin the test to
    // whatever ran before it.
    const before = env.DB.keys.size;
    check('there is a key to delete', before > 0);

    const missingConfirm = await call('/admin/api/delete', { method: 'POST', cookie: sessionCookie, body: { keyId: created.keyId } });
    equal('a delete without confirmation is refused', missingConfirm.response.status, 400);
    equal('the key still exists after a refused delete', env.DB.keys.size, before);

    const wrongConfirm = await call('/admin/api/delete', { method: 'POST', cookie: sessionCookie, body: { keyId: created.keyId, confirm: 'something else' } });
    equal('a mismatched confirmation is refused', wrongConfirm.response.status, 400);
    equal('the key still exists', env.DB.keys.size, before);

    const unknown = await call('/admin/api/delete', { method: 'POST', cookie: sessionCookie, body: { keyId: 'key-nope', confirm: 'key-nope' } });
    equal('deleting an unknown key is a 404', unknown.response.status, 404);

    const ok = await call('/admin/api/delete', { method: 'POST', cookie: sessionCookie, body: { keyId: created.keyId, confirm: created.keyId } });
    equal('a confirmed delete works', ok.response.status, 200);
    equal('one key was removed', env.DB.keys.size, before - 1);
    equal('its activation is gone too', env.DB.activations.size, 0);

    // The key must no longer authorize.
    const validateRequest = new Request('https://licenses.example/v1/licenses/validate', {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ key: created.key, hwid: 'aabbccdd11223344556677889900aabb' })
    });
    const payload = await (await worker.fetch(validateRequest, env, {})).json();
    equal('a deleted key no longer authorizes', payload.status, 'invalid_key');
}

// --- the public endpoint is unchanged ---------------------------------------

{
    const wrongMethod = await worker.fetch(new Request('https://licenses.example/v1/licenses/validate', { method: 'GET' }), env, {});
    equal('the validator still refuses GET', wrongMethod.status, 404);

    const unknownPath = await worker.fetch(new Request('https://licenses.example/v1/other', { method: 'POST' }), env, {});
    equal('an unknown path is still 404', unknownPath.status, 404);

    // An admin route that does not exist must be a 404 behind the session, not a
    // 401, so the shape of the surface is not revealed to someone probing without
    // a session.
    const noSession = await worker.fetch(new Request('https://licenses.example/admin/api/nothing'), env, {});
    equal('an unknown admin route without a session is 401', noSession.status, 401);

    const withSession = await call('/admin/api/nothing', { cookie: sessionCookie });
    equal('an unknown admin route with a session is 404', withSession.response.status, 404);
}

// --- the panel itself -------------------------------------------------------

{
    const response = await worker.fetch(new Request('https://licenses.example/admin'), env, {});
    const html = await response.text();

    equal('the panel is served', response.status, 200);
    check('it is html', response.headers.get('content-type').includes('text/html'));
    check('it is not framed', response.headers.get('x-frame-options') === 'DENY');
    check('it has a content security policy', (response.headers.get('content-security-policy') ?? '').includes("default-src 'none'"));
    check('it does not embed a password', !html.includes(PASSWORD));
    check('it is not indexed', html.includes('noindex'));

    // The panel calls the routes that exist. A typo here would show as a silent
    // failure in the browser, which is the hardest kind to notice.
    for (const route of ['login', 'session', 'keys', 'revoke', 'free']) {
        check(`the panel calls ${route}`, html.includes(`'${route}'`) || html.includes(`'${route}?`), `no reference to ${route}`);
    }
}

// --- logout -----------------------------------------------------------------

{
    const out = await call('/admin/api/logout', { method: 'POST', cookie: sessionCookie });
    equal('logout succeeds', out.response.status, 200);
    check('the cookie is cleared', out.setCookie.includes('Max-Age=0'));
}

// --- unconfigured -----------------------------------------------------------

// A deployment that forgot the secrets must close the surface, not open it.
{
    const broken = { DB: createFakeDb(), ADMIN_PASSWORD_HASH: undefined, SESSION_SECRET: undefined };

    const login = await worker.fetch(adminRequest('/admin/api/login', { method: 'POST', body: { password: 'anything' } }), broken, {});
    equal('login without a configured password is 503', login.status, 503);

    const list = await worker.fetch(adminRequest('/admin/api/keys', { cookie: 'rave_session=1.2' }), broken, {});
    equal('the list without a signing key is 401', list.status, 401);

    // And with DB missing entirely.
    const noDb = await worker.fetch(adminRequest('/admin/api/keys', { cookie: sessionCookie }), { ADMIN_PASSWORD_HASH: HASH, SESSION_SECRET: env.SESSION_SECRET }, {});
    equal('without a database the panel is 503', noDb.status, 503);
}

console.log(failures === 0
    ? `PASS: ${checks} checks -- route guarding, login, session, create, revoke, free, delete, panel, unconfigured`
    : `FAILED: ${failures} of ${checks} checks`);

process.exit(failures === 0 ? 0 : 1);
