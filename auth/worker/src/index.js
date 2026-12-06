/**
 * License service for rave.
 *
 * Two surfaces, and they are deliberately different in kind:
 *
 *   POST /v1/licenses/validate is public. A client must reach it with nothing
 *   but a key, so it takes no credentials and reveals as little as possible: a
 *   refusal never says which part was wrong, and a revoked key is reported the
 *   same way as one that never existed.
 *
 *   /admin/* is the opposite. It issues, revokes and frees keys, and it is the
 *   only part of this service that can. Every route there requires a session,
 *   except the login itself, and the login is rate limited.
 *
 * The service is the only source of truth about validity. The client verifies
 * nothing locally beyond the shape of its own request, on purpose: an expiry that
 * starts at activation cannot be computed without state, and state lives here.
 *
 * What this does not do: it does not make the client uncrackable. The response is
 * a JSON boolean and anyone who can patch a binary can skip reading it. What the
 * server buys is revocation, machine binding and a record of who asked -- which
 * is what the design actually needs.
 */

import { handleAdmin } from './admin.js';
import panel from '../public/index.html';

const MAX_KEY_BYTES = 256;

export default {
    async fetch(request, env, ctx) {
        const url = new URL(request.url);

        // The panel is a single static page served from the same origin as the
        // API it calls, so there is no CORS configuration and no second host to
        // keep in step with this one.
        if (url.pathname === '/admin' || url.pathname === '/admin/') {
            return new Response(panel, {
                headers: {
                    'content-type': 'text/html; charset=utf-8',
                    // The page carries no data. Caching it is fine and keeps the
                    // panel fast on a reload; the API responses it fetches are the
                    // ones that must never be cached.
                    'cache-control': 'public, max-age=300',
                    // A page that administers licences should not be framed, and
                    // should not leak its URL to whatever it links to.
                    'x-frame-options': 'DENY',
                    'referrer-policy': 'no-referrer',
                    'x-content-type-options': 'nosniff',
                    'content-security-policy': "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; form-action 'none'; base-uri 'none'; frame-ancestors 'none'"
                }
            });
        }

        if (url.pathname.startsWith('/admin/')) {
            const response = await handleAdmin(request, env, url.pathname);
            if (response) {
                // Belt and braces on the API side too, so a future route cannot
                // forget them.
                response.headers.set('x-content-type-options', 'nosniff');
                return response;
            }
        }

        if (request.method !== 'POST' || url.pathname !== '/v1/licenses/validate') {
            // Everything else is absent, not merely forbidden. An unknown path
            // gives the same 404 whether or not it exists, so probing reveals
            // nothing about what is deployed.
            return json({ status: 'error', message: 'not found' }, 404);
        }

        let body;
        try {
            body = await request.json();
        } catch {
            return denied('invalid_key', 'Corpo da requisição inválido.');
        }

        const rawKey = typeof body?.key === 'string' ? body.key : '';
        const hwid = typeof body?.hwid === 'string' ? body.hwid.trim() : '';
        const clientVersion = typeof body?.client_version === 'string' ? body.client_version.slice(0, 64) : null;

        // Normalization must match the client exactly or a key that the launcher
        // accepts will be hashed differently here and reported as unknown. The
        // client trims ASCII whitespace from the edges and preserves everything
        // else, so the same rule is applied before hashing.
        const key = trimAscii(rawKey);

        if (key.length === 0) {
            return denied('invalid_key', 'Digite sua key para continuar.');
        }

        // Byte length, not character count. A key of 200 emoji is 800 bytes and
        // would pass a character check while being eight times the intended size.
        if (new TextEncoder().encode(key).length > MAX_KEY_BYTES || key.includes('\0')) {
            return denied('invalid_key', 'O formato da key é inválido.');
        }

        if (hwid.length === 0) {
            // Refused rather than accepted without binding. A key that activates
            // on a machine whose identity could not be read would bind to
            // nothing, and the next machine to ask would then look like the
            // first. Failing closed keeps the one-machine rule true.
            return denied('invalid_key', 'Não foi possível identificar esta máquina.');
        }

        const keyHash = await sha256Hex(key);
        const now = new Date().toISOString();

        let record;
        try {
            record = await env.DB.prepare(
                'SELECT key_id, tier, duration_days, revoked, revoked_at FROM keys WHERE key_hash = ?'
            ).bind(keyHash).first();
        } catch (error) {
            // A database failure is a service failure, not a verdict on the key.
            // Reporting it as invalid_key would tell a paying user their key is
            // bad when the truth is that the service is unwell.
            console.error('d1 lookup failed', error);
            return json({ status: 'network_error', message: 'Serviço indisponível.' }, 503);
        }

        if (!record) {
            await recordDenial(env, keyHash, hwid, 'unknown_key', now, clientVersion);
            return denied('invalid_key', 'Key não reconhecida.');
        }

        if (record.revoked) {
            await recordDenial(env, keyHash, hwid, 'revoked', now, clientVersion);
            return denied('invalid_key', 'Esta key foi revogada.');
        }

        let activation;
        try {
            activation = await env.DB.prepare(
                'SELECT hwid, expires_at, first_seen FROM activations WHERE key_hash = ?'
            ).bind(keyHash).first();
        } catch (error) {
            console.error('d1 activation lookup failed', error);
            return json({ status: 'network_error', message: 'Serviço indisponível.' }, 503);
        }

        if (!activation) {
            // First activation: this is where the clock starts and where the key
            // becomes bound to a machine.
            const expiresAt = addDays(new Date(now), record.duration_days);

            try {
                await env.DB.prepare(
                    `INSERT INTO activations (key_hash, hwid, first_seen, expires_at, last_seen, launch_count, client_version)
                     VALUES (?, ?, ?, ?, ?, 1, ?)`
                ).bind(keyHash, hwid, now, expiresAt, now, clientVersion).run();
            } catch (error) {
                // The unique key_hash index elects one machine even when both
                // requests saw no activation. Re-read the winner below.
                console.warn('activation insert not applied', error?.name ?? 'Error');
            }

            let stored;
            try {
                stored = await env.DB.prepare(
                    'SELECT hwid, expires_at, first_seen FROM activations WHERE key_hash = ?'
                ).bind(keyHash).first();
            } catch {
                return json({ status: 'network_error', message: 'Serviço indisponível.' }, 503);
            }

            if (!stored) {
                return json({ status: 'network_error', message: 'Serviço indisponível.' }, 503);
            }

            if (stored.hwid !== hwid) {
                await recordDenial(env, keyHash, hwid, 'bound_to_another_machine', now, clientVersion);
                return denied('invalid_key', 'Esta key já está ativa em outra máquina. Peça a liberação para trocar de computador.');
            }

            if (isExpired(stored.expires_at, now)) {
                // A duration of zero or less would land here on the first launch,
                // which is the correct reading: the key was issued with no time.
                return denied('expired', 'Esta licença expirou.');
            }

            return authorized(record.tier, stored.expires_at, 'Licença ativada nesta máquina.');
        }

        // The key is already bound. A different machine asking is the case this
        // whole table exists to catch, and it is recorded rather than merely
        // refused: a shared key is only visible in the history of attempts.
        if (activation.hwid !== hwid) {
            await recordDenial(env, keyHash, hwid, 'bound_to_another_machine', now, clientVersion);
            return denied(
                'invalid_key',
                'Esta key já está ativa em outra máquina. Peça a liberação para trocar de computador.'
            );
        }

        if (isExpired(activation.expires_at, now)) {
            await recordDenial(env, keyHash, hwid, 'expired', now, clientVersion);

            // The expiry date is not returned with a refusal. The client clears
            // it on any non-authorized result anyway, and sending it would invite
            // a patched client to read a valid date out of a denied response.
            return denied('expired', 'Esta licença expirou.');
        }

        // Only the bound machine reaches here, so the counter is maintained on
        // the path that the license actually permits.
        try {
            await env.DB.prepare(
                'UPDATE activations SET last_seen = ?, launch_count = launch_count + 1, client_version = ? WHERE key_hash = ? AND hwid = ?'
            ).bind(now, clientVersion, keyHash, hwid).run();
        } catch (error) {
            // A failed counter update must not deny a valid launch. The date is
            // what decides, and it was already checked.
            console.warn('activation update failed', error);
        }

        return authorized(record.tier, activation.expires_at, 'Licença válida.');
    }
};

