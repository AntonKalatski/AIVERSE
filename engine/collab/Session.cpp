#include "engine/collab/Session.h"
#include <algorithm>
#include <cstdio>
#include <random>

namespace aiverse::collab {

namespace {
std::string utf8Prefix(const std::string& s, size_t max) {
    size_t n = std::min(s.size(), max);
    while (n > 0 && n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

bool parseLine(const std::string& line, Json& out) {
    try { out = Json::parse(line); } catch (const JsonError&) { return false; }
    return out.isObject() && out["t"].isString();
}

Json message(const char* type) { Json j = Json::object(); j.set("t", Json::string(type)); return j; }
std::string line(const Json& j) { return j.dump(-1); }

bool isColor(const std::string& c) {
    if (c.size() != 7 || c[0] != '#') return false;
    return std::all_of(c.begin() + 1, c.end(), [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)); });
}

bool numbers(const Json& a, size_t n) {
    if (!a.isArray() || a.items().size() != n) return false;
    return std::all_of(a.items().begin(), a.items().end(), [](const Json& v) { return v.isNumber(); });
}

Json strings(const Json& a, size_t max) {
    Json out = Json::array();
    if (!a.isArray()) return out;
    for (const auto& v : a.items()) {
        if (out.items().size() >= max) break;
        if (v.isString() && !v.str().empty() && v.str().size() <= 256) out.push(v);
    }
    return out;
}

Presence decodePresence(const Json& j, const Limits& limits) {
    Presence p;
    p.actor = ActorId(std::max<int64_t>(0, j.getInt("actor")));
    p.name = utf8Prefix(j.getStr("name"), limits.maxNameBytes);
    p.color = isColor(j.getStr("color")) ? j.getStr("color") : defaultColor(p.actor);
    p.kind = j.getStr("kind") == "agent" ? "agent" : "human";
    p.state = sanitizePresenceState(j["state"], limits);
    p.online = j.getBool("online", true);
    return p;
}
} // namespace

std::string defaultColor(ActorId actor) {
    static const char* palette[] = {"#4f8cff", "#ff6b5b", "#34c47c", "#f5b83d", "#b06bff", "#20c5d6",
                                    "#ff7ac6", "#8bc34a", "#ff9f43", "#5c6bc0", "#26a69a", "#ec407a"};
    return palette[actor % 12];
}

Json encodeChange(const Change& c) {
    Json j = Json::object();
    j.set("actor", Json::number(int64_t(c.actor)));
    j.set("cs", Json::number(int64_t(c.clientSeq)));
    j.set("base", Json::number(int64_t(c.base)));
    j.set("label", Json::string(c.label));
    if (!c.by.empty()) j.set("by", Json::string(c.by));
    Json ops = Json::array();
    for (const auto& op : c.ops) ops.push(encodeOp(op));
    j.set("ops", std::move(ops));
    return j;
}

bool decodeChange(const Json& j, Change& out, const Limits& limits, std::string* error) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return false; };
    if (!j.isObject()) return fail("change is not an object");
    Change c;
    const int64_t cs = j.getInt("cs", 0), base = j.getInt("base", 0), actor = j.getInt("actor", 0);
    if (cs < 1 || base < 0 || actor < 0 || actor > int64_t(UINT32_MAX)) return fail("bad change counters");
    c.clientSeq = uint64_t(cs); c.base = uint64_t(base); c.actor = ActorId(actor);
    c.label = utf8Prefix(j.getStr("label"), limits.maxLabelBytes);
    c.by = utf8Prefix(j.getStr("by"), limits.maxNameBytes);
    const Json& ops = j["ops"];
    if (!ops.isArray() || ops.items().empty()) return fail("change has no operations");
    if (ops.items().size() > limits.maxOpsPerChange) return fail("too many operations in one change");
    for (const auto& o : ops.items()) {
        Op op;
        std::string why;
        if (!decodeOp(o, op, &why)) return fail(why);
        c.ops.push_back(std::move(op));
    }
    out = std::move(c);
    return true;
}

Json encodePresence(const Presence& p) {
    Json j = Json::object();
    j.set("actor", Json::number(int64_t(p.actor)));
    j.set("name", Json::string(p.name));
    j.set("color", Json::string(p.color));
    j.set("kind", Json::string(p.kind));
    j.set("online", Json::fromBool(p.online));
    j.set("state", p.state);
    return j;
}

