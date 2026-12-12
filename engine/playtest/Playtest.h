// AIVERSE agent playtest (docs/playtest.md): bots play a project and an observer looks for crashes, dead ends and stuck
// objects, collects per-player statistics and keeps a top-down frame of every incident. The report (PlaytestReport.cpp)
// folds many runs into balance numbers and a Markdown / HTML page with frames, replays and repro commands.
//
// Shared by every project and read-only: the observer only reads the simulation (ECS Transform / Owner, events, executed commands)
// and the optional diagnostic source "playtest.intent" that a gameplay module registers to say which objects are trying
// to move where. It never submits commands, never touches simulation state and is not part of any checksum.
// Bots act through the ordinary player command stream (Simulation::submit), the same input a human player's UI sends.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "../data/Json.h"
#include "../sim/Simulation.h"

namespace aiverse::playtest {

// Diagnostic source a gameplay module may register (Simulation::registerDiagnosticSource). reader(tick) returns
//   {"bounds": [x0, z0, x1, z1],                          optional world rectangle for frames
//    "terrain": {"w": W, "h": H, "rows": ["#..", ...]},    optional coarse blocked cells ('#') over bounds, row 0 = z0
//    "movers": [[entityPacked, x, z, goalX, goalZ], ...]}  objects that currently want to move (for stuck detection)
inline constexpr const char* kIntentSource = "playtest.intent";

enum class IncidentKind : uint8_t { Crash, ScriptError, Stuck, DeadEnd, Idle, Frozen, Timeout, Nondeterministic };
const char* incidentKindName(IncidentKind k);
// true for kinds that fail a playtest run (crash, script error, nondeterminism); the rest are findings to review
bool incidentIsFailure(IncidentKind k);

struct Config {
    uint32_t sampleTicks = 0;        // observation period; 0 = one game second
    double stuckSeconds = 30;        // a mover that stays within stuckDistance this long is stuck
    double stuckDistance = 1.0;      // world units
    double stuckClusterCell = 8.0;   // stuck movers within one cell of this size form one incident; later ones there add to it
    double stuckArriveRadius = 2.0;  // a mover this close to its goal is waiting at the destination (crowd), not stuck
    double deadEndSeconds = 180;     // a player that keeps commanding but sees no own event / object count change
    double idleSeconds = 240;        // an alive player that issues no command at all
    double frozenSeconds = 90;       // nothing moves and no event happens anywhere
    std::vector<uint8_t> passiveSlots;   // slots that legitimately never command (waves, monsters): no idle / dead end
    size_t maxIncidents = 64;
    bool frames = true;              // top-down PNG frame of every incident (up to maxFrames) and a timeline
    int frameSize = 384;             // pixels on the long side (the frame keeps the world's aspect)
    size_t maxFrames = 24;
    double timelineSeconds = 120;    // overview frame every N game seconds (0 = none); always one at the end
};

struct Incident {
    IncidentKind kind = IncidentKind::Crash;
    uint32_t tick = 0;
    uint8_t player = 0;              // 0 = world / not one player
    uint64_t entity = 0;             // Entity::packed() of the first object involved (0 = none)
    uint32_t count = 1;              // objects in a stuck cluster (all episodes at that spot)
    uint32_t repeats = 1;            // stuck: how many times objects got stuck at this spot in the run
    double x = 0, z = 0;             // where (world units), when known
    double goalX = 0, goalZ = 0;     // stuck: where the objects wanted to go
    bool hasPos = false, hasGoal = false;
    std::string detail;
    int frame = -1;                  // index into Observer::frames(), -1 = none
};

struct Frame {
    uint32_t tick = 0;
    std::string label;               // "incident-3", "timeline-120s", "final"
    std::vector<uint8_t> png;
};

struct PlayerStats {
    uint8_t slot = 0, team = 0;
    std::string name;
    bool passive = false;
    bool alive = true;
    uint64_t commands = 0;
    uint32_t objectsPeak = 0, objectsFinal = 0;
    uint64_t events = 0;             // events attributed to this player (SimEvent::player)
    std::map<std::string, int64_t> counters;   // module-labelled numbers (built / lost / gathered ...), set by the host
};

class Observer {
public:
    explicit Observer(Config cfg = {}) : cfg_(std::move(cfg)) {}
    // Call once after Simulation::setup, before the first step.
    void begin(Simulation& sim);
    // Call after every Simulation::step (and after the host's own bookkeeping of the tick's events).
    void afterStep(Simulation& sim);
    // The host caught an exception from the simulation or a bot, or the script log reported an error.
    void noteCrash(Simulation& sim, const std::string& what);
    void noteScriptError(Simulation& sim, const std::string& what);
    void addIncident(Simulation& sim, Incident in);
    // Call once when the run ends (winner, draw or time limit). Adds the timeout incident and the final frame.
    void finish(Simulation& sim, bool timeLimit);

