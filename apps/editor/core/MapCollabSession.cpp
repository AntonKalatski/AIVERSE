#include "apps/editor/core/MapCollabSession.h"
#include <chrono>
#include <ctime>
#include <filesystem>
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

namespace {
std::string sessionStamp() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
    return buf;
}
int64_t wallMs() {
    return int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}
} // namespace

std::string MapCollabSession::journalMapPath(const MapDoc& map) const {
    if (map.path.empty() || projectDir_.empty()) return map.path;
    std::error_code ec;
    const auto rel = std::filesystem::weakly_canonical(map.path, ec)
                         .lexically_relative(std::filesystem::weakly_canonical(projectDir_, ec));
    const std::string text = rel.generic_string();
    return ec || text.empty() || text.rfind("..", 0) == 0 ? std::filesystem::path(map.path).filename().string() : text;
}

Json MapCollabSession::withPart(const Json& doc, const char* key, const Json& value) {
    Json out = doc.isObject() ? doc : Json::object();
    if (value.isNull()) out.erase(key);
    else out.set(key, value);
    return out;
}

MapCollabSession::MapCollabSession() = default;
MapCollabSession::~MapCollabSession() = default;

Json MapCollabSession::host(MapDoc& map, const std::string& address, uint16_t port, bool loopbackOnly, const Identity& who) {
    if (active()) throw std::runtime_error("Leave the current collaborative session first");
    assignMissingEntityIds(map);
    codec_ = {};
    Json doc = codec_.encode(map);
    files_.reset(projectDir_, sessionStamp());
    filesError_.clear(); filesBackedUp_ = 0;
    if (files_.enabled()) doc.set("files", files_.scan());
    auto key = net::randomKey();
    auto server = std::make_unique<collab::HostServer>(doc, key);
    relayUrl_.clear();
    if (!relay_.empty()) {   // over the internet: the room relay is the only way in
        std::string r = relay_;
        if (r.rfind("ws://", 0) == 0) r = r.substr(5);
        while (!r.empty() && r.back() == '/') r.pop_back();
        if (r.empty() || r.find('/') != std::string::npos || r.find("://") != std::string::npos || r.find('@') != std::string::npos)
            throw std::runtime_error("Relay address must look like relay.example.org:47391 (wss is not supported natively)");
        const bool bracketed = r[0] == '[';
        const size_t colon = r.rfind(':');
        if (bracketed ? r.find("]:") == std::string::npos : colon == std::string::npos)
            r += ":" + std::to_string(collab::kDefaultRelayPort);
        relayUrl_ = "ws://" + r;
        invite_.address = "relay+" + relayUrl_ + "/" + collab::newRoomId();
    } else {
        const uint16_t wanted = port ? port : collab::kDefaultPort;
        if (!server->listen(wanted, loopbackOnly) && !server->listen(0, loopbackOnly))
            throw std::runtime_error("Cannot open a port for the collaborative session");
        const std::string host = !address.empty() ? address : (loopbackOnly ? std::string("127.0.0.1") : primaryLanAddress());
        invite_.address = "ws://" + host + ":" + std::to_string(server->port());
    }
    invite_.key = key;
    server_ = std::move(server);
    if (!relayUrl_.empty()) {
        std::string url, room;
        collab::parseRelayAddress(invite_.address, url, room);
        relayHost_ = std::make_unique<collab::RelayHost>(*server_, url, room);
    }
    if (journal_.open(projectDir_, journalMapPath(map), doc, wallMs())) {
        server_->host().onAccepted = [this](uint64_t seq, const collab::Change& c) {
            const auto& people = server_->host().participants();
            const auto it = people.find(c.actor);
            journal_.append(seq, c, it != people.end() ? it->second.name : "Participant " + std::to_string(c.actor),
                            wallMs(), server_->host().document());
        };
    }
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
    if (!connect && inv.address.rfind("relay+", 0) == 0)
        connect = [](const std::string& address) { return collab::connectViaRelay(address); };
    link_ = std::make_unique<collab::ParticipantLink>(*client_, inv, std::move(connect));
    files_.reset(projectDir_, sessionStamp());
    filesError_.clear(); filesBackedUp_ = 0;
    hasShared_ = false;
    error_.clear();
    return status();
}

void MapCollabSession::leave() {
    if (server_) journal_.close(true);   // a clean leave: nothing to recover
    if (link_) link_->disconnect();
    link_.reset();
    client_.reset();
    relayHost_.reset();
    server_.reset();
    relayUrl_.clear();
    hasShared_ = false;
    shared_ = Json();
    invite_ = {};
    presence_ = Json::object();
    files_.reset("", "");
}

