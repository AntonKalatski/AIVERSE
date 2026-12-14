-- Online backend reference storage (tools/online/server.py). Server-only: never ship in a client bundle.
-- Sessions live in the meta service's `sessions` table (tools/meta/db/001_initial.sql), so one bearer token
-- works for /v1 and for the meta service's /rpc.
CREATE TABLE IF NOT EXISTS accounts (
    id TEXT PRIMARY KEY,
    name TEXT UNIQUE,            -- login name (NULL for a guest that never registered)
    display TEXT NOT NULL,
    password TEXT,               -- scrypt$n$r$p$salt$hash (NULL for guests)
    device TEXT UNIQUE,          -- SHA-256 of the guest device secret (NULL once linked or for name accounts)
    created INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS saves (
    account TEXT NOT NULL,
    slot TEXT NOT NULL,
    revision INTEGER NOT NULL,
    data BLOB NOT NULL,
    sha256 TEXT NOT NULL,
    numeric_mode TEXT NOT NULL,  -- "float" | "deterministic": the numeric mode of the build that wrote the save
    format INTEGER NOT NULL,     -- the game's save format version (Simulation saves: save state version)
    build TEXT NOT NULL,
    label TEXT NOT NULL,
    updated INTEGER NOT NULL,
    PRIMARY KEY (account, slot)
);
CREATE TABLE IF NOT EXISTS ratings (
    queue TEXT NOT NULL,
    account TEXT NOT NULL,
    value REAL NOT NULL,
    games INTEGER NOT NULL,
    PRIMARY KEY (queue, account)
);
CREATE TABLE IF NOT EXISTS match_requests (
    id TEXT PRIMARY KEY,
    account TEXT NOT NULL,
    queue TEXT NOT NULL,
    compat TEXT NOT NULL,
    state TEXT NOT NULL,         -- waiting | matched | cancelled | expired
    queued INTEGER NOT NULL,     -- unix ms
    polled INTEGER NOT NULL,     -- unix ms of the client's last poll
    match TEXT,
    slot INTEGER,
    team INTEGER,
    ticket TEXT                  -- ClientTicket::encode(): a secret of this account (holds its session keys)
);
CREATE INDEX IF NOT EXISTS match_requests_queue ON match_requests(queue, state);
CREATE TABLE IF NOT EXISTS matches (
    id TEXT PRIMARY KEY,
    queue TEXT NOT NULL,
    compat TEXT NOT NULL,
    server TEXT NOT NULL,        -- "host:port" players connect to ("" when the game hosts the match itself)
    control TEXT NOT NULL,       -- battle server control address ("" without one)
    players TEXT NOT NULL,       -- JSON [{account, slot, team}]
    created INTEGER NOT NULL,
    state TEXT NOT NULL,         -- running | rated | void
    result TEXT                  -- JSON of the applied result
);