    const std::vector<Incident>& incidents() const { return incidents_; }
    const std::vector<Frame>& frames() const { return frames_; }
    std::vector<PlayerStats>& players() { return players_; }
    const std::vector<PlayerStats>& players() const { return players_; }
    bool hasIntent() const { return bool(intent_); }
    uint64_t droppedIncidents() const { return dropped_; }

    // One run as JSON (schema "aiverse.playtest.run/1"); frame paths are "<framePrefix><label>.png".
    Json toJson(const Simulation& sim, const std::string& framePrefix) const;

private:
    struct Mover { double ax = 0, az = 0; uint32_t anchorTick = 0; bool reported = false; uint32_t seen = 0; };
    struct Watch { uint32_t progressTick = 0, commandTick = 0; uint32_t objects = 0; bool deadEndReported = false, idleReported = false; };

    void sample(Simulation& sim);
    int captureFrame(Simulation& sim, const std::string& label, const Incident* focus);
    void readIntent(Simulation& sim, Json& out);

    Config cfg_;
    uint32_t sampleTicks_ = 20, tickRate_ = 20;
    Simulation::DiagnosticReader intent_;
    Json terrain_;
    double bounds_[4] = {0, 0, 0, 0};
    bool hasBounds_ = false;
    std::vector<Incident> incidents_;
    std::vector<Frame> frames_;
    std::vector<PlayerStats> players_;
    std::vector<Watch> watch_;
    std::map<uint64_t, Mover> movers_;
    std::map<std::pair<int64_t, int64_t>, size_t> stuckCells_;   // cluster cell -> incident index (repeats merge)
    size_t commandCursor_ = 0;
    uint32_t lastActivityTick_ = 0, nextTimeline_ = 0;
    bool frozenReported_ = false, finished_ = false;
    uint64_t dropped_ = 0;
    uint32_t endTick_ = 0;
    int result_ = 0;
};

// Encode RGBA8 (top-down rows) as PNG.
std::vector<uint8_t> encodePng(int w, int h, const std::vector<uint8_t>& rgba);

// ---------------------------------------------------------------- report (PlaytestReport.cpp)
// Fold run JSONs (Observer::toJson, plus host fields "map", "seed", "winner", "replay", "repro") into a summary:
// classes per run, incidents by kind, win rate per slot with a 95% Wilson interval and an imbalance flag, match length.
Json summarize(const std::vector<Json>& runs);
// Human report pages; frame / replay paths are kept relative to the report folder.
std::string reportMarkdown(const Json& summary, const std::vector<Json>& runs);
std::string reportHtml(const Json& summary, const std::vector<Json>& runs);
// Run class: a failure ("crash" | "error" | "nondeterministic") or else the outcome ("win" | "draw" | "timeout").
// Stuck objects, dead ends, idle players and frozen worlds are findings counted per run, not a class.
std::string classify(const Json& run);

} // namespace aiverse::playtest
