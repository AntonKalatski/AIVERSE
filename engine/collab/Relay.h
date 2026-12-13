// COLLAB over the internet (docs/collab.md, C8): a room relay the game developer runs on any machine with a public
// address (their own VPS, a home server with a forwarded port). Nothing is hosted by AIVERSE.
//
// The hosting Studio keeps one WebSocket to the relay and registers a room; each participant dials the relay and
// names the room. The relay only forwards bytes: every frame is already sealed end to end with the invite key
// (Link.h), so the relay can neither read nor alter the session, and a participant without the key is refused by
// the host as on a LAN.
//
// Wire format. First message from any client: JSON text {"aiverseRelay":1,"role":"host"|"join","room":"<id>"}.
// Relay -> host: 'O'+u32 channel (participant arrived), 'D'+u32+payload, 'C'+u32 (participant gone),
//                'E'+text (refused, then closed). Host -> relay: 'D'+u32+payload, 'C'+u32 (drop that participant).
// Relay <-> participant: payload bytes unchanged.
// Invite address: "relay+ws://<relay-host>:<port>/<room>".
//
// Control and I/O only; GPU-TWIN: exempt — network plumbing, no computation to twin.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "engine/collab/Link.h"
#include "engine/net/Conn.h"

namespace aiverse::net { class WsListener; }

namespace aiverse::collab {

constexpr uint16_t kDefaultRelayPort = 47391;

// "relay+ws://host:port/room" -> ("ws://host:port", room). Room: 16..64 of [A-Za-z0-9_-].
bool parseRelayAddress(const std::string& address, std::string& wsUrl, std::string& room);
bool validRoom(const std::string& room);
std::string newRoomId();   // 32 random hex characters

struct RelayLimits {
    size_t maxRooms = 1000;
    size_t maxChannelsPerRoom = 32;
    size_t maxMessageBytes = kFrameBytes + 4096;
    uint64_t helloTimeoutMs = 10000;
};

class RelayServer {
public:
    explicit RelayServer(RelayLimits limits = {});
    ~RelayServer();
    bool listen(uint16_t port, bool loopbackOnly = false);   // native WebSocket listener; port 0 = free port
    uint16_t port() const;
    void addConn(std::unique_ptr<net::Conn> conn);           // any reliable connection (tests)
    void poll(uint64_t now);
    size_t rooms() const { return rooms_.size(); }
    size_t channels() const;
    size_t refused() const { return refused_; }

private:
    struct Client {
        int id;
        std::unique_ptr<net::Conn> conn;
        uint64_t since = 0;
        enum class Role { Unknown, Host, Join } role = Role::Unknown;
        std::string room;
        uint32_t channel = 0;   // join: its channel in the room
        bool dead = false;
        uint64_t closeAt = 0;   // refused host: closed once its reason had time to go out
    };
    struct Room { int host = 0; uint32_t nextChannel = 1; std::map<uint32_t, int> channels; };
    void onHello(Client& c, const net::Bytes& msg);
    void onHostMessage(Client& host, const net::Bytes& msg);
    void onJoinMessage(Client& join, const net::Bytes& msg);
    void kill(Client& c);
    void refuse(Client& c, const std::string& why);
    Client* find(int id);

    RelayLimits limits_;
    std::unique_ptr<net::WsListener> listener_;
    std::vector<Client> clients_;
    std::map<std::string, Room> rooms_;
    int nextId_ = 1;
    size_t refused_ = 0;
    uint64_t now_ = 0;
};

// Host side: keeps the room registered (reconnecting with backoff) and hands each participant arriving through the
// relay to the HostServer as an ordinary connection.
class RelayHost {
public:
    using Connect = ParticipantLink::Connect;
    RelayHost(HostServer& server, std::string wsUrl, std::string room, Connect connect = {});
    ~RelayHost();
    void poll(uint64_t now);
    bool registered() const { return registered_; }
    const std::string& error() const { return error_; }
    size_t reconnects() const { return reconnects_; }
    class Channel;

private:
    void lost(uint64_t now, const std::string& why);
    HostServer& server_;
    std::string url_, room_;
    Connect connect_;
    std::unique_ptr<net::Conn> conn_;
    std::map<uint32_t, std::shared_ptr<struct RelayChannelState>> channels_;
    bool registered_ = false;
    uint64_t retryAt_ = 0, backoff_ = 250;
    size_t reconnects_ = 0;
    std::string error_;
};

// Participant side: a connection to the relay that has already asked for `room`; use as ParticipantLink::Connect.
std::unique_ptr<net::Conn> connectViaRelay(const std::string& address, const ParticipantLink::Connect& dial = {});

} // namespace aiverse::collab
