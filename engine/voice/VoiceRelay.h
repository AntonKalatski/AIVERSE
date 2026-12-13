// AIVERSE VOICE · server-side routing of voice packets. Transport-agnostic, no codec, never decodes or records.
//
// A host server (the lobby/match server, the replica server, a standalone relay) registers members in groups (a room,
// a match, a party) and hands every received voice datagram to route(). The relay:
//   * validates the header (VoiceFormat.h) and drops anything malformed or oversized;
//   * rewrites the speaker field to the sender's member id, so nobody can speak as somebody else;
//   * applies a per-speaker token-bucket rate limit;
//   * refuses senders that may not talk (server-muted, spectators when spectators may not talk to players);
//   * picks listeners by channel: All (whole group), Team (same team), Proximity (listener pose within radius of the
//     speaker pose; members without a pose hear nothing on this channel), Direct (the speaker's whisper target);
//     custom channels (>= kVoiceCustomChannel) reach members subscribed to that channel id;
//   * skips listeners who muted the speaker and pairs where either side blocked the other (blocks are two-way).
// Spectators hear players unless spectatorsHearPlayers is false; players never hear spectators unless
// spectatorsTalkToPlayers is true.
//
// Control code (no GPU twin): a few hundred members per group, one header per packet.
#pragma once
#include "VoiceFormat.h"
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace aiverse::voice {

struct RelaySettings {
    float proximityRadius = 30.f;        // metres (world units) for the Proximity channel
    uint32_t maxPacketsPerSec = 60;      // 50 frames/s + end markers and slack
    uint32_t burstPackets = 20;
    bool spectatorsTalkToPlayers = false;
    bool spectatorsHearPlayers = true;
};

struct RelayStats { uint64_t received = 0, forwarded = 0, malformed = 0, rateLimited = 0, refused = 0, unknownSender = 0; };

class VoiceRelay {
public:
    using Deliver = std::function<void(uint32_t listener, std::span<const uint8_t> packet)>;

    explicit VoiceRelay(RelaySettings s = {}) : settings_(s) {}
    void setSettings(const RelaySettings& s) { settings_ = s; }
    const RelaySettings& settings() const { return settings_; }

    // Members. Adding an existing id updates group/team/spectator and keeps mutes, blocks and pose.
    void addMember(uint32_t id, uint32_t group, uint8_t team, bool spectator = false);
    void removeMember(uint32_t id);
    bool hasMember(uint32_t id) const { return members_.count(id) != 0; }
    void setPose(uint32_t id, float x, float y, float z);
    void clearPose(uint32_t id);
    void setServerMuted(uint32_t id, bool muted);     // moderation: this member's voice is dropped
    void setMuted(uint32_t listener, uint32_t speaker, bool muted);  // listener-side mute (saves the bandwidth too)
    void setBlocked(uint32_t a, uint32_t b, bool blocked);           // two-way
    void setWhisperTarget(uint32_t id, uint32_t target);             // 0 = none
    void subscribe(uint32_t id, uint8_t channel, bool on);           // custom channels

    // Routes one datagram received from `sender` at nowMs. deliver() is called once per listener with the packet
    // whose speaker field was rewritten. Returns the number of listeners.
    int route(uint32_t sender, std::span<const uint8_t> datagram, uint64_t nowMs, const Deliver& deliver);

    // Who would hear `speaker` on `channel` now (tests, Studio, MCP).
    std::vector<uint32_t> listeners(uint32_t speaker, uint8_t channel) const;
    const RelayStats& stats() const { return stats_; }
    size_t members() const { return members_.size(); }
    std::vector<uint32_t> memberIds() const { std::vector<uint32_t> v; for (const auto& [id, _] : members_) v.push_back(id); return v; }

private:
    struct Member {
        uint32_t group = 0;
        uint8_t team = 0;
        bool spectator = false, serverMuted = false, hasPose = false;
        float x = 0, y = 0, z = 0;
        uint32_t whisper = 0;
        std::set<uint32_t> muted;     // speakers this listener muted
        std::set<uint8_t> channels;   // custom channel subscriptions
        double tokens = 0;
        uint64_t lastRefill = 0;
        bool primed = false;
    };
    bool hears(const Member& sp, uint32_t speakerId, const Member& li, uint32_t listenerId, uint8_t channel) const;
    bool blocked(uint32_t a, uint32_t b) const;

    RelaySettings settings_;
    std::map<uint32_t, Member> members_;
    std::set<std::pair<uint32_t, uint32_t>> blocks_;   // (min, max)
    RelayStats stats_;
    std::vector<uint8_t> scratch_;
};

} // namespace aiverse::voice
