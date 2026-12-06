#!/usr/bin/env node
/**
 * Key issuer. Runs on your machine, never on the server.
 *
 * A key is a random string. Nothing about it is derivable, and the server does
 * not need it to be: it stores a hash and looks that up. So issuing is just
 * generating randomness and recording it.
 *
 *   node auth/issuer/issue.mjs new --days 30 --tier standard --note "friend-01"
 *   node auth/issuer/issue.mjs list
 *   node auth/issuer/issue.mjs revoke --key-id key-xxxx
 *   node auth/issuer/issue.mjs hash --key "<key>"
 *
 * The generated key is printed once and not stored. Only its hash goes to the
 * server, which means a key that is not written down at issue time cannot be
 * recovered from the database -- by you or by anyone who takes the database. That
 * is the point, and it is also the one way to lose a key, so the output says so.
 *
 * `hash` exists for the support case: it turns the key a user pasted into the
 * value the database holds, so a row can be found without storing plaintext.
 */

import { randomBytes, createHash } from 'node:crypto';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

const ALPHABET = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
const GROUPS = 4;
const GROUP_SIZE = 5;

// Crockford-style alphabet with I, O, 0 and 1 removed. A key gets read aloud,
// pasted from a chat, and retyped; the four characters that survive that process
// worst are the ones that look like each other.
function generateKey() {
    const groups = [];
    const bytes = randomBytes(GROUPS * GROUP_SIZE * 2);
    let index = 0;

    for (let g = 0; g < GROUPS; g++) {
        let group = '';
        while (group.length < GROUP_SIZE) {
            const byte = bytes[index++];
            if (index >= bytes.length) throw new Error('entropy exhausted');

            // Rejection sampling rather than a modulo. 256 is not a multiple of
            // 32, so a plain modulo would make the first eight characters of the
            // alphabet slightly more likely, and a key that is not uniformly
            // random is a smaller keyspace than it looks.
            if (byte >= 256 - (256 % ALPHABET.length)) continue;

            group += ALPHABET[byte % ALPHABET.length];
        }
        groups.push(group);
    }

    return groups.join('-');
}

export function normalizeKey(value) {
    const whitespace = ' \t\r\n\f\v';
    let start = 0;
    let end = value.length;

    while (start < end && whitespace.includes(value[start])) start++;
    while (end > start && whitespace.includes(value[end - 1])) end--;

    return value.slice(start, end);
}

// Must match the worker and the launcher: trim the edges, preserve everything
// else, then hash the exact bytes.
export function hashKey(value) {
    return createHash('sha256').update(normalizeKey(value), 'utf8').digest('hex');
}

function generateKeyId() {
    // The public identifier, safe to paste in a support thread. It carries no
    // secret, so it can appear in logs and messages where the key must not.
    return 'key-' + randomBytes(6).toString('hex');
}

// The command-line surface.
//
// Kept in a function and invoked only when this file is the entry point, so the
// hashing and generation can be imported by a test without the argument parser
// running and exiting the process.
function runCli() {
const { values, positionals } = parseArgs({
    allowPositionals: true,
    options: {
        days: { type: 'string', default: '30' },
        tier: { type: 'string', default: 'standard' },
        note: { type: 'string' },
        'key-id': { type: 'string' },
        key: { type: 'string' },
        json: { type: 'boolean', default: false }
    }
});

const command = positionals[0];

if (command === 'new') {
    const days = Number.parseInt(values.days, 10);

    if (!Number.isFinite(days) || days <= 0 || days > 3650) {
        console.error('days must be a whole number between 1 and 3650');
        process.exit(2);
    }

    if (values.tier.length === 0 || values.tier.length > 32) {
        console.error('tier must be between 1 and 32 characters');
        process.exit(2);
    }

    const key = generateKey();
    const keyHash = hashKey(key);
    const keyId = generateKeyId();
    const createdAt = new Date().toISOString();
    const note = values.note ?? '';

    if (values.json) {
        console.log(JSON.stringify({ key, keyHash, keyId, tier: values.tier, durationDays: days, note, createdAt }, null, 2));
    } else {
        console.log('');
        console.log('  key      : ' + key);
        console.log('  key id   : ' + keyId);
        console.log('  tier     : ' + values.tier);
        console.log('  duration : ' + days + ' days, starting at first activation');
        console.log('  note     : ' + (note || '(none)'));
        console.log('');
        console.log('  This key is shown once and is not stored anywhere.');
        console.log('  Only its hash goes to the server, so a key not saved now cannot be');
        console.log('  recovered from the database later. Save it before closing this.');
        console.log('');
        console.log('  Store it:');
        console.log('');
        console.log('    wrangler d1 execute rave-licenses --remote --command \\');
        console.log(`      "INSERT INTO keys (key_hash, key_id, tier, duration_days, note, created_at) VALUES ('${keyHash}', '${keyId}', '${values.tier}', ${days}, '${note.replace(/'/g, "''")}', '${createdAt}')"`);
        console.log('');
    }
} else if (command === 'hash') {
    if (!values.key) {
        console.error('--key is required');
        process.exit(2);
    }
    console.log(hashKey(values.key));
} else if (command === 'revoke') {
    if (!values['key-id']) {
        console.error('--key-id is required');
        process.exit(2);
    }

    const revokedAt = new Date().toISOString();

    console.log('');
    console.log('  Store it:');
    console.log('');
    console.log('    wrangler d1 execute rave-licenses --remote --command \\');
    console.log(`      "UPDATE keys SET revoked = 1, revoked_at = '${revokedAt}' WHERE key_id = '${values['key-id']}'"`);
    console.log('');
    console.log('  Revocation takes effect on the next launch. The worker holds no cache,');
    console.log('  so there is no window in which a revoked key still works.');
    console.log('');
} else if (command === 'list') {
    console.log('');
    console.log('    wrangler d1 execute rave-licenses --remote --command \\');
    console.log('      "SELECT k.key_id, k.tier, k.duration_days, k.revoked, k.note, a.hwid, a.expires_at, a.launch_count FROM keys k LEFT JOIN activations a ON a.key_hash = k.key_hash ORDER BY k.created_at DESC"');
    console.log('');
    console.log('  The key itself is not in the result because it is not in the database.');
    console.log('');
} else {
    console.log('usage:');
    console.log('  issue.mjs new [--days 30] [--tier standard] [--note "..."] [--json]');
    console.log('  issue.mjs hash --key "<key>"');
    console.log('  issue.mjs revoke --key-id key-xxxx');
    console.log('  issue.mjs list');
    process.exit(command ? 2 : 0);
}
}

// Only run the command line when invoked directly.
//
// pathToFileURL rather than string concatenation: on Windows argv[1] is a
// backslash path with a drive letter, and hand-building a file URL from it
// produces something that never compares equal, so the CLI would silently do
// nothing.
if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    runCli();
}
