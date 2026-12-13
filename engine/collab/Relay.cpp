#include "engine/collab/Relay.h"
#include <algorithm>
#include <deque>
#include "engine/data/Json.h"
#include "engine/net/Crypto.h"
#include "engine/net/WebSocket.h"

namespace aiverse::collab {
namespace {
void putU32(net::Bytes& b, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(uint8_t(v >> s));
}
bool getU32(const net::Bytes& b, uint32_t& v) {
    if (b.size() < 5) return false;
    v = (uint32_t(b[1]) << 24) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 8) | uint32_t(b[4]);
    return true;
}
net::Bytes control(char type, uint32_t channel) {
    net::Bytes b(1, uint8_t(type));
    putU32(b, channel);
    return b;
}
net::Bytes data(uint32_t channel, const uint8_t* p, size_t n) {
    net::Bytes b;
    b.reserve(5 + n);
    b.push_back(uint8_t('D'));
    putU32(b, channel);
    b.insert(b.end(), p, p + n);
    return b;
}
net::Bytes hello(const char* role, const std::string& room) {
    Json h = Json::object();
    h.set("aiverseRelay", Json::number(int64_t(1)));
    h.set("role", Json::string(role));
    h.set("room", Json::string(room));
    const std::string t = h.dump(-1);
    return net::Bytes(t.begin(), t.end());
}
} // namespace

bool validRoom(const std::string& room) {
    if (room.size() < 16 || room.size() > 64) return false;
    return std::all_of(room.begin(), room.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
    });
}

bool parseRelayAddress(const std::string& address, std::string& wsUrl, std::string& room) {
    const std::string prefix = "relay+ws://";
    if (address.rfind(prefix, 0) != 0) return false;
    const std::string rest = address.substr(prefix.size());
    const size_t slash = rest.rfind('/');
    if (slash == std::string::npos || slash == 0) return false;
    const std::string hostPort = rest.substr(0, slash), r = rest.substr(slash + 1);
    if (!validRoom(r) || hostPort.find('/') != std::string::npos || hostPort.find('@') != std::string::npos) return false;
    wsUrl = "ws://" + hostPort;
    room = r;
    return true;
}

std::string newRoomId() {
    static const char* hex = "0123456789abcdef";
    const auto k = net::randomKey();
    std::string out;
    for (size_t i = 0; i < 16; ++i) { out += hex[k[i] >> 4]; out += hex[k[i] & 15]; }
    return out;
}

// ---------------------------------------------------------------- relay server

RelayServer::RelayServer(RelayLimits limits) : limits_(limits) {}
RelayServer::~RelayServer() = default;

bool RelayServer::listen(uint16_t port, bool loopbackOnly) {
    auto l = std::make_unique<net::WsListener>();
    if (!l->open(port, loopbackOnly)) return false;
    listener_ = std::move(l);
    return true;
}
uint16_t RelayServer::port() const { return listener_ ? listener_->port() : 0; }

size_t RelayServer::channels() const {
    size_t n = 0;
    for (const auto& [id, room] : rooms_) n += room.channels.size();
    return n;
}

void RelayServer::addConn(std::unique_ptr<net::Conn> conn) {
    if (!conn) return;
    Client c;
    c.id = nextId_++;
    c.conn = std::move(conn);
    clients_.push_back(std::move(c));
}

RelayServer::Client* RelayServer::find(int id) {
    for (auto& c : clients_) if (c.id == id && !c.dead) return &c;
    return nullptr;
}

void RelayServer::refuse(Client& c, const std::string& why) {
    ++refused_;
    if (c.role != Client::Role::Join) {   // a host gets the reason, then the link closes; a participant just sees it close
        net::Bytes b(why.size() + 1, uint8_t('E'));
        std::copy(why.begin(), why.end(), b.begin() + 1);
        c.conn->send(b);
        c.role = Client::Role::Unknown;
        c.closeAt = now_ + 250;
        return;
    }
    c.role = Client::Role::Unknown;
    c.conn->close();
    c.dead = true;
}

void RelayServer::kill(Client& c) {
    if (c.dead) return;
    c.dead = true;
    if (c.role == Client::Role::Host) {
        auto it = rooms_.find(c.room);
        if (it != rooms_.end() && it->second.host == c.id) {
            for (const auto& [ch, id] : it->second.channels)
                if (Client* j = find(id)) { j->conn->close(); j->dead = true; }
            rooms_.erase(it);
        }
    } else if (c.role == Client::Role::Join) {
        auto it = rooms_.find(c.room);
        if (it != rooms_.end()) {
            it->second.channels.erase(c.channel);
            if (Client* h = find(it->second.host)) h->conn->send(control('C', c.channel));
        }
    }
    c.conn->close();
}