Json sanitizePresenceState(const Json& s, const Limits& limits) {
    Json out = Json::object();
    if (!s.isObject()) return out;
    const Json& cursor = s["cursor"];
    if (cursor.isObject() && cursor["x"].isNumber() && cursor["y"].isNumber() && cursor["z"].isNumber()) {
        Json c = Json::object();
        c.set("x", cursor["x"]); c.set("y", cursor["y"]); c.set("z", cursor["z"]);
        out.set("cursor", std::move(c));
    }
    const Json& pointer = s["pointer"];
    if (pointer.isObject() && pointer["panel"].isString() && pointer["panel"].str().size() <= 64 &&
        pointer["x"].isNumber() && pointer["y"].isNumber()) {
        Json c = Json::object();
        c.set("panel", pointer["panel"]); c.set("x", pointer["x"]); c.set("y", pointer["y"]);
        out.set("pointer", std::move(c));
    }
    if (s["selection"].isArray()) out.set("selection", strings(s["selection"], limits.maxSelection));
    if (s["lease"].isArray()) out.set("lease", strings(s["lease"], limits.maxSelection));
    const Json& camera = s["camera"];
    if (camera.isObject() && numbers(camera["pos"], 3) && numbers(camera["target"], 3)) {
        Json c = Json::object();
        c.set("pos", camera["pos"]); c.set("target", camera["target"]);
        if (camera["fov"].isNumber()) c.set("fov", camera["fov"]);
        out.set("camera", std::move(c));
    }
    const Json& agent = s["agent"];
    if (agent.isObject() && agent["name"].isString()) {
        Json a = Json::object();
        a.set("name", Json::string(utf8Prefix(agent["name"].str(), limits.maxNameBytes)));
        if (agent["status"].isString()) a.set("status", Json::string(utf8Prefix(agent["status"].str(), 256)));
        out.set("agent", std::move(a));
    }
    for (const char* k : {"panel", "field", "status"})
        if (s[k].isString()) out.set(k, Json::string(utf8Prefix(s[k].str(), 256)));
    if (out.dump(-1).size() > limits.maxPresenceBytes) { out.erase("selection"); out.erase("lease"); }
    return out;
}

// ---------------------------------------------------------------- host

Host::Host(Json document, Limits limits) : doc_(std::move(document)), limits_(limits) {}

std::string Host::newToken() {
    if (tokenSource) return tokenSource();
    std::random_device rd;
    char buf[40];
    std::snprintf(buf, sizeof buf, "%08x%08x%08x%08x", rd(), rd(), rd(), rd());
    return buf;
}

std::vector<Host::Out> Host::toOthers(int conn, const std::string& l) const {
    std::vector<Out> out;
    for (const auto& [c, a] : conns_) if (c != conn) out.push_back({c, l});
    return out;
}

std::vector<Host::Out> Host::toAll(const std::string& l) const { return toOthers(-1, l); }

std::vector<Host::Out> Host::onLine(int conn, const std::string& text) {
    Json msg;
    auto it = conns_.find(conn);
    if (!parseLine(text, msg)) return {{conn, line(message("error")), true}};
    const std::string t = msg["t"].str();
    if (it == conns_.end()) {
        if (t != "hello") return {{conn, line(message("error")), true}};
        return hello(conn, msg);
    }
    if (t == "change") return change(conn, it->second, msg);
    if (t == "presence") return presence(conn, it->second, msg);
    if (t == "hello") return {};
    return {{conn, line(message("error")), true}};
}

std::vector<Host::Out> Host::hello(int conn, const Json& msg) {
    if (msg.getInt("protocol") != kProtocol) {
        Json e = message("error"); e.set("error", Json::string("protocol mismatch"));
        return {{conn, line(e), true}};
    }
    ActorId actor = 0;
    const std::string resume = msg.getStr("resume");
    if (!resume.empty()) {
        for (const auto& [id, a] : actors_) {
            if (a.token != resume) continue;
            const bool busy = std::any_of(conns_.begin(), conns_.end(), [&](const auto& c) { return c.second == id; });
            if (!busy) actor = id;
            break;
        }
    }
    if (actor == 0) {
        if (conns_.size() >= limits_.maxParticipants) {
            Json e = message("error"); e.set("error", Json::string("session is full"));
            return {{conn, line(e), true}};
        }
        actor = nextActor_++;
        actors_[actor].token = newToken();
    }
    conns_[conn] = actor;
    Presence& p = people_[actor];
    p.actor = actor;
    p.name = utf8Prefix(msg.getStr("name"), limits_.maxNameBytes);
    if (p.name.empty()) p.name = "Participant " + std::to_string(actor);
    p.kind = msg.getStr("kind") == "agent" ? "agent" : "human";
    p.color = isColor(msg.getStr("color")) ? msg.getStr("color") : defaultColor(actor);
    p.online = true;

    Json w = message("welcome");
    w.set("protocol", Json::number(int64_t(kProtocol)));
    w.set("actor", Json::number(int64_t(actor)));
    w.set("resume", Json::string(actors_[actor].token));
    w.set("seq", Json::number(int64_t(seq_)));
    w.set("acked", Json::number(int64_t(actors_[actor].lastClientSeq)));
    w.set("doc", doc_);
    Json peers = Json::array();
    for (const auto& [id, other] : people_) if (id != actor && other.online) peers.push(encodePresence(other));
    w.set("peers", std::move(peers));
    w.set("self", encodePresence(p));

    std::vector<Out> out{{conn, line(w)}};
    Json joined = message("presence");
    joined.set("p", encodePresence(p));
    for (auto& o : toOthers(conn, line(joined))) out.push_back(std::move(o));
    return out;
}

