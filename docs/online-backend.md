# Online backend: accounts, cloud saves, leaderboards, matchmaking and parties

A game gets a working online backend without writing a server: player accounts, cloud saves, leaderboards,
matchmaking that puts players into battles, and parties of friends who queue together and talk in their own voice room. The reference server ships with the engine, like the key server of the
protected build (`tools/protected_build/key_server.py`). Use it for development and small projects, and as the protocol
reference for a production backend.

| Piece | Where | What |
|---|---|---|
| Reference server | `tools/online/server.py`, `tools/online/db/*.sql` (schema migrations, applied in order) | HTTP/JSON over SQLite: accounts, saves, leaderboards, matchmaking, parties |
| C++ client | `engine/net/online/Online.h` (`AIVERSE::online`) | `OnlineClient` on the platform HTTP stack, completions on `pump()` |
| Lua | `engine/net/online/OnlineLua.h` | the `online` table of the game client's UI Lua |
| MCP / Studio | `online_project_get/set`, `online_server_config_set/get`; Online backend panel | project settings and server configuration |
| Skill | `skills/network/aiverse-online-backend` | how agents set it up |
| Tests | `tests/online/` (CTest `online_backend`), `tests/online_mcp.py` (CTest `online_mcp`) | end to end with a real battle server |

## What it reuses

The online server composes engine pieces that already exist and adds only what was missing:

- **Leaderboards, profiles, chat, economy**: the C++ meta service (`docs/meta-service.md`) through its reference host
  (`tools/meta/server.py`, `Host.dispatch`). One session token works for `/v1` and for the meta service's `/rpc`.
- **Match tickets**: `engine/net/MatchTicket.h`, issued with `aiverse_battle ticket` and sealed for the battle servers' key.
- **Battles**: `aiverse_server --battle-port ... --control-port ...` (`docs/battle-net.md`). The matchmaker allocates
  matches over the signed control channel (`BattleControl.h`) and collects their reports.
- **Party voice**: the standalone voice relay (`aiverse_voicerelay`, `engine/voice/VoiceRelayServer.h`,
  `docs/voice-chat.md`). The server issues voice tickets with `aiverse_voicerelay ticket` for the party's room.
- **Lockstep guard**: a float build's compatibility key ends in `|numeric:float` (`engine/net/LockstepMode.h`);
  lockstep queues refuse it, so float and deterministic builds never meet.

New: accounts, cloud saves, the HTTP matchmaker and parties.

## Quick start

```sh
aiverse_battle keygen > server.key; aiverse_battle keygen > control.key; chmod 600 *.key
aiverse_server --udp-port 0 --ws-port 0 --hosted-only --battle-port 27017 --server-key-file server.key \
  --control-port 27018 --control-key-file control.key --public-address play.example.com:27017
python3 tools/online/server.py --db online.sqlite init --config online/online.json
python3 tools/online/server.py --db online.sqlite authority battle-eu1     # credential for game servers, never for players
python3 tools/online/server.py --db online.sqlite serve --config online/online.json \
  --meta-binary aiverse_meta_service --meta-config online/meta-service.json \
  --battle-tool aiverse_battle --server-key-file server.key --control-key-file control.key
```

`online_server_config_set` writes both configuration files from the project and returns this `serve` command.
`aiverse_meta_service` is built with `AIVERSE_BUILD_TOOLS` (or `tests/meta`). Without `--meta-binary` the
leaderboard endpoints answer 501; without `--battle-tool` / `--server-key-file` queues that name servers cannot issue tickets.

game.json:

```json
"online": { "url": "https://play.example.com", "protocol": 1, "map": "duel", "autoJoin": true }
```

`url` must be `https://`; plain `http://` is accepted only for `127.0.0.1` / `localhost`, because the session token
travels with every request. `protocol` is the game's own network protocol number and `map` the default map id; with
the `version` of game.json they form the compatibility key `"<version>|protocol:<n>|map:<id>"`.

## Server configuration

`online.json` (validated at start; unknown keys are errors):

