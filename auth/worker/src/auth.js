/**
 * Authentication for the administration surface.
 *
 * The license validator is public on purpose: a client has to reach it without
 * credentials beyond the key itself. The admin endpoints are the opposite, and
 * this module is what keeps them from being the weakest part of the system.
 *
 * The design, and why each choice was made:
 *
 *   The password is stored as a PBKDF2 hash in a Worker secret, never in the
 *   repository and never in wrangler.toml. A secret is set with
 *   `wrangler secret put` and is not readable back out, so a leaked repository
 *   does not leak the password.
 *
 *   PBKDF2 with a high iteration count, unlike the key hashing in the validator.
 *   License keys are high-entropy random strings, so a fast hash is correct for
 *   them; a password is chosen by a human and needs a slow one. Using the same
 *   hash for both would be the mistake.
 *
 *   A session is a signed token rather than a stored session id. D1 is the only
 *   storage available and a table of live sessions would grow without bound and
 *   need cleanup jobs. An HMAC over an expiry is stateless and cannot be forged
 *   without the signing key.
 *
 *   Login is rate limited per client address. Without it the password is
 *   attackable at whatever rate the network allows, and a slow hash only helps
 *   if the attacker is forced to wait between guesses.
 *
 *   Every failure is the same failure to the client. Telling an attacker whether
 *   the password was wrong or the account was locked is a small gift.
 */

const SESSION_TTL_SECONDS = 12 * 60 * 60;      // half a day
const PBKDF2_ITERATIONS = 100000;              // Hosted Worker PBKDF2 cap confirmed in production; not the OWASP recommendation.
const LOGIN_WINDOW_SECONDS = 15 * 60;
const LOGIN_MAX_ATTEMPTS = 8;

// --- password ---------------------------------------------------------------

