// AIVERSE VOICE · standalone voice relay (party voice, voice outside a match, games that do not run the AIVERSE match
// server) and its client side.
//
// Admission reuses match tickets (engine/net/MatchTicket.h) as voice tokens: whoever runs the party or lobby (the
// game's online backend, `aiverse_battle ticket`, a game server) shares the relay's 32-byte key and issues a ticket
// per player with issueVoiceTicket():
//   claims.matchId  = the voice room (a party, a lobby, a squad): members of one room hear each other;
//   claims.slot     = team inside the room (1..255; 0 is issued as 1: one team, the Team channel is the whole room);
//   claims.playerId = the stable account id; reconnecting with the same ticket keeps the member id;
//   claims.compatHash = voiceCompatHash(), so a voice token is never accepted by a battle server and vice versa.
// The client connects over the secure UDP transport (SecureUdp.h: encrypted, NAT-rebinding safe), receives a Welcome
// with its member id and then sends and receives voice packets as datagrams. Routing, mutes, blocks, whisper, custom
// channels and rate limits are the shared VoiceRelay; the relay never decodes, mixes or stores audio.
//
//   VoiceRelayServer relay({.serverKey = key});   relay.open(27030);   each tick: relay.update(nowMs);
//   VoiceRelayClient c(net::connectSecure(ticket));   VoiceChat chat(&audio, c.link());
//   each frame: c.update(nowMs); chat.setLocalId(c.localId()); chat.update(dt, nowMs);
//
// Native builds only (browsers have no UDP; a web client reaches voice through the match server's WebSocket path).
#pragma once
#ifndef __EMSCRIPTEN__
#include "VoiceLink.h"
#include "VoiceRelay.h"
#include "engine/net/Protocol.h"
#include "engine/net/SecureUdp.h"
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::voice {

// Compatibility hash every voice ticket carries (wire version of the voice packets).
uint64_t voiceCompatHash();

// Issues a voice ticket for one player. ttlMs bounds the connect and reconnects (a party session: hours).
net::ClientTicket issueVoiceTicket(const net::Key& relayKey, uint64_t room, const std::string& playerId, uint8_t team,
                                   const std::string& relayAddress, uint64_t ttlMs, uint64_t nowUnixMs = net::unixMs());

struct VoiceRelayServerConfig {
    net::Key serverKey{};
    RelaySettings relay;
    uint32_t maxMembers = 4096;
    uint32_t maxRoomSize = 64;                       // members per voice room; more are refused at the handshake
    std::function<uint64_t()> clock = net::unixMs;   // ticket expiry clock (tests use a fake one)
    net::SecureLinkConfig link;
};

struct VoiceRelayMember {
    uint32_t id = 0;
    uint64_t room = 0;
    std::string playerId;
    uint8_t team = 0;
    bool connected = false;
};

struct VoiceRelayServerStats { uint64_t accepted = 0, reconnects = 0, refusedFull = 0, closed = 0, controls = 0; };

class VoiceRelayServer {
public:
    explicit VoiceRelayServer(VoiceRelayServerConfig cfg);
    ~VoiceRelayServer();
    VoiceRelayServer(const VoiceRelayServer&) = delete;
    VoiceRelayServer& operator=(const VoiceRelayServer&) = delete;
    bool open(uint16_t port, bool loopbackOnly = false);
    void attach(std::unique_ptr<net::DatagramPort> port);   // SimNet in tests
    uint16_t port() const;
    // Accepts connections, pumps every session, routes voice. Call every few milliseconds (voice is 50 packets/s).
    void update(uint64_t nowMs);
    // Moderation from the operator / backend (not reachable from clients).
    void setServerMuted(uint32_t member, bool muted) { relay_.setServerMuted(member, muted); }
    bool kick(uint32_t member);
    std::vector<VoiceRelayMember> members() const;
    const VoiceRelay& relay() const { return relay_; }
    const VoiceRelayServerStats& stats() const { return stats_; }
    const net::SecureStats& transportStats() const { return listener_.stats(); }
private:
    struct Session {
        VoiceRelayMember info;
        std::unique_ptr<net::Conn> conn;
    };
    uint32_t groupOf(uint64_t room);
    size_t roomSize(uint64_t room) const;
    void drop(Session& s);
    void deliver(uint32_t listener, std::span<const uint8_t> bytes);
    VoiceRelayServerConfig cfg_;
    net::SecureListener listener_;
    VoiceRelay relay_;
    std::map<uint32_t, Session> sessions_;                       // by member id
    std::map<std::pair<uint64_t, std::string>, uint32_t> ids_;  // (room, playerId) -> member id, kept for reconnects
    std::map<uint64_t, uint32_t> groups_;                       // room -> VoiceRelay group
    uint32_t nextId_ = 1, nextGroup_ = 1;
    uint64_t now_ = 0;
    VoiceRelayServerStats stats_;
};

// Client side of the standalone relay: owns the connection, answers link() for VoiceChat.
class VoiceRelayClient {
public:
    explicit VoiceRelayClient(std::unique_ptr<net::Conn> conn);
    void update(uint64_t nowMs);
    bool connected() const { return conn_ && conn_->state() == net::ConnState::Connected; }
    bool closed() const { return !conn_ || conn_->state() == net::ConnState::Closed; }
    uint32_t localId() const { return localId_; }   // 0 until the relay's Welcome arrives
    // Send/recv/control for VoiceChat. The client must outlive the VoiceChat that uses the link.
    VoiceLink link();
    // Custom channel subscription (channels >= kVoiceCustomChannel), e.g. a squad inside the party.
    void subscribe(uint8_t channel, bool on);
    net::Conn* conn() { return conn_.get(); }
private:
    void control(const net::VoiceControlMsg& m);
    std::unique_ptr<net::Conn> conn_;
    std::deque<std::vector<uint8_t>> in_;
    uint32_t localId_ = 0;
};

} // namespace aiverse::voice
#endif
