// COLLAB stage C8: sessions over the internet through a room relay. Address parsing, a host and participants
// meeting in a room over loopback links (edits converge, wrong key refused by the host, unknown room, room in
// use, relay restart / host reconnect), and the same over real WebSockets on 127.0.0.1.
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>
#include "engine/collab/Relay.h"
#include "tests/TestCheck.h"

using namespace aiverse;
using namespace aiverse::collab;

#define CHECK AIVERSE_TEST_CHECK

namespace {
const char* kScene = R"({"name":"Map","entities":[{"id":"e1","x":1},{"id":"e2","x":2}]})";
Path P(const char* t) { Path p; CHECK(parsePath(t, p)); return p; }

void testAddresses() {
    std::string url, room;
    CHECK(parseRelayAddress("relay+ws://relay.example.org:47391/0123456789abcdef0123", url, room));
    CHECK(url == "ws://relay.example.org:47391" && room == "0123456789abcdef0123");
    CHECK(parseRelayAddress("relay+ws://[::1]:9/abcdefghijklmnop", url, room) && url == "ws://[::1]:9");
    CHECK(!parseRelayAddress("ws://relay.example.org/0123456789abcdef", url, room));
    CHECK(!parseRelayAddress("relay+ws://relay.example.org/short", url, room));
    CHECK(!parseRelayAddress("relay+ws://relay.example.org/0123456789abcdef!", url, room));
    CHECK(!parseRelayAddress("relay+ws:///0123456789abcdef", url, room));
    CHECK(!parseRelayAddress("relay+ws://user@host/0123456789abcdef", url, room));
    const std::string a = newRoomId(), b = newRoomId();
    CHECK(validRoom(a) && a.size() == 32 && a != b);
    Invite inv;
    CHECK(Invite::parse(Invite::create("relay+ws://h:1/" + a).text(), inv) && inv.address == "relay+ws://h:1/" + a);
}

// Everything over in-process links: relay <-> host, relay <-> participants.
struct RelayWorld {
    std::unique_ptr<RelayServer> relay = std::make_unique<RelayServer>();
    HostServer server;
    net::Key key;
    std::string room = newRoomId();
    std::unique_ptr<RelayHost> relayHost;
    std::vector<std::unique_ptr<Client>> clients;
    std::vector<std::unique_ptr<ParticipantLink>> links;
    uint64_t now = 1000;
    bool relayUp = true;
    std::vector<net::Conn*> hostEnds;

