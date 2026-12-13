// COLLAB core tests (docs/collab.md): document operations, host order, per-field merge, replica rebase,
// per-author undo, reconnect, hostile input, presence and randomized convergence.
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include "engine/collab/Session.h"
#include "tests/TestCheck.h"

using namespace aiverse;
using namespace aiverse::collab;

#define CHECK AIVERSE_TEST_CHECK

namespace {
Json J(const char* text) { return Json::parse(text); }
Path P(const char* text) { Path p; CHECK(parsePath(text, p)); return p; }

// In-memory session: per-link FIFO queues, like TCP; delivery order across links is up to the test.
struct Net {
    Host host;
    struct Peer { std::unique_ptr<Client> client; int conn = -1; std::deque<std::string> up, down; bool online = false; };
    std::vector<Peer> peers;
    int nextConn = 1;
    explicit Net(Json doc) : host(std::move(doc)) {}

    size_t add(const std::string& name, const std::string& kind = "human") {
        Peer p; p.client = std::make_unique<Client>(name, kind);
        peers.push_back(std::move(p));
        connect(peers.size() - 1);
        return peers.size() - 1;
    }
    void connect(size_t i) {
        auto& p = peers[i];
        p.conn = nextConn++; p.online = true; p.up.clear(); p.down.clear();
        p.up.push_back(p.client->helloLine());
    }
    void drop(size_t i) {   // the link breaks: in-flight lines in both directions are lost
        auto& p = peers[i];
        if (!p.online) return;
        p.online = false; p.up.clear(); p.down.clear();
        p.client->disconnected();
        route(host.onDisconnect(p.conn));
    }
    void send(size_t i, const std::string& line) { if (!line.empty() && peers[i].online) peers[i].up.push_back(line); }
    void route(const std::vector<Host::Out>& outs) {
        for (const auto& o : outs)
            for (auto& p : peers)
                if (p.online && p.conn == o.conn) p.down.push_back(o.line);
    }
    bool deliverUp(size_t i) {
        auto& p = peers[i];
        if (p.up.empty()) return false;
        const std::string l = p.up.front(); p.up.pop_front();
        route(host.onLine(p.conn, l));
        return true;
    }
    bool deliverDown(size_t i) {
        auto& p = peers[i];
        if (p.down.empty()) return false;
        const std::string l = p.down.front(); p.down.pop_front();
        for (const auto& back : p.client->onLine(l)) send(i, back);
        return true;
    }
    void flush() {
        bool any = true;
        while (any) {
            any = false;
            for (size_t i = 0; i < peers.size(); ++i) { any |= deliverUp(i); any |= deliverDown(i); }
        }
    }
    Client& c(size_t i) { return *peers[i].client; }
};

const char* kScene = R"({"name":"Map","settings":{"fog":1,"sky":"day"},
  "entities":[{"id":"e1","type":"tree","x":1,"z":1},{"id":"e2","type":"rock","x":2,"z":2},{"id":"e3","type":"house","x":3,"z":3}]})";

void testPaths() {
    Path p = P("/entities/#e~12/x");
    CHECK(p.size() == 3 && p[1].byId && p[1].key == "e/2" && !p[2].byId);
    CHECK(pathText(p) == "/entities/#e~12/x");
    Path hashKey{{"#tag", false}, {"a~b", false}};
    Path back;
    CHECK(parsePath(pathText(hashKey), back) && back == hashKey);
    CHECK(parsePath("", back) && back.empty());
    CHECK(!parsePath("entities", back));
    CHECK(!parsePath("/#", back));
    CHECK(!parsePath("/a~", back));
    CHECK(!parsePath("/a~9", back));
    std::string deep;
    for (int i = 0; i < 40; ++i) deep += "/k";
    CHECK(!parsePath(deep, back));
}

