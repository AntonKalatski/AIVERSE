// Message transport shared by the client and the server.
//
// A Conn is a reliable, ordered pipe of whole messages (byte vectors) between a client and the
// server, whatever carries it: UDP with our own reliability layer (native), WebSocket (web and
// native fallback), or an in-process loopback with simulated latency (tests).
// Everything is poll-based: call update(now) every frame/tick; no threads.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::net {

using Bytes = std::vector<uint8_t>;

// Wall-clock milliseconds (steady). Networking timing only; never feeds the simulation.
uint64_t nowMs();

constexpr uint16_t kDefaultUdpPort = 27015;
constexpr uint16_t kDefaultWsPort = 27016;
constexpr size_t kMaxMessageSize = 4u << 20; // larger messages are dropped and close the conn
constexpr size_t kMaxConnDatagram = 1100;     // payload of one unreliable datagram (fits kMaxDatagram with headers)

// Received datagrams waiting for recvDatagram(); the oldest are dropped past the cap (voice prefers fresh data).
struct DatagramInbox {
    static constexpr size_t kCap = 256;
    std::vector<Bytes> q;
    size_t head = 0;
    void push(const uint8_t* d, size_t n) {
        if (n == 0 || n > kMaxConnDatagram) return;
        if (q.size() - head >= kCap) ++head;
        q.emplace_back(d, d + n);
    }
    bool pop(Bytes& out) {
        if (head >= q.size()) { q.clear(); head = 0; return false; }
        out = std::move(q[head++]);
        if (head == q.size()) { q.clear(); head = 0; }
        return true;
    }
};

enum class ConnState { Connecting, Connected, Closed };

class Conn {
public:
    virtual ~Conn() = default;
    virtual void send(const Bytes& msg) = 0;   // queued; delivered reliably and in order
    // Replaceable snapshots: UDP is unreliable/latest-only; ordered transports fall back to send.
    virtual void sendLatest(const Bytes& msg) { send(msg); }
    virtual bool recv(Bytes& msg) = 0;         // next received message, if any
    // Unreliable, unordered datagrams (voice; at most kMaxConnDatagram bytes), kept apart from the message stream so
    // they never delay or reorder it. sendDatagram returns false when the transport has none (WebSocket, loopback
    // without datagrams): the caller then carries the bytes inside an ordinary message instead.
    virtual bool sendDatagram(const Bytes& /*data*/) { return false; }
    virtual bool recvDatagram(Bytes& /*data*/) { return false; }
    virtual void update(uint64_t now) = 0;     // pump I/O, resends, keepalives, timeouts
    virtual ConnState state() const = 0;
    virtual void close() = 0;
    virtual uint32_t rttMs() const { return 0; }
    virtual std::string describe() const = 0;  // "udp 1.2.3.4:5", for logs
};

// Two connected in-process endpoints. latencyMs/jitterMs delay delivery (order is preserved,
// like TCP); time is whatever the caller passes to update(), so tests can run faster than real time.
// datagrams: the pair also carries unreliable datagrams (unordered: each gets its own jitter, datagramLossPercent are lost).
struct LoopbackOptions { uint32_t latencyMs = 0, jitterMs = 0; uint64_t seed = 1; bool datagrams = true; uint32_t datagramLossPercent = 0; };
std::pair<std::unique_ptr<Conn>, std::unique_ptr<Conn>> makeLoopbackPair(LoopbackOptions opt = {});

// Client connections. Host may be a name or an IPv4/IPv6 literal. On the web build only
// connectWebSocket exists (browsers have no UDP); url is "ws://host:port" or "wss://...".
std::unique_ptr<Conn> connectUdp(const std::string& host, uint16_t port);
std::unique_ptr<Conn> connectWebSocket(const std::string& url);

// "udp://host:port", "ws://host:port", "wss://host/path", or "host[:port]" (UDP natively,
// WebSocket on the web). Returns nullptr for a malformed address.
std::unique_ptr<Conn> connectTo(const std::string& address);

} // namespace aiverse::net
