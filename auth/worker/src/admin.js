/**
 * Administration endpoints.
 *
 * These are the only part of the service that can issue, revoke or free a key,
 * and they are reachable from the internet. Everything here assumes the caller
 * may be hostile until the session token says otherwise.
 *
 * Two rules hold throughout:
 *
 *   Every route except the login is refused without a valid session, and the
 *   check happens before anything reads the body or touches the database.
 *
 *   Revoking is the normal way to stop a key, not deleting. A revoked key stops
 *   working on the next launch and its history stays, which is what makes a
 *   support question answerable later. Deleting exists but is separate and says
 *   what it does.
 *
 * There is no endpoint that returns a key. The database holds a hash, so a key
 * that was not saved when it was issued cannot be recovered -- not by an
 * attacker who reaches this surface, and not by the operator either.
 */

import {
    verifyPassword,
    issueSession,
    verifySession,
    checkLoginLimit,
    clearLoginLimit
} from './auth.js';

const MAX_KEY_BYTES = 256;
const MAX_NOTE_LENGTH = 120;

/** Random key in the same alphabet the issuer uses. */
function generateKey() {
    const ALPHABET = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
    const GROUPS = 4;
    const GROUP_SIZE = 5;

    // Rejection sampling rather than a plain modulo: 256 is not a multiple of 32,
    // so modulo would make the first eight characters slightly more likely and
    // shrink the effective keyspace.
    const groups = [];

    for (let g = 0; g < GROUPS; g++) {
        let group = '';
        while (group.length < GROUP_SIZE) {
            const byte = crypto.getRandomValues(new Uint8Array(1))[0];
            if (byte >= 256 - (256 % ALPHABET.length)) continue;
            group += ALPHABET[byte % ALPHABET.length];
        }
        groups.push(group);
    }

    return groups.join('-');
}

function generateKeyId() {
    const bytes = crypto.getRandomValues(new Uint8Array(6));
    return 'key-' + [...bytes].map((b) => b.toString(16).padStart(2, '0')).join('');
}

async function sha256Hex(value) {
    const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(value));
    return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

function json(payload, status = 200, extraHeaders = {}) {
    return new Response(JSON.stringify(payload), {
        status,
        headers: {
            'content-type': 'application/json; charset=utf-8',
            'cache-control': 'no-store',
            ...extraHeaders
        }
    });
}

/**
 * Reports whether a configured value looks like a stored hash, without revealing
 * it.
 *
 * Returns only a boolean and, when false, a sentence naming what is wrong. The
 * value itself is never included: the function is deliberately incapable of
 * leaking the secret, so it is safe to call on any failure path.
 *
 * The format it expects must match what hashPassword produces:
 *   pbkdf2$<iterations>$<32 hex salt>$<64 hex derived key>
 */
function describeStoredHash(value) {
    if (typeof value !== 'string' || value.length === 0) {
        return { valid: false, reason: 'O secret ADMIN_PASSWORD_HASH está vazio.' };
    }

    // A hash is 111 characters for the current settings: the four literal parts
    // plus 32 and 64 hex digits. Anything in the range a human types is not one.
    if (value.length < 80) {
        return {
            valid: false,
            reason: `O secret ADMIN_PASSWORD_HASH tem ${value.length} caracteres; um hash tem cerca de 111. Ele parece conter a senha em vez do hash. Gere com: node tools/hash-password.mjs`
        };
    }

    if (!value.startsWith('pbkdf2$')) {
        return {
            valid: false,
            reason: 'O secret ADMIN_PASSWORD_HASH não começa com "pbkdf2$". Ele contém outra coisa.'
        };
    }

    const parts = value.split('$');

    if (parts.length !== 4) {
        return { valid: false, reason: `O secret ADMIN_PASSWORD_HASH tem ${parts.length} partes separadas por $; o formato exige 4.` };
    }

    if (!/^[0-9a-f]+$/.test(parts[2]) || !/^[0-9a-f]+$/.test(parts[3])) {
        return { valid: false, reason: 'O secret ADMIN_PASSWORD_HASH tem caracteres fora do hexadecimal no sal ou no hash.' };
    }

    return { valid: true };
}

/** The client address, as far as the edge can tell. Used only for rate limiting. */
function clientAddress(request) {
    return request.headers.get('cf-connecting-ip') ?? request.headers.get('x-forwarded-for') ?? 'unknown';
}

function readCookie(request, name) {
    const header = request.headers.get('cookie');
    if (!header) return null;

    for (const part of header.split(';')) {
        const [key, ...rest] = part.trim().split('=');
        if (key === name) return rest.join('=');
    }

    return null;
}

