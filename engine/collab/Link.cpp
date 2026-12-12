// GPU-TWIN: exempt — control and I/O (network transport), no bulk numeric work.
#include "engine/collab/Link.h"
#include <algorithm>
#include "engine/net/WebSocket.h"

namespace aiverse::collab {

namespace {
const char* kPrefix = "aiverse-collab:1:";
const std::string kChallengeAd = "collab1|challenge";
std::string upAd(const std::string& c) { return "collab1|c2h|" + c; }
std::string downAd(const std::string& c) { return "collab1|h2c|" + c; }

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}

std::string randomHex(size_t bytes) {
    std::vector<uint8_t> b(bytes);
    net::secureRandom(b.data(), b.size());
    return hex(b.data(), b.size());
}
} // namespace

std::string Invite::text() const { return kPrefix + address + "#" + hex(key.data(), key.size()); }

bool Invite::parse(const std::string& text, Invite& out) {
    const std::string prefix = kPrefix;
    if (text.compare(0, prefix.size(), prefix) != 0) return false;
    const size_t hash = text.rfind('#');
    if (hash == std::string::npos || hash <= prefix.size() || text.size() - hash - 1 != 64) return false;
    Invite inv;
    inv.address = text.substr(prefix.size(), hash - prefix.size());
    for (size_t i = 0; i < 32; ++i) {
        const int hi = hexValue(text[hash + 1 + 2 * i]), lo = hexValue(text[hash + 2 + 2 * i]);
        if (hi < 0 || lo < 0) return false;
        inv.key[i] = uint8_t(hi * 16 + lo);
    }
    if (net::isZero(inv.key)) return false;
    out = std::move(inv);
    return true;
}

Invite Invite::create(const std::string& address) { Invite i; i.address = address; i.key = net::randomKey(); return i; }

net::Bytes sealFrame(const net::Key& key, const std::string& ad, char more, const std::string& part) {
    net::Nonce nonce;
    net::secureRandom(nonce.data(), nonce.size());
    std::string plain;
    plain.reserve(part.size() + 1);
    plain += more;
    plain += part;
    auto sealed = net::aeadSeal(key, nonce, reinterpret_cast<const uint8_t*>(ad.data()), ad.size(),
                                reinterpret_cast<const uint8_t*>(plain.data()), plain.size());
    net::Bytes out(nonce.begin(), nonce.end());
    out.insert(out.end(), sealed.begin(), sealed.end());
    return out;
}

bool openFrame(const net::Key& key, const std::string& ad, const net::Bytes& sealed, char& more, std::string& part) {
    if (sealed.size() < 24 + net::kMacSize + 1) return false;
    net::Nonce nonce;
    std::copy(sealed.begin(), sealed.begin() + 24, nonce.begin());
    std::vector<uint8_t> plain;
    if (!net::aeadOpen(key, nonce, reinterpret_cast<const uint8_t*>(ad.data()), ad.size(), sealed.data() + 24,
                       sealed.size() - 24, plain) || plain.empty())
        return false;
    more = char(plain[0]);
    if (more != 'M' && more != 'E') return false;
    part.assign(reinterpret_cast<const char*>(plain.data()) + 1, plain.size() - 1);
    return true;
}

void sendLine(net::Conn& conn, const net::Key& key, const std::string& ad, const std::string& line) {
    size_t at = 0;
    do {
        const size_t n = std::min(kFrameBytes, line.size() - at);
        const bool last = at + n >= line.size();
        conn.send(sealFrame(key, ad, last ? 'E' : 'M', line.substr(at, n)));
        at += n;
    } while (at < line.size());
}

bool LineReader::feed(const net::Key& key, const std::string& ad, const net::Bytes& sealed, std::vector<std::string>& lines) {
    char more = 0;
    std::string part;
    if (!openFrame(key, ad, sealed, more, part)) return false;
    if (partial.size() + part.size() > kMaxLineBytes) return false;
    partial += part;
    if (more == 'E') { lines.push_back(std::move(partial)); partial.clear(); }
    return true;
}

// ---------------------------------------------------------------- host

HostServer::HostServer(Json document, net::Key key, Limits limits) : host_(std::move(document), limits), key_(key) {}
HostServer::~HostServer() = default;

bool HostServer::listen(uint16_t port, bool loopbackOnly) {
#ifndef __EMSCRIPTEN__
    listener_ = std::make_unique<net::WsListener>();
    if (!listener_->open(port, loopbackOnly)) { listener_.reset(); return false; }
    return true;
#else
    (void)port; (void)loopbackOnly;
    return false;
#endif
}