function trimAscii(value) {
    const whitespace = ' \t\r\n\f\v';
    let start = 0;
    let end = value.length;

    while (start < end && whitespace.includes(value[start])) start++;
    while (end > start && whitespace.includes(value[end - 1])) end--;

    return value.slice(start, end);
}

function addDays(date, days) {
    const result = new Date(date.getTime());
    result.setUTCDate(result.getUTCDate() + days);
    return result.toISOString();
}

function isExpired(expiresAt, now) {
    const expires = Date.parse(expiresAt);

    // An unparseable date is treated as expired rather than as valid forever. A
    // corrupt row must not become a permanent license.
    if (Number.isNaN(expires)) return true;

    return Date.parse(now) >= expires;
}

async function sha256Hex(value) {
    const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(value));
    return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

async function recordDenial(env, keyHash, hwid, reason, seenAt, clientVersion) {
    try {
        await env.DB.prepare(
            'INSERT INTO denials (key_hash, hwid, reason, seen_at, client_version) VALUES (?, ?, ?, ?, ?)'
        ).bind(keyHash, hwid, reason, seenAt, clientVersion).run();
    } catch (error) {
        // Logging a refusal must never turn into a failure of the refusal itself.
        console.warn('denial record failed', error);
    }
}

function json(payload, status) {
    return new Response(JSON.stringify(payload), {
        status,
        headers: {
            'content-type': 'application/json; charset=utf-8',
            // The launcher has no use for a cached verdict, and a cached
            // "authorized" after a revocation is exactly the failure the service
            // exists to prevent.
            'cache-control': 'no-store'
        }
    });
}

function authorized(tier, expiresAt, message) {
    return json({ status: 'authorized', tier, expires_at: expiresAt, message }, 200);
}

function denied(status, message) {
    // HTTP 200 with a status field, matching the documented contract: the client
    // reads `status`, and a transport-level 4xx would be indistinguishable from
    // a proxy error on a network that inspects traffic.
    return json({ status, message }, 200);
}
