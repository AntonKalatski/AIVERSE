// aiverse_collab_relay — room relay for Studio collaborative sessions over the internet (docs/collab.md, C8).
// Run it on a machine the participants can reach (your own server or a forwarded port); it forwards sealed
// frames between a hosting Studio and its participants and can read none of them.
//
//   aiverse_collab_relay [--port 47391] [--max-rooms 1000] [--loopback]
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include "engine/collab/Relay.h"
#include "engine/net/Conn.h"

namespace {
volatile std::sig_atomic_t stop = 0;
void onSignal(int) { stop = 1; }
}

int main(int argc, char** argv) {
    uint16_t port = aiverse::collab::kDefaultRelayPort;
    bool loopback = false;
    aiverse::collab::RelayLimits limits;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--port" && i + 1 < argc) port = uint16_t(std::atoi(argv[++i]));
        else if (a == "--max-rooms" && i + 1 < argc) limits.maxRooms = size_t(std::max(1, std::atoi(argv[++i])));
        else if (a == "--loopback") loopback = true;
        else if (a == "--help" || a == "-h") {
            std::printf("usage: aiverse_collab_relay [--port N] [--max-rooms N] [--loopback]\n");
            return 0;
        } else { std::fprintf(stderr, "unknown argument: %s\n", a.c_str()); return 2; }
    }
    aiverse::collab::RelayServer relay(limits);
    if (!relay.listen(port, loopback)) { std::fprintf(stderr, "cannot listen on port %u\n", unsigned(port)); return 1; }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::printf("AIVERSE collab relay on port %u. Invites look like aiverse-collab:1:relay+ws://<this-host>:%u/<room>#<key>\n",
                unsigned(relay.port()), unsigned(relay.port()));
    std::fflush(stdout);
    size_t lastRooms = size_t(-1), lastChannels = size_t(-1);
    while (!stop) {
        relay.poll(aiverse::net::nowMs());
        if (relay.rooms() != lastRooms || relay.channels() != lastChannels) {
            lastRooms = relay.rooms(); lastChannels = relay.channels();
            std::printf("rooms %zu, participants %zu, refused %zu\n", lastRooms, lastChannels, relay.refused());
            std::fflush(stdout);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return 0;
}