Json MapCollabSession::recovery() const {
    Json out = Json::object();
    if (active() || !CollabJournal::exists(projectDir_)) return out;
    CollabJournal::Recovered r;
    std::string err;
    if (!CollabJournal::read(projectDir_, r, &err)) { out.set("error", Json::string(err)); return out; }
    out.set("map", Json::string(r.mapPath));
    out.set("changes", Json::number(int64_t(r.changes)));
    out.set("startedMs", Json::number(r.startedMs));
    out.set("lastMs", Json::number(r.lastMs));
    return out;
}

Json MapCollabSession::hostRecovered(MapDoc& map, const std::string& address, uint16_t port, bool loopbackOnly,
                                     const Identity& who) {
    if (active()) throw std::runtime_error("Leave the current collaborative session first");
    CollabJournal::Recovered r;
    std::string err;
    if (!CollabJournal::read(projectDir_, r, &err)) throw std::runtime_error("Cannot restore the session: " + err);
    if (r.mapPath != journalMapPath(map)) throw std::runtime_error("Open the session's map first: " + r.mapPath);
    MapData data;
    if (!MapCollabCodec::decode(r.document, data, &err)) throw std::runtime_error("Cannot restore the session map: " + err);
    if (!projectDir_.empty() && r.document["files"].isObject()) {   // restore shared files before hosting scans them
        CollabProjectFiles restore;
        restore.reset(projectDir_, sessionStamp() + "-restore");
        restore.apply(Json(), r.document["files"], true);
    }
    map.replaceData(std::move(data));
    return host(map, address, port, loopbackOnly, who);
}

Json MapCollabSession::history(size_t limit) const {
    if (server_) return collabHistoryJson(journal_.history(), limit);
    std::deque<CollabHistoryEntry> h;
    if (client_) {
        for (const auto& c : client_->recent()) {
            CollabHistoryEntry e;
            e.seq = c.seq; e.actor = c.actor; e.by = c.by; e.label = c.label;
            const auto& peers = client_->peers();
            const auto it = peers.find(c.actor);
            e.name = c.actor == client_->actor() ? std::string("You") : it != peers.end() ? it->second.name : "Participant " + std::to_string(c.actor);
            h.push_back(std::move(e));
        }
    }
    return collabHistoryJson(h, limit);
}

void MapCollabSession::pump(uint64_t now) {
    if (!link_) return;
    link_->poll(now);
    if (relayHost_) relayHost_->poll(now);
    if (server_) { server_->poll(now); link_->poll(now); }
    if (relayHost_) relayHost_->poll(now);
}

void MapCollabSession::applyRemote(MapDoc& map) {
    MapData next;
    std::string err;
    if (!MapCollabCodec::decode(client_->document(), next, &err)) { error_ = "Session map: " + err; return; }
    map.replaceData(std::move(next));
    shared_ = client_->document();
    seenRevision_ = map.revision;
}

bool MapCollabSession::reconcile(MapDoc& map, bool firstWelcome) {
    const Json& doc = client_->document();
    if (files_.enabled() && (firstWelcome || !collab::equivalent(doc["files"], shared_["files"]))) {
        const auto r = files_.apply(firstWelcome ? Json() : shared_["files"], doc["files"], firstWelcome);
        filesBackedUp_ += r.backedUp;
        if (!r.error.empty()) filesError_ = r.error;
    }
    const bool mapChanged = firstWelcome || !collab::equivalent(doc["map"], shared_["map"]) ||
                            !collab::equivalent(doc["grid"], shared_["grid"]);
    if (mapChanged) applyRemote(map);
    else shared_ = doc;
    return mapChanged;
}

bool MapCollabSession::sync(MapDoc& map, bool canWrite, const std::string& label, uint64_t now, int author) {
    if (!active()) return false;
    pump(now);
    if (!client_->everJoined() || !canWrite) return false;
    if (!hasShared_) {   // first welcome on a joining Studio: the session's map (and files) replace the open ones
        hasShared_ = true;
        client_->takeChanged();
        reconcile(map, true);
        return true;
    }
    if (map.revision != seenRevision_) {
        const Json encoded = codec_.encode(map);
        Json local = withPart(withPart(shared_, "map", encoded["map"]), "grid", encoded["grid"]);
        auto ops = collab::diff(shared_, local);
        if (!ops.empty()) link_->send(client_->edit(std::move(ops), label.empty() ? std::string("Edit") : label, author));
        shared_ = std::move(local);
        seenRevision_ = map.revision;
        pump(now);
    }
    // When others' changes arrived, look at the disk first (no interval): a local save not sent yet must go out
    // before their version is written over it, so the replica merges both.
    const bool remote = client_->takeChanged();
    if (files_.enabled() && files_.changedOnDisk(now, remote ? 0 : 1000)) {
        Json local = withPart(shared_, "files", files_.scan(shared_["files"]));
        auto ops = collab::diff(shared_, local);
        if (!ops.empty()) link_->send(client_->edit(std::move(ops), "Project files", author));
        shared_ = std::move(local);
        pump(now);
    }
    if ((remote || client_->takeChanged()) && !collab::equivalent(client_->document(), shared_)) return reconcile(map, false);
    return false;
}

