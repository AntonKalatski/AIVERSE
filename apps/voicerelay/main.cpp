// aiverse_voicerelay: standalone voice relay for party / lobby voice outside a match (engine/voice/VoiceRelayServer.h,
// docs/voice-chat.md). It routes Opus packets between members of a voice room and never decodes or stores audio.
//
//   aiverse_voicerelay keygen                                    new 32-byte relay key (hex) on stdout
//   aiverse_voicerelay serve --key-file K [--port 27030] [--loopback] [--proximity M] [--max-room N]
//   aiverse_voicerelay ticket --key-file K --room ID --player NAME [--team T] [--address host:port] [--ttl-min 240]
//
// The game's backend normally issues tickets itself (issueVoiceTicket / any MatchTicket issuer with voiceCompatHash()).
#include "engine/net/Crypto.h"
#include "engine/net/MatchTicket.h"
#include "voice/VoiceRelayServer.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace aiverse;

namespace {
volatile std::sig_atomic_t g_stop = 0;

int usage() {
    std::printf("usage: aiverse_voicerelay keygen | serve --key-file K [--port P] | ticket --key-file K --room ID --player NAME "
                "(see docs/voice-chat.md)\n");
    return 2;
}

bool readKey(const std::string& path, net::Key& key) {
    std::ifstream f(path);
    std::string hex;
    f >> hex;
    auto k = net::keyFromHex(hex);
    if (!k) { std::fprintf(stderr, "error: the key file does not hold a 64-digit hex key\n"); return false; }
    key = *k;
    return true;
}

std::string arg(const std::vector<std::string>& a, const char* name, const std::string& def = {}) {
    for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i] == name) return a[i + 1];
    return def;
}
bool flag(const std::vector<std::string>& a, const char* name) {
    for (const auto& s : a) if (s == name) return true;
    return false;
}

int serve(const std::vector<std::string>& a) {
    voice::VoiceRelayServerConfig cfg;
    const std::string keyFile = arg(a, "--key-file");
    if (keyFile.empty() || !readKey(keyFile, cfg.serverKey)) return usage();
    const int port = std::atoi(arg(a, "--port", "27030").c_str());
    if (port < 0 || port > 65535) return usage();   // 0 = any free port (printed)
    cfg.relay.proximityRadius = float(std::atof(arg(a, "--proximity", "30").c_str()));
    cfg.maxRoomSize = uint32_t(std::max(2, std::atoi(arg(a, "--max-room", "64").c_str())));
    voice::VoiceRelayServer relay(cfg);
    if (!relay.open(uint16_t(port), flag(a, "--loopback"))) {
        std::fprintf(stderr, "error: cannot open UDP port %d\n", port);
        return 1;
    }
    std::signal(SIGINT, [](int) { g_stop = 1; });
    std::signal(SIGTERM, [](int) { g_stop = 1; });
    std::printf("voice relay: listening on UDP %u\n", unsigned(relay.port()));
    std::fflush(stdout);
    uint64_t lastLog = net::nowMs();
    while (!g_stop) {
        const uint64_t now = net::nowMs();
        relay.update(now);
        if (now - lastLog >= 60000) {
            lastLog = now;
            const auto& r = relay.relay().stats();
            const auto& s = relay.stats();
            std::printf("voice relay: %zu members, accepted %llu, forwarded %llu, rate-limited %llu, malformed %llu\n",
                        relay.relay().members(), (unsigned long long)s.accepted, (unsigned long long)r.forwarded,
                        (unsigned long long)r.rateLimited, (unsigned long long)r.malformed);
            std::fflush(stdout);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    std::printf("voice relay: stopped\n");
    return 0;
}

int ticket(const std::vector<std::string>& a) {
    net::Key key{};
    const std::string keyFile = arg(a, "--key-file"), player = arg(a, "--player"), room = arg(a, "--room");
    if (keyFile.empty() || player.empty() || room.empty() || player.size() > 64 || !readKey(keyFile, key)) return usage();
    const uint64_t roomId = std::strtoull(room.c_str(), nullptr, 10);
    const int team = std::atoi(arg(a, "--team", "1").c_str());
    const uint64_t ttl = uint64_t(std::max(1, std::atoi(arg(a, "--ttl-min", "240").c_str()))) * 60000ull;
    const auto t = voice::issueVoiceTicket(key, roomId, player, uint8_t(std::clamp(team, 1, 255)),
                                           arg(a, "--address", "127.0.0.1:27030"), ttl);
    std::printf("%s\n", t.encode().c_str());
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const std::string cmd = argv[1];
    std::vector<std::string> a(argv + 2, argv + argc);
    if (cmd == "keygen") {
        const auto k = net::randomKey();
        std::printf("%s\n", net::toHexString(k.data(), k.size()).c_str());
        return 0;
    }
    if (cmd == "serve") return serve(a);
    if (cmd == "ticket") return ticket(a);
    return usage();
}
