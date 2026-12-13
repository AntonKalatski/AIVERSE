#pragma once
// Building functional modules: public runtime vocabulary shared by the
// world owner (BuildingWorldRuntime), gameplay/AI readers, MCP and Studio.
// Game-independent: a module is any operable socket of a generated building
// (personnel door, small/large gate, sliding roof, operable window).
// Canonical state lives in the persistent ECS resource BuildingEcsSceneCollection;
// everything here is derived from it on the authoritative world thread.
#include "engine/buildings/BuildingEcsRuntime.h"
#include "engine/data/Json.h"
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::building {

enum class BuildingModuleAction : uint8_t { Close = 0, Open = 1, Toggle = 2 };
inline const char* buildingModuleActionName(BuildingModuleAction a) {
    switch (a) {
        case BuildingModuleAction::Close: return "close";
        case BuildingModuleAction::Open: return "open";
        case BuildingModuleAction::Toggle: return "toggle";
    }
    return "unknown";
}
inline bool parseBuildingModuleAction(const std::string& text, BuildingModuleAction& out) {
    if (text == "close") { out = BuildingModuleAction::Close; return true; }
    if (text == "open") { out = BuildingModuleAction::Open; return true; }
    if (text == "toggle") { out = BuildingModuleAction::Toggle; return true; }
    return false;
}
// Existing shared Command envelope: param 0/1 are the legacy binary
// aperture commands, 2..5 are lift commands, 6 is the module toggle.
constexpr int64_t kBuildingModuleToggleParam = 6;
constexpr uint16_t kBuildingModuleMaxStep = 250; // permille per fixed tick

inline const char* buildingModuleKindName(BuildingFeatureKind kind) {
    switch (kind) {
        case BuildingFeatureKind::PersonnelDoor: return "door";
        case BuildingFeatureKind::SmallGate: return "small-gate";
        case BuildingFeatureKind::LargeGate: return "large-gate";
        case BuildingFeatureKind::SlidingRoof: return "roof";
        case BuildingFeatureKind::Window: return "window";
        default: return "other";
    }
}

// Read-only per-socket view for gameplay, AI, MCP and Studio.
struct BuildingModuleState {
    std::string socketId;
    BuildingFeatureKind kind = BuildingFeatureKind::PersonnelDoor;
    uint32_t featureIndex = 0;
    uint16_t physicalPermille = 0; // 0 closed .. 1000 fully open
    bool open = false;             // fully open endpoint
    bool moving = false;
    bool targetOpen = false;       // direction while moving
    uint16_t stepPermille = 0;     // effective travel per tick while moving
    uint64_t revision = 0;
    bool traversable = false;      // committed, graph-acknowledged and fully open
};

enum class BuildingModuleEventKind : uint8_t {
    StartedOpening = 0, StartedClosing = 1, Opened = 2, Closed = 3, Stalled = 4, Reversed = 5
};
inline const char* buildingModuleEventName(BuildingModuleEventKind k) {
    switch (k) {
        case BuildingModuleEventKind::StartedOpening: return "started-opening";
        case BuildingModuleEventKind::StartedClosing: return "started-closing";
        case BuildingModuleEventKind::Opened: return "opened";
        case BuildingModuleEventKind::Closed: return "closed";
        case BuildingModuleEventKind::Stalled: return "stalled";
        case BuildingModuleEventKind::Reversed: return "reversed";
    }
    return "unknown";
}
struct BuildingModuleEvent {
    uint64_t sceneId = 0;
    std::string socketId;
    BuildingModuleEventKind kind = BuildingModuleEventKind::Opened;
    uint16_t physicalPermille = 0;
    uint32_t tick = 0; // fixed tick that committed the change
};

// World resource rewritten by the "building.world" system every tick
// (derived, not persisted): gameplay and AI systems registered after it
// read the transitions of the current tick. Replay regenerates it exactly.
struct BuildingModuleEventLog {
    uint32_t tick = 0;
    std::vector<BuildingModuleEvent> events;
};

// Deterministic transition detection from two committed canonical records
// of the same scene (socket order is the stable authored order).
inline void buildingModuleTransitions(uint64_t sceneId, uint32_t tick,
                                      const std::vector<BuildingEcsLeafState>& before,
                                      const std::vector<BuildingEcsLeafState>& after,
                                      bool graphAcknowledged,
                                      std::vector<BuildingModuleEvent>& out) {
    if (before.size() != after.size()) return;
    for (size_t i = 0; i < after.size(); ++i) {
        const auto& a = before[i];
        const auto& b = after[i];
        if (a.socketId != b.socketId) return;
        auto emit = [&](BuildingModuleEventKind kind) {
            out.push_back({sceneId, b.socketId, kind, b.physicalPermille, tick});
        };
        const bool startedNow = b.moving && !a.moving;
        if (startedNow) emit(b.targetOpen ? BuildingModuleEventKind::StartedOpening
                                          : BuildingModuleEventKind::StartedClosing);
        else if (a.moving && b.moving && a.targetOpen != b.targetOpen) emit(BuildingModuleEventKind::Reversed);
        if (b.physicalPermille != a.physicalPermille) {
            if (b.physicalPermille == 1000) emit(BuildingModuleEventKind::Opened);
            else if (b.physicalPermille == 0) emit(BuildingModuleEventKind::Closed);
        } else if (a.moving && b.moving && graphAcknowledged) {
            // A committed tick without progress: swept obstruction or a
            // physical publication refusal. The motion stays requested.
            emit(BuildingModuleEventKind::Stalled);
        }
    }
}

inline Json buildingModuleStateJson(const BuildingModuleState& s) {
    Json row = Json::object();
    row.set("socketId", Json::string(s.socketId));
    row.set("kind", Json::string(buildingModuleKindName(s.kind)));
    row.set("featureIndex", Json::number(int64_t(s.featureIndex)));
    row.set("permille", Json::number(int64_t(s.physicalPermille)));
    row.set("open", Json::fromBool(s.open));
    row.set("moving", Json::fromBool(s.moving));
    row.set("targetOpen", Json::fromBool(s.targetOpen));
    row.set("stepPermille", Json::number(int64_t(s.stepPermille)));
    row.set("revision", Json::string(std::to_string(s.revision)));
    row.set("traversable", Json::fromBool(s.traversable));
    return row;
}
inline Json buildingModuleEventJson(const BuildingModuleEvent& e) {
    Json row = Json::object();
    row.set("sceneId", Json::string(std::to_string(e.sceneId)));
    row.set("socketId", Json::string(e.socketId));
    row.set("event", Json::string(buildingModuleEventName(e.kind)));
    row.set("permille", Json::number(int64_t(e.physicalPermille)));
    row.set("tick", Json::number(int64_t(e.tick)));
    return row;
}

} // namespace aiverse::building