void testApplyAndInverse() {
    Json doc = J(kScene);
    const Json before = doc;
    std::vector<Op> ops = {
        Op::set(P("/entities/#e2/x"), J("9")),
        Op::set(P("/settings/new/deep"), J("true")),
        Op::erase(P("/settings/sky")),
        Op::insert(P("/entities"), J(R"({"id":"e4","type":"lamp"})"), "e1"),
        Op::move(P("/entities"), "e3", ""),
        Op::remove(P("/entities"), "e1"),
    };
    std::vector<std::vector<Op>> inverses;
    for (const auto& op : ops) { inverses.push_back(inverse(doc, op)); CHECK(apply(doc, op)); CHECK(effectHolds(doc, op)); }
    CHECK(doc["entities"].items().size() == 3);
    CHECK(elementId(doc["entities"][0]) == "e3" && elementId(doc["entities"][1]) == "e4");
    CHECK(doc["settings"]["new"].getBool("deep") && !doc["settings"].has("sky"));
    for (size_t i = ops.size(); i-- > 0;) for (const auto& inv : inverses[i]) CHECK(apply(doc, inv));
    CHECK(equivalent(doc, before));

    // A removed element ignores later writes into it; an existing id is not inserted twice.
    Json d = J(kScene);
    CHECK(apply(d, Op::remove(P("/entities"), "e2")));
    CHECK(!apply(d, Op::set(P("/entities/#e2/x"), J("5"))));
    CHECK(!apply(d, Op::insert(P("/entities"), J(R"({"id":"e1"})"), "")));
    CHECK(!apply(d, Op::set(P("/entities/#e1"), J(R"({"id":"other"})"))));   // id must stay
    CHECK(inverse(d, Op::remove(P("/entities"), "e2")).empty());
    // A missing anchor appends.
    CHECK(apply(d, Op::insert(P("/entities"), J(R"({"id":"e9"})"), "gone")));
    CHECK(elementId(d["entities"][d["entities"].items().size() - 1]) == "e9");
}

void testDiff() {
    Json a = J(kScene);
    Json b = J(R"({"name":"Map 2","settings":{"fog":1,"rain":true},
      "entities":[{"id":"e3","type":"house","x":3,"z":4},{"id":"e5","type":"well"},{"id":"e1","type":"tree","x":1,"z":1}],
      "grid":[1,2,3]})");
    auto ops = diff(a, b);
    Json c = a;
    for (const auto& op : ops) apply(c, op);
    CHECK(equivalent(c, b));
    // Element edits stay element-scoped (no whole-array Set) so concurrent edits merge.
    for (const auto& op : ops) CHECK(!(op.kind == OpKind::Set && pathText(op.path) == "/entities"));
    CHECK(diff(a, a).empty());
    // Round trip through the wire codec.
    for (const auto& op : ops) {
        Op back;
        CHECK(decodeOp(Json::parse(encodeOp(op).dump(-1)), back));
        CHECK(back.kind == op.kind && back.path == op.path && back.id == op.id && back.after == op.after && equivalent(back.value, op.value));
    }
}