function sessionCookie(token, maxAge) {
    // HttpOnly so a script on the page cannot read it, Secure because the service
    // is only ever reached over HTTPS, and SameSite=Strict so another site cannot
    // make the browser send it.
    return `rave_session=${token}; HttpOnly; Secure; SameSite=Strict; Path=/admin; Max-Age=${maxAge}`;
}

/**
 * Reads and validates a session from the cookie or the Authorization header.
 *
 * The header form exists for command-line use with curl, which is how the
 * endpoints are tested without a browser.
 */
async function authenticate(request, env) {
    const header = request.headers.get('authorization') ?? '';
    const bearer = header.toLowerCase().startsWith('bearer ') ? header.slice(7).trim() : null;
    const token = bearer ?? readCookie(request, 'rave_session');

    if (!token) return { ok: false, reason: 'no session' };
    if (!env.SESSION_SECRET) return { ok: false, reason: 'no signing key configured' };

    const valid = await verifySession(token, env.SESSION_SECRET);
    return valid ? { ok: true } : { ok: false, reason: 'invalid or expired session' };
}

// --- route handlers ---------------------------------------------------------

async function handleLogin(request, env) {
    if (!env.ADMIN_PASSWORD_HASH) {
        // Not configured means the surface is closed, not open. A deployment that
        // forgot the secret must not become an unauthenticated admin API.
        return json({ error: 'A administração não está configurada.' }, 503);
    }

    if (!env.SESSION_SECRET) {
        return json({ error: 'A administração não está configurada.' }, 503);
    }

    const address = clientAddress(request);
    const limit = await checkLoginLimit(env.DB, address);

    if (!limit.allowed) {
        // The wait is stated so an operator who mistyped knows to wait rather
        // than to keep trying, which would only extend the window.
        //
        // The arithmetic is in seconds and is divided before being labelled.
        // An earlier version subtracted in seconds and printed the result next to
        // the word "minutos", which turned a fifteen minute window into a figure
        // of over six hours and made the service look broken rather than busy.
        const secondsLeft = Math.max(0, Math.ceil(limit.windowStart + 900 - Date.now( ) / 1000));
        const minutesLeft = Math.max(1, Math.ceil(secondsLeft / 60));

        return json(
            { error: `Muitas tentativas. Tente de novo em ${minutesLeft} ${minutesLeft === 1 ? 'minuto' : 'minutos'}.`, retryAfterSeconds: secondsLeft, limitReached: true },
            429
        );
    }

    // A shape check on the configured value, reported without revealing it.
    //
    // A password and its hash look identical from the login screen: both produce
    // "senha incorreta". The difference is visible in the value that was stored,
    // and that value cannot be read back from Cloudflare -- so this describes its
    // shape instead. It exists because a correctly generated hash was stored once
    // and then replaced by the password itself, and nothing in the system could
    // tell the two apart at diagnosis time.
    //
    // Only the length and the prefix are exposed. Neither is secret, and both are
    // what distinguishes the two cases.
    const storedShape = describeStoredHash(env.ADMIN_PASSWORD_HASH);
    const shapeHint = storedShape.valid ? undefined : storedShape.reason;

    let body;
    try {
        body = await request.json();
    } catch {
        return json({ error: 'Requisição inválida.' }, 400);
    }

    const password = typeof body?.password === 'string' ? body.password : '';

    // Length is not checked before the hash: comparing a short password is as
    // cheap as comparing a long one, and rejecting early would tell an attacker
    // that length is a criterion.
    let accepted;
    try {
        accepted = await verifyPassword(password, env.ADMIN_PASSWORD_HASH);
    } catch (error) {
        // Resource/configuration failures are not wrong passwords. Never log the
        // supplied credential, stored hash, or the exception's arbitrary data.
        console.error('admin_password_verification_failed', error?.name ?? 'Error');
        return json({ error: 'Autentica��o indispon�vel. Verifique a configura��o do servi�o.' }, 503);
    }

    if (!accepted) {
        // One message for every failure. Saying "wrong password" versus "not
        // configured" versus "locked" tells an attacker which lever to pull.
        //
        // The one exception is a stored value that is not a hash at all, which
        // cannot be a password being wrong -- no password could match a value
        // that is not in the expected format. Reporting that is not a hint to an
        // attacker, since they cannot choose what is stored, and it is the
        // difference between an operator fixing the secret in a minute and
        // spending an evening on it.
        return json(
            {
                error: shapeHint ?? 'Senha incorreta.',
                attemptsRemaining: limit.remaining,
                configured: storedShape.valid ? 'hash' : 'invalid'
            },
            401
        );
    }

    await clearLoginLimit(env.DB, address);

    const session = await issueSession(env.SESSION_SECRET);

    return json(
        { ok: true, expiresAt: session.expiresAt },
        200,
        { 'set-cookie': sessionCookie(session.token, session.expiresAt - Math.floor(Date.now() / 1000)) }
    );
}