void RelayServer::onHello(Client& c, const net::Bytes& msg) {
    Json h;
    try { h = Json::parse(std::string(msg.begin(), msg.end())); } catch (const std::exception&) { refuse(c, "bad hello"); return; }
    const std::string role = h.getStr("role"), room = h.getStr("room");
    if (h.getInt("aiverseRelay") != 1 || !validRoom(room) || (role != "host" && role != "join")) { refuse(c, "bad hello"); return; }
    if (role == "host") {
        auto it = rooms_.find(room);
        if (it != rooms_.end() && find(it->second.host)) { refuse(c, "room in use"); return; }
        if (it == rooms_.end() && rooms_.size() >= limits_.maxRooms) { refuse(c, "relay is full"); return; }
        c.role = Client::Role::Host;
        c.room = room;
        rooms_[room] = Room{c.id, 1, {}};
        c.conn->send(net::Bytes(1, uint8_t('R')));
        return;
    }
    c.role = Client::Role::Join;
    auto it = rooms_.find(room);
    if (it == rooms_.end()) { refuse(c, "no such session"); return; }
    if (it->second.channels.size() >= limits_.maxChannelsPerRoom) { refuse(c, "session is full"); return; }
    Client* host = find(it->second.host);
    if (!host) { refuse(c, "no such session"); return; }
    c.room = room;
    c.channel = it->second.nextChannel++;
    it->second.channels[c.channel] = c.id;
    host->conn->send(control('O', c.channel));
}

void RelayServer::onHostMessage(Client& host, const net::Bytes& msg) {
    uint32_t ch = 0;
    if (msg.empty() || !getU32(msg, ch)) { refuse(host, "bad message"); return; }
    auto& room = rooms_[host.room];
    auto it = room.channels.find(ch);
    if (it == room.channels.end()) return;   // already gone; the host learns from 'C'
    Client* j = find(it->second);
    if (!j) return;
    if (msg[0] == 'D') j->conn->send(net::Bytes(msg.begin() + 5, msg.end()));
    else if (msg[0] == 'C') { room.channels.erase(it); j->role = Client::Role::Unknown; j->conn->close(); j->dead = true; }
    else refuse(host, "bad message");
}

void RelayServer::onJoinMessage(Client& join, const net::Bytes& msg) {
    auto it = rooms_.find(join.room);
    if (it == rooms_.end()) { kill(join); return; }
    Client* host = find(it->second.host);
    if (!host) { kill(join); return; }
    host->conn->send(data(join.channel, msg.data(), msg.size()));
}

void RelayServer::poll(uint64_t now) {
    now_ = now;
    if (listener_) for (auto& c : listener_->poll(now)) addConn(std::move(c));
    for (size_t i = 0; i < clients_.size(); ++i) {
        Client& c = clients_[i];
        if (c.dead) continue;
        if (!c.since) c.since = now ? now : 1;
        c.conn->update(now);
        if (c.closeAt) {   // refused: drain and ignore input until the reason went out
            net::Bytes drop;
            while (c.conn->recv(drop)) {}
            if (now >= c.closeAt || c.conn->state() == net::ConnState::Closed) { c.conn->close(); c.dead = true; }
            continue;
        }
        net::Bytes msg;
        while (!c.dead && c.conn->recv(msg)) {
            if (msg.size() > limits_.maxMessageBytes) { refuse(c, "message too large"); break; }
            if (c.closeAt) break;
            if (c.role == Client::Role::Unknown) onHello(c, msg);
            else if (c.role == Client::Role::Host) onHostMessage(c, msg);
            else onJoinMessage(c, msg);
        }
        if (!c.dead && !c.closeAt && c.role == Client::Role::Unknown && now - c.since > limits_.helloTimeoutMs) refuse(c, "no hello");
        if (!c.dead && !c.closeAt && c.conn->state() == net::ConnState::Closed) kill(c);
    }
    for (auto& c : clients_) if (!c.dead) c.conn->update(now);
    for (auto& c : clients_) if (c.dead) c.conn->update(now);   // flush refusals
    clients_.erase(std::remove_if(clients_.begin(), clients_.end(), [](const Client& c) { return c.dead; }), clients_.end());
}

