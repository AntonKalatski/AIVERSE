#include "VoiceRelayServer.h"
#ifndef __EMSCRIPTEN__
#include "engine/net/Protocol.h"

namespace aiverse::voice {

uint64_t voiceCompatHash() {
    return net::compatibilityHash("aiverse-voice|wire:" + std::to_string(int(kVoiceWireVersion)));
}

net::ClientTicket issueVoiceTicket(const net::Key& relayKey, uint64_t room, const std::string& playerId, uint8_t team,
                                   const std::string& relayAddress, uint64_t ttlMs, uint64_t nowUnixMs) {
    net::TicketClaims c;
    c.matchId = room;
    c.playerId = playerId;
    c.slot = team ? team : 1;   // match tickets need a non-zero slot (openTicket); one team = the whole room
    c.compatHash = voiceCompatHash();
    c.expiresAtMs = nowUnixMs + ttlMs;
    return net::issueTicket(relayKey, c, relayAddress);
}

namespace {
net::SecureServerConfig listenerConfig(const VoiceRelayServerConfig& cfg, std::function<bool(const net::TicketClaims&)> admit) {
    net::SecureServerConfig sc;
    sc.serverKey = cfg.serverKey;
    sc.admit = std::move(admit);
    sc.clock = cfg.clock;
    sc.link = cfg.link;
    sc.link.redundancyMs = 0;   // control messages are rare; voice itself is datagrams
    sc.maxSessions = cfg.maxMembers;
    return sc;
}
} // namespace

VoiceRelayServer::VoiceRelayServer(VoiceRelayServerConfig cfg)
    : cfg_(std::move(cfg)),
      listener_(listenerConfig(cfg_, [this](const net::TicketClaims& c) {
          if (c.compatHash != voiceCompatHash() || c.playerId.empty()) return false;
          if (ids_.count({c.matchId, c.playerId})) return true;   // reconnect: the seat is kept
          if (roomSize(c.matchId) >= cfg_.maxRoomSize || sessions_.size() >= cfg_.maxMembers) {
              ++stats_.refusedFull;
              return false;
          }
          return true;
      })),
      relay_(cfg_.relay) {}

VoiceRelayServer::~VoiceRelayServer() = default;

bool VoiceRelayServer::open(uint16_t port, bool loopbackOnly) { return listener_.open(port, loopbackOnly); }
void VoiceRelayServer::attach(std::unique_ptr<net::DatagramPort> port) { listener_.attach(std::move(port)); }
uint16_t VoiceRelayServer::port() const { return listener_.port(); }

uint32_t VoiceRelayServer::groupOf(uint64_t room) {
    auto it = groups_.find(room);
    if (it != groups_.end()) return it->second;
    return groups_[room] = nextGroup_++;
}

size_t VoiceRelayServer::roomSize(uint64_t room) const {
    size_t n = 0;
    for (const auto& [id, s] : sessions_) n += s.info.room == room;
    return n;
}

void VoiceRelayServer::drop(Session& s) {
    if (s.conn) s.conn->close();
    s.conn.reset();
    relay_.removeMember(s.info.id);
    ++stats_.closed;
}

bool VoiceRelayServer::kick(uint32_t member) {
    auto it = sessions_.find(member);
    if (it == sessions_.end()) return false;
    ids_.erase({it->second.info.room, it->second.info.playerId});   // a kicked player needs a fresh ticket's seat again
    drop(it->second);
    sessions_.erase(it);
    return true;
}

void VoiceRelayServer::deliver(uint32_t listener, std::span<const uint8_t> bytes) {
    auto it = sessions_.find(listener);
    if (it == sessions_.end() || !it->second.conn) return;
    net::Bytes b(bytes.begin(), bytes.end());
    if (!it->second.conn->sendDatagram(b)) it->second.conn->send(net::encodeVoiceMessage(net::Msg::VoiceRelayed, b.data(), b.size()));
}

void VoiceRelayServer::update(uint64_t nowMs) {
    now_ = nowMs;
    for (auto& a : listener_.poll(nowMs)) {
        const auto key = std::make_pair(a.claims.matchId, a.claims.playerId);
        uint32_t id;
        auto known = ids_.find(key);
        if (known != ids_.end()) {
            id = known->second;
            ++stats_.reconnects;
        } else {
            id = nextId_++;
            ids_[key] = id;
        }
        Session& s = sessions_[id];
        if (s.conn) s.conn->close();
        s.info = {id, a.claims.matchId, a.claims.playerId, a.claims.slot, true};
        s.conn = std::move(a.conn);
        relay_.addMember(id, groupOf(a.claims.matchId), a.claims.slot, false);
        net::VoiceControlMsg w;
        w.op = net::VoiceOp::Welcome;
        w.target = id;
        w.on = 1;
        s.conn->send(net::encode(w));
        ++stats_.accepted;
    }
    const auto route = [&](uint32_t sender, const net::Bytes& b, size_t offset) {
        relay_.route(sender, {b.data() + offset, b.size() - offset}, nowMs,
                     [&](uint32_t l, std::span<const uint8_t> bytes) { deliver(l, bytes); });
    };
    std::vector<uint32_t> closed;
    for (auto& [id, s] : sessions_) {
        if (!s.conn) continue;
        s.conn->update(nowMs);
        if (s.conn->state() == net::ConnState::Closed) { closed.push_back(id); continue; }
        net::Bytes b;
        while (s.conn->recvDatagram(b)) route(id, b, 0);
        while (s.conn->recv(b)) {
            if (b.empty()) continue;
            switch (net::peekType(b)) {
            case net::Msg::Voice: route(id, b, 1); break;
            case net::Msg::VoiceControl: {
                ByteReader r(b.data() + 1, b.size() - 1);
                net::VoiceControlMsg m;
                if (!net::decode(r, m)) break;
                ++stats_.controls;
                switch (m.op) {
                case net::VoiceOp::Mute: relay_.setMuted(id, m.target, m.on); break;
                case net::VoiceOp::Block: relay_.setBlocked(id, m.target, m.on); break;
                case net::VoiceOp::Whisper: relay_.setWhisperTarget(id, m.on ? m.target : 0); break;
                case net::VoiceOp::Pose: relay_.setPose(id, float(m.xCm) / 100.f, float(m.yCm) / 100.f, float(m.zCm) / 100.f); break;
                case net::VoiceOp::ClearPose: relay_.clearPose(id); break;
                case net::VoiceOp::Subscribe: if (m.target <= 255) relay_.subscribe(id, uint8_t(m.target), m.on); break;
                case net::VoiceOp::ServerMute:   // operator only (setServerMuted)
                case net::VoiceOp::Welcome: break;
                }
                break;
            }
            default: break;   // nothing else travels on a voice relay connection
            }
        }
    }
    // A closed session keeps its member id for reconnects (ids_), but leaves the relay until it comes back.
    for (uint32_t id : closed) {
        Session& s = sessions_[id];
        drop(s);
        s.info.connected = false;
        sessions_.erase(id);
    }
}

std::vector<VoiceRelayMember> VoiceRelayServer::members() const {
    std::vector<VoiceRelayMember> v;
    for (const auto& [id, s] : sessions_) v.push_back(s.info);
    return v;
}

// ------------------------------------------------------------------ client
VoiceRelayClient::VoiceRelayClient(std::unique_ptr<net::Conn> conn) : conn_(std::move(conn)) {}

void VoiceRelayClient::update(uint64_t nowMs) {
    if (!conn_) return;
    conn_->update(nowMs);
    net::Bytes b;
    while (conn_->recvDatagram(b)) {
        if (in_.size() >= 256) in_.pop_front();
        in_.push_back(std::move(b));
    }
    while (conn_->recv(b)) {
        if (b.empty()) continue;
        if (net::peekType(b) == net::Msg::VoiceRelayed) {
            if (in_.size() >= 256) in_.pop_front();
            in_.emplace_back(b.begin() + 1, b.end());
        } else if (net::peekType(b) == net::Msg::VoiceControl) {
            ByteReader r(b.data() + 1, b.size() - 1);
            net::VoiceControlMsg m;
            if (net::decode(r, m) && m.op == net::VoiceOp::Welcome) localId_ = m.target;
        }
    }
}

void VoiceRelayClient::control(const net::VoiceControlMsg& m) {
    if (connected()) conn_->send(net::encode(m));
}

void VoiceRelayClient::subscribe(uint8_t channel, bool on) {
    net::VoiceControlMsg m;
    m.op = net::VoiceOp::Subscribe;
    m.target = channel;
    m.on = on ? 1 : 0;
    control(m);
}

VoiceLink VoiceRelayClient::link() {
    VoiceLink l;
    l.send = [this](const std::vector<uint8_t>& b) {
        if (!connected()) return false;
        if (conn_->sendDatagram(b)) return true;
        conn_->send(net::encodeVoiceMessage(net::Msg::Voice, b.data(), b.size()));
        return true;
    };
    l.recv = [this](std::vector<uint8_t>& b) {
        if (in_.empty()) return false;
        b = std::move(in_.front());
        in_.pop_front();
        return true;
    };
    l.control.mute = [this](uint32_t speaker, bool muted) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Mute; m.target = speaker; m.on = muted ? 1 : 0; control(m);
    };
    l.control.block = [this](uint32_t target, bool blocked) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Block; m.target = target; m.on = blocked ? 1 : 0; control(m);
    };
    l.control.whisper = [this](uint32_t target) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Whisper; m.target = target; m.on = target ? 1 : 0; control(m);
    };
    l.control.pose = [this](float x, float y, float z) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Pose;
        m.xCm = int32_t(x * 100.f); m.yCm = int32_t(y * 100.f); m.zCm = int32_t(z * 100.f);
        control(m);
    };
    return l;
}

} // namespace aiverse::voice
#endif