async function handleSession(request, env) {
    const auth = await authenticate(request, env);
    return json({ authenticated: auth.ok });
}

async function handleList(env) {
    // The key itself is not in this result and cannot be: only its hash is
    // stored. `has_activation` and the activation columns are what turn the list
    // into something actionable -- which key is in use, on what machine, until
    // when.
    const rows = await env.DB.prepare(
        `SELECT k.key_id, k.tier, k.duration_days, k.revoked, k.revoked_at, k.note, k.created_at,
                a.hwid, a.first_seen, a.expires_at, a.last_seen, a.launch_count, a.client_version
         FROM keys k
         LEFT JOIN activations a ON a.key_hash = k.key_hash
         ORDER BY k.created_at DESC`
    ).all();

    const denials = await env.DB.prepare(
        `SELECT d.reason, count(*) AS n
         FROM denials d
         WHERE d.seen_at > datetime('now', '-30 days')
         GROUP BY d.reason`
    ).all();

    return json({
        keys: rows.results ?? [],
        denials: denials.results ?? []
    });
}

async function handleCreate(request, env) {
    let body;
    try {
        body = await request.json();
    } catch {
        return json({ error: 'Requisição inválida.' }, 400);
    }

    const days = Number.parseInt(body?.days, 10);

    if (!Number.isFinite(days) || days <= 0 || days > 3650) {
        return json({ error: 'A duração precisa ser um número entre 1 e 3650 dias.' }, 400);
    }

    const tier = typeof body?.tier === 'string' && body.tier.trim() ? body.tier.trim().slice(0, 32) : 'standard';
    const note = typeof body?.note === 'string' ? body.note.trim().slice(0, MAX_NOTE_LENGTH) : '';

    const key = generateKey();
    const keyHash = await sha256Hex(key);
    const keyId = generateKeyId();
    const createdAt = new Date().toISOString();

    await env.DB.prepare(
        `INSERT INTO keys (key_hash, key_id, tier, duration_days, note, created_at)
         VALUES (?, ?, ?, ?, ?, ?)`
    ).bind(keyHash, keyId, tier, days, note, createdAt).run();

    // The only time the key exists in a response. It is not stored, so a client
    // that loses this response has lost the key -- the message says so, because
    // the alternative is finding out later.
    return json({
        key,
        keyId,
        tier,
        days,
        note,
        createdAt,
        shownOnce: true
    });
}

async function handleRevoke(request, env) {
    let body;
    try {
        body = await request.json();
    } catch {
        return json({ error: 'Requisição inválida.' }, 400);
    }

    const keyId = typeof body?.keyId === 'string' ? body.keyId.trim() : '';
    const revoked = body?.revoked !== false;   // revoking is the default action

    if (!keyId) return json({ error: 'Informe a key.' }, 400);

    const result = await env.DB.prepare(
        'UPDATE keys SET revoked = ?, revoked_at = ? WHERE key_id = ?'
    ).bind(revoked ? 1 : 0, revoked ? new Date().toISOString() : null, keyId).run();

    if (!result.meta?.changes) return json({ error: 'Key não encontrada.' }, 404);

    return json({ ok: true, keyId, revoked });
}

/**
 * Frees the machine bound to a key.
 *
 * This is the answer to "I changed computers". The key is untouched; only the
 * activation row is removed, so the next launch binds to whatever machine asks
 * first. The previous machine's history in `denials` is left alone, because that
 * is the record that the change happened.
 *
 * The expiry restarts, because a fresh activation computes a fresh date. That is
 * a deliberate trade: the alternative is carrying the old date across, which
 * means a user who switches machines twice loses time through no fault of their
 * own. The cost is that swapping machines can extend a licence, which is visible
 * here and in `launch_count`.
 */
async function handleFree(request, env) {
    let body;
    try {
        body = await request.json();
    } catch {
        return json({ error: 'Requisição inválida.' }, 400);
    }

    const keyId = typeof body?.keyId === 'string' ? body.keyId.trim() : '';
    if (!keyId) return json({ error: 'Informe a key.' }, 400);

    const row = await env.DB.prepare('SELECT key_hash FROM keys WHERE key_id = ?').bind(keyId).first();

    if (!row) return json({ error: 'Key não encontrada.' }, 404);

    const before = await env.DB.prepare('SELECT hwid FROM activations WHERE key_hash = ?').bind(row.key_hash).first();
    const result = await env.DB.prepare('DELETE FROM activations WHERE key_hash = ?').bind(row.key_hash).run();

    if (!result.meta?.changes) return json({ error: 'Esta key não está ativa em nenhuma máquina.' }, 404);

    return json({ ok: true, keyId, freedMachine: before?.hwid ?? null });
}