void testMergeAndRebase() {
    Net net(J(kScene));
    const size_t a = net.add("Anna"), b = net.add("Claude", "agent");
    net.flush();
    CHECK(net.c(a).joined() && net.c(b).joined() && net.c(a).actor() != net.c(b).actor());
    CHECK(net.c(a).peers().size() == 1 && net.c(a).peers().begin()->second.kind == "agent");

    // Different fields of one object and different objects: both survive.
    net.send(a, net.c(a).edit({Op::set(P("/entities/#e1/x"), J("10"))}, "move tree"));
    net.send(b, net.c(b).edit({Op::set(P("/entities/#e1/z"), J("20")), Op::set(P("/entities/#e2/type"), J("\"boulder\""))}, "agent"));
    // Before confirmation each side sees its own edit only.
    CHECK(net.c(a).document()["entities"][0].getInt("x") == 10 && net.c(a).document()["entities"][0].getInt("z") == 1);
    CHECK(net.c(a).pending() == 1);
    net.flush();
    for (size_t i : {a, b}) {
        CHECK(equivalent(net.c(i).document(), net.host.document()));
        CHECK(net.c(i).pending() == 0);
    }
    CHECK(net.host.document()["entities"][0].getInt("x") == 10 && net.host.document()["entities"][0].getInt("z") == 20);

    // The same field: the later write in host order wins; the loser's own pending value does not flicker.
    net.send(a, net.c(a).edit({Op::set(P("/settings/fog"), J("2"))}, "fog A"));
    net.send(b, net.c(b).edit({Op::set(P("/settings/fog"), J("3"))}, "fog B"));
    net.deliverUp(a); net.deliverUp(b);   // host order: A then B
    net.deliverDown(b);                   // B receives A's op while its own is pending
    CHECK(net.c(b).document()["settings"].getInt("fog") == 3);
    net.flush();
    CHECK(net.host.document()["settings"].getInt("fog") == 3);
    CHECK(equivalent(net.c(a).document(), net.host.document()));

    // Remove beats a concurrent edit of the removed object.
    net.send(a, net.c(a).edit({Op::remove(P("/entities"), "e3")}, "delete house"));
    net.send(b, net.c(b).edit({Op::set(P("/entities/#e3/x"), J("99"))}, "move house"));
    net.flush();
    CHECK(find(net.host.document(), P("/entities/#e3")) == nullptr);
    CHECK(equivalent(net.c(b).document(), net.host.document()));

    // Concurrent inserts after the same anchor both survive.
    net.send(a, net.c(a).edit({Op::insert(P("/entities"), J(R"({"id":"a1"})"), "e1")}, "add"));
    net.send(b, net.c(b).edit({Op::insert(P("/entities"), J(R"({"id":"b1"})"), "e1")}, "add"));
    net.flush();
    CHECK(find(net.host.document(), P("/entities/#a1")) && find(net.host.document(), P("/entities/#b1")));
    CHECK(equivalent(net.c(a).document(), net.c(b).document()));
}

void testUndoPerAuthor() {
    Net net(J(kScene));
    const size_t a = net.add("Anna"), b = net.add("Boris");
    net.flush();
    net.send(a, net.c(a).edit({Op::set(P("/entities/#e1/x"), J("5"))}, "A x"));
    net.flush();
    net.send(b, net.c(b).edit({Op::set(P("/entities/#e2/x"), J("7"))}, "B x"));
    net.flush();
    // A's undo reverts A's edit only.
    auto r = net.c(a).undo();
    CHECK(r.done && r.applied == 1 && r.skipped == 0 && r.label == "A x");
    net.send(a, r.line);
    net.flush();
    CHECK(net.host.document()["entities"][0].getInt("x") == 1 && net.host.document()["entities"][1].getInt("x") == 7);
    // Redo brings it back.
    auto rr = net.c(a).redo();
    CHECK(rr.done);
    net.send(a, rr.line);
    net.flush();
    CHECK(net.host.document()["entities"][0].getInt("x") == 5);

    // Someone overwrote the field afterwards: the undo skips it and says so.
    net.send(a, net.c(a).edit({Op::set(P("/settings/sky"), J("\"night\"")), Op::set(P("/settings/fog"), J("4"))}, "A sky"));
    net.flush();
    net.send(b, net.c(b).edit({Op::set(P("/settings/sky"), J("\"dusk\""))}, "B sky"));
    net.flush();
    auto u = net.c(a).undo();
    CHECK(u.applied == 1 && u.skipped == 1);
    net.send(a, u.line);
    net.flush();
    CHECK(net.host.document()["settings"].getStr("sky") == "dusk" && net.host.document()["settings"].getInt("fog") == 1);

    // Undo of a delete restores the element in place, with its fields.
    net.send(b, net.c(b).edit({Op::remove(P("/entities"), "e2")}, "B delete"));
    net.flush();
    auto ud = net.c(b).undo();
    CHECK(ud.done);
    net.send(b, ud.line);
    net.flush();
    CHECK(elementId(net.host.document()["entities"][1]) == "e2" && net.host.document()["entities"][1].getInt("x") == 7);
    for (size_t i : {a, b}) CHECK(equivalent(net.c(i).document(), net.host.document()));

    // The local agent working through A's Studio has its own undo stack and its name on its changes.
    net.c(a).setAgentName("Claude");
    net.send(a, net.c(a).edit({Op::set(P("/settings/fog"), J("8"))}, "person"));
    net.send(a, net.c(a).edit({Op::set(P("/name"), J("\"Agent map\""))}, "agent", 1));
    net.flush();
    CHECK(net.c(b).recent().back().by == "Claude" && net.c(b).recent().back().label == "agent");
    CHECK(net.c(a).canUndo(1) && net.c(a).undoLabel(1) == "agent" && net.c(a).undoLabel() == "person");
    auto ua = net.c(a).undo(1);
    net.send(a, ua.line);
    net.flush();
    CHECK(net.host.document().getStr("name") == "Map" && net.host.document()["settings"].getInt("fog") == 8);
    CHECK(!net.c(a).canUndo(1) && net.c(a).canRedo(1));
}

