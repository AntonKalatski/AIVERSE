// Voice chat in the lobby/match server (docs/voice-chat.md): relay membership follows rooms, packets are routed by
// engine/voice/VoiceRelay. The server never decodes voice and never stores it.
#include "ServerInternal.h"

#include <algorithm>

namespace aiverse::net {

void Server::Impl::syncVoice() {
    voice.setSettings(cfg.voiceRelay);
    std::vector<uint32_t> present;
    for (auto& [rid, room] : rooms) {
        for (size_t s = 0; s < room->slots.size(); ++s) {
            const SlotEntry& e = room->slots[s];
            if (e.kind != SlotKind::Human || !e.clientId) continue;
            const uint8_t team = s < room->map.slotTeams.size() ? room->map.slotTeams[s] : uint8_t(s + 1);
            voice.addMember(e.clientId, rid, team, false);
            present.push_back(e.clientId);
        }
        for (uint32_t sp : room->spectators) { voice.addMember(sp, rid, 0, true); present.push_back(sp); }
    }
    std::sort(present.begin(), present.end());
    for (auto& [cid, c] : clients)
        if (voice.hasMember(cid) && !std::binary_search(present.begin(), present.end(), cid)) voice.removeMember(cid);
    // Members whose client record is gone entirely.
    std::vector<uint32_t> gone;
    for (uint32_t id : voice.memberIds()) if (!clients.count(id)) gone.push_back(id);
    for (uint32_t id : gone) voice.removeMember(id);
}

void Server::Impl::onVoice(Client& c, const uint8_t* packet, size_t n) {
    voice.route(c.id, {packet, n}, now, [&](uint32_t listener, std::span<const uint8_t> bytes) {
        Client* l = client(listener);
        if (!l || !l->conn) return;
        Bytes b(bytes.begin(), bytes.end());
        if (!l->conn->sendDatagram(b)) l->conn->send(encodeVoiceMessage(Msg::VoiceRelayed, b.data(), b.size()));
    });
}

void Server::Impl::onVoiceControl(Client& c, ByteReader& r) {
    VoiceControlMsg m;
    if (!decode(r, m)) return;
    switch (m.op) {
    case VoiceOp::Mute: voice.setMuted(c.id, m.target, m.on); break;
    case VoiceOp::Block: voice.setBlocked(c.id, m.target, m.on); break;
    case VoiceOp::Whisper: voice.setWhisperTarget(c.id, m.on ? m.target : 0); break;
    case VoiceOp::Pose: voice.setPose(c.id, float(m.xCm) / 100.f, float(m.yCm) / 100.f, float(m.zCm) / 100.f); break;
    case VoiceOp::ClearPose: voice.clearPose(c.id); break;
    case VoiceOp::Subscribe: if (m.target <= 255) voice.subscribe(c.id, uint8_t(m.target), m.on); break;
    case VoiceOp::ServerMute: {
        Room* room = this->room(c.roomId);
        if (room && room->hostId == c.id && m.target != c.id) {
            voice.setServerMuted(m.target, m.on);
            log("voice: host %u %s client %u", c.id, m.on ? "muted" : "unmuted", m.target);
        }
        break;
    }
    case VoiceOp::Welcome: break;   // relay -> client only
    }
}

const voice::VoiceRelay& Server::voiceRelay() const { return impl_->voice; }

} // namespace aiverse::net
