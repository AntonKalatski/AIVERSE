#include "VoiceRelay.h"

#include <algorithm>

namespace aiverse::voice {

void VoiceRelay::addMember(uint32_t id, uint32_t group, uint8_t team, bool spectator) {
    Member& m = members_[id];
    m.group = group;
    m.team = team;
    m.spectator = spectator;
}

void VoiceRelay::removeMember(uint32_t id) {
    members_.erase(id);
    for (auto it = blocks_.begin(); it != blocks_.end();) it = (it->first == id || it->second == id) ? blocks_.erase(it) : std::next(it);
    for (auto& [_, m] : members_) {
        m.muted.erase(id);
        if (m.whisper == id) m.whisper = 0;
    }
}

void VoiceRelay::setPose(uint32_t id, float x, float y, float z) {
    if (auto it = members_.find(id); it != members_.end()) { it->second.x = x; it->second.y = y; it->second.z = z; it->second.hasPose = true; }
}
void VoiceRelay::clearPose(uint32_t id) { if (auto it = members_.find(id); it != members_.end()) it->second.hasPose = false; }
void VoiceRelay::setServerMuted(uint32_t id, bool muted) { if (auto it = members_.find(id); it != members_.end()) it->second.serverMuted = muted; }
void VoiceRelay::setMuted(uint32_t listener, uint32_t speaker, bool muted) {
    if (auto it = members_.find(listener); it != members_.end()) { if (muted) it->second.muted.insert(speaker); else it->second.muted.erase(speaker); }
}
void VoiceRelay::setBlocked(uint32_t a, uint32_t b, bool on) {
    if (a == b) return;
    const auto key = std::minmax(a, b);
    if (on) blocks_.insert({key.first, key.second}); else blocks_.erase({key.first, key.second});
}
void VoiceRelay::setWhisperTarget(uint32_t id, uint32_t target) { if (auto it = members_.find(id); it != members_.end()) it->second.whisper = target == id ? 0 : target; }
void VoiceRelay::subscribe(uint32_t id, uint8_t channel, bool on) {
    if (channel < kVoiceCustomChannel) return;
    if (auto it = members_.find(id); it != members_.end()) { if (on) it->second.channels.insert(channel); else it->second.channels.erase(channel); }
}

bool VoiceRelay::blocked(uint32_t a, uint32_t b) const {
    const auto key = std::minmax(a, b);
    return blocks_.count({key.first, key.second}) != 0;
}

bool VoiceRelay::hears(const Member& sp, uint32_t speakerId, const Member& li, uint32_t listenerId, uint8_t channel) const {
    if (listenerId == speakerId || li.group != sp.group) return false;
    if (li.muted.count(speakerId) || blocked(speakerId, listenerId)) return false;
    if (sp.spectator && !li.spectator && !settings_.spectatorsTalkToPlayers) return false;
    if (!sp.spectator && li.spectator && !settings_.spectatorsHearPlayers) return false;
    switch (channel) {
    case uint8_t(VoiceChannel::All): return true;
    case uint8_t(VoiceChannel::Team): return li.team == sp.team && li.spectator == sp.spectator;
    case uint8_t(VoiceChannel::Proximity): {
        if (!sp.hasPose || !li.hasPose) return false;
        const float dx = li.x - sp.x, dy = li.y - sp.y, dz = li.z - sp.z;
        return dx * dx + dy * dy + dz * dz <= settings_.proximityRadius * settings_.proximityRadius;
    }
    case uint8_t(VoiceChannel::Direct): return sp.whisper == listenerId;
    default: return channel >= kVoiceCustomChannel && li.channels.count(channel) != 0;
    }
}

std::vector<uint32_t> VoiceRelay::listeners(uint32_t speaker, uint8_t channel) const {
    std::vector<uint32_t> out;
    const auto sp = members_.find(speaker);
    if (sp == members_.end()) return out;
    for (const auto& [id, li] : members_)
        if (hears(sp->second, speaker, li, id, channel)) out.push_back(id);
    return out;
}

int VoiceRelay::route(uint32_t sender, std::span<const uint8_t> datagram, uint64_t nowMs, const Deliver& deliver) {
    ++stats_.received;
    const auto h = peekVoicePacket(datagram.data(), datagram.size());
    if (!h) { ++stats_.malformed; return 0; }
    auto spIt = members_.find(sender);
    if (spIt == members_.end()) { ++stats_.unknownSender; return 0; }
    Member& sp = spIt->second;
    // Token bucket.
    if (!sp.primed) { sp.primed = true; sp.tokens = settings_.burstPackets; sp.lastRefill = nowMs; }
    if (nowMs > sp.lastRefill) {
        sp.tokens = std::min<double>(settings_.burstPackets, sp.tokens + double(nowMs - sp.lastRefill) * settings_.maxPacketsPerSec / 1000.0);
        sp.lastRefill = nowMs;
    }
    if (sp.tokens < 1.0) { ++stats_.rateLimited; return 0; }
    sp.tokens -= 1.0;
    if (sp.serverMuted) { ++stats_.refused; return 0; }
    scratch_.assign(datagram.begin(), datagram.end());
    for (int i = 0; i < 4; ++i) scratch_[2 + size_t(i)] = uint8_t(sender >> (8 * i));
    int n = 0;
    for (const auto& [id, li] : members_) {
        if (!hears(sp, sender, li, id, h->channel)) continue;
        deliver(id, scratch_);
        ++n;
    }
    stats_.forwarded += uint64_t(n);
    return n;
}

} // namespace aiverse::voice