// ---------------------------------------------------------------- host side

struct RelayChannelState {
    uint32_t id = 0;
    std::deque<net::Bytes> in, out;
    bool remoteClosed = false, localClosed = false;
};

class RelayHost::Channel final : public net::Conn {
public:
    explicit Channel(std::shared_ptr<RelayChannelState> s) : s_(std::move(s)) {}
    ~Channel() override { s_->localClosed = true; }
    void send(const net::Bytes& msg) override { if (!s_->localClosed && !s_->remoteClosed) s_->out.push_back(msg); }
    bool recv(net::Bytes& msg) override {
        if (s_->in.empty()) return false;
        msg = std::move(s_->in.front());
        s_->in.pop_front();
        return true;
    }
    void update(uint64_t) override {}
    net::ConnState state() const override {
        return s_->remoteClosed || s_->localClosed ? net::ConnState::Closed : net::ConnState::Connected;
    }
    void close() override { s_->localClosed = true; }
    std::string describe() const override { return "relay channel " + std::to_string(s_->id); }

private:
    std::shared_ptr<RelayChannelState> s_;
};

RelayHost::RelayHost(HostServer& server, std::string wsUrl, std::string room, Connect connect)
    : server_(server), url_(std::move(wsUrl)), room_(std::move(room)), connect_(std::move(connect)) {
    if (!connect_) connect_ = [](const std::string& a) { return net::connectTo(a); };
}

RelayHost::~RelayHost() {
    for (auto& [id, s] : channels_) s->remoteClosed = true;
    if (conn_) conn_->close();
}

void RelayHost::lost(uint64_t now, const std::string& why) {
    if (!why.empty()) error_ = why;
    for (auto& [id, s] : channels_) s->remoteClosed = true;
    channels_.clear();
    if (conn_) conn_->close();
    conn_.reset();
    registered_ = false;
    retryAt_ = now + backoff_;
    backoff_ = std::min<uint64_t>(backoff_ * 2, 5000);
    ++reconnects_;
}

void RelayHost::poll(uint64_t now) {
    if (!conn_) {
        if (now < retryAt_) return;
        conn_ = connect_(url_);
        if (!conn_) { lost(now, "cannot reach the relay"); return; }
        conn_->send(hello("host", room_));
    }
    conn_->update(now);
    net::Bytes msg;
    while (conn_ && conn_->recv(msg)) {
        if (msg.empty()) continue;
        const char type = char(msg[0]);
        if (type == 'R') { registered_ = true; backoff_ = 250; error_.clear(); continue; }
        if (type == 'E') { lost(now, "relay refused: " + std::string(msg.begin() + 1, msg.end())); return; }
        uint32_t ch = 0;
        if (!getU32(msg, ch)) { lost(now, "bad relay message"); return; }
        if (type == 'O') {
            auto s = std::make_shared<RelayChannelState>();
            s->id = ch;
            channels_[ch] = s;
            server_.addConn(std::make_unique<Channel>(s));
        } else if (type == 'D') {
            auto it = channels_.find(ch);
            if (it != channels_.end()) it->second->in.emplace_back(msg.begin() + 5, msg.end());
        } else if (type == 'C') {
            auto it = channels_.find(ch);
            if (it != channels_.end()) { it->second->remoteClosed = true; channels_.erase(it); }
        }
    }
    if (!conn_) return;
    for (auto it = channels_.begin(); it != channels_.end();) {
        auto& s = *it->second;
        while (!s.out.empty()) {
            const auto& m = s.out.front();
            conn_->send(data(s.id, m.data(), m.size()));
            s.out.pop_front();
        }
        if (s.localClosed) { conn_->send(control('C', s.id)); it = channels_.erase(it); }
        else ++it;
    }
    conn_->update(now);
    if (conn_->state() == net::ConnState::Closed) lost(now, registered_ ? "relay connection lost" : "cannot reach the relay");
}

std::unique_ptr<net::Conn> connectViaRelay(const std::string& address, const ParticipantLink::Connect& dial) {
    std::string url, room;
    if (!parseRelayAddress(address, url, room)) return nullptr;
    auto conn = dial ? dial(url) : net::connectTo(url);
    if (!conn) return nullptr;
    conn->send(hello("join", room));
    return conn;
}

} // namespace aiverse::collab
