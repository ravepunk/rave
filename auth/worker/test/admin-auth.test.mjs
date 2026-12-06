/**
 * Tests the admin authentication.
 *
 * These are the parts that decide whether a stranger can issue themselves a
 * licence, which makes them the most important code in the service to get right
 * and the easiest to get subtly wrong. Everything here runs without a network.
 *
 *   node auth/worker/test/admin-auth.test.mjs
 */

import {
    verifyPassword,
    hashPassword,
    issueSession,
    verifySession,
    checkLoginLimit,
    clearLoginLimit,
    limits
} from '../src/auth.js';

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

// --- password ---------------------------------------------------------------

const stored = await hashPassword('correct horse battery staple', 1000);  // low iterations: this is a test

check('stored form has four parts', stored.split('$').length === 4, stored);
check('stored form names the algorithm', stored.startsWith('pbkdf2$'));
check('stored form is not the password', !stored.includes('correct horse'));

check('the right password verifies', await verifyPassword('correct horse battery staple', stored));
check('a wrong password does not', !(await verifyPassword('wrong', stored)));
check('a prefix does not', !(await verifyPassword('correct horse battery stapl', stored)));
check('a suffix does not', !(await verifyPassword('correct horse battery staple!', stored)));
check('empty does not', !(await verifyPassword('', stored)));
check('case matters', !(await verifyPassword('Correct Horse Battery Staple', stored)));

// Emulate the hosted platform cap: the default generator and verifier must
// never ask WebCrypto for the unsupported 210000-iteration operation.
{
    const original = crypto.subtle.deriveBits.bind(crypto.subtle);
    const descriptor = Object.getOwnPropertyDescriptor(crypto.subtle, 'deriveBits');
    let calls = 0;
    Object.defineProperty(crypto.subtle, 'deriveBits', {configurable: true, value: async (params, ...args) => {
        calls++;
        if (params.iterations > 100000) throw new DOMException('Hosted iteration cap', 'NotSupportedError');
        return original(params, ...args);
    }});
    try {
        const compatible = await hashPassword('runtime-cap-fixture');
        check('default hash uses hosted-supported iteration count', compatible.startsWith('pbkdf2$100000$'));
        check('supported hash verifies with hosted cap', await verifyPassword('runtime-cap-fixture', compatible));
        check('supported hash rejects wrong password', !await verifyPassword('wrong-fixture', compatible));
        check('native PBKDF2 was exercised', calls === 3);
    } finally {
        if (descriptor) Object.defineProperty(crypto.subtle, 'deriveBits', descriptor);
        else delete crypto.subtle.deriveBits;
    }
}

// Two hashes of the same password differ, because the salt differs. Without a
// salt, two administrators with the same password would share a hash and a
// precomputed table would work against both.
const second = await hashPassword('correct horse battery staple', 1000);
check('the salt makes each hash unique', stored !== second);
check('both still verify', await verifyPassword('correct horse battery staple', second));

// Malformed stored values must be refused rather than throwing or, worse,
// matching. A truncated secret in the environment is a plausible mistake.
{
    const bad = [
        '', 'pbkdf2$1000$abcd', 'pbkdf2$1000$abcd$', 'pbkdf2$notanumber$abcd$ef',
        'pbkdf2$1000$zz$ef', 'pbkdf2$10$abcd$ef', 'pbkdf2$99999999$abcd$ef',
        'bcrypt$1000$abcd$ef', 'pbkdf2$1000$abcd$ef$extra'
    ];

    for (const value of bad) {
        const accepted = await verifyPassword('correct horse battery staple', value);
        check(`malformed stored value refused: ${value.slice(0, 24)}`, !accepted);
    }

    check('non-string password refused', !(await verifyPassword(null, stored)));
    check('non-string stored refused', !(await verifyPassword('x', null)));
}

// --- session ----------------------------------------------------------------

const SECRET = 'a-test-signing-key-that-is-long-enough-to-be-plausible';
const now = 1_700_000_000;

