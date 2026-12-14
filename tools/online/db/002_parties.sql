-- Online backend schema 2: parties (groups that play and talk together). tools/online/server.py, docs/online-backend.md#parties
CREATE TABLE IF NOT EXISTS parties (
    id TEXT PRIMARY KEY,
    leader TEXT NOT NULL,
    code TEXT UNIQUE NOT NULL,   -- join code the members share (rotated by the leader)
    voice_room INTEGER NOT NULL, -- voice relay room of the party (engine/voice/VoiceRelayServer.h claims.matchId)
    created INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS party_members (
    account TEXT PRIMARY KEY,    -- one party per account
    party TEXT NOT NULL,
    joined INTEGER NOT NULL,     -- unix ms; the oldest member becomes leader when the leader leaves
    compat TEXT                  -- compatibility key of the member's build (NULL: not ready to queue)
);
CREATE INDEX IF NOT EXISTS party_members_party ON party_members(party);
-- Requests the leader queued for the whole party share a batch "<party id>/<random>": the matchmaker seats them
-- together on one team, and one member dropping out cancels the rest.
ALTER TABLE match_requests ADD COLUMN party TEXT;