function toHex(buffer) {
    return [...new Uint8Array(buffer)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

function fromHex(hex) {
    if (typeof hex !== 'string' || hex.length % 2 !== 0 || !/^[0-9a-f]+$/i.test(hex)) throw new Error('Invalid hex');
    const bytes = new Uint8Array(hex.length / 2);
    for (let i = 0; i < bytes.length; i++) bytes[i] = Number.parseInt(hex.substr(i * 2, 2), 16);
    return bytes;
}

async function pbkdf2(password, salt, iterations) {
    const material = await crypto.subtle.importKey('raw', new TextEncoder().encode(password), 'PBKDF2', false, ['deriveBits']);

    return crypto.subtle.deriveBits(
        { name: 'PBKDF2', salt, iterations, hash: 'SHA-256' },
        material,
        256
    );
}

/**
 * Verifies a password against the stored value.
 *
 * The stored format is `pbkdf2$<iterations>$<salt hex>$<hash hex>`, so the
 * iteration count travels with the hash and can be raised later without
 * invalidating the existing password.
 */
export async function verifyPassword(password, stored) {
    if (typeof password !== 'string' || typeof stored !== 'string') return false;

    const parts = stored.split('$');
    if (parts.length !== 4 || parts[0] !== 'pbkdf2') return false;

    if (!/^[0-9]+$/.test(parts[1])) return false;
    const iterations = Number(parts[1]);
    if (!Number.isFinite(iterations) || iterations < 1000 || iterations > 5000000) return false;

    let salt;
    let expected;

    try {
        salt = fromHex(parts[2]);
        expected = fromHex(parts[3]);
    } catch {
        return false;
    }

    if (salt.length === 0 || expected.length === 0) return false;

    const actual = new Uint8Array(await pbkdf2(password, salt, iterations));

    if (actual.length !== expected.length) return false;

    // Compared byte by byte without an early return. A comparison that stops at
    // the first difference leaks how much of the hash was correct through timing,
    // which for a hash is a way to recover it a byte at a time.
    let difference = 0;
    for (let i = 0; i < actual.length; i++) difference |= actual[i] ^ expected[i];

    return difference === 0;
}

/** Builds the stored form. Used by the local hashing tool, not by the Worker. */
export async function hashPassword(password, iterations = PBKDF2_ITERATIONS) {
    const salt = crypto.getRandomValues(new Uint8Array(16));
    const derived = new Uint8Array(await pbkdf2(password, salt, iterations));
    return `pbkdf2$${iterations}$${toHex(salt)}$${toHex(derived)}`;
}

// --- session ----------------------------------------------------------------

function base64url(bytes) {
    return btoa(String.fromCharCode(...new Uint8Array(bytes)))
        .replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
}

async function sign(value, key) {
    // An empty key cannot be imported by the platform, which throws rather than
    // returning a failure. Refusing here means a missing or empty secret reads as
    // "no session" instead of crashing the request -- a Worker that throws on
    // every request is harder to diagnose than one that refuses cleanly.
    if (typeof key !== 'string' || key.length === 0) return null;

    const material = await crypto.subtle.importKey('raw', new TextEncoder().encode(key), { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
    return base64url(await crypto.subtle.sign('HMAC', material, new TextEncoder().encode(value)));
}

/**
 * Issues a session token: `<expiry>.<signature>`.
 *
 * Nothing secret is placed in the token. It carries only when it stops being
 * valid, and the signature is what makes that claim trustworthy. Storing a user
 * name or a role in it would be fine too, but there is one administrator, so
 * there is nothing to store.
 */
export async function issueSession(secret, nowSeconds = Math.floor(Date.now() / 1000)) {
    const expiry = nowSeconds + SESSION_TTL_SECONDS;
    const signature = await sign(String(expiry), secret);

    if (!signature) return null;

    return { token: `${expiry}.${signature}`, expiresAt: expiry };
}

export async function verifySession(token, secret, nowSeconds = Math.floor(Date.now() / 1000)) {
    if (typeof token !== 'string') return false;

    const dot = token.indexOf('.');
    if (dot <= 0) return false;

    const expiryText = token.slice(0, dot);
    const signature = token.slice(dot + 1);

    const expiry = Number.parseInt(expiryText, 10);
    if (!Number.isFinite(expiry)) return false;

    const expected = await sign(expiryText, secret);

    // A null here means the signing key is absent or unusable, which is not a
    // verdict about the token. Refusing is the only safe reading.
    if (!expected) return false;

    if (signature.length !== expected.length) return false;

    let difference = 0;
    for (let i = 0; i < signature.length; i++) difference |= signature.charCodeAt(i) ^ expected.charCodeAt(i);

    if (difference !== 0) return false;

    // Checked after the signature, so an unsigned token cannot be used to probe
    // the clock or to distinguish an expired session from a forged one.
    return expiry > nowSeconds;
}

// --- login rate limit -------------------------------------------------------

/**
 * Records an attempt and reports whether the limit has been reached.
 *
 * Kept in D1 so the count survives a Worker restart and is shared across the
 * edge, which an in-memory counter would not be. The row is keyed by address and
 * window, so the table stays small: one row per address per fifteen minutes.
 */
export async function checkLoginLimit(db, address, nowMs = Date.now()) {
    const windowStart = Math.floor(nowMs / 1000 / LOGIN_WINDOW_SECONDS) * LOGIN_WINDOW_SECONDS;
    const now = new Date(nowMs).toISOString();

    try {
        await db.prepare(
            `INSERT INTO login_attempts (address, window_start, attempts, first_seen, last_seen)
             VALUES (?, ?, 1, ?, ?)
             ON CONFLICT(address, window_start) DO UPDATE SET
                attempts = attempts + 1,
                last_seen = excluded.last_seen`
        ).bind(address, windowStart, now, now).run();

        const row = await db.prepare(
            'SELECT attempts FROM login_attempts WHERE address = ? AND window_start = ?'
        ).bind(address, windowStart).first();

        const attempts = row?.attempts ?? 1;

        return {
            allowed: attempts <= LOGIN_MAX_ATTEMPTS,
            attempts,
            remaining: Math.max(0, LOGIN_MAX_ATTEMPTS - attempts),
            windowStart
        };
    } catch (error) {
        // A failure to count must not become a failure to protect. Refusing the
        // login is the safe direction when the limiter is broken: the cost is
        // that a legitimate login during a database problem has to be retried.
        console.error('login limit check failed', error);
        return { allowed: false, attempts: -1, remaining: 0, windowStart };
    }
}

/** Clears the counter after a successful login, so a later typo starts fresh. */
export async function clearLoginLimit(db, address, nowMs = Date.now()) {
    const windowStart = Math.floor(nowMs / 1000 / LOGIN_WINDOW_SECONDS) * LOGIN_WINDOW_SECONDS;

    try {
        await db.prepare('DELETE FROM login_attempts WHERE address = ? AND window_start = ?').bind(address, windowStart).run();
    } catch (error) {
        console.warn('login limit clear failed', error);
    }
}

export const limits = {
    sessionTtlSeconds: SESSION_TTL_SECONDS,
    loginWindowSeconds: LOGIN_WINDOW_SECONDS,
    loginMaxAttempts: LOGIN_MAX_ATTEMPTS,
    pbkdf2Iterations: PBKDF2_ITERATIONS
};