void testReconnect() {
    Net net(J(kScene));
    const size_t a = net.add("Anna"), b = net.add("Boris");
    net.flush();
    const ActorId first = net.c(a).actor();
    // An edit reaches the host but its echo is lost; another is lost on the way up; one is made offline.
    net.send(a, net.c(a).edit({Op::set(P("/entities/#e1/x"), J("11"))}, "1"));
    net.deliverUp(a);
    net.send(a, net.c(a).edit({Op::set(P("/entities/#e1/z"), J("12"))}, "2"));
    net.drop(a);
    CHECK(net.c(a).edit({Op::set(P("/name"), J("\"Offline\""))}, "3").empty());
    CHECK(net.c(a).pending() == 3);
    net.send(b, net.c(b).edit({Op::set(P("/entities/#e2/x"), J("13"))}, "B"));
    net.flush();
    net.connect(a);
    net.flush();
    CHECK(net.c(a).actor() == first);   // resumed, not a new participant
    CHECK(net.c(a).pending() == 0);
    const Json& d = net.host.document();
    CHECK(d["entities"][0].getInt("x") == 11 && d["entities"][0].getInt("z") == 12 && d.getStr("name") == "Offline");
    CHECK(d["entities"][1].getInt("x") == 13);
    CHECK(equivalent(net.c(a).document(), d) && equivalent(net.c(b).document(), d));
    CHECK(net.host.seq() == 4);   // the duplicate resend of "1" was not applied twice
}

