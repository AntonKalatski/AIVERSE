// Client <-> server messages. Every message is [u8 type][fields], little-endian, built on the same
// ByteWriter/ByteReader as replays. Bump kProtocolVersion on any incompatible change.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "Conn.h"
#include "NetText.h"
#include "../sim/Command.h"

namespace aiverse::net {

constexpr uint32_t kProtocolVersion = 3; // 2: texts are localization keys (NetText); 3: delta resume

enum class Msg : uint8_t {
    // client -> server
    Hello = 1, ListRooms, CreateRoom, JoinRoom, LeaveRoom, SetMap, SetSettings, TakeSlot, SetSlotKind,
    SetReady, StartMatch, Chat, QueueJoin, QueueLeave, InputFrame, Checksum, MatchResult, Ping,
    ResultReport, Away,   // hosted battles (BattleProtocol.h); older servers ignore them
    ClockRate,            // game speed the client's simulation asks for (match modes); older servers ignore it
    MarkupPause,          // MARKUP on a player's client: pause (1) / resume (0) the match for everyone; older servers ignore it
    LivePatchCommit,      // the pausing client's accepted LivePatch edits at the stop tick (Stage 50); older servers ignore it
    Voice,                // voice packet (engine/voice/VoiceFormat.h) when the transport has no datagram path; older servers ignore it
    VoiceControl,         // voice mute / block / whisper / pose / channel subscription (VoiceControlMsg); older servers ignore it
    // server -> client
    Welcome = 64, Error, RoomList, RoomState, QueueStatus, MatchStart, TickBatch, SlotControl,
    PlayerStatus, Desync, MatchEnd, ChatMsg, Pong,
    MatchPayload,         // hosted battles: start payload before MatchStart (BattleProtocol.h)
    ClockRateSet,         // the match clock now runs at this rate from this tick; older clients ignore it
    MatchPause,           // the match is paused at a tick by a player's MARKUP (or resumed); older clients ignore it
    LivePatchApply,       // edits another player accepted in MARKUP, to apply at the stop tick (Stage 50)
    VoiceRelayed,         // a relayed voice packet when the transport has no datagram path; older clients ignore it
};

enum class ErrorCode : uint16_t {
    None = 0, Version, BadRequest, NoSuchRoom, RoomFull, DataMismatch, NotHost, NotReady, InGame, NoSuchQueue, ServerFull,
    NumericMode,   // this side was built in the float numeric mode: lockstep needs deterministic (LockstepMode.h)
};

// A playable map as both sides see it. dataHash = hashFileContents({rules, map}): players can only
// meet on byte-identical game data, otherwise the lockstep simulation would desync.
struct MapInfo {
    std::string file;               // relative to the game folder, e.g. "maps/valley.json"
    std::string title;
    uint64_t dataHash = 0;
    std::vector<uint8_t> slotTeams; // team of each player slot (index 0 = slot 1)
    uint8_t players() const { return uint8_t(slotTeams.size()); }
};

struct RoomSettings {
    uint32_t tickRate = 20;
    uint32_t inputDelay = 2;          // ticks between issuing a command and its execution
    uint32_t rollbackWindow = 8;      // ticks a client may predict ahead of confirmation (0 = pure lockstep)
    uint32_t lagToleranceMs = 300;    // the server waits this long past a tick's time for late inputs
    uint32_t checksumInterval = 20;   // ticks between desync checks
    uint32_t spectatorDelayTicks = 60;
    bool allowSpectators = true;
};

enum class SlotKind : uint8_t { Open = 0, Human = 1, Bot = 2, Closed = 3 };
enum class RoomPhase : uint8_t { Lobby = 0, InMatch = 1, Finished = 2 };

struct SlotEntry { SlotKind kind = SlotKind::Open; uint32_t clientId = 0; std::string name; bool ready = false; bool connected = true; };
struct Spectator { uint32_t clientId = 0; std::string name; };

struct RoomSummary {
    uint32_t id = 0;
    std::string name, gameId, mapFile, mapTitle;
    uint64_t dataHash = 0;
    uint8_t occupied = 0, slots = 0;
    RoomPhase phase = RoomPhase::Lobby;
};

struct RoomStateMsg {
    uint32_t id = 0, hostId = 0;
    std::string name, gameId;
    MapInfo map;
    RoomSettings settings;
    RoomPhase phase = RoomPhase::Lobby;
    bool matchmade = false;
    std::vector<SlotEntry> slots;   // one per map slot
    std::vector<Spectator> spectators;
};

struct QueueInfo { std::string id, title; uint8_t teams = 2, teamSize = 1; bool botFill = false; };

struct HelloMsg {
    uint32_t protocol = kProtocolVersion;
    std::string name, gameId;
    uint64_t clientKey = 0, reconnectToken = 0;
    // Delta resume: the client still has the match running (network drop, not a restart). The
    // server then only sends confirmed input from resumeTick on instead of the whole history.
    uint64_t resumeSeed = 0;     // seed of the match the client still has (0 = none)
    uint32_t resumeTick = 0;     // the client's confirmedNext()
};
struct WelcomeMsg { uint32_t clientId = 0; uint64_t reconnectToken = 0; std::string serverName; bool resumed = false; std::vector<QueueInfo> queues; };
struct ErrorMsg { ErrorCode code = ErrorCode::None; NetText text; };

struct QueueStatusMsg { uint8_t state = 0; std::string queueId; uint32_t waitedSec = 0, inQueue = 0; }; // state: 0 idle, 1 searching, 2 found

struct MatchPlayer { uint8_t slot = 0, team = 0; SlotKind kind = SlotKind::Human; uint32_t clientId = 0; std::string name; };
struct MatchStartMsg {
    uint32_t roomId = 0;
    uint64_t seed = 0;
    RoomSettings settings;
    MapInfo map;
    std::string gameId;
    std::vector<MatchPlayer> players;
    uint8_t localSlot = 0;                // 0 = spectator
    std::vector<uint8_t> controlled;      // slots whose commands this client sends (own + hosted bots)
    bool resumed = false;                 // reconnect / late spectator: history follows in TickBatch
};

// Confirmed input for ticks [first, first + count). Commands carry their tick; empty ticks are implicit.
struct TickBatchMsg { uint32_t serverTick = 0, first = 0, count = 0; std::vector<Command> commands; };
struct InputFrameMsg { uint32_t tick = 0; std::vector<Command> commands; };
struct ChecksumMsg { uint32_t tick = 0; uint64_t hash = 0; };
// Game speed (GameModule::speedScale, e.g. a time-limit speed-up): rate in 1/65536 ticks per nominal tick.
// Client -> server (Msg::ClockRate): the rate its simulation is at, tick = its sim tick. Server -> client
// (Msg::ClockRateSet): every player asked for this rate, the match clock runs at it from nominal tick `tick`.
constexpr uint32_t kClockRateOne = 65536, kClockRateMin = 65536 / 4, kClockRateMax = 65536 * 4;
struct ClockRateMsg { uint32_t tick = 0; uint32_t rate = kClockRateOne; };
// MARKUP in a network match (LivePatch Stage 47, docs/markup.md "Multiplayer"): a player's client asks the server to
// pause (MarkupPauseMsg on=1). The server picks the stop tick past every client's reach (its horizon), confirms input
// up to it, then freezes the match clock; every client stops at exactly that tick and shows who paused. Only that
// client may resume; when it disconnects or leaves the pause becomes "orphaned" and any remaining player may resume.
struct MarkupPauseMsg { uint8_t on = 0; };
struct MatchPauseMsg {
    uint8_t paused = 0, bySlot = 0, orphaned = 0;
    uint32_t tick = 0, byClient = 0;
    std::string byName;
};
// LivePatch in a network match (Stage 50, docs/livepatch.md): the pausing client sends the player-0 live commands its
// accepted edit recorded at the stop tick (LivePatchCommit); the server checks them, keeps them as the first input of
// that tick (replays, the arbiter, late joiners) and relays them (LivePatchApply) to the other players, who apply
// them at the same tick before the match runs on.
struct LivePatchMsg { uint32_t tick = 0, byClient = 0, first = 0; std::vector<Command> commands; };   // first: index in the tick's list
inline constexpr size_t kLivePatchMaxCommands = 512;
// Voice chat (docs/voice-chat.md): packets travel as Conn datagrams; on transports without them (WebSocket) as
// Msg::Voice (client -> server) / Msg::VoiceRelayed (server -> client) carrying the same bytes after the type byte.
// VoiceControlMsg drives the server's VoiceRelay for this client. Pose is in centimetres (presentation data, never
// simulation state). ServerMute is honoured only from the room host.
// Welcome (relay -> client only): target is the id the relay knows this client by (standalone relay, VoiceRelayServer.h).
enum class VoiceOp : uint8_t { Mute = 1, Block = 2, Whisper = 3, Pose = 4, ClearPose = 5, Subscribe = 6, ServerMute = 7, Welcome = 8 };
struct VoiceControlMsg {
    VoiceOp op = VoiceOp::Mute;
    uint32_t target = 0;          // client id (Mute, Block, Whisper, ServerMute) or channel id (Subscribe)
    uint8_t on = 0;
    int32_t xCm = 0, yCm = 0, zCm = 0;   // Pose only
};
Bytes encode(const VoiceControlMsg&); bool decode(ByteReader&, VoiceControlMsg&);
Bytes encodeVoiceMessage(Msg type, const uint8_t* packet, size_t n);   // Msg::Voice / Msg::VoiceRelayed
struct MatchResultMsg { uint32_t tick = 0; int32_t result = 0; uint64_t hash = 0; };
struct PlayerStatusMsg { uint8_t slot = 0; uint8_t status = 0; }; // 0 connected, 1 disconnected, 2 left
struct DesyncMsg { uint32_t tick = 0; std::vector<std::pair<uint8_t, uint64_t>> hashes; };
struct MatchEndMsg { int32_t result = 0; NetText reason; /* empty = decided in the game */ std::vector<std::pair<uint8_t, int32_t>> ratingDelta; };
struct ChatMsg { uint32_t from = 0; std::string name, text; };

// ---- encoding
struct Writer : ByteWriter {
    explicit Writer(Msg t) { u8(uint8_t(t)); }
    void boolean(bool b) { u8(b ? 1 : 0); }
    void u64v(uint64_t v) { u64(v); }
};

void write(ByteWriter& w, const MapInfo& m);
bool read(ByteReader& r, MapInfo& m);
void write(ByteWriter& w, const RoomSettings& s);
bool read(ByteReader& r, RoomSettings& s);
void write(ByteWriter& w, const NetText& t);
bool read(ByteReader& r, NetText& t);
void writeCommands(ByteWriter& w, const std::vector<Command>& cmds);
bool readCommands(ByteReader& r, std::vector<Command>& cmds);

Bytes encode(const HelloMsg&);        bool decode(ByteReader&, HelloMsg&);
Bytes encode(const WelcomeMsg&);      bool decode(ByteReader&, WelcomeMsg&);
Bytes encode(const ErrorMsg&);        bool decode(ByteReader&, ErrorMsg&);
Bytes encode(const std::vector<RoomSummary>&); bool decode(ByteReader&, std::vector<RoomSummary>&);
Bytes encode(const RoomStateMsg&);    bool decode(ByteReader&, RoomStateMsg&);
Bytes encode(const QueueStatusMsg&);  bool decode(ByteReader&, QueueStatusMsg&);
Bytes encode(const MatchStartMsg&);   bool decode(ByteReader&, MatchStartMsg&);
Bytes encode(const TickBatchMsg&);    bool decode(ByteReader&, TickBatchMsg&);
Bytes encode(const InputFrameMsg&);   bool decode(ByteReader&, InputFrameMsg&);
Bytes encode(const ChecksumMsg&);     bool decode(ByteReader&, ChecksumMsg&);
Bytes encode(const ClockRateMsg&, bool fromServer);   bool decode(ByteReader&, ClockRateMsg&);
Bytes encode(const MatchResultMsg&);  bool decode(ByteReader&, MatchResultMsg&);
Bytes encode(const MarkupPauseMsg&);  bool decode(ByteReader&, MarkupPauseMsg&);
Bytes encode(const MatchPauseMsg&);   bool decode(ByteReader&, MatchPauseMsg&);
Bytes encode(const LivePatchMsg&, bool fromServer); bool decode(ByteReader&, LivePatchMsg&);
Bytes encode(const PlayerStatusMsg&); bool decode(ByteReader&, PlayerStatusMsg&);
Bytes encode(const DesyncMsg&);       bool decode(ByteReader&, DesyncMsg&);
Bytes encode(const MatchEndMsg&);     bool decode(ByteReader&, MatchEndMsg&);
Bytes encode(Msg type, const ChatMsg&); bool decode(ByteReader&, ChatMsg&); // Msg::Chat (c->s) or Msg::ChatMsg (s->c)

// Small requests built inline by NetClient (type + a few fields) use Writer directly.
inline Msg peekType(const Bytes& b) { return b.empty() ? Msg(0) : Msg(b[0]); }

} // namespace aiverse::net
