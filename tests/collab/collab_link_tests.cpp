// COLLAB transport tests (stage C2): invite codes, sealed frames, host server and participant links over
// loopback (latency, drops, reconnect, wrong key, tampering, large welcome) and a real WebSocket on 127.0.0.1.
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>
#include "engine/collab/Link.h"
#include "tests/TestCheck.h"

using namespace aiverse;
using namespace aiverse::collab;

#define CHECK AIVERSE_TEST_CHECK

namespace {
Path P(const char* t) { Path p; CHECK(parsePath(t, p)); return p; }
const char* kScene = R"({"name":"Map","entities":[{"id":"e1","x":1},{"id":"e2","x":2}]})";

struct LoopSession {
    HostServer server;
    net::Key key;
    std::vector<std::unique_ptr<Client>> clients;
    std::vector<std::unique_ptr<ParticipantLink>> links;
    std::vector<net::Conn*> lastConn;   // participant end of each link's newest connection
    uint64_t now = 1000;
    LoopSession(Json doc, net::Key k) : server(std::move(doc), k), key(k) {}

    size_t add(const std::string& name, const net::Key& useKey, uint32_t latency = 20) {
        const size_t i = clients.size();
        clients.push_back(std::make_unique<Client>(name));
        lastConn.push_back(nullptr);
        Invite inv; inv.address = "loop"; inv.key = useKey;
        links.push_back(std::make_unique<ParticipantLink>(*clients[i], inv, [this, i, latency](const std::string&) {
            net::LoopbackOptions o; o.latencyMs = latency; o.jitterMs = 5; o.seed = 7 + i;
            auto [a, b] = net::makeLoopbackPair(o);
            lastConn[i] = a.get();
            server.addConn(std::move(b));
            return std::move(a);
        }));
        return i;
    }
    void run(uint64_t ms) {
        for (uint64_t t = 0; t < ms; t += 5) {
            now += 5;
            for (auto& l : links) l->poll(now);
            server.poll(now);
        }
    }
};

void testInvite() {
    Invite a = Invite::create("ws://192.168.1.20:47390");
    Invite b;
    CHECK(Invite::parse(a.text(), b) && b.address == a.address && b.key == a.key);
    CHECK(!Invite::parse("aiverse-collab:1:ws://x#00", b));
    CHECK(!Invite::parse("aiverse-collab:2:ws://x#" + std::string(64, 'a'), b));
    CHECK(!Invite::parse("aiverse-collab:1:ws://x#" + std::string(64, '0'), b));   // zero key
    CHECK(!Invite::parse("aiverse-collab:1:ws://x#" + std::string(63, 'a') + "g", b));
}

void testFrames() {
    const net::Key k = net::randomKey(), other = net::randomKey();
    auto f = sealFrame(k, "ad1", 'E', "hello");
    char more = 0; std::string part;
    CHECK(openFrame(k, "ad1", f, more, part) && more == 'E' && part == "hello");
    CHECK(!openFrame(other, "ad1", f, more, part));   // wrong key
    CHECK(!openFrame(k, "ad2", f, more, part));       // recorded on another connection / direction
    f[30] ^= 1;
    CHECK(!openFrame(k, "ad1", f, more, part));       // tampered
    CHECK(!openFrame(k, "ad1", net::Bytes(10, 0), more, part));
}

void testLoopback() {
    const net::Key key = net::randomKey();
    LoopSession s(Json::parse(kScene), key);
    const size_t a = s.add("Anna", key), b = s.add("Boris", key, 60);
    s.run(500);
    CHECK(s.links[a]->state() == ParticipantLink::State::Joined && s.links[b]->state() == ParticipantLink::State::Joined);
    CHECK(s.clients[a]->peers().size() == 1);
    s.links[a]->send(s.clients[a]->edit({Op::set(P("/entities/#e1/x"), Json::number(int64_t(10)))}, "a"));
    s.links[b]->send(s.clients[b]->edit({Op::set(P("/entities/#e2/x"), Json::number(int64_t(20)))}, "b"));
    s.run(500);
    for (size_t i : {a, b}) CHECK(equivalent(s.clients[i]->document(), s.server.host().document()));
    CHECK(s.server.host().document()["entities"][1].getInt("x") == 20);

    // The link drops; edits continue offline; the participant reconnects as the same actor and catches up.
    const ActorId actor = s.clients[a]->actor();
    s.lastConn[a]->close();
    s.run(20);
    CHECK(s.links[a]->state() != ParticipantLink::State::Joined);
    s.links[a]->send(s.clients[a]->edit({Op::set(P("/name"), Json::string("Offline edit"))}, "offline"));
    s.links[b]->send(s.clients[b]->edit({Op::remove(P("/entities"), "e1")}, "b remove"));
    s.run(2000);
    CHECK(s.links[a]->state() == ParticipantLink::State::Joined && s.links[a]->reconnects() >= 1);
    CHECK(s.clients[a]->actor() == actor);
    for (size_t i : {a, b}) CHECK(equivalent(s.clients[i]->document(), s.server.host().document()));
    CHECK(s.server.host().document().getStr("name") == "Offline edit");

    // A participant with the wrong key never joins and never reads the document.
    const size_t eve = s.add("Eve", net::randomKey());
    s.run(300);
    CHECK(!s.clients[eve]->everJoined());
    // A raw connection that answers the challenge with the wrong key is refused by the host.
    {
        auto [mine, theirs] = net::makeLoopbackPair();
        s.server.addConn(std::move(theirs));
        s.run(10);
        mine->update(s.now);
        net::Bytes challenge;
        CHECK(mine->recv(challenge));
        sendLine(*mine, net::randomKey(), "collab1|c2h|whatever", R"({"t":"hello","protocol":1})");
        const size_t before = s.server.refused();
        s.run(20);
        CHECK(s.server.refused() == before + 1);
    }
    s.links[eve]->disconnect();
    s.run(50);
    CHECK(s.server.host().online() == 2);
}

void testLargeWelcome() {
    const net::Key key = net::randomKey();
    Json doc = Json::parse(kScene);
    doc.set("blob", Json::string(std::string(3u << 20, 'h')));   // 3 MiB: travels as several frames
    LoopSession s(std::move(doc), key);
    const size_t a = s.add("Anna", key);
    s.run(300);
    CHECK(s.clients[a]->joined() && s.clients[a]->document().getStr("blob").size() == (3u << 20));
}

void testWebSocket() {
    const net::Key key = net::randomKey();
    HostServer server(Json::parse(kScene), key);
    if (!server.listen(0, true)) { std::printf("websocket listen unavailable; skipped\n"); return; }
    Invite inv; inv.key = key; inv.address = "ws://127.0.0.1:" + std::to_string(server.port());
    Client c1("Anna"), c2("Claude", "agent");
    ParticipantLink l1(c1, inv), l2(c2, inv);
    auto spin = [&](int ms, auto done) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end && !done()) {
            const uint64_t now = net::nowMs();
            l1.poll(now); l2.poll(now); server.poll(now);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    spin(5000, [&] { return c1.joined() && c2.joined(); });
    CHECK(c1.joined() && c2.joined());
    l1.send(c1.edit({Op::insert(P("/entities"), Json::parse(R"({"id":"ws1","x":5})"), "e2")}, "add over ws"));
    l2.send(c2.setPresence(Json::parse(R"({"status":"Agent placing trees"})")));
    spin(3000, [&] {
        return c2.document()["entities"].items().size() == 3 && c1.peers().count(c2.actor()) &&
               c1.peers().at(c2.actor()).state.getStr("status") == "Agent placing trees";
    });
    CHECK(equivalent(c2.document(), server.host().document()) && equivalent(c1.document(), server.host().document()));
    CHECK(c1.peers().at(c2.actor()).kind == "agent");
}
} // namespace

int main() {
    testInvite();
    testFrames();
    testLoopback();
    testLargeWelcome();
    testWebSocket();
    std::printf("collab link tests passed\n");
    return 0;
}