void testHostileInput() {
    Host host(J(kScene));
    // Anything before hello closes the connection.
    auto out = host.onLine(1, R"({"t":"change","change":{"cs":1,"ops":[]}})");
    CHECK(out.size() == 1 && out[0].close);
    CHECK(host.onLine(2, "not json")[0].close);
    CHECK(host.onLine(3, R"({"t":"hello","protocol":99})")[0].close);
    // A participant cannot speak for another actor.
    host.onLine(4, R"({"t":"hello","protocol":1,"name":"Eve"})");
    host.onLine(5, R"({"t":"hello","protocol":1,"name":"Bob"})");
    uint64_t seenActor = 0;
    host.onAccepted = [&](uint64_t, const Change& c) { seenActor = c.actor; };
    host.onLine(4, R"({"t":"change","change":{"actor":2,"cs":1,"ops":[{"k":"set","p":"/name","v":"x"}]}})");
    CHECK(seenActor == 1);
    // Malformed operations are rejected, not applied.
    const Json before = host.document();
    for (const char* bad : {
             R"({"t":"change","change":{"cs":2,"ops":[{"k":"explode","p":"/name"}]}})",
             R"({"t":"change","change":{"cs":3,"ops":[{"k":"set","p":"name","v":1}]}})",
             R"({"t":"change","change":{"cs":4,"ops":[{"k":"insert","p":"/entities","v":{"type":"no id"},"after":""}]}})",
             R"({"t":"change","change":{"cs":5,"ops":[{"k":"erase","p":"/entities/#e1"}]}})",
             R"({"t":"change","change":{"cs":0,"ops":[{"k":"set","p":"/name","v":1}]}})",
             R"({"t":"change","change":{"cs":6,"ops":[]}})"}) {
        auto r = host.onLine(4, bad);
        CHECK(r.size() == 1 && !r[0].close && Json::parse(r[0].line).getStr("t") == "reject");
    }
    CHECK(equivalent(host.document(), before));
    // Too many operations in one change.
    Limits small; small.maxOpsPerChange = 2;
    Host h2(J(kScene), small);
    h2.onLine(1, R"({"t":"hello","protocol":1})");
    auto r = h2.onLine(1, R"({"t":"change","change":{"cs":1,"ops":[{"k":"set","p":"/a","v":1},{"k":"set","p":"/b","v":1},{"k":"set","p":"/c","v":1}]}})");
    CHECK(Json::parse(r[0].line).getStr("t") == "reject");
    // A client survives a hostile host line.
    Client c("A");
    CHECK(c.onLine("garbage").empty() && !c.lastError().empty());
    CHECK(c.edit({Op::set(P("/x"), J("1"))}, "before join").empty());
}

void testPresence() {
    Net net(J(kScene));
    const size_t a = net.add("Anna"), b = net.add("Claude", "agent");
    net.flush();
    net.send(a, net.c(a).setPresence(J(R"({"cursor":{"x":1,"y":0,"z":2},"selection":["entity:@e1"],"camera":{"pos":[0,10,0],"target":[0,0,0],"fov":60},"evil":{"x":1},"panel":"Inspector"})")));
    CHECK(net.c(a).setPresence(J(R"({"cursor":{"x":1,"y":0,"z":2},"selection":["entity:@e1"],"camera":{"pos":[0,10,0],"target":[0,0,0],"fov":60},"panel":"Inspector"})")).empty());   // unchanged
    net.flush();
    const auto& seen = net.c(b).peers().at(net.c(a).actor());
    CHECK(seen.name == "Anna" && seen.state["selection"][0].str() == "entity:@e1" && !seen.state.has("evil"));
    CHECK(seen.color == defaultColor(net.c(a).actor()));
    net.send(b, net.c(b).setPresence(J(R"({"status":"Placing 40 trees","lease":["entity:@e2"]})")));
    net.flush();
    CHECK(net.c(a).peers().at(net.c(b).actor()).state.getStr("status") == "Placing 40 trees");
    // A late joiner receives everyone already present.
    const size_t c = net.add("Vera");
    net.flush();
    CHECK(net.c(c).peers().size() == 2);
    net.drop(b);
    net.flush();
    CHECK(net.c(a).peers().count(net.c(b).actor()) == 0);
    // Oversized state keeps the small fields.
    Json big = Json::object();
    Json sel = Json::array();
    for (int i = 0; i < 200; ++i) sel.push(Json::string(std::string(200, 'x') + std::to_string(i)));
    big.set("selection", sel);
    big.set("panel", Json::string("Scene"));
    Json clean = sanitizePresenceState(big, Limits{});
    CHECK(!clean.has("selection") && clean.getStr("panel") == "Scene");
}

