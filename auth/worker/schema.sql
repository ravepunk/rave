-- Schema for the rave license service on Cloudflare D1.
--
-- Two tables, and the split between them is the whole design: `keys` is what you
-- issue and can revoke, `activations` is what the service learns when a machine
-- first uses a key. The expiry date lives in neither at issue time, because a
-- license that expires N days after activation does not have a date until it is
-- activated.
--
-- Apply with:
--   wrangler d1 execute rave-licenses --file=schema.sql --remote

PRAGMA foreign_keys = ON;

-- One row per issued key.
--
-- `key_hash` rather than the key itself. A database that holds plaintext keys is
-- a database whose contents are a working license for everyone in it, and the
-- service never needs the plaintext: it hashes what the client sends and looks
-- that up. The hash is SHA-256 of the normalized key, stored as lowercase hex.
--
-- A plain hash is correct here and a password hash would be wrong. These keys are
-- high-entropy random strings, not user-chosen passwords, so there is no
-- dictionary to attack and nothing for a slow KDF to buy. A slow hash would only
-- add latency to every launch.
CREATE TABLE IF NOT EXISTS keys
(
    key_hash       TEXT PRIMARY KEY,
    key_id         TEXT NOT NULL UNIQUE,   -- public identifier, safe to show in support
    tier           TEXT NOT NULL DEFAULT 'standard',
    duration_days  INTEGER NOT NULL,       -- starts counting at first activation
    revoked        INTEGER NOT NULL DEFAULT 0,
    note           TEXT,
    created_at     TEXT NOT NULL,          -- UTC ISO 8601
    -- Set when the key is revoked, so a support question can be answered with
    -- when rather than only whether.
    revoked_at     TEXT
);

CREATE INDEX IF NOT EXISTS keys_key_id ON keys ( key_id );
CREATE INDEX IF NOT EXISTS keys_revoked ON keys ( revoked );

-- One active machine per key. The unique key_hash index below also enforces
-- this when two machines attempt their first activation concurrently.
--
-- `expires_at` is written on first activation and never changes afterwards, so a
-- later launch cannot extend a license by re-activating.
CREATE TABLE IF NOT EXISTS activations
(
    key_hash       TEXT NOT NULL,
    hwid           TEXT NOT NULL,
    first_seen     TEXT NOT NULL,          -- UTC ISO 8601, when expires_at was computed
    expires_at     TEXT NOT NULL,          -- UTC ISO 8601, first_seen + duration_days
    last_seen      TEXT NOT NULL,
    launch_count   INTEGER NOT NULL DEFAULT 1,
    client_version TEXT,                   -- last version seen, for diagnosing a mismatch
    PRIMARY KEY ( key_hash, hwid ),
    FOREIGN KEY ( key_hash ) REFERENCES keys ( key_hash ) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS activations_key ON activations ( key_hash );
CREATE UNIQUE INDEX IF NOT EXISTS activations_one_machine ON activations ( key_hash );
CREATE INDEX IF NOT EXISTS activations_hwid ON activations ( hwid );

-- Every distinct (key, machine) pair is kept, including refused ones.
--
-- A refusal is the interesting event: it is how a shared key is noticed, and it
-- is the only evidence that someone tried. The table above records successful
-- activations because those carry the expiry date; this one records attempts that
-- were turned away, so the history survives.
CREATE TABLE IF NOT EXISTS denials
(
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    key_hash   TEXT NOT NULL,
    hwid       TEXT NOT NULL,
    reason     TEXT NOT NULL,              -- bound_to_another_machine, expired, revoked, unknown_key
    seen_at    TEXT NOT NULL,
    client_version TEXT
);

CREATE INDEX IF NOT EXISTS denials_key ON denials ( key_hash );
CREATE INDEX IF NOT EXISTS denials_seen ON denials ( seen_at );

-- Login attempts against the admin surface, counted per address per window.
--
-- In the database rather than in memory because the Worker runs in many places
-- at once and restarts freely; a counter that resets on deploy, or that exists
-- separately at each edge location, would let an attacker guess far more often
-- than the limit suggests.
--
-- One row per address per window, so the table does not grow with the number of
-- attempts. Old rows are harmless and can be deleted at leisure.
CREATE TABLE IF NOT EXISTS login_attempts
(
    address      TEXT NOT NULL,
    window_start INTEGER NOT NULL,          -- unix seconds, floored to the window
    attempts     INTEGER NOT NULL DEFAULT 0,
    first_seen   TEXT NOT NULL,
    last_seen    TEXT NOT NULL,
    PRIMARY KEY ( address, window_start )
);

CREATE INDEX IF NOT EXISTS login_attempts_window ON login_attempts ( window_start );
