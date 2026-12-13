// Native side of the browser participant interop test (docs/collab.md, C10; driven by
// apps/studio-web/tests/collabWebInterop.test.mjs). Hosts a COLLAB session on loopback (directly or through
// an in-process room relay) with one native participant, and answers line commands on stdin:
//   seal <keyhex> <noncehex> <adhex> <plainhex>  -> "sealed <hex>"      (Monocypher crypto_aead_lock)
//   doc                                         -> "doc <host document JSON>"
//   native <label> <ops JSON array>             -> native participant edits; "ok"
//   nativedoc                                   -> "nativedoc <native participant's document JSON>"
//   peers                                       -> "peers <host participants JSON>"
//   quit
// On start prints "invite <text>". Argument "--relay" serves the session through a RelayServer.
#include <atomic>
#include <cstdio>
#include <deque>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include "engine/collab/Link.h"
#include "engine/collab/Relay.h"
#include "engine/net/Crypto.h"

using namespace aiverse;
using namespace aiverse::collab;

namespace {
std::string hexOf(const std::vector<uint8_t>& b) { return net::toHexString(b.data(), b.size()); }
std::vector<uint8_t> bytesOf(const std::string& h) { std::vector<uint8_t> b; net::fromHexString(h == "-" ? "" : h, b); return b; }
void say(const std::string& s) { std::fwrite(s.data(), 1, s.size(), stdout); std::fputc('\n', stdout); std::fflush(stdout); }
} // namespace

int main(int argc, char** argv) {
    const bool viaRelay = argc > 1 && std::string(argv[1]) == "--relay";
    Json doc = Json::parse(R"({"map":{"name":"Interop","entities":[{"id":"e1","type":"rock","owner":0,"pos":[1,2]},)"
                           R"({"id":"e2","type":"tree","owner":0,"pos":[3,4],"name":"Old oak"}]},"grid":{}})");
    const Invite base = Invite::create("ws://127.0.0.1:0");
    HostServer server(doc, base.key);
    RelayServer relay;
    std::unique_ptr<RelayHost> relayHost;
    std::string address;
    if (viaRelay) {
        if (!relay.listen(0, true)) { say("error relay listen"); return 2; }
        const std::string room = newRoomId();
        relayHost = std::make_unique<RelayHost>(server, "ws://127.0.0.1:" + std::to_string(relay.port()), room);
        address = "relay+ws://127.0.0.1:" + std::to_string(relay.port()) + "/" + room;
    } else {
        if (!server.listen(0, true)) { say("error listen"); return 2; }
        address = "ws://127.0.0.1:" + std::to_string(server.port());
    }
    Invite invite = base;
    invite.address = address;

    // The native participant ("Anna's Studio") on the same session.
    Client native("Anna");
    ParticipantLink nativeLink(native, invite, viaRelay ? ParticipantLink::Connect([](const std::string& a) { return connectViaRelay(a); })
                                                        : ParticipantLink::Connect());

    std::mutex mu;
    std::deque<std::string> commands;
    std::atomic<bool> eof{false};
    std::thread reader([&] {
        std::string line;
        while (std::getline(std::cin, line)) { std::lock_guard<std::mutex> l(mu); commands.push_back(line); }
        eof = true;
    });
    reader.detach();

    bool announced = false;
    for (;;) {
        const uint64_t now = net::nowMs();
        if (relayHost) relay.poll(now);
        if (relayHost) relayHost->poll(now);
        server.poll(now);
        nativeLink.poll(now);
        if (!announced && native.joined() && (!relayHost || relayHost->registered())) { say("invite " + invite.text()); announced = true; }
        std::string cmd;
        {
            std::lock_guard<std::mutex> l(mu);
            if (!commands.empty()) { cmd = commands.front(); commands.pop_front(); }
        }
        if (cmd.empty()) {
            if (eof) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        const size_t sp = cmd.find(' ');
        const std::string verb = cmd.substr(0, sp), rest = sp == std::string::npos ? "" : cmd.substr(sp + 1);
        if (verb == "quit") break;
        if (verb == "seal") {
            const size_t a = rest.find(' '), b = rest.find(' ', a + 1), c = rest.find(' ', b + 1);
            const auto key = net::keyFromHex(rest.substr(0, a));
            const auto nb = bytesOf(rest.substr(a + 1, b - a - 1));
            const auto adb = bytesOf(rest.substr(b + 1, c - b - 1));
            const auto pb = bytesOf(rest.substr(c + 1));
            if (!key || nb.size() != 24) { say("error seal"); continue; }
            net::Nonce nonce;
            std::copy(nb.begin(), nb.end(), nonce.begin());
            say("sealed " + hexOf(net::aeadSeal(*key, nonce, adb.data(), adb.size(), pb.data(), pb.size())));
        } else if (verb == "doc") {
            say("doc " + server.host().document().dump(-1));
        } else if (verb == "nativedoc") {
            say("nativedoc " + native.document().dump(-1));
        } else if (verb == "native") {
            const size_t s2 = rest.find(' ');
            std::vector<Op> ops;
            const Json list = Json::parse(rest.substr(s2 + 1));
            for (const auto& o : list.items()) { Op op; if (decodeOp(o, op)) ops.push_back(op); }
            nativeLink.send(native.edit(ops, rest.substr(0, s2)));
            say("ok");
        } else if (verb == "peers") {
            Json arr = Json::array();
            for (const auto& [id, p] : server.host().participants()) arr.push(encodePresence(p));
            say("peers " + arr.dump(-1));
        } else {
            say("error unknown command");
        }
    }
    nativeLink.disconnect();
    return 0;
}
