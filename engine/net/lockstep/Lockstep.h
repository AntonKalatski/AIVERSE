// Lockstep multiplayer module: one include for everything a deterministic input-lockstep game needs.
//
//   Mode guard     LockstepMode.h      lockstep runs only in the deterministic numeric mode (docs/numeric-mode.md)
//   Session        ../Rollback.h       input lockstep with rollback and prediction, checksums every N ticks
//   Client         ../NetClient.h      lobby, matchmaking, reconnect, late join, attach() builds the session
//   Server         ../server/Server.h  confirms input per tick, detects desyncs, verdict re-simulation, replays
//   Replays        ../../sim/Replay.h, MatchRecord.h, ../../sim/ReplayKeyframes.h  record, verify, seek
//   Desyncs        Desync.h            per-section state hashes, reports, diff
//
// Project setting: game.json "multiplayer": {"mode": "lockstep" | "authoritative"} (absent = no network play).
// "lockstep" requires an explicit "simulation": {"numericMode": "deterministic"}: the project default is float,
// and a float build refuses lockstep at runtime (LockstepMode.h). "authoritative" (engine/net/authority) runs in
// either mode. CMake: link AIVERSE::lockstep. Guide: docs/lockstep.md; skill: skills/network/aiverse-lockstep.
#pragma once
#include <string>
#include "../LockstepMode.h"
#include "Desync.h"
#include "MatchRecord.h"
#include "../Rollback.h"
#include "../NetClient.h"
#include "../../sim/Replay.h"
#include "../../sim/ReplayKeyframes.h"
#include "ProjectMultiplayer.h"