{
    const { token, expiresAt } = await issueSession(SECRET, now);

    equal('expiry is the ttl ahead', expiresAt, now + limits.sessionTtlSeconds);
    check('token has two parts', token.split('.').length === 2);

    check('a fresh token verifies', await verifySession(token, SECRET, now));
    check('it still verifies just before expiry', await verifySession(token, SECRET, expiresAt - 1));
    check('it does not verify at expiry', !(await verifySession(token, SECRET, expiresAt)));
    check('it does not verify after expiry', !(await verifySession(token, SECRET, expiresAt + 1)));

    check('a different secret rejects it', !(await verifySession(token, SECRET + 'x', now)));
    check('an empty secret rejects it', !(await verifySession(token, '', now)));

    // The signature is what matters. Changing the expiry without re-signing must
    // fail, or a user could extend their own session indefinitely.
    const [expiry, signature] = token.split('.');
    const extended = `${Number(expiry) + 86400}.${signature}`;
    check('an extended expiry without a new signature fails', !(await verifySession(extended, SECRET, now)));

    check('a tampered signature fails', !(await verifySession(`${expiry}.${signature.slice(0, -1)}x`, SECRET, now)));
    check('truncated token fails', !(await verifySession(expiry, SECRET, now)));
    check('empty token fails', !(await verifySession('', SECRET, now)));
    check('null token fails', !(await verifySession(null, SECRET, now)));
    check('non-numeric expiry fails', !(await verifySession(`abc.${signature}`, SECRET, now)));
}

// Two sessions issued at the same second are identical, which is correct: the
// token carries no per-session state, so there is nothing to make them differ.
{
    const a = await issueSession(SECRET, now);
    const b = await issueSession(SECRET, now);
    equal('the same inputs give the same token', a.token, b.token);

    const later = await issueSession(SECRET, now + 1);
    check('a different second gives a different token', a.token !== later.token);
}

// --- login rate limit -------------------------------------------------------

const ATTEMPTS = limits.loginMaxAttempts;

function fakeDb() {
    const rows = new Map();
    let failNext = false;

    return {
        rows,
        failNext() { failNext = true; },
        prepare(sql) {
            const normalized = sql.replace(/\s+/g, ' ').trim();
            return {
                _p: [],
                bind(...p) { this._p = p; return this; },
                async run() {
                    if (failNext) { failNext = false; throw new Error('database unavailable'); }
                    const [address, windowStart, firstSeen, lastSeen] = this._p;

                    if (normalized.startsWith('INSERT INTO login_attempts')) {
                        const key = `${address}|${windowStart}`;
                        const row = rows.get(key);
                        if (row) { row.attempts++; row.last_seen = lastSeen; }
                        else rows.set(key, { address, window_start: windowStart, attempts: 1, first_seen: firstSeen, last_seen: lastSeen });
                        return { success: true };
                    }

                    if (normalized.startsWith('DELETE FROM login_attempts')) {
                        rows.delete(`${this._p[0]}|${this._p[1]}`);
                        return { success: true };
                    }

                    throw new Error(`unhandled run: ${normalized}`);
                },
                async first() {
                    const row = rows.get(`${this._p[0]}|${this._p[1]}`);
                    return row ? { attempts: row.attempts } : null;
                }
            };
        }
    };
}

{
    const db = fakeDb();
    const address = '203.0.113.7';

    // Attempts up to the limit are allowed, the one after is not.
    for (let i = 1; i <= ATTEMPTS; i++) {
        const result = await checkLoginLimit(db, address);
        check(`attempt ${i} of ${ATTEMPTS} is allowed`, result.allowed, `attempts=${result.attempts}`);
    }

    const blocked = await checkLoginLimit(db, address);
    check('the attempt past the limit is refused', !blocked.allowed);

    // A different address is unaffected, which is the point of counting per
    // address rather than globally.
    const other = await checkLoginLimit(db, '198.51.100.4');
    check('another address is not affected', other.allowed);

    // A successful login clears the counter so a later typo does not inherit it.
    await clearLoginLimit(db, address);
    const afterClear = await checkLoginLimit(db, address);
    check('clearing the counter resets it', afterClear.allowed && afterClear.attempts === 1);

    // The window moves, so the limit does not lock someone out forever.
    const nextWindow = (Math.floor(now / limits.loginWindowSeconds) + 1) * limits.loginWindowSeconds * 1000;
    const fresh = await checkLoginLimit(db, address, nextWindow);
    check('a new window starts fresh', fresh.allowed && fresh.attempts === 1);
}

// A broken limiter must refuse rather than wave the login through. The failure
// direction matters: counting is what protects the password.
{
    const db = fakeDb();
    db.failNext();
    const result = await checkLoginLimit(db, '203.0.113.9');
    check('a failed limit check refuses the login', !result.allowed);
}

console.log(failures === 0
    ? `PASS: ${checks} checks -- password verification, session signing, expiry, tampering, login rate limit`
    : `FAILED: ${failures} of ${checks} checks`);

process.exit(failures === 0 ? 0 : 1);
