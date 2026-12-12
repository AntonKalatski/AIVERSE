#include "apps/editor/core/MapCollabSession.h"
#include <stdexcept>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace aiverse::editor {

std::string primaryLanAddress() {
    // A connected UDP socket picks the outgoing interface without sending anything.
    std::string out = "127.0.0.1";
#ifdef _WIN32
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return out;
#else
    int s = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return out;
#endif
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);   // TEST-NET-1: never contacted
    if (::connect(s, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0) {
        sockaddr_in local{};
        socklen_t len = sizeof local;
        char buf[INET_ADDRSTRLEN] = {};
        if (::getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0 &&
            inet_ntop(AF_INET, &local.sin_addr, buf, sizeof buf) && local.sin_addr.s_addr != 0)
            out = buf;
    }
#ifdef _WIN32
    ::closesocket(s);
#else
    ::close(s);
#endif
    return out;
}

MapCollabSession::MapCollabSession() = default;
MapCollabSession::~MapCollabSession() = default;

Json MapCollabSession::host(MapDoc& map, const std::string& address, uint16_t port, bool loopbackOnly, const Identity& who) {
    if (active()) throw std::runtime_error("Leave the current collaborative session first");
    assignMissingEntityIds(map);
    codec_ = {};
    const Json doc = codec_.encode(map);
    auto key = net::randomKey();
    auto server = std::make_unique<collab::HostServer>(doc, key);
    const uint16_t wanted = port ? port : collab::kDefaultPort;
    if (!server->listen(wanted, loopbackOnly) && !server->listen(0, loopbackOnly))
        throw std::runtime_error("Cannot open a port for the collaborative session");
    const std::string host = !address.empty() ? address : (loopbackOnly ? std::string("127.0.0.1") : primaryLanAddress());
    invite_.address = "ws://" + host + ":" + std::to_string(server->port());
    invite_.key = key;
    server_ = std::move(server);
    client_ = std::make_unique<collab::Client>(who.name, who.kind, who.color);
    collab::Invite local = invite_;
    local.address = "loopback";
    link_ = std::make_unique<collab::ParticipantLink>(*client_, local, [this](const std::string&) {
        auto [mine, theirs] = net::makeLoopbackPair();
        server_->addConn(std::move(theirs));
        return std::move(mine);
    });
    shared_ = doc;
    hasShared_ = true;
    seenRevision_ = map.revision;
    error_.clear();
    return status();
}

Json MapCollabSession::join(const std::string& text, const Identity& who, collab::ParticipantLink::Connect connect) {
    if (active()) throw std::runtime_error("Leave the current collaborative session first");
    collab::Invite inv;
    if (!collab::Invite::parse(text, inv)) throw std::runtime_error("Not a collaborative session invite");
    invite_ = inv;
    codec_ = {};
    client_ = std::make_unique<collab::Client>(who.name, who.kind, who.color);
    link_ = std::make_unique<collab::ParticipantLink>(*client_, inv, std::move(connect));
    hasShared_ = false;
    error_.clear();
    return status();
}

void MapCollabSession::leave() {
    if (link_) link_->disconnect();
    link_.reset();
    client_.reset();
    server_.reset();
    hasShared_ = false;
    shared_ = Json();
    invite_ = {};
}

void MapCollabSession::pump(uint64_t now) {
    if (!link_) return;
    link_->poll(now);
    if (server_) { server_->poll(now); link_->poll(now); }
}

void MapCollabSession::applyRemote(MapDoc& map) {
    MapData next;
    std::string err;
    if (!MapCollabCodec::decode(client_->document(), next, &err)) { error_ = "Session map: " + err; return; }
    map.replaceData(std::move(next));
    shared_ = client_->document();
    seenRevision_ = map.revision;
}

bool MapCollabSession::sync(MapDoc& map, bool canWrite, const std::string& label, uint64_t now) {
    if (!active()) return false;
    pump(now);
    if (!client_->everJoined() || !canWrite) return false;
    if (!hasShared_) {   // first welcome on a joining Studio: the session's map replaces the open one
        hasShared_ = true;
        client_->takeChanged();
        applyRemote(map);
        return true;
    }
    if (map.revision != seenRevision_) {
        Json local = codec_.encode(map);
        auto ops = collab::diff(shared_, local);
        if (!ops.empty()) link_->send(client_->edit(std::move(ops), label.empty() ? std::string("Edit") : label));
        shared_ = std::move(local);
        seenRevision_ = map.revision;
        pump(now);
    }
    if (client_->takeChanged() && !collab::equivalent(client_->document(), shared_)) {
        applyRemote(map);
        return true;
    }
    return false;
}

Json MapCollabSession::step(MapDoc& map, bool redo, uint64_t now) {
    if (!active() || !client_->everJoined()) throw std::runtime_error("Not in a collaborative session");
    sync(map, true, "Edit", now);   // local edits first, so undo sees them
    auto r = redo ? client_->redo() : client_->undo();
    if (!r.done && r.applied == 0 && r.skipped == 0) throw std::runtime_error(redo ? "Nothing to redo" : "Nothing to undo");
    link_->send(r.line);
    if (!collab::equivalent(client_->document(), shared_)) applyRemote(map);
    client_->takeChanged();
    Json out = Json::object();
    out.set("label", Json::string(r.label));
    out.set("applied", Json::number(int64_t(r.applied)));
    out.set("skipped", Json::number(int64_t(r.skipped)));
    return out;
}

void MapCollabSession::setPresence(const Json& state) {
    if (link_ && client_) link_->send(client_->setPresence(state));
}

Json MapCollabSession::status() const {
    Json s = Json::object();
    s.set("active", Json::fromBool(active()));
    if (!active()) return s;
    s.set("hosting", Json::fromBool(hosting()));
    if (hosting()) {
        s.set("invite", Json::string(invite_.text()));
        s.set("address", Json::string(invite_.address));
        s.set("online", Json::number(int64_t(server_->host().online())));
    }
    const char* state = link_->state() == collab::ParticipantLink::State::Joined ? "joined"
                      : link_->state() == collab::ParticipantLink::State::Connecting ? "connecting" : "offline";
    s.set("link", Json::string(state));
    s.set("actor", Json::number(int64_t(client_->actor())));
    s.set("seq", Json::number(int64_t(client_->seq())));
    s.set("pending", Json::number(int64_t(client_->pending())));
    s.set("canUndo", Json::fromBool(client_->canUndo()));
    s.set("canRedo", Json::fromBool(client_->canRedo()));
    s.set("undoLabel", Json::string(client_->undoLabel()));
    Json peers = Json::array();
    for (const auto& [id, p] : client_->peers()) peers.push(collab::encodePresence(p));
    s.set("peers", std::move(peers));
    const std::string err = !error_.empty() ? error_ : client_->lastError();
    if (!err.empty()) s.set("error", Json::string(err));
    return s;
}

} // namespace aiverse::editor