std::vector<Host::Out> Host::change(int conn, ActorId actor, const Json& msg) {
    Change c;
    std::string why;
    if (!decodeChange(msg["change"], c, limits_, &why)) {
        Json r = message("reject");
        r.set("cs", Json::number(std::max<int64_t>(0, msg["change"].getInt("cs", 0))));
        r.set("error", Json::string(why));
        return {{conn, line(r)}};
    }
    Actor& a = actors_[actor];
    if (c.clientSeq <= a.lastClientSeq) return {};   // a resend after reconnect: already applied
    a.lastClientSeq = c.clientSeq;
    c.actor = actor;
    for (const auto& op : c.ops) apply(doc_, op);
    ++seq_;
    if (onAccepted) onAccepted(seq_, c);
    Json m = message("op");
    m.set("seq", Json::number(int64_t(seq_)));
    m.set("change", encodeChange(c));
    return toAll(line(m));
}

std::vector<Host::Out> Host::presence(int conn, ActorId actor, const Json& msg) {
    Presence& p = people_[actor];
    Json state = sanitizePresenceState(msg["state"], limits_);
    if (equivalent(state, p.state)) return {};
    p.state = std::move(state);
    Json m = message("presence");
    m.set("p", encodePresence(p));
    return toOthers(conn, line(m));
}

std::vector<Host::Out> Host::onDisconnect(int conn) {
    auto it = conns_.find(conn);
    if (it == conns_.end()) return {};
    const ActorId actor = it->second;
    conns_.erase(it);
    people_[actor].online = false;
    Json m = message("leave");
    m.set("actor", Json::number(int64_t(actor)));
    return toAll(line(m));
}

// ---------------------------------------------------------------- participant

Client::Client(std::string name, std::string kind, std::string color, Limits limits)
    : name_(utf8Prefix(name, limits.maxNameBytes)), kind_(kind == "agent" ? "agent" : "human"),
      color_(isColor(color) ? color : std::string()), limits_(limits) {}

std::string Client::helloLine() const {
    Json h = message("hello");
    h.set("protocol", Json::number(int64_t(kProtocol)));
    h.set("name", Json::string(name_));
    h.set("kind", Json::string(kind_));
    if (!color_.empty()) h.set("color", Json::string(color_));
    if (!token_.empty()) h.set("resume", Json::string(token_));
    return line(h);
}

std::string Client::send(const Change& c) const {
    Json m = message("change");
    Change copy = c;
    copy.base = seq_;
    m.set("change", encodeChange(copy));
    return line(m);
}

void Client::rebase() {
    visible_ = confirmed_;
    for (const auto& p : pending_)
        for (const auto& op : p.change.ops) apply(visible_, op);
}