```json
{
  "schema": 1, "game": "com.example.game",
  "sessions": { "days": 30 },
  "accounts": { "guest": true, "passwords": true },
  "saves": { "slots": 8, "maxBytes": 1048576 },
  "leaderboards": { "rating": {}, "arcade": { "clientScores": true } },
  "queues": [{
    "id": "duel", "mode": "lockstep", "teams": 2, "teamSize": 1, "board": "rating",
    "ratingRange": 200, "ratingWidenPerSec": 10, "botFillSec": 0, "ticketSeconds": 600, "queueTimeoutSec": 300,
    "servers": [{ "address": "play.example.com:27017", "control": "10.0.0.5:27018" }],
    "allocate": { "gameId": "com.example.game", "mapId": "duel", "map": "maps/duel.json", "tickRate": 20,
                  "joinTimeoutMs": 30000, "maxDurationSec": 1800 }
  }],
  "parties": { "maxSize": 4 },
  "voice": { "relays": ["voice.example.com:27030"], "ticketMinutes": 240 }
}
```

`parties` turns parties on (2..64 players). `voice` (needs `parties`) lists the voice relays; start the server with
`--voice-tool aiverse_voicerelay --voice-key-file relay.key` (the key from `aiverse_voicerelay keygen`, shared with the
relays).

`allocate` holds the battle-allocation fields of `BattleControl.h` (map, tick rate, game data, allowed commands);
the matchmaker adds the match id, compatibility key, seed and players. A server without `control` is one that seats
players by ticket itself: the matchmaker only issues tickets for it. A queue without `servers` gives players the match
id, slot and team, and the game connects them its own way. The leaderboards' update rule (`best`, `latest`, `sum`)
lives in the meta service definition (`meta-service.json`, `boards`).

## Accounts

- **Guest**: `POST /v1/auth/guest {device}`. The device secret is random (`OnlineClient::newDeviceSecret`) and stays on
  the device; the same secret signs into the same account.
- **Name and password**: `POST /v1/auth/register {name, password}` and `POST /v1/auth/login`. Passwords are stored with
  scrypt (N 16384, r 8, p 1); names are unique without regard to case; five failed sign-ins in five minutes lock the name
  for the rest of the window (429).
- **Linking**: `register` with a guest's token turns that guest into a named account. The account id, saves and ratings
  stay; the device secret stops being a credential.
- `POST /v1/auth/logout` revokes the token; `GET /v1/me` reads the account. Sessions are SHA-256 hashed in the database.
- `server.py authority NAME` creates a trusted credential (`server:NAME`) for game and battle servers. Players never get one.

## Cloud saves

`GET /v1/saves`, `GET|PUT|DELETE /v1/saves/<slot>`. A save holds the game's bytes (base64 in JSON) and metadata:
`revision`, `numericMode` (`float` or `deterministic`, the build that wrote it), `format` (the game's save format
version), `build`, `label`, `sha256`, `size`, `updated`.

- **Compare and swap**: `PUT` carries the revision it replaces (0 for a new slot). If another device saved first the
  server answers 409 `conflict` with the current metadata. Load, merge, save again. The Lua table remembers the last
  revision it saw per slot.
- **Numeric mode**: the rule of `engine/core/Archive.h`. A build reads saves of its own mode, and a float build also
  reads deterministic saves (Q47.16 converts exactly); a deterministic build refuses float saves. `OnlineClient::loadSave`
  applies it: the reply keeps status 200, sets code `numeric_mode` and leaves the data empty. `inspectSimulationSave`
  reads the mode and version from a `Simulation::serialize()` header, and `cloudSaveFromSimulation` fills them in.
- Limits: `saves.slots` per account and `saves.maxBytes` per save (413 `too_large`, 409 `slots_full`).

## Leaderboards

`GET /v1/leaderboards/<board>?limit=` returns the top entries with display names and the caller's own entry.
Scores reach a board in three ways:

- matchmaking: a queue with `board` submits each player's new rating after a rated match;
- a game server with an authority credential: `POST /v1/leaderboards/<board>/scores {account, score, operation}`;
- the player, only on boards with `clientScores: true`. Such scores are not verified; use it for casual boards only.

`operation` makes retries safe (the meta service answers Duplicate for a repeated id). The online server creates the
player's meta profile on first use. Everything else of the meta service (economy, friends, clans, chat, tournaments) is
`POST /rpc` with the same token.