    explicit RelayWorld(const net::Key& k) : server(Json::parse(kScene), k), key(k) {}
    std::unique_ptr<net::Conn> dialRelay() {
        if (!relayUp) return nullptr;
        net::LoopbackOptions o; o.latencyMs = 15; o.jitterMs = 3; o.seed = now;
        auto [mine, theirs] = net::makeLoopbackPair(o);
        relay->addConn(std::move(theirs));
        return std::move(mine);
    }
    void startHost() {
        relayHost = std::make_unique<RelayHost>(server, "ws://relay", room, [this](const std::string&) {
            auto c = dialRelay();
            if (c) hostEnds.push_back(c.get());
            return c;
        });
    }
    size_t join(const std::string& name, const net::Key& useKey, const std::string& useRoom = "") {
        const size_t i = clients.size();
        clients.push_back(std::make_unique<Client>(name));
        Invite inv; inv.key = useKey; inv.address = "relay+ws://relay:1/" + (useRoom.empty() ? room : useRoom);
        links.push_back(std::make_unique<ParticipantLink>(*clients[i], inv, [this](const std::string& address) {
            return connectViaRelay(address, [this](const std::string&) { return dialRelay(); });
        }));
        return i;
    }
    void run(uint64_t ms) {
        for (uint64_t t = 0; t < ms; t += 5) {
            now += 5;
            for (auto& l : links) l->poll(now);
            relay->poll(now);
            relayHost->poll(now);
            server.poll(now);
            relay->poll(now);
        }
    }
};

void testLoopbackRoom() {
    const net::Key key = net::randomKey();
    RelayWorld w(key);
    w.startHost();
    w.run(200);
    CHECK(w.relayHost->registered() && w.relay->rooms() == 1);

    const size_t a = w.join("Anna", key), b = w.join("Bo", key);
    w.run(800);
    CHECK(w.links[a]->state() == ParticipantLink::State::Joined && w.links[b]->state() == ParticipantLink::State::Joined);
    CHECK(w.relay->channels() == 2);

    w.links[a]->send(w.clients[a]->edit({Op::set(P("/entities/#e1/x"), Json::number(int64_t(10)))}, "Move"));
    w.links[b]->send(w.clients[b]->edit({Op::set(P("/entities/#e2/x"), Json::number(int64_t(20)))}, "Move"));
    w.run(800);
    for (const auto& c : w.clients) {
        CHECK(c->document()["entities"][0].getInt("x") == 10 && c->document()["entities"][1].getInt("x") == 20);
        CHECK(equivalent(c->document(), w.server.host().document()));
    }

    // A participant with the wrong key reaches the room but the host refuses it; the relay cannot help it.
    const size_t bad = w.join("Mallory", net::randomKey());
    w.run(1000);
    CHECK(!w.clients[bad]->everJoined());   // it cannot open the host's challenge, so it never gets in
    // An unknown room never joins.
    const size_t lost = w.join("Lost", key, newRoomId());
    w.run(600);
    CHECK(!w.clients[lost]->everJoined() && w.relay->refused() >= 1);

    // A second host cannot take a live room.
    HostServer other(Json::parse(kScene), key);
    RelayHost thief(other, "ws://relay", w.room, [&](const std::string&) { return w.dialRelay(); });
    for (int i = 0; i < 40; ++i) { w.now += 5; thief.poll(w.now); w.run(5); }
    CHECK(!thief.registered() && thief.error().find("room in use") != std::string::npos);

    // The relay restarts: rooms are gone, the host registers again, participants reconnect and keep editing.
    const size_t before = w.links[a]->reconnects();
    w.relayUp = false;
    w.relay = std::make_unique<RelayServer>();
    w.run(300);
    CHECK(!w.relayHost->registered());
    w.relayUp = true;
    w.run(8000);
    CHECK(w.relayHost->registered() && w.relayHost->reconnects() >= 1);
    CHECK(w.links[a]->state() == ParticipantLink::State::Joined && w.links[a]->reconnects() > before);
    w.links[a]->send(w.clients[a]->edit({Op::set(P("/name"), Json::string("Renamed"))}, "Rename"));
    w.run(1500);
    CHECK(w.server.host().document().getStr("name") == "Renamed" && w.clients[b]->document().getStr("name") == "Renamed");
}

void testWebSocketRoom() {
    RelayServer relay;
    if (!relay.listen(0, true)) { std::printf("relay listen unavailable; skipped\n"); return; }
    const net::Key key = net::randomKey();
    HostServer server(Json::parse(kScene), key);
    const std::string room = newRoomId();
    const std::string base = "127.0.0.1:" + std::to_string(relay.port());
    RelayHost host(server, "ws://" + base, room);
    Client anna("Anna");
    Invite inv; inv.key = key; inv.address = "relay+ws://" + base + "/" + room;
    ParticipantLink link(anna, inv, [](const std::string& address) { return connectViaRelay(address); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    bool edited = false;
    while (std::chrono::steady_clock::now() < deadline) {
        const uint64_t now = net::nowMs();
        relay.poll(now); host.poll(now); server.poll(now); link.poll(now); relay.poll(now);
        if (link.state() == ParticipantLink::State::Joined && !edited) {
            link.send(anna.edit({Op::set(P("/entities/#e1/x"), Json::number(int64_t(7)))}, "Move"));
            edited = true;
        }
        if (edited && server.host().document()["entities"][0].getInt("x") == 7) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(host.registered() && link.state() == ParticipantLink::State::Joined);
    CHECK(server.host().document()["entities"][0].getInt("x") == 7);
}
} // namespace

int main() {
    testAddresses();
    testLoopbackRoom();
    testWebSocketRoom();
    std::printf("collab relay tests passed\n");
    return 0;
}