std::vector<std::string> Client::onLine(const std::string& text) {
    Json msg;
    if (!parseLine(text, msg)) { error_ = "malformed message from host"; return {}; }
    const std::string t = msg["t"].str();
    if (t == "welcome") {
        if (msg.getInt("protocol") != kProtocol) { error_ = "protocol mismatch"; return {}; }
        actor_ = ActorId(std::max<int64_t>(0, msg.getInt("actor")));
        token_ = msg.getStr("resume");
        seq_ = uint64_t(std::max<int64_t>(0, msg.getInt("seq")));
        const uint64_t acked = uint64_t(std::max<int64_t>(0, msg.getInt("acked")));
        confirmed_ = msg["doc"];
        while (!pending_.empty() && pending_.front().clientSeq <= acked) pending_.pop_front();
        if (!pending_.empty()) clientSeq_ = std::max(clientSeq_, pending_.back().clientSeq);
        peers_.clear();
        for (const auto& p : msg["peers"].items()) {
            Presence pr = decodePresence(p, limits_);
            if (pr.actor != 0 && pr.actor != actor_) peers_[pr.actor] = std::move(pr);
        }
        if (msg["self"].isObject()) color_ = msg["self"].getStr("color", color_);
        joined_ = everJoined_ = true;
        rebase();
        changed_ = true;
        std::vector<std::string> out;
        for (const auto& p : pending_) out.push_back(send(p.change));
        if (presence_.size() > 0) {
            Json m = message("presence"); m.set("state", presence_);
            out.push_back(line(m));
        }
        return out;
    }
    if (!everJoined_) { error_ = "message before welcome"; return {}; }
    if (t == "op") {
        Change c;
        Limits relaxed = limits_;
        relaxed.maxOpsPerChange = SIZE_MAX;
        if (!decodeChange(msg["change"], c, relaxed, &error_)) return {};
        seq_ = uint64_t(std::max<int64_t>(0, msg.getInt("seq")));
        for (const auto& op : c.ops) apply(confirmed_, op);
        recent_.push_back({seq_, c.actor, c.by, c.label});
        while (recent_.size() > kMaxRecent) recent_.pop_front();
        if (c.actor == actor_ && !pending_.empty() && pending_.front().clientSeq == c.clientSeq) {
            pending_.pop_front();   // own change confirmed: visible already holds it
        } else if (pending_.empty()) {
            for (const auto& op : c.ops) apply(visible_, op);
            changed_ = true;
        } else {
            rebase();
            changed_ = true;
        }
        return {};
    }
    if (t == "reject") {
        const uint64_t cs = uint64_t(std::max<int64_t>(0, msg.getInt("cs")));
        error_ = msg.getStr("error", "change rejected");
        auto it = std::find_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return p.clientSeq == cs; });
        if (it != pending_.end()) { pending_.erase(it); rebase(); changed_ = true; }
        return {};
    }
    if (t == "presence") {
        Presence p = decodePresence(msg["p"], limits_);
        if (p.actor != 0 && p.actor != actor_) peers_[p.actor] = std::move(p);
        return {};
    }
    if (t == "leave") {
        peers_.erase(ActorId(std::max<int64_t>(0, msg.getInt("actor"))));
        return {};
    }
    if (t == "error") { error_ = msg.getStr("error", "host error"); return {}; }
    return {};
}

std::string Client::edit(std::vector<Op> ops, std::string label, int author) {
    if (!everJoined_) { error_ = "not joined"; return {}; }
    Entry entry{utf8Prefix(label, limits_.maxLabelBytes), {}};
    for (auto& op : ops) {
        std::vector<Op> inv = inverse(visible_, op);
        if (!apply(visible_, op)) continue;
        entry.steps.push_back({std::move(op), std::move(inv)});
    }
    if (entry.steps.empty()) return {};
    auto& undo = undo_[slot(author)];
    redo_[slot(author)].clear();
    Change c;
    c.actor = actor_;
    c.clientSeq = ++clientSeq_;
    c.label = entry.label;
    if (slot(author) == 1) c.by = agentName_;
    for (const auto& s : entry.steps) c.ops.push_back(s.forward);
    pending_.push_back({c.clientSeq, c});
    undo.push_back(std::move(entry));
    while (undo.size() > kMaxUndo) undo.pop_front();
    return joined_ ? send(c) : std::string();
}

Client::UndoResult Client::step(std::deque<Entry>& from, std::deque<Entry>& to, int author) {
    UndoResult r;
    if (from.empty() || !everJoined_) return r;
    Entry e = std::move(from.back());
    from.pop_back();
    r.label = e.label;
    Entry back{e.label, {}};
    for (auto s = e.steps.rbegin(); s != e.steps.rend(); ++s) {
        if (!effectHolds(visible_, s->forward)) { ++r.skipped; continue; }
        for (const auto& inv : s->inverse) {
            std::vector<Op> again = inverse(visible_, inv);
            if (!apply(visible_, inv)) continue;
            back.steps.push_back({inv, std::move(again)});
        }
        ++r.applied;
    }
    if (back.steps.empty()) return r;
    Change c;
    c.actor = actor_;
    c.clientSeq = ++clientSeq_;
    c.label = e.label;
    if (slot(author) == 1) c.by = agentName_;
    for (const auto& s : back.steps) c.ops.push_back(s.forward);
    pending_.push_back({c.clientSeq, c});
    to.push_back(std::move(back));
    while (to.size() > kMaxUndo) to.pop_front();
    r.done = true;
    r.line = joined_ ? send(c) : std::string();
    return r;
}

const std::string& Client::undoLabel(int author) const {
    static const std::string none;
    const auto& undo = undo_[slot(author)];
    return undo.empty() ? none : undo.back().label;
}

std::string Client::setPresence(const Json& state) {
    Json s = sanitizePresenceState(state, limits_);
    if (equivalent(s, presence_)) return {};
    presence_ = std::move(s);
    if (!joined_) return {};
    Json m = message("presence");
    m.set("state", presence_);
    return line(m);
}

} // namespace aiverse::collab