## Matchmaking

1. `POST /v1/match/queue {queue, compatibilityKey}` → `{request, state: "waiting"}`. A lockstep queue answers 422
   `numeric_mode` to a float build's key. A new request cancels the player's previous one.
2. The client polls `GET /v1/match/requests/<id>` every 1-3 s (a request nobody polled for 30 s expires).
   `DELETE` cancels it.
3. The server groups requests of the same queue and **identical compatibility key** (same version, protocol, map and
   numeric mode). The oldest request anchors a group; others join within its rating window, which widens with waiting
   time. Teams are filled strongest first in snake order (1, 2, 2, 1, …), like the room server's matchmaker. With
   `botFillSec` a group that waited that long starts with bots in the free slots.
4. The server allocates the match on the first battle server that accepts it (a full or unreachable server is skipped;
   if none accepts, the group keeps waiting), issues one ticket per player and answers
   `{state: "matched", match, server, slot, team, players, ticket}`.
5. The game joins with the ticket: `net::joinBattle(ticket, ...)` in C++, `game.joinBattle(ticket)` in Lua; with
   `autoJoin` the Lua host does it as soon as the match is found.
6. Results: the matchmaker reads the battle servers' reports (control op `reports`). Matches with consensus or a
   server-verified result and no desync or abort are rated; others are void. Other game servers report with an authority
   credential: `POST /v1/match/<id>/result {winner}` (team number, -1 draw, 0 no result). Ratings are team Elo
   (K 32, the formula of `engine/meta/Rating.h`); `GET /v1/ratings/<queue>` reads the player's rating.

The battle server's `reports` op hands each report out once, so give a battle server to one matchmaker only.

## Parties

A party is a group of players who play and talk together. It lives on the server, so it survives restarts and works
across devices; one account is in at most one party.

| Request | What |
|---|---|
| `POST /v1/party {compatibilityKey}` | create a party (leaves the current one); the caller leads it |
| `POST /v1/party/join {code, compatibilityKey}` | join by the 8-character code the leader shares (case-insensitive); 409 `party_full`, 409 `party_busy` while the party is queued, 404 for an unknown or changed code |
| `GET /v1/party` | the party: `party, leader, code, maxSize, voice, members [{account, display, leader, ready}]`, and `request {request, queue, state}` once the leader queued it |
| `POST /v1/party/ready {compatibilityKey}` | update this member's build key (after an update or another map) |
| `POST /v1/party/leave` | leave; the oldest member leads next; the last one out closes the party |
| `POST /v1/party/kick {account}`, `/promote {account}`, `/code` | leader only: remove a member, hand over the lead, new code (the old one stops working) |
| `POST /v1/party/voice` | a voice ticket for the party's room: `{party, room, relay, ticket, expiresInSec}` |

**Queueing together.** The leader's `POST /v1/match/queue` queues the whole party; a member gets 403 `denied`. Every
member's compatibility key must equal the leader's (409 `party_not_ready` lists the others), and the party must fit one
team (422 `party_too_large`). Each member gets its own request (the same batch), finds it through `GET /v1/party` and
polls it like a solo request; each receives its own ticket. The matchmaker treats the party as one unit: it is seated on
one team, its rating is the members' average, and teams are filled biggest unit first onto the weakest team that has
room (solo-only matches keep the snake order). One member cancelling or not polling for 30 s takes the whole party out of
the queue, and nobody can join a queued party.

**Voice.** All members get tickets for the same room on the same relay (the room picks the relay), so they hear each
other outside matches; inside a match the match server's voice takes over (lobby and team voice, `docs/voice-chat.md`).
Tickets are match tickets sealed for the relay's key with `voiceCompatHash()`: a battle server never accepts them, and
the relay never accepts a battle ticket. The game client joins the room by itself when game.json has `voice` and
`online.partyVoice` is not false: `OnlineHost` fetches the ticket (and a new one before it expires) and hands it to the
client's voice (`ClientVoice::setPartyTicket`), which connects over secure UDP and reconnects with the latest ticket.
Browsers have no UDP, so web clients have party voice only through a match server.

## Lua