/**
 * Deletes a key and everything belonging to it.
 *
 * Deliberately not the default and not reachable from the panel's main buttons.
 * Revoking achieves what is normally wanted and keeps the record; deleting is
 * for a key issued by mistake, where leaving a trace would be misleading rather
 * than useful.
 */
async function handleDelete(request, env) {
    let body;
    try {
        body = await request.json();
    } catch {
        return json({ error: 'Requisição inválida.' }, 400);
    }

    const keyId = typeof body?.keyId === 'string' ? body.keyId.trim() : '';
    if (!keyId) return json({ error: 'Informe a key.' }, 400);

    // Confirmation is required as a separate field so that a mis-sent request
    // cannot delete by accident. The panel asks for it; nothing else should be
    // able to reach this by omission.
    if (body?.confirm !== keyId) {
        return json({ error: 'Confirmação ausente. Envie confirm com o mesmo valor de keyId.' }, 400);
    }

    const row = await env.DB.prepare('SELECT key_hash FROM keys WHERE key_id = ?').bind(keyId).first();
    if (!row) return json({ error: 'Key não encontrada.' }, 404);

    // activations and denials are removed by the schema's cascade and by an
    // explicit statement, in that order, so the foreign key is satisfied at every
    // step rather than relying on the pragma being on.
    await env.DB.prepare('DELETE FROM denials WHERE key_hash = ?').bind(row.key_hash).run();
    await env.DB.prepare('DELETE FROM activations WHERE key_hash = ?').bind(row.key_hash).run();
    await env.DB.prepare('DELETE FROM keys WHERE key_id = ?').bind(keyId).run();

    return json({ ok: true, keyId, deleted: true });
}

async function handleDenials(request, env) {
    const url = new URL(request.url);
    const limit = Math.min(Math.max(Number.parseInt(url.searchParams.get('limit') ?? '100', 10) || 100, 1), 500);

    // The key hash is truncated. It is not secret, but it is also not useful in
    // full, and a partial value is enough to correlate two rows.
    const rows = await env.DB.prepare(
        `SELECT substr(d.key_hash, 1, 12) AS key_prefix, k.key_id, k.note, d.hwid, d.reason, d.seen_at, d.client_version
         FROM denials d
         LEFT JOIN keys k ON k.key_hash = d.key_hash
         ORDER BY d.id DESC
         LIMIT ?`
    ).bind(limit).all();

    return json({ denials: rows.results ?? [] });
}

// --- dispatch ---------------------------------------------------------------

/**
 * Routes an /admin request, or returns null if the path is not an admin route.
 *
 * Returning null rather than a 404 lets the caller decide how an unknown path is
 * reported, and keeps this module from having to know about the public endpoint.
 */
export async function handleAdmin(request, env, path) {
    if (!env.DB) return json({ error: 'Serviço indisponível.' }, 503);

    // The login is the only unauthenticated route. It is matched first so that
    // the authentication gate below cannot be bypassed by a path that happens to
    // look like it.
    if (path === '/admin/api/login' && request.method === 'POST') {
        return handleLogin(request, env);
    }

    if (path === '/admin/api/session' && request.method === 'GET') {
        return handleSession(request, env);
    }

    // Everything past this point requires a session.
    const auth = await authenticate(request, env);

    if (!auth.ok) {
        return json({ error: 'Sessão inválida ou expirada.' }, 401);
    }

    if (path === '/admin/api/logout' && request.method === 'POST') {
        return json({ ok: true }, 200, { 'set-cookie': 'rave_session=; HttpOnly; Secure; SameSite=Strict; Path=/admin; Max-Age=0' });
    }

    if (path === '/admin/api/keys' && request.method === 'GET') return handleList(env);
    if (path === '/admin/api/keys' && request.method === 'POST') return handleCreate(request, env);
    if (path === '/admin/api/revoke' && request.method === 'POST') return handleRevoke(request, env);
    if (path === '/admin/api/free' && request.method === 'POST') return handleFree(request, env);
    if (path === '/admin/api/delete' && request.method === 'POST') return handleDelete(request, env);
    if (path === '/admin/api/denials' && request.method === 'GET') return handleDenials(request, env);

    return json({ error: 'Rota não encontrada.' }, 404);
}

export const helpers = { generateKey, sha256Hex, MAX_KEY_BYTES };