void testConvergence(uint32_t seed, int steps) {
    std::mt19937 rng(seed);
    auto pick = [&](size_t n) { return size_t(rng() % n); };
    Net net(J(kScene));
    for (int i = 0; i < 4; ++i) net.add("P" + std::to_string(i), i == 3 ? "agent" : "human");
    net.flush();
    int serial = 0;
    for (int s = 0; s < steps; ++s) {
        const size_t i = pick(net.peers.size());
        Client& cl = net.c(i);
        const int action = int(pick(100));
        const Json& doc = cl.document();
        const auto& ents = doc["entities"].items();
        auto someId = [&]() { return ents.empty() ? std::string("none") : elementId(ents[pick(ents.size())]); };
        if (action < 30) {
            const char* fields[] = {"x", "z", "type"};
            net.send(i, cl.edit({Op::set(P(("/entities/#" + someId() + "/" + fields[pick(3)]).c_str()), Json::number(int64_t(rng() % 100)))}, "set"));
        } else if (action < 38) {
            Json e = Json::object();
            e.set("id", Json::string("n" + std::to_string(i) + "-" + std::to_string(++serial)));
            e.set("x", Json::number(int64_t(pick(50))));
            net.send(i, cl.edit({Op::insert(P("/entities"), e, pick(3) ? someId() : std::string())}, "insert"));
        } else if (action < 44) {
            net.send(i, cl.edit({Op::remove(P("/entities"), someId())}, "remove"));
        } else if (action < 50) {
            net.send(i, cl.edit({Op::move(P("/entities"), someId(), pick(4) ? someId() : std::string())}, "move"));
        } else if (action < 56) {
            const std::string k = "/settings/k" + std::to_string(pick(4));
            net.send(i, pick(3) ? cl.edit({Op::set(P(k.c_str()), Json::number(int64_t(pick(9))))}, "setting")
                                : cl.edit({Op::erase(P(k.c_str()))}, "erase"));
        } else if (action < 60) {
            Json after = doc;
            after.set("name", Json::string("name" + std::to_string(pick(5))));
            if (!ents.empty()) after.member("entities").at(pick(ents.size())).set("z", Json::number(int64_t(pick(7))));
            net.send(i, cl.commit(after, "commit"));
        } else if (action < 64) {
            net.send(i, cl.undo().line);
        } else if (action < 67) {
            net.send(i, cl.redo().line);
        } else if (action < 70) {
            Json st = Json::object();
            Json cur = Json::object();
            cur.set("x", Json::number(int64_t(pick(10)))); cur.set("y", Json::number(int64_t(0))); cur.set("z", Json::number(int64_t(pick(10))));
            st.set("cursor", cur);
            net.send(i, cl.setPresence(st));
        } else if (action < 72) {
            if (net.peers[i].online) net.drop(i); else net.connect(i);
        } else {
            // Deliver some traffic in a random interleaving across links (FIFO within a link).
            for (int k = 0; k < 3; ++k) { const size_t j = pick(net.peers.size()); if (pick(2)) net.deliverUp(j); else net.deliverDown(j); }
        }
    }
    for (size_t i = 0; i < net.peers.size(); ++i) if (!net.peers[i].online) net.connect(i);
    net.flush();
    for (size_t i = 0; i < net.peers.size(); ++i) {
        CHECK(net.c(i).pending() == 0);
        CHECK(equivalent(net.c(i).confirmed(), net.host.document()));
        CHECK(equivalent(net.c(i).document(), net.host.document()));
        CHECK(net.c(i).seq() == net.host.seq());
    }
}
} // namespace

int main(int argc, char** argv) {
    testPaths();
    testApplyAndInverse();
    testDiff();
    testMergeAndRebase();
    testUndoPerAuthor();
    testReconnect();
    testHostileInput();
    testPresence();
    const int seeds = argc > 1 ? std::atoi(argv[1]) : 40;
    for (int s = 1; s <= seeds; ++s) testConvergence(uint32_t(s), 1500);
    std::printf("collab tests passed (%d convergence seeds x 1500 steps, 4 participants)\n", seeds);
    return 0;
}
