// VOICE stage V3: client sessions end to end. Capture source -> VoiceChat -> (direct link | real lobby server over
// loopback) -> VoiceChat -> frame sink / offline AudioEngine mix; InputFlow push-to-talk, mute and channel actions;
// 3D placement of proximity voices; settings round trip. Headless: no audio device, no microphone.
#include "engine/audio/Audio.h"
#include "engine/net/server/Server.h"
#include "engine/platform/Microphone.h"
#include "voice/VoiceChat.h"
#include "voice/VoiceChatInput.h"
#include "voice/VoiceChatLua.h"
#include "voice/VoiceNetLink.h"
#include "voice/VoiceRelayServer.h"
#include "engine/net/SimNet.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <set>
#include <numbers>
#include <random>

using namespace aiverse;
using namespace aiverse::voice;
namespace in = aiverse::lib::gameplay::inputflow;

namespace {
int g_failed = 0;
#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

constexpr int F = kVoiceFrameSamples;

// Harmonic "voice" at about -20 dBFS with a 4 Hz syllable envelope, plus faint noise.
struct Talker {
    double phase = 0, t = 0;
    std::mt19937 rng{5};
    std::normal_distribution<float> g{0.f, 1.f};
    void fill(float* x, int n, bool talking) {
        for (int i = 0; i < n; ++i, t += 1.0 / kVoiceSampleRate) {
            float v = 0.f;
            if (talking) {
                const double f0 = 130.0 + 30.0 * std::sin(2 * std::numbers::pi * 0.5 * t);
                phase += 2 * std::numbers::pi * f0 / kVoiceSampleRate;
                for (int k = 1; k * f0 < 3500; ++k) v += float(std::sin(k * phase) / k);
                v *= 0.12f * float(0.6 + 0.4 * std::sin(2 * std::numbers::pi * 4 * t));
            }
            x[i] = v + 0.0005f * g(rng);
        }
    }
};

// A direct "relay": packets of A reach B with A's id written in (as the server does).
struct Pipe {
    std::deque<std::vector<uint8_t>> q;
    uint32_t speaker = 0;
    VoiceLink sender() {
        VoiceLink l;
        l.send = [this](const std::vector<uint8_t>& b) {
            auto c = b;
            for (int i = 0; i < 4; ++i) c[2 + size_t(i)] = uint8_t(speaker >> (8 * i));
            q.push_back(std::move(c));
            return true;
        };
        l.recv = [](std::vector<uint8_t>&) { return false; };
        return l;
    }
    VoiceLink receiver() {
        VoiceLink l;
        l.send = [](const std::vector<uint8_t>&) { return true; };
        l.recv = [this](std::vector<uint8_t>& b) { if (q.empty()) return false; b = std::move(q.front()); q.pop_front(); return true; };
        return l;
    }
};

void testHeadlessOpenMic() {
    Pipe pipe; pipe.speaker = 7;
    VoiceChatSettings sa; sa.mode = TalkMode::OpenMic; sa.channel = uint8_t(VoiceChannel::All);
    VoiceChat a(nullptr, pipe.sender(), sa, 7);
    VoiceChat b(nullptr, pipe.receiver(), {}, 9);
    a.capture().openSource();
    std::map<uint32_t, int> frames;
    double energy = 0;
    b.setFrameSink([&](uint32_t id, std::span<const float> f) { ++frames[id]; for (float v : f) energy += double(v) * v; });
    Talker talker;
    std::vector<float> chunk(480);
    uint64_t now = 0;
    bool sawSpeaking = false;
    // 1 s silence, 3 s talking, 1 s silence; 10 ms updates.
    for (int step = 0; step < 500; ++step, now += 10) {
        talker.fill(chunk.data(), 480, step >= 100 && step < 400);
        a.capture().push(chunk.data(), chunk.size());
        a.update(0.01, now);
        b.update(0.01, now);
        for (auto& s : b.speakers()) sawSpeaking |= s.id == 7 && s.speaking;
    }
    std::printf("open mic: A captured %llu frames, sent %llu packets; B decoded %d frames from speaker 7, rms %.4f\n",
                (unsigned long long)a.stats().framesCaptured, (unsigned long long)a.stats().packetsSent, frames[7],
                std::sqrt(energy / std::max(1, frames[7] * F)));
    CHECK(a.stats().framesCaptured >= 245);
    CHECK(a.stats().packetsSent >= 130 && a.stats().packetsSent <= 175);   // ~150 talk frames + end marker, not the silence
    CHECK(frames[7] >= 130);
    CHECK(sawSpeaking);
    CHECK(b.speakers().size() == 1 && !b.speakers()[0].speaking);          // quiet again at the end
}

void testInputFlowPushToTalk() {
    Pipe pipe; pipe.speaker = 3;
    VoiceChat a(nullptr, pipe.sender(), {}, 3);   // PushToTalk by default
    a.capture().openSource();
    in::InputFlow flow;
    CHECK(installVoiceChatInput(flow));
    CHECK(activateVoiceChatInput(flow));
    VoiceChatInput input;
    Talker talker;
    std::vector<float> chunk(960);
    uint64_t now = 0;
    auto frame = [&](bool talk) {
        talker.fill(chunk.data(), 960, talk);
        a.capture().push(chunk.data(), chunk.size());
        const auto events = flow.update(0.02f);
        input.apply(flow, events, a);
        a.update(0.02, now);
        now += 20;
    };
    for (int i = 0; i < 20; ++i) frame(true);
    CHECK(pipe.q.empty());                        // talking without the key sends nothing
    flow.setControl({in::Device::Keyboard, int(platform::Key::V), 0}, 1.f);
    for (int i = 0; i < 25; ++i) frame(true);
    const size_t held = pipe.q.size();
    CHECK(held >= 20 && a.talking());
    flow.cancelAll();                             // focus lost: the action is canceled, push-to-talk released
    frame(true);
    frame(true);
    CHECK(!a.talking());
    const auto last = decodeVoicePacket(pipe.q.back().data(), pipe.q.back().size());
    CHECK(last && (last->flags & VoiceFlagEndOfTalk));
    // A gamepad binding drives the same action.
    pipe.q.clear();
    flow.setControl({in::Device::GamepadButton, int(platform::PadButton::Down), 0}, 1.f);
    for (int i = 0; i < 5; ++i) frame(true);
    CHECK(a.talking() && !pipe.q.empty());
    flow.setControl({in::Device::GamepadButton, int(platform::PadButton::Down), 0}, 0.f);
    frame(false);
    // Mute toggle and channel cycling are triggered actions.
    auto tap = [&](platform::Key k) {
        flow.setControl({in::Device::Keyboard, int(k), 0}, 1.f); frame(false);
        flow.setControl({in::Device::Keyboard, int(k), 0}, 0.f); frame(false);
    };
    tap(platform::Key::F7);
    CHECK(a.mode() == TalkMode::Muted);
    tap(platform::Key::F7);
    CHECK(a.mode() == TalkMode::PushToTalk);
    CHECK(a.channel() == uint8_t(VoiceChannel::Team));
    tap(platform::Key::F9);
    CHECK(a.channel() == uint8_t(VoiceChannel::All));
    tap(platform::Key::F9);
    CHECK(a.channel() == uint8_t(VoiceChannel::Proximity));
    tap(platform::Key::F9);
    CHECK(a.channel() == uint8_t(VoiceChannel::Team));
    // Rebinding: PTT moved to B.
    std::printf("input: PTT sent %zu packets while held; focus loss released it with an end marker; mute/channel actions OK\n", held);
}

// Mixes `seconds` of the offline engine and returns (left, right) energy.
std::pair<double, double> mix(audio::AudioEngine& eng, VoiceChat& b, Pipe& pipe, VoiceChat& a, Talker& talker, double seconds, uint64_t& now) {
    std::vector<float> chunk(480), out(480 * 2);
    double el = 0, er = 0;
    for (int step = 0; step < int(seconds * 100); ++step, now += 10) {
        talker.fill(chunk.data(), 480, true);
        a.capture().push(chunk.data(), chunk.size());
        a.update(0.01, now);
        b.update(0.01, now);
        eng.update(0.01);
        eng.render(out.data(), 480);
        for (int i = 0; i < 480; ++i) { el += double(out[size_t(2 * i)]) * out[size_t(2 * i)]; er += double(out[size_t(2 * i + 1)]) * out[size_t(2 * i + 1)]; }
    }
    (void)pipe;
    return {el, er};
}

void testEngineProximity() {
    audio::AudioEngine eng;
    audio::AudioConfig cfg; cfg.openDevice = false; cfg.sampleRate = 48000; cfg.reverb = false;
    eng.init(cfg);
    audio::ListenerPose lp;   // at the origin, looking down -z, right = +x
    eng.setListener(lp);
    Pipe pipe; pipe.speaker = 5;
    VoiceChatSettings sa; sa.mode = TalkMode::OpenMic; sa.channel = uint8_t(VoiceChannel::Proximity);
    VoiceChat a(nullptr, pipe.sender(), sa, 5);
    a.capture().openSource();
    VoiceChat b(&eng, pipe.receiver(), {}, 6);
    b.setSpeakerPosition(5, 6.f, 0.f, 0.f);       // to the right, 6 m
    Talker talker;
    uint64_t now = 0;
    mix(eng, b, pipe, a, talker, 0.6, now);       // VAD attack, jitter buffer fill
    auto [l, r] = mix(eng, b, pipe, a, talker, 1.0, now);
    std::printf("proximity: speaker at +x -> left %.3f right %.3f (ratio %.1f)\n", l, r, r / std::max(l, 1e-12));
    CHECK(r > 0.01 && r > 2.0 * l);
    CHECK(b.speakers().size() == 1 && b.speakers()[0].positional && b.speakers()[0].speaking);
    // Far beyond proximityMax: silent.
    b.setSpeakerPosition(5, 200.f, 0.f, 0.f);
    auto [l2, r2] = mix(eng, b, pipe, a, talker, 0.5, now);
    std::printf("proximity: speaker at 200 m -> left %.5f right %.5f\n", l2, r2);
    CHECK(r2 < r * 0.01);
    // Team channel: 2D, centred.
    a.setChannel(uint8_t(VoiceChannel::Team));
    talker.t += 0; // keep talking; the talk spurt continues, so the voice keeps its mode until it goes idle
    VoiceChat c(&eng, pipe.receiver(), {}, 6);    // a fresh listener session starts its voice in Team mode
    std::vector<float> chunk(480), out(960);
    double cl = 0, cr = 0;
    for (int step = 0; step < 100; ++step, now += 10) {
        talker.fill(chunk.data(), 480, true);
        a.capture().push(chunk.data(), chunk.size());
        a.update(0.01, now);
        c.update(0.01, now);
        eng.update(0.01);
        eng.render(out.data(), 480);
        if (step > 40) for (int i = 0; i < 480; ++i) { cl += double(out[size_t(2 * i)]) * out[size_t(2 * i)]; cr += double(out[size_t(2 * i + 1)]) * out[size_t(2 * i + 1)]; }
    }
    std::printf("team channel: left %.3f right %.3f\n", cl, cr);
    CHECK(cl > 0.01 && std::fabs(cl - cr) < 0.05 * (cl + cr));
    // Local mute: nothing more is decoded for that speaker.
    c.setMuted(5, true);
    const auto before = c.speakers()[0].net.decoded;
    for (int step = 0; step < 30; ++step, now += 10) {
        talker.fill(chunk.data(), 480, true);
        a.capture().push(chunk.data(), chunk.size());
        a.update(0.01, now);
        c.update(0.01, now);
    }
    CHECK(c.speakers()[0].muted && c.speakers()[0].net.decoded == before);
    eng.shutdown();
}

void testSettings() {
    Pipe p;
    VoiceChatSettings s; s.mode = TalkMode::OpenMic; s.channel = 2; s.outputVolume = 0.75f; s.capture.denoiseDb = 18; s.inputDevice = "USB Mic";
    s.speakerVolume[12] = 1.5f; s.muted = {4, 9};
    VoiceChat a(nullptr, p.receiver(), s);
    const std::string text = a.saveSettings();
    VoiceChat b(nullptr, p.receiver());
    CHECK(b.loadSettings(text));
    const auto& t = b.settings();
    CHECK(t.mode == TalkMode::OpenMic && t.channel == 2 && std::fabs(t.outputVolume - 0.75f) < 1e-6f && t.capture.denoiseDb == 18.f);
    CHECK(t.inputDevice == "USB Mic" && std::fabs(t.speakerVolume.at(12) - 1.5f) < 1e-6f && t.muted == std::set<uint32_t>({4, 9}));
    CHECK(b.saveSettings() == text);
    CHECK(!b.loadSettings("not json"));
    CHECK(b.loadSettings(R"({"speakerVolume": {"x": 50}, "volume": 999})") && b.settings().speakerVolume.empty() && b.settings().outputVolume == 2.f);
    std::printf("settings: %s\n", text.c_str());
}

void testThroughServer() {
    net::ServerConfig cfg; cfg.udpPort = 0; cfg.wsPort = 0; cfg.log = false; cfg.voice = true;
    net::Server srv(cfg);
    auto join = [&](uint64_t key) {
        auto [c, s] = net::makeLoopbackPair({20, 10, key, true, 5});
        srv.addConnection(std::move(s));
        return std::make_unique<net::NetClient>(std::move(c), net::ClientIdentity{"P" + std::to_string(key), "com.aiverse.voicetest", key});
    };
    auto na = join(1), nb = join(2);
    uint64_t now = 1000;
    auto pump = [&](int steps) { for (int i = 0; i < steps; ++i, now += 10) { srv.update(now); na->update(now); nb->update(now); na->takeEvents(); nb->takeEvents(); } };
    pump(20);
    net::MapInfo map{"maps/a.json", "A", 1, {1, 1}};
    na->createRoom("r", map);
    pump(10);
    nb->refreshRooms();
    pump(10);
    if (nb->rooms().empty()) { CHECK(false); return; }
    nb->joinRoom(nb->rooms()[0].id, 1);
    pump(20);
    VoiceChatSettings sa; sa.mode = TalkMode::OpenMic;
    VoiceChat a(nullptr, voiceLinkFor(*na), sa, na->clientId());
    VoiceChat b(nullptr, voiceLinkFor(*nb), {}, nb->clientId());
    a.capture().openSource();
    int got = 0;
    uint32_t from = 0;
    b.setFrameSink([&](uint32_t id, std::span<const float>) { ++got; from = id; });
    Talker talker;
    std::vector<float> chunk(480);
    for (int step = 0; step < 300; ++step, now += 10) {
        talker.fill(chunk.data(), 480, step > 20);
        a.capture().push(chunk.data(), chunk.size());
        srv.update(now);
        na->update(now); nb->update(now);
        na->takeEvents(); nb->takeEvents();
        a.update(0.01, now);
        b.update(0.01, now);
    }
    std::printf("through the server (5%% datagram loss, 20+-10 ms): B decoded %d frames from client %u (A is %u); relay forwarded %llu\n",
                got, from, na->clientId(), (unsigned long long)srv.voiceRelay().stats().forwarded);
    CHECK(got >= 120 && from == na->clientId());
    // Local mute reaches the relay: forwarding stops.
    b.setMuted(na->clientId(), true);
    pump(5);
    const auto fwd = srv.voiceRelay().stats().forwarded;
    for (int step = 0; step < 50; ++step, now += 10) {
        talker.fill(chunk.data(), 480, true);
        a.capture().push(chunk.data(), chunk.size());
        srv.update(now); na->update(now); nb->update(now); na->takeEvents(); nb->takeEvents();
        a.update(0.01, now); b.update(0.01, now);
    }
    CHECK(srv.voiceRelay().stats().forwarded == fwd);
}

// Party voice through the standalone relay (VoiceRelayServer) over secure UDP on a simulated network: voice tickets,
// rooms, teams, Welcome ids, refusal of foreign tickets and full rooms, reconnect keeps the member id, kick.
void testStandaloneRelay() {
    net::SimNetwork simnet(21);
    const net::Key key = net::randomKey();
    const uint64_t unix0 = 1'800'000'000'000ull;
    uint64_t now = 1000;
    VoiceRelayServerConfig rc;
    rc.serverKey = key;
    rc.maxRoomSize = 3;
    rc.clock = [&] { return unix0 + now; };
    VoiceRelayServer relay(rc);
    relay.attach(simnet.open("10.0.0.1", 27030));
    const auto server = net::SimNetwork::address("10.0.0.1", 27030);
    uint16_t nextPort = 41000;
    auto connect = [&](const net::ClientTicket& t) {
        auto c = std::make_unique<VoiceRelayClient>(
            net::connectSecure(simnet.open("10.2.0." + std::to_string(nextPort % 200 + 1), nextPort, net::linkPreset("wifi")), server, t));
        ++nextPort;
        return c;
    };
    auto ticket = [&](uint64_t room, const char* player, uint8_t team) {
        auto t = issueVoiceTicket(key, room, player, team, "10.0.0.1:27030", 3600000, unix0 + now);
        return t;
    };
    {   // team 0 ("no teams") still makes a ticket the relay can open: match tickets need a non-zero slot
        const auto t0 = ticket(9, "solo", 0);
        const auto opened = net::openTicket(key, t0.sealed, unix0 + now);
        CHECK(opened && opened->slot == 1 && opened->compatHash == voiceCompatHash());
    }
    std::vector<std::unique_ptr<VoiceRelayClient>> cl;
    cl.push_back(connect(ticket(7, "alice", 1)));
    cl.push_back(connect(ticket(7, "bob", 1)));
    cl.push_back(connect(ticket(7, "dave", 2)));
    cl.push_back(connect(ticket(8, "carol", 1)));
    auto tick = [&](int steps) {
        for (int i = 0; i < steps; ++i) { now += 10; simnet.setTime(now); for (auto& c : cl) if (c) c->update(now); relay.update(now); }
    };
    tick(100);
    bool welcomed = true;
    for (auto& c : cl) welcomed = welcomed && c->connected() && c->localId() != 0;
    CHECK(welcomed && relay.members().size() == 4);
    // A battle ticket for the same key (other compatibility hash) and a fourth member of room 7 are refused.
    net::TicketClaims battle; battle.matchId = 7; battle.playerId = "mallory"; battle.slot = 1;
    battle.compatHash = net::compatibilityHash("1.0|protocol:3|map:x"); battle.expiresAtMs = unix0 + now + 600000;
    auto foreign = connect(net::issueTicket(key, battle, "10.0.0.1:27030"));
    auto extra = connect(ticket(7, "erin", 1));
    for (int i = 0; i < 200; ++i) { now += 10; simnet.setTime(now); foreign->update(now); extra->update(now); tick(1); }
    CHECK(!foreign->connected() && !extra->connected());
    CHECK(relay.stats().refusedFull >= 1 && relay.members().size() == 4);

    VoiceChatSettings sa; sa.mode = TalkMode::OpenMic;   // Team channel
    VoiceChat a(nullptr, cl[0]->link(), sa, cl[0]->localId());
    VoiceChat b(nullptr, cl[1]->link(), {}, cl[1]->localId());
    VoiceChat d(nullptr, cl[2]->link(), {}, cl[2]->localId());
    VoiceChat c(nullptr, cl[3]->link(), {}, cl[3]->localId());
    a.capture().openSource();
    std::map<char, int> heard;
    uint32_t bFrom = 0;
    b.setFrameSink([&](uint32_t id, std::span<const float>) { ++heard['b']; bFrom = id; });
    d.setFrameSink([&](uint32_t, std::span<const float>) { ++heard['d']; });
    c.setFrameSink([&](uint32_t, std::span<const float>) { ++heard['c']; });
    Talker talker;
    std::vector<float> chunk(480);
    auto talk = [&](int steps) {
        for (int step = 0; step < steps; ++step) {
            talker.fill(chunk.data(), 480, true);
            a.capture().push(chunk.data(), chunk.size());
            tick(1);
            a.update(0.01, now); b.update(0.01, now); c.update(0.01, now); d.update(0.01, now);
        }
    };
    talk(250);
    std::printf("standalone relay (wifi preset): team channel: bob %d frames (from %u, alice is %u), dave (other team) %d, carol (other room) %d\n",
                heard['b'], bFrom, cl[0]->localId(), heard['d'], heard['c']);
    CHECK(heard['b'] >= 90 && bFrom == cl[0]->localId());
    CHECK(heard['d'] == 0 && heard['c'] == 0);
    a.setChannel(uint8_t(VoiceChannel::All));
    heard.clear();
    talk(150);
    std::printf("standalone relay: all channel: bob %d, dave %d, carol %d\n", heard['b'], heard['d'], heard['c']);
    CHECK(heard['b'] >= 60 && heard['d'] >= 60 && heard['c'] == 0);
    // Reconnect with the same ticket (new address): same member id.
    const uint32_t bobId = cl[1]->localId();
    cl[1] = connect(ticket(7, "bob", 1));
    tick(100);
    CHECK(cl[1]->connected() && cl[1]->localId() == bobId && relay.stats().reconnects >= 1);
    // Kick: dave leaves the relay.
    const uint32_t daveId = cl[2]->localId();
    CHECK(relay.kick(daveId));
    tick(5);
    CHECK(!relay.relay().hasMember(daveId));
}
// Lua table `voice` (VoiceChatLua.h) on a headless session: mode, channel, speakers, mute, settings, permission, and
// a nil session.
void testLua() {
    std::vector<std::vector<uint8_t>> sent;
    VoiceLink link;
    link.send = [&](const std::vector<uint8_t>& b) { sent.push_back(b); return true; };
    link.recv = [](std::vector<uint8_t>&) { return false; };
    std::set<uint32_t> relayMuted;
    link.control.mute = [&](uint32_t id, bool on) { if (on) relayMuted.insert(id); else relayMuted.erase(id); };
    auto session = std::make_unique<VoiceChat>(nullptr, link);
    VoiceChat* current = session.get();
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    openVoiceLua(L, [&] { return current; });
    auto run = [&](const char* code) {
        const bool ok = luaL_dostring(L, code) == LUA_OK;
        if (!ok) std::printf("lua error: %s\n", lua_tostring(L, -1));
        lua_settop(L, 0);
        return ok;
    };
    CHECK(run("assert(voice.available()) assert(voice.mode() == 'ptt') assert(voice.channel() == 'team')"));
    CHECK(run("voice.setMode('open') voice.setChannel('proximity') assert(voice.mode() == 'open') assert(voice.channel() == 'proximity')"));
    CHECK(session->mode() == TalkMode::OpenMic && session->channel() == uint8_t(VoiceChannel::Proximity));
    CHECK(run("voice.setChannel(20) assert(voice.channel() == 20)"));
    CHECK(!run("voice.setChannel(3 + 4)"));   // custom channels start at 16
    CHECK(!run("voice.setMode('loud')"));
    CHECK(run("voice.mute(7, true) voice.setVolume(7, 1.5) assert(type(voice.speakers()) == 'table')"));
    CHECK(relayMuted.count(7) == 1 && session->settings().muted.count(7) == 1);
    CHECK(run("local s = voice.saveSettings() assert(s:find('\"mode\"')) assert(voice.loadSettings(s))"));
    CHECK(run("assert(voice.permission() == 'granted') assert(voice.requestPermission() == 'granted')"));
    CHECK(run("assert(voice.micLevel() <= 0) assert(voice.talking() == false) voice.pushToTalk(true) voice.pushToTalk(false)"));
    current = nullptr;
    CHECK(run("assert(not voice.available()) assert(voice.mode() == nil) assert(#voice.speakers() == 0) assert(voice.setMode('open') == false)"));
    lua_close(L);
    std::printf("lua: voice.* table OK\n");
}
} // namespace

void testMicrophonePermission() {
    namespace mic = platform::microphone;
    // Desktop Linux / Windows: no app-level permission; request() is harmless.
    mic::request();
    CHECK(mic::permission() == mic::Permission::Granted);
    CHECK(std::string(mic::permissionName(mic::Permission::Denied)) == "denied");
}

int main() {
    testMicrophonePermission();
    testHeadlessOpenMic();
    testInputFlowPushToTalk();
    testEngineProximity();
    testSettings();
    testThroughServer();
    testStandaloneRelay();
    testLua();
    if (g_failed) { std::printf("voice_chat: %d check(s) failed\n", g_failed); return 1; }
    std::printf("voice_chat: all checks passed\n");
    return 0;
}