Json MapCollabSession::step(MapDoc& map, bool redo, uint64_t now, int author) {
    if (!active() || !client_->everJoined()) throw std::runtime_error("Not in a collaborative session");
    sync(map, true, author == 1 ? "Agent edit" : "Edit", now, author);   // local edits first, so undo sees them
    auto r = redo ? client_->redo(author) : client_->undo(author);
    if (!r.done && r.applied == 0 && r.skipped == 0) throw std::runtime_error(redo ? "Nothing to redo" : "Nothing to undo");
    link_->send(r.line);
    if (!collab::equivalent(client_->document(), shared_)) reconcile(map, false);
    client_->takeChanged();
    Json out = Json::object();
    out.set("label", Json::string(r.label));
    out.set("applied", Json::number(int64_t(r.applied)));
    out.set("skipped", Json::number(int64_t(r.skipped)));
    return out;
}

void MapCollabSession::setPresence(const Json& state) {
    const Json agent = presence_["agent"];
    presence_ = state.isObject() ? state : Json::object();
    if (agent.isObject()) presence_.set("agent", agent);
    if (link_ && client_) link_->send(client_->setPresence(presence_));
}

bool MapCollabSession::mergePresence(const Json& patch) {
    if (!patch.isObject()) return false;
    Json next = presence_;
    for (const auto& [key, value] : patch.members()) {
        if (key == "agent") continue;                     // owned by setAgentPresence
        if (value.isNull()) next.erase(key);
        else next.set(key, value);
    }
    if (next.dump(-1) == presence_.dump(-1)) return false;
    presence_ = std::move(next);
    if (link_ && client_) link_->send(client_->setPresence(presence_));
    return true;
}

void MapCollabSession::setAgentPresence(const std::string& name, const std::string& status) {
    if (name.empty()) presence_.erase("agent");
    else {
        Json a = Json::object();
        a.set("name", Json::string(name));
        if (!status.empty()) a.set("status", Json::string(status));
        presence_.set("agent", std::move(a));
        if (client_) client_->setAgentName(name);
    }
    if (link_ && client_) link_->send(client_->setPresence(presence_));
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
        if (relayHost_) {
            Json r = Json::object();
            r.set("url", Json::string(relayUrl_));
            r.set("registered", Json::fromBool(relayHost_->registered()));
            if (!relayHost_->error().empty()) r.set("error", Json::string(relayHost_->error()));
            s.set("relay", std::move(r));
        }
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
    s.set("agentCanUndo", Json::fromBool(client_->canUndo(1)));
    s.set("agentCanRedo", Json::fromBool(client_->canRedo(1)));
    Json recent = Json::array();
    for (const auto& r : client_->recent()) {
        Json e = Json::object();
        e.set("seq", Json::number(int64_t(r.seq)));
        e.set("actor", Json::number(int64_t(r.actor)));
        if (!r.by.empty()) e.set("by", Json::string(r.by));
        e.set("label", Json::string(r.label));
        recent.push(std::move(e));
    }
    s.set("recent", std::move(recent));
    Json peers = Json::array();
    for (const auto& [id, p] : client_->peers()) peers.push(collab::encodePresence(p));
    s.set("peers", std::move(peers));
    if (files_.enabled()) {
        Json f = Json::object();
        f.set("shared", Json::number(int64_t(client_->document()["files"].size())));
        f.set("written", Json::number(int64_t(files_.revision())));
        f.set("backedUp", Json::number(int64_t(filesBackedUp_)));
        if (filesBackedUp_) f.set("backupFolder", Json::string(files_.backupDir().lexically_relative(
                                                       files_.backupDir().parent_path().parent_path().parent_path()).generic_string()));
        if (!filesError_.empty()) f.set("error", Json::string(filesError_));
        s.set("files", std::move(f));
    }
    const std::string err = !error_.empty() ? error_ : client_->lastError();
    if (!err.empty()) s.set("error", Json::string(err));
    return s;
}

} // namespace aiverse::editor
