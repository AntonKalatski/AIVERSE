// COLLAB transport (docs/collab.md, stage C2): the session's JSON lines over net::Conn, sealed with the
// invite key.
//
// Natively the host listens with WebSocket (net::WsListener, reachable through a reverse proxy or the C8
// room relay too); tests use in-process loopback pairs. Every message is
//     nonce (24 bytes) || XChaCha20-Poly1305(invite key, nonce, ad, line)
// where ad binds the direction and a per-connection challenge the host sends first, so a message recorded
// on one connection is refused on another and a host message is never accepted as a participant's. Only
// holders of the invite key can join or read the document. A message that fails to open closes the link.
//
// Participants reconnect on their own with backoff (250 ms .. 5 s); the session layer resends pending
// changes after the welcome (Client), so a dropped link loses no work.
//
// GPU-TWIN: exempt — control and I/O (network transport), no bulk numeric work.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "engine/collab/Session.h"
#include "engine/net/Conn.h"
#include "engine/net/Crypto.h"

namespace aiverse::net { class WsListener; }

namespace aiverse::collab {

constexpr uint16_t kDefaultPort = 47390;

// "aiverse-collab:1:<address>#<64 hex key>", address like "ws://192.168.1.20:47390".
struct Invite {
    std::string address;
    net::Key key{};
    std::string text() const;
    static bool parse(const std::string& text, Invite& out);
    static Invite create(const std::string& address);   // fresh random key
};

// Sealing primitives (exposed for tests and the relay). Lines longer than kFrameBytes (a whole-document
// welcome) travel as several sealed frames; a receiver accepts at most kMaxLineBytes in total.
constexpr size_t kFrameBytes = size_t(1) << 20;
constexpr size_t kMaxLineBytes = size_t(256) << 20;
net::Bytes sealFrame(const net::Key& key, const std::string& ad, char more, const std::string& part);
bool openFrame(const net::Key& key, const std::string& ad, const net::Bytes& sealed, char& more, std::string& part);
// Sends one line as frames; receives frames into whole lines (false: tampered, wrong key or too long).
void sendLine(net::Conn& conn, const net::Key& key, const std::string& ad, const std::string& line);
struct LineReader {
    std::string partial;
    bool feed(const net::Key& key, const std::string& ad, const net::Bytes& sealed, std::vector<std::string>& lines);
};

class HostServer {
public:
    HostServer(Json document, net::Key key, Limits limits = {});
    ~HostServer();
    // WebSocket listener (native only); port 0 picks a free port.
    bool listen(uint16_t port, bool loopbackOnly = false);
    uint16_t port() const;
    // Any accepted reliable connection (loopback in tests, relay links).
    void addConn(std::unique_ptr<net::Conn> conn);
    void poll(uint64_t now);
    Host& host() { return host_; }
    size_t connections() const { return links_.size(); }
    size_t refused() const { return refused_; }   // links closed for a bad key, tampering or a protocol error

private:
    struct Link { int id; std::unique_ptr<net::Conn> conn; std::string challenge; LineReader reader; bool dead = false; };
    void deliver(const std::vector<Host::Out>& outs);
    void drop(Link& link);
    Host host_;
    net::Key key_;
    std::unique_ptr<net::WsListener> listener_;
    std::vector<Link> links_;
    int nextId_ = 1;
    size_t refused_ = 0;
};

class ParticipantLink {
public:
    using Connect = std::function<std::unique_ptr<net::Conn>(const std::string& address)>;
    enum class State { Offline, Connecting, Joined };
    // `client` must outlive the link. `connect` defaults to net::connectTo.
    ParticipantLink(Client& client, Invite invite, Connect connect = {});
    void poll(uint64_t now);
    // Sends a line the Client produced (edit / undo / presence); "" is ignored. Offline lines are dropped:
    // the Client keeps pending changes and presence and resends them after the next welcome.
    void send(const std::string& line);
    void disconnect();   // closes the link and stops reconnecting
    State state() const { return state_; }
    size_t reconnects() const { return reconnects_; }
    bool changed() { return client_.takeChanged(); }

private:
    void lost(uint64_t now);
    Client& client_;
    Invite invite_;
    Connect connect_;
    std::unique_ptr<net::Conn> conn_;
    std::string challenge_;
    LineReader reader_;
    State state_ = State::Offline;
    bool stopped_ = false;
    uint64_t retryAt_ = 0, backoff_ = 250;
    size_t reconnects_ = 0;
};

} // namespace aiverse::collab
