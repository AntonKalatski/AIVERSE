// VOICE stage V2: datagrams on loopback / UDP / secure UDP, the VoiceRelay routing matrix, and voice through the lobby
// server (rooms, teams, spectators, mute, block, whisper, proximity, host mute, rate limit, WebSocket-style fallback).
// No game data needed: rooms use a hand-made MapInfo.
#include "engine/net/NetClient.h"
#include "engine/net/SecureUdp.h"
#include "engine/net/SimNet.h"
#include "engine/net/Udp.h"
#include "engine/net/server/Server.h"
#include "voice/VoiceFormat.h"
#include "voice/VoiceRelay.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <thread>

using namespace aiverse;
using voice::VoiceChannel;

namespace {
int g_failed = 0;
#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

net::Bytes packet(uint32_t speaker, VoiceChannel ch, uint16_t seq, uint8_t fill = 7, size_t n = 40) {
    voice::VoicePacket p{speaker, uint8_t(ch), seq, 0, std::vector<uint8_t>(n, fill)};
    net::Bytes b;
    voice::encodeVoicePacket(p, b);
    return b;
}

// ------------------------------------------------------------------ transports
void testLoopbackDatagrams() {
    auto [a, b] = net::makeLoopbackPair({20, 30, 5, true, 0});
    for (int i = 0; i < 100; ++i) CHECK(a->sendDatagram(net::Bytes{uint8_t(i), 1, 2}));
    a->send(net::Bytes{42});
    std::set<int> got;
    bool reordered = false;
    int last = -1, msgs = 0;
    for (uint64_t t = 0; t < 100; ++t) {
        a->update(t); b->update(t);
        net::Bytes d;
        while (b->recvDatagram(d)) { got.insert(d[0]); reordered |= d[0] < last; last = d[0]; }
        while (b->recv(d)) msgs += d == net::Bytes{42};
    }
    CHECK(got.size() == 100);
    CHECK(reordered);           // unordered path really reorders under jitter
    CHECK(msgs == 1);           // the message stream is separate
    auto [c, d] = net::makeLoopbackPair({0, 0, 1, false, 0});
    CHECK(!c->sendDatagram(net::Bytes{1}));   // no datagram path: caller must fall back
    auto [e, f] = net::makeLoopbackPair({0, 0, 3, true, 30});
    int arrived = 0;
    for (int i = 0; i < 1000; ++i) e->sendDatagram(net::Bytes{1});
    e->update(1); f->update(1);
    net::Bytes x;
    while (f->recvDatagram(x)) ++arrived;
    std::printf("loopback datagrams: 100/100 delivered with reordering; 30%% loss setting -> %d/1000 arrived\n", arrived);
    CHECK(arrived > 600 && arrived < 780);
}

void testUdpDatagrams() {
    net::UdpListener lis;
    CHECK(lis.open(0, true));
    auto c = net::connectUdp("127.0.0.1", lis.port());
    CHECK(c != nullptr);
    if (!c) return;
    std::unique_ptr<net::Conn> peer;
    int c2s = 0, s2c = 0;
    const uint64_t t0 = net::nowMs();
    bool sent = false;
    while (net::nowMs() - t0 < 5000 && (c2s < 20 || s2c < 20)) {
        const uint64_t now = net::nowMs();
        for (auto& p : lis.poll(now)) peer = std::move(p);
        c->update(now);
        if (peer) peer->update(now);
        if (!sent && peer && c->state() == net::ConnState::Connected) {
            for (int i = 0; i < 20; ++i) { CHECK(c->sendDatagram(packet(1, VoiceChannel::All, uint16_t(i)))); CHECK(peer->sendDatagram(packet(2, VoiceChannel::Team, uint16_t(i)))); }
            sent = true;
        }
        net::Bytes d;
        while (peer && peer->recvDatagram(d)) c2s += voice::peekVoicePacket(d.data(), d.size()).has_value();
        while (c->recvDatagram(d)) s2c += voice::peekVoicePacket(d.data(), d.size()).has_value();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::printf("udp datagrams: %d/20 client->server, %d/20 server->client\n", c2s, s2c);
    CHECK(c2s == 20 && s2c == 20);
    CHECK(!c->sendDatagram(net::Bytes(net::kMaxConnDatagram + 1, 0)));
}

void testSecureDatagrams() {
    net::SimNetwork simnet(9);
    const net::Key key = net::randomKey();
    const uint64_t unix0 = 1'800'000'000'000ull;
    uint64_t now = 1000;
    net::SecureServerConfig sc;
    sc.serverKey = key;
    sc.admit = [](const net::TicketClaims& c) { return c.matchId == 42; };
    sc.clock = [&] { return unix0 + now; };
    net::SecureListener server(sc);
    server.attach(simnet.open("10.0.0.1", 27017));
    net::TicketClaims claims;
    claims.matchId = 42; claims.playerId = "alice"; claims.slot = 1; claims.expiresAtMs = unix0 + 600000; claims.compatHash = net::compatibilityHash("1.0|protocol:3|map:x");
    auto ticket = net::issueTicket(key, claims, "x:1");
    auto client = net::connectSecure(simnet.open("10.1.0.1", 40000, net::linkPreset("wifi")), net::SimNetwork::address("10.0.0.1", 27017), ticket);
    std::unique_ptr<net::Conn> peer;
    int c2s = 0, s2c = 0;
    bool sent = false;
    for (int i = 0; i < 600; ++i) {
        now += 10; simnet.setTime(now);
        client->update(now);
        for (auto& a : server.poll(now)) peer = std::move(a.conn);
        if (peer) peer->update(now);
        if (!sent && peer && client->state() == net::ConnState::Connected) {
            for (int k = 0; k < 50; ++k) { client->sendDatagram(packet(1, VoiceChannel::All, uint16_t(k))); peer->sendDatagram(packet(2, VoiceChannel::All, uint16_t(k))); }
            sent = true;
        }
        net::Bytes d;
        while (peer && peer->recvDatagram(d)) c2s += voice::peekVoicePacket(d.data(), d.size()).has_value();
        while (client->recvDatagram(d)) s2c += voice::peekVoicePacket(d.data(), d.size()).has_value();
    }
    std::printf("secure udp datagrams (wifi preset): %d/50 client->server, %d/50 server->client\n", c2s, s2c);
    CHECK(sent);
    CHECK(c2s >= 40 && s2c >= 40);   // the wifi preset loses a few datagrams; nothing is retransmitted
}

// ------------------------------------------------------------------ relay matrix
void testRelayMatrix() {
    voice::VoiceRelay r;
    r.addMember(1, 100, 1);
    r.addMember(2, 100, 1);
    r.addMember(3, 100, 2);
    r.addMember(4, 100, 0, true);   // spectator
    r.addMember(5, 200, 1);         // another room
    auto L = [&](uint32_t s, VoiceChannel c) { return r.listeners(s, uint8_t(c)); };
    CHECK((L(1, VoiceChannel::All) == std::vector<uint32_t>{2, 3, 4}));
    CHECK((L(1, VoiceChannel::Team) == std::vector<uint32_t>{2}));
    CHECK((L(4, VoiceChannel::All).empty()));                 // spectators do not talk to players by default
    r.addMember(6, 100, 0, true);
    CHECK((L(4, VoiceChannel::All) == std::vector<uint32_t>{6}));
    CHECK((L(4, VoiceChannel::Team) == std::vector<uint32_t>{6}));
    CHECK(L(1, VoiceChannel::Proximity).empty());             // nobody has a pose yet
    r.setPose(1, 0, 0, 0); r.setPose(2, 10, 0, 0); r.setPose(3, 100, 0, 0);
    CHECK((L(1, VoiceChannel::Proximity) == std::vector<uint32_t>{2}));
    r.setWhisperTarget(1, 3);
    CHECK((L(1, VoiceChannel::Direct) == std::vector<uint32_t>{3}));
    r.subscribe(2, 20, true); r.subscribe(3, 20, true);
    CHECK((L(1, VoiceChannel(20)) == std::vector<uint32_t>{2, 3}));
    r.setMuted(2, 1, true);
    CHECK((L(1, VoiceChannel::All) == std::vector<uint32_t>{3, 4, 6}));
    r.setBlocked(3, 1, true);                                 // two-way
    CHECK((L(1, VoiceChannel::All) == std::vector<uint32_t>{4, 6}));
    const auto from3 = L(3, VoiceChannel::All);
    CHECK(std::find(from3.begin(), from3.end(), 1u) == from3.end());
    r.removeMember(3);
    r.addMember(3, 100, 2);
    CHECK((L(1, VoiceChannel::All) == std::vector<uint32_t>{3, 4, 6}));   // leaving clears blocks with that id

    // route(): speaker id is rewritten; malformed and rate-limited packets are counted.
    voice::RelaySettings s; s.maxPacketsPerSec = 50; s.burstPackets = 10;
    voice::VoiceRelay q(s);
    q.addMember(1, 1, 1); q.addMember(2, 1, 1);
    std::vector<uint32_t> speakers;
    auto deliver = [&](uint32_t, std::span<const uint8_t> b) { speakers.push_back(voice::peekVoicePacket(b.data(), b.size())->speaker); };
    CHECK(q.route(1, packet(999, VoiceChannel::All, 0), 0, deliver) == 1);
    CHECK(speakers.size() == 1 && speakers[0] == 1);
    net::Bytes junk{1, 2, 3};
    CHECK(q.route(1, junk, 0, deliver) == 0 && q.stats().malformed == 1);
    CHECK(q.route(77, packet(77, VoiceChannel::All, 0), 0, deliver) == 0 && q.stats().unknownSender == 1);
    int ok = 0;
    for (int i = 0; i < 100; ++i) ok += q.route(1, packet(1, VoiceChannel::All, uint16_t(i)), 0, deliver);
    CHECK(ok == 9 && q.stats().rateLimited == 91);            // burst of 10, one used above
    ok = 0;
    for (uint64_t t = 1000; t < 2000; t += 20) ok += q.route(1, packet(1, VoiceChannel::All, 0), t, deliver);
    CHECK(ok == 50);                                          // steady 50 packets/s pass
    q.setServerMuted(1, true);
    CHECK(q.route(1, packet(1, VoiceChannel::All, 0), 5000, deliver) == 0 && q.stats().refused == 1);
}

// ------------------------------------------------------------------ through the lobby server
struct Player {
    explicit Player(std::string n) : name(std::move(n)) {}
    std::string name;
    std::unique_ptr<net::NetClient> net;
    std::vector<voice::VoicePacket> heard;
};

void pump(net::Server& srv, std::vector<Player*> ps, uint64_t& now, int steps) {
    for (int i = 0; i < steps; ++i, now += 10) {
        srv.update(now);
        for (auto* p : ps) {
            p->net->update(now);
            p->net->takeEvents();
            net::Bytes b;
            while (p->net->recvVoice(b))
                if (auto v = voice::decodeVoicePacket(b.data(), b.size())) p->heard.push_back(*v);
        }
    }
}

void connect(net::Server& srv, Player& p, uint64_t key, bool datagrams) {
    auto [c, s] = net::makeLoopbackPair({15, 5, key, datagrams, 0});
    srv.addConnection(std::move(s));
    p.net = std::make_unique<net::NetClient>(std::move(c), net::ClientIdentity{p.name, "com.aiverse.voicetest", key});
}

size_t heardFrom(const Player& p, uint32_t speaker) {
    return size_t(std::count_if(p.heard.begin(), p.heard.end(), [&](auto& v) { return v.speaker == speaker; }));
}

void testServerRelay() {
    net::ServerConfig cfg;
    cfg.udpPort = 0; cfg.wsPort = 0; cfg.log = false;
    cfg.voice = true;
    net::Server srv(cfg);
    Player a{"A"}, b{"B"}, c{"C"}, s{"S"};
    connect(srv, a, 1, true);
    connect(srv, b, 2, true);
    connect(srv, c, 3, false);   // WebSocket-like: no datagram path, Msg::Voice / Msg::VoiceRelayed instead
    connect(srv, s, 4, true);
    std::vector<Player*> all{&a, &b, &c, &s};
    uint64_t now = 1000;
    pump(srv, all, now, 20);
    net::MapInfo map{"maps/arena.json", "Arena", 0xABCD, {1, 2, 1}};
    a.net->createRoom("voice", map);
    pump(srv, all, now, 10);
    for (Player* p : {&b, &c}) { p->net->refreshRooms(); }
    pump(srv, all, now, 10);
    CHECK(!b.net->rooms().empty());
    if (b.net->rooms().empty()) return;
    const uint32_t room = b.net->rooms()[0].id;
    b.net->joinRoom(room, 0xABCD);
    c.net->joinRoom(room, 0xABCD);
    s.net->refreshRooms();
    pump(srv, all, now, 10);
    s.net->joinRoom(room, 0xABCD, true);
    pump(srv, all, now, 20);
    const uint32_t ia = a.net->clientId(), ib = b.net->clientId(), ic = c.net->clientId(), is = s.net->clientId();
    // Slots: A=1 (team 1), B=2 (team 2), C=3 (team 1); S spectates.
    auto clear = [&] { for (auto* p : all) p->heard.clear(); };

    for (uint16_t i = 0; i < 10; ++i) a.net->sendVoice(packet(ib, VoiceChannel::All, i));   // forged speaker id
    pump(srv, all, now, 20);
    CHECK(heardFrom(b, ia) == 10 && heardFrom(c, ia) == 10 && heardFrom(s, ia) == 10);
    CHECK(heardFrom(b, ib) == 0 && a.heard.empty());              // id rewritten, no echo to the speaker
    clear();

    for (uint16_t i = 0; i < 10; ++i) a.net->sendVoice(packet(0, VoiceChannel::Team, i));
    pump(srv, all, now, 20);
    CHECK(heardFrom(c, ia) == 10 && heardFrom(b, ia) == 0 && heardFrom(s, ia) == 0);
    clear();

    for (uint16_t i = 0; i < 10; ++i) c.net->sendVoice(packet(0, VoiceChannel::All, i));      // fallback path both ways
    pump(srv, all, now, 20);
    CHECK(heardFrom(a, ic) == 10 && heardFrom(b, ic) == 10);
    clear();

    for (uint16_t i = 0; i < 5; ++i) s.net->sendVoice(packet(0, VoiceChannel::All, i));       // spectator -> players: no
    pump(srv, all, now, 20);
    CHECK(heardFrom(a, is) == 0 && heardFrom(b, is) == 0);
    clear();

    net::VoiceControlMsg mute; mute.op = net::VoiceOp::Mute; mute.target = ia; mute.on = 1;
    b.net->voiceControl(mute);
    net::VoiceControlMsg pa; pa.op = net::VoiceOp::Pose; pa.xCm = 0;
    net::VoiceControlMsg pc; pc.op = net::VoiceOp::Pose; pc.xCm = 1500;     // 15 m away
    net::VoiceControlMsg pb; pb.op = net::VoiceOp::Pose; pb.xCm = 9000;     // 90 m away
    a.net->voiceControl(pa); c.net->voiceControl(pc); b.net->voiceControl(pb);
    pump(srv, all, now, 10);
    for (uint16_t i = 0; i < 10; ++i) a.net->sendVoice(packet(0, VoiceChannel::All, i));
    for (uint16_t i = 0; i < 10; ++i) a.net->sendVoice(packet(0, VoiceChannel::Proximity, uint16_t(100 + i)));
    pump(srv, all, now, 20);
    CHECK(heardFrom(b, ia) == 0);                                  // B muted A
    CHECK(heardFrom(c, ia) == 20);                                 // all + proximity (15 m < 30 m)
    clear();

    net::VoiceControlMsg w; w.op = net::VoiceOp::Whisper; w.target = ic; w.on = 1;
    a.net->voiceControl(w);
    pump(srv, all, now, 10);
    for (uint16_t i = 0; i < 4; ++i) a.net->sendVoice(packet(0, VoiceChannel::Direct, i));
    pump(srv, all, now, 20);
    CHECK(heardFrom(c, ia) == 4 && heardFrom(s, ia) == 0);
    clear();

    net::VoiceControlMsg sm; sm.op = net::VoiceOp::ServerMute; sm.target = ia; sm.on = 1;
    s.net->voiceControl(sm);                                       // not the host: ignored
    sm.target = ic;
    a.net->voiceControl(sm);                                       // host mutes C
    pump(srv, all, now, 10);
    for (uint16_t i = 0; i < 6; ++i) { a.net->sendVoice(packet(0, VoiceChannel::All, i)); c.net->sendVoice(packet(0, VoiceChannel::All, i)); }
    pump(srv, all, now, 20);
    CHECK(heardFrom(c, ia) == 6 && heardFrom(a, ic) == 0 && heardFrom(s, ic) == 0);
    const auto& st = srv.voiceRelay().stats();
    std::printf("server relay: received %llu forwarded %llu refused %llu rate-limited %llu malformed %llu members %zu\n",
                (unsigned long long)st.received, (unsigned long long)st.forwarded, (unsigned long long)st.refused,
                (unsigned long long)st.rateLimited, (unsigned long long)st.malformed, srv.voiceRelay().members());
    CHECK(srv.voiceRelay().members() == 4);
    clear();

    b.net->leaveRoom();
    pump(srv, all, now, 10);
    CHECK(srv.voiceRelay().members() == 3);
    for (uint16_t i = 0; i < 3; ++i) a.net->sendVoice(packet(0, VoiceChannel::All, i));
    pump(srv, all, now, 20);
    CHECK(heardFrom(b, ia) == 0 && heardFrom(c, ia) == 3);

    // Voice off in the config: packets go nowhere.
    net::ServerConfig off = cfg; off.voice = false;
    net::Server srv2(off);
    Player x{"X"}, y{"Y"};
    connect(srv2, x, 11, true); connect(srv2, y, 12, true);
    std::vector<Player*> xy{&x, &y};
    pump(srv2, xy, now, 20);
    x.net->createRoom("r", map);
    pump(srv2, xy, now, 10);
    y.net->refreshRooms();
    pump(srv2, xy, now, 10);
    if (!y.net->rooms().empty()) y.net->joinRoom(y.net->rooms()[0].id, 0xABCD);
    pump(srv2, xy, now, 10);
    for (uint16_t i = 0; i < 5; ++i) x.net->sendVoice(packet(0, VoiceChannel::All, i));
    pump(srv2, xy, now, 20);
    CHECK(y.heard.empty() && srv2.voiceRelay().stats().received == 0);
}

void testConfig() {
    auto j = Json::parse(R"({"voice": {"proximityRadius": 12, "maxPacketsPerSec": 80, "spectatorsTalkToPlayers": true}})");
    const auto c = net::loadServerConfig(j);
    CHECK(c.voice && c.voiceRelay.proximityRadius == 12.f && c.voiceRelay.maxPacketsPerSec == 80 && c.voiceRelay.spectatorsTalkToPlayers);
    CHECK(!net::loadServerConfig(Json::parse("{}")).voice);
    net::VoiceControlMsg m; m.op = net::VoiceOp::Pose; m.xCm = -250; m.yCm = 7; m.zCm = 123456;
    auto b = net::encode(m);
    ByteReader r(b.data() + 1, b.size() - 1);
    net::VoiceControlMsg back;
    CHECK(net::decode(r, back) && back.op == net::VoiceOp::Pose && back.xCm == -250 && back.yCm == 7 && back.zCm == 123456);
    net::Bytes bad{uint8_t(net::Msg::VoiceControl), 99, 0, 0, 0, 0, 0};
    ByteReader rb(bad.data() + 1, bad.size() - 1);
    CHECK(!net::decode(rb, back));
}
} // namespace

int main() {
    testLoopbackDatagrams();
    testUdpDatagrams();
    testSecureDatagrams();
    testRelayMatrix();
    testServerRelay();
    testConfig();
    if (g_failed) { std::printf("voice_net: %d check(s) failed\n", g_failed); return 1; }
    std::printf("voice_net: all checks passed\n");
    return 0;
}
