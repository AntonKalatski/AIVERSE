#pragma once
// Studio collaborative session (docs/collab.md, C5): what Scene shows of other participants.
// Pure helpers between MapCollabSession::status() and the Scene overlay / camera, kept out of the
// renderer so they are tested on every platform. Not a compute algorithm (a few peers per frame);
// no GPU twin applies.
#include <cstdint>
#include <string>
#include <vector>
#include "engine/data/Json.h"

namespace aiverse::editor {

struct CollabPeerMark {
    uint32_t actor = 0;
    std::string name, kind;                 // kind: "human" or "agent"
    uint8_t rgb[3] = {79, 140, 255};
    std::vector<std::string> selection;     // Studio object ids ("entity:@<id>", "light:<id>")
    bool hasCamera = false;
    float eye[3] = {0, 0, 0}, target[3] = {0, 0, 0};
    std::string agentStatus;                // presence agent.status, if any
};

// "#rrggbb" (case-insensitive) -> rgb; false leaves rgb untouched.
bool parseCollabColor(const std::string& text, uint8_t rgb[3]);

// Online peers other than the local actor, from MapCollabSession::status(). Malformed entries are skipped.
std::vector<CollabPeerMark> collabPeerMarks(const Json& status);

// Orbit camera that looks from `eye` at `target` (inverse of render::Camera::eye()). False when the two
// points coincide or are not finite.
struct CollabOrbit { float yaw = 0, pitch = 0, distance = 0; float target[3] = {0, 0, 0}; };
bool collabOrbitFromEye(const float eye[3], const float target[3], CollabOrbit& out);

// Presence patch for the local view: {"camera":{"pos":[...],"target":[...]},"selection":[...]}. Positions are
// rounded to centimetres so an idle camera does not resend presence every frame.
Json collabViewPresence(const float eye[3], const float target[3], const std::vector<std::string>& selection);

} // namespace aiverse::editor