The game client opens the `online` table when its UI Lua starts (`engine/net/online/OnlineLua.h` lists every function).
The session and the device secret are kept in the player's data folder (owner-only files, `online-session.json`,
`online-device.txt`); a session is sent only to the URL it was issued by.

```lua
online.signIn(function(r) if not r.ok then game.notice(r.detail) end end)
online.save("progress", game.encode(state), function(r)
  if r.code == "conflict" then online.load("progress", merge) end
end)
online.leaderboard("rating", 20, function(r) show(r.entries, r.me) end)
online.queue("duel", {map = "duel"})
game.on("online", function(e) if e.event == "matched" then showVersus(e.players) end end)
```

```lua
online.createParty(function(r) if r.ok then showCode(online.party().code) end end)   -- leader
online.joinParty(codeFromFriend, function(r) if r.code == "party_full" then game.notice("full") end end)
online.queue("squad")            -- the leader queues everyone; members get the same "matched" event
game.on("online", function(e) if e.event == "party" then showMembers(e.members, e.leader) end end)
```

Callbacks get one table: `ok`, `status`, `code`, `detail` plus the reply fields. Events: `session` (signed in or out),
`matched` / `queue` (match state changed), `joinFailed` (the ticket was refused: `reason`), `party` (members, leader,
code or the party's queue request changed; no `party` field once the player is out of a party). The host re-reads the
party every 3 s while the player is in one. `online.partyVoice(fn)` tells where the voice room is (relay, room); the
ticket itself stays in C++.

## C++

```cpp
#include "engine/net/online/Online.h"   // link AIVERSE::online
online::OnlineClient online("https://play.example.com");
online.onSession = [](const online::Session& s) { secureStore(s.toJson()); };
online.signInGuest(deviceSecret, [](const online::Reply& r) { /* r.ok(), r.code, r.data */ });
if (auto save = online::cloudSaveFromSimulation("slot1", sim.serialize(), buildId)) online.storeSave(*save);
online.joinQueue("duel", net::compatibilityKey(version, protocol, "duel"));
// every frame on the UI thread:
online.pump();
if (auto ticket = online.matchTicket()) net::joinBattle(ticket->encode(), options, &why);
meta::RemoteBackend metaBackend(online.metaTransport());   // the meta service with the same session
online.createParty(compatKey);  online.joinParty(code, compatKey);  online.refreshParty();   // party(), every 2-5 s
online.partyVoiceTicket([](const online::Reply& r, const online::VoiceTicket& t) {
    if (r.ok()) relay = std::make_unique<voice::VoiceRelayClient>(net::connectSecure(*t.decode()));
});
```

`OnlineClient` never runs in simulation ticks and touches no ECS state. Redirects are refused so the bearer token cannot
be forwarded to another host. It is network I/O and control code with no bulk computation, so it has no GPU twin.

## Running it in production

The reference server binds 127.0.0.1, handles one request at a time and keeps everything in one SQLite file. Before
players use it: TLS termination in front (reverse proxy, `--public-origin` for browser clients), rate and connection
limits per address, backups of the database, monitoring, and secret handling for the server and control keys. The
meta service part starts one native process per request (`docs/meta-service.md`). The HTTP protocol above is the
contract; a production backend can implement it on other storage and keep the engine client and Lua unchanged.

## Verification

- `tests/online/online_backend_test.py` (CTest `online_backend`): starts `aiverse_server` with battle and control
  ports, the online server with the meta service, and runs `aiverse_online_tests`: config validation, HTTP limits,
  accounts and linking, throttle, saves with conflicts and the numeric-mode rule, lockstep queue refusing a float key,
  real allocation and tickets opened with the server key, results to ratings and the leaderboard, client score policy,
  the meta service through the same session, the Lua table, and battle reports through a signed control channel.
  Parties: codes, leader-only queueing, readiness and size checks, members adopting the party request, cancel by any
  member, leader tools, voice tickets for one room that a real `VoiceRelayServer` admits (both members get a member id
  in the same room), the `OnlineHost` party voice hook and Lua table; in process with a fake clock: party seating on one
  team where snake order would split it, a silent member expiring the party, leadership hand-over, size limit, schema
  migration 1 -> 2.
- `tests/online_mcp.py` (CTest `online_mcp`): the MCP operations on a copied project.