uint16_t HostServer::port() const {
#ifndef __EMSCRIPTEN__
    return listener_ ? listener_->port() : 0;
#else
    return 0;
#endif
}

void HostServer::addConn(std::unique_ptr<net::Conn> conn) {
    if (!conn) return;
    Link link{nextId_++, std::move(conn), randomHex(16), {}, false};
    Json c = Json::object();
    c.set("t", Json::string("challenge"));
    c.set("c", Json::string(link.challenge));
    sendLine(*link.conn, key_, kChallengeAd, c.dump(-1));
    links_.push_back(std::move(link));
}

void HostServer::drop(Link& link) {
    if (link.dead) return;
    link.dead = true;
    if (link.conn) link.conn->close();
    deliver(host_.onDisconnect(link.id));
}

void HostServer::deliver(const std::vector<Host::Out>& outs) {
    for (const auto& o : outs) {
        for (auto& l : links_) {
            if (l.id != o.conn || l.dead) continue;
            sendLine(*l.conn, key_, downAd(l.challenge), o.line);
            if (o.close) { ++refused_; drop(l); }
            break;
        }
    }
}

void HostServer::poll(uint64_t now) {
#ifndef __EMSCRIPTEN__
    if (listener_)
        for (auto& c : listener_->poll(now)) addConn(std::move(c));
#endif
    for (size_t i = 0; i < links_.size(); ++i) {
        if (links_[i].dead) continue;
        links_[i].conn->update(now);
        net::Bytes msg;
        while (!links_[i].dead && links_[i].conn->recv(msg)) {
            std::vector<std::string> lines;
            if (!links_[i].reader.feed(key_, upAd(links_[i].challenge), msg, lines)) { ++refused_; drop(links_[i]); break; }
            for (const auto& l : lines) {
                if (links_[i].dead) break;
                deliver(host_.onLine(links_[i].id, l));
            }
        }
        if (!links_[i].dead && links_[i].conn->state() == net::ConnState::Closed) drop(links_[i]);
    }
    for (auto& l : links_) if (!l.dead && l.conn) l.conn->update(now);   // flush what this poll queued
    links_.erase(std::remove_if(links_.begin(), links_.end(), [](const Link& l) { return l.dead; }), links_.end());
}

// ---------------------------------------------------------------- participant

ParticipantLink::ParticipantLink(Client& client, Invite invite, Connect connect)
    : client_(client), invite_(std::move(invite)), connect_(std::move(connect)) {
    if (!connect_) connect_ = [](const std::string& address) { return net::connectTo(address); };
}

void ParticipantLink::send(const std::string& line) {
    if (line.empty() || !conn_ || challenge_.empty()) return;
    sendLine(*conn_, invite_.key, upAd(challenge_), line);
}

void ParticipantLink::disconnect() {
    stopped_ = true;
    if (conn_) conn_->close();
    conn_.reset();
    client_.disconnected();
    state_ = State::Offline;
}

void ParticipantLink::lost(uint64_t now) {
    if (conn_) conn_->close();
    conn_.reset();
    challenge_.clear();
    reader_ = {};
    client_.disconnected();
    state_ = State::Offline;
    retryAt_ = now + backoff_;
    backoff_ = std::min<uint64_t>(5000, backoff_ * 2);
    ++reconnects_;
}

void ParticipantLink::poll(uint64_t now) {
    if (stopped_) return;
    if (state_ == State::Offline) {
        if (now < retryAt_) return;
        conn_ = connect_(invite_.address);
        if (!conn_) { lost(now); return; }
        state_ = State::Connecting;
    }
    conn_->update(now);
    net::Bytes msg;
    while (conn_ && conn_->recv(msg)) {
        std::vector<std::string> lines;
        if (challenge_.empty()) {
            if (!reader_.feed(invite_.key, kChallengeAd, msg, lines)) { lost(now); return; }
            for (const auto& l : lines) {
                Json c;
                try { c = Json::parse(l); } catch (const JsonError&) { lost(now); return; }
                if (c.getStr("t") != "challenge" || c.getStr("c").size() != 32) { lost(now); return; }
                challenge_ = c.getStr("c");
                send(client_.helloLine());
            }
            continue;
        }
        if (!reader_.feed(invite_.key, downAd(challenge_), msg, lines)) { lost(now); return; }
        for (const auto& l : lines)
            for (const auto& back : client_.onLine(l)) send(back);
        if (client_.joined() && state_ != State::Joined) { state_ = State::Joined; backoff_ = 250; }
    }
    if (conn_ && conn_->state() == net::ConnState::Closed) { lost(now); return; }
    if (conn_) conn_->update(now);
}

} // namespace aiverse::collab
