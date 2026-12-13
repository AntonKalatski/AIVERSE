// Device telemetry data model (docs/device-telemetry.md): the frame time histogram, the per-interval statistics, crash
// records, the report JSON (schema 1) and the path scrubber every outgoing string passes through.
//
// Header-only and platform-free: engine/services/Telemetry.cpp builds sessions on it, the reference server
// (tools/telemetry/telemetry_server.py) reads the same schema, and tests check it without a window.
// Presentation/diagnostics only: nothing here is simulation state, so plain doubles are used (no Real / fixed point).
#pragma once
#include "engine/platform/PluginJson.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::telemetry {

inline constexpr int kSchema = 1;

// Platform thermal state, in the order of Apple's NSProcessInfoThermalState; Android's AThermal statuses map onto it
// (none/light -> nominal, moderate -> fair, severe -> serious, critical and above -> critical).
enum class Thermal : uint8_t { Unknown, Nominal, Fair, Serious, Critical };
inline const char* name(Thermal t) {
    switch (t) {
        case Thermal::Nominal: return "nominal";
        case Thermal::Fair: return "fair";
        case Thermal::Serious: return "serious";
        case Thermal::Critical: return "critical";
        default: return "unknown";
    }
}

// Frame interval histogram with fixed buckets, so recording a frame never allocates: 0.25 ms steps up to 50 ms
// (200 buckets), 2 ms steps up to 250 ms (100 buckets), one overflow bucket. Percentiles return the bucket's upper edge,
// at most 0.25 ms off below 50 ms.
struct FrameHistogram {
    static constexpr int kFine = 200, kCoarse = 100, kBuckets = kFine + kCoarse + 1;
    std::array<uint32_t, kBuckets> bucket{};
    uint64_t count = 0;
    double sumMs = 0, maxMs = 0;
    uint32_t over33 = 0, over50 = 0;   // frames slower than 30 fps / 20 fps

    static int index(double ms) {
        if (!(ms > 0)) return 0;
        if (ms < 50.0) return std::min(kFine - 1, int(ms / 0.25));
        if (ms < 250.0) return kFine + std::min(kCoarse - 1, int((ms - 50.0) / 2.0));
        return kBuckets - 1;
    }
    static double upperEdge(int i) {
        if (i < kFine) return 0.25 * double(i + 1);
        if (i < kFine + kCoarse) return 50.0 + 2.0 * double(i - kFine + 1);
        return 250.0;
    }
    void add(double ms) {
        if (!std::isfinite(ms) || ms < 0) return;
        ++bucket[size_t(index(ms))];
        ++count;
        sumMs += ms;
        maxMs = std::max(maxMs, ms);
        if (ms > 1000.0 / 30.0) ++over33;
        if (ms > 50.0) ++over50;
    }
    double percentile(double q) const {
        if (!count) return 0;
        const uint64_t rank = std::max<uint64_t>(1, uint64_t(std::ceil(q * double(count))));
        uint64_t seen = 0;
        for (int i = 0; i < kBuckets; ++i) {
            seen += bucket[size_t(i)];
            if (seen >= rank) return i == kBuckets - 1 ? maxMs : std::min(upperEdge(i), maxMs);
        }
        return maxMs;
    }
    double meanMs() const { return count ? sumMs / double(count) : 0; }
    void clear() { *this = FrameHistogram{}; }
};

// Device description sent with every report. Only coarse hardware classes: no serial numbers, advertising or
// install ids, accounts, names, locale or network data.
struct DeviceInfo {
    std::string platform;   // "android", "ios", "macos", "windows", "linux", "web"
    std::string os;         // OS version ("14", "17.5", "10.0.22631")
    std::string model;      // hardware model ("SM-A055F", "iPhone15,2", "MacBookPro18,1"); "" if unknown
    std::string gpu;        // renderer string of the graphics device
    std::string backend;    // "vulkan", "metal", "gl", "webgl2"
    int cpuCores = 0;
    int64_t ramMiB = 0;     // physical memory; 0 if unknown
};

// What the game is: id and version from game.json, the engine version, a build tag (content hash) so reports of two
// builds of the same version are told apart.
struct BuildInfo {
    std::string game, version, engine, build;
};

// One closed reporting interval of a session.
struct IntervalStats {
    double durationSec = 0;
    FrameHistogram frames;
    double rssMiB = 0, peakRssMiB = 0, availMiB = -1;   // availMiB < 0: unknown
    bool memoryKnown = false;
    std::array<double, 5> thermalSec{};                 // seconds in each Thermal state (index = enum value)
    bool thermalKnown = false;
    double throttleSec = 0;                             // seconds judged throttled (see Session::sampleVitals)
    Thermal worst() const {
        for (int i = 4; i >= 1; --i) if (thermalSec[size_t(i)] > 0) return Thermal(i);
        return Thermal::Unknown;
    }
};

// A crash captured by engine/platform/CrashCapture on the previous run.
struct CrashRecord {
    std::string session;                // session id of the run that crashed
    std::string type;                   // "signal", "exception", "terminate"
    std::string name;                   // "SIGSEGV", "EXCEPTION_ACCESS_VIOLATION", "std::terminate"
    std::string message;                // what() of an uncaught exception etc., scrubbed
    std::vector<std::string> frames;    // "module+0xoffset [symbol]", module = file name only
    double uptimeSec = -1;
};

// --- path scrubbing ---------------------------------------------------------------------------------------------
// No file system path may leave the device (AGENTS.md local path privacy). Every outgoing string goes through
// scrubPaths: anything that looks like an absolute or home-relative path (/x/y, ~/x, C:\x, \\server\x, file://...)
// is replaced by its last component. Module names in stacks are file names already; this is the second line.

inline bool pathChar(char c) {
    return c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '"' && c != '\'' && c != '(' && c != ')' &&
           c != '<' && c != '>' && c != ',' && c != ';' && c != '[' && c != ']' && c != '{' && c != '}';
}
inline std::string scrubPaths(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    size_t i = 0;
    auto startsPath = [&](size_t p) -> size_t {   // length of the path prefix marker at p, 0 = no path here
        const bool boundary = p == 0 || !pathChar(in[p - 1]) || in[p - 1] == '=' || in[p - 1] == ':';
        if (!boundary) return 0;
        if (in.substr(p, 7) == "file://") return 7;
        if (in[p] == '/' && p + 1 < in.size() && pathChar(in[p + 1]) && in[p + 1] != '/') return 1;
        if (in[p] == '~' && p + 1 < in.size() && (in[p + 1] == '/' || in[p + 1] == '\\')) return 2;
        if (in[p] == '\\' && p + 1 < in.size() && in[p + 1] == '\\') return 2;
        if (p + 2 < in.size() && std::isalpha(static_cast<unsigned char>(in[p])) && in[p + 1] == ':' &&
            (in[p + 2] == '\\' || in[p + 2] == '/'))
            return 3;
        return 0;
    };
    while (i < in.size()) {
        const size_t marker = startsPath(i);
        if (!marker) { out += in[i++]; continue; }
        size_t end = i + marker;
        while (end < in.size() && pathChar(in[end])) ++end;
        std::string_view path = in.substr(i, end - i);
        // a lone "/" word or a ratio like "/s" with no further separator is not a path worth hiding, but a single
        // component after a root ("/home") still names a private directory: keep only what follows the last separator
        size_t cut = path.find_last_of("/\\");
        std::string_view leaf = cut == std::string_view::npos ? path : path.substr(cut + 1);
        out += leaf.empty() ? std::string_view("<path>") : leaf;
        i = end;
    }
    return out;
}
// True when s still holds something scrubPaths would change (used by tests and the server-side check).
inline bool hasPath(std::string_view s) { return scrubPaths(s) != s; }

// --- JSON ------------------------------------------------------------------------------------------------------
namespace json = plugins::json;

inline json::Value num(double v, int decimals = 2) {
    if (!std::isfinite(v)) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return json::Value::number(std::string(buf));
}
inline json::Value str(std::string_view s, size_t maxLen = 256) {
    std::string clean = scrubPaths(s);
    if (clean.size() > maxLen) clean.resize(maxLen);
    return json::Value::string(std::move(clean));
}

inline json::Value deviceJson(const DeviceInfo& d) {
    json::Value o = json::Value::object();
    o.set("platform", str(d.platform, 16)).set("os", str(d.os, 32)).set("model", str(d.model, 64))
     .set("gpu", str(d.gpu, 96)).set("backend", str(d.backend, 16))
     .set("cores", json::Value::number(int64_t(d.cpuCores))).set("ramMiB", json::Value::number(d.ramMiB));
    return o;
}
inline void header(json::Value& o, const char* kind, const std::string& session, const BuildInfo& b, const DeviceInfo& d) {
    o.set("schema", json::Value::number(int64_t(kSchema))).set("kind", json::Value::string(kind))
     .set("session", str(session, 32)).set("game", str(b.game, 128)).set("version", str(b.version, 32))
     .set("engine", str(b.engine, 32)).set("build", str(b.build, 64)).set("device", deviceJson(d));
}

inline json::Value intervalJson(const std::string& session, uint32_t seq, const BuildInfo& b, const DeviceInfo& d,
                                const IntervalStats& s) {
    json::Value o = json::Value::object();
    header(o, "interval", session, b, d);
    o.set("seq", json::Value::number(int64_t(seq))).set("durationSec", num(s.durationSec, 1));
    json::Value f = json::Value::object();
    const FrameHistogram& h = s.frames;
    f.set("count", json::Value::number(int64_t(h.count))).set("meanMs", num(h.meanMs()))
     .set("p50Ms", num(h.percentile(0.50))).set("p95Ms", num(h.percentile(0.95))).set("p99Ms", num(h.percentile(0.99)))
     .set("maxMs", num(h.maxMs)).set("over33", json::Value::number(int64_t(h.over33)))
     .set("over50", json::Value::number(int64_t(h.over50)));
    o.set("frames", f);
    json::Value m = json::Value::object();
    m.set("known", json::Value::boolean_(s.memoryKnown)).set("rssMiB", num(s.rssMiB, 1)).set("peakMiB", num(s.peakRssMiB, 1));
    if (s.availMiB >= 0) m.set("availMiB", num(s.availMiB, 1));
    o.set("memory", m);
    json::Value t = json::Value::object();
    t.set("known", json::Value::boolean_(s.thermalKnown));
    for (int i = 1; i <= 4; ++i) t.set(std::string(name(Thermal(i))) + "Sec", num(s.thermalSec[size_t(i)], 1));
    t.set("worst", json::Value::string(name(s.worst())));
    o.set("thermal", t);
    o.set("throttled", json::Value::boolean_(s.throttleSec > 0)).set("throttleSec", num(s.throttleSec, 1));
    return o;
}

inline json::Value crashJson(const CrashRecord& c, const BuildInfo& b, const DeviceInfo& d) {
    json::Value o = json::Value::object();
    header(o, "crash", c.session, b, d);
    json::Value k = json::Value::object();
    k.set("type", str(c.type, 16)).set("name", str(c.name, 64)).set("message", str(c.message, 512));
    json::Value fr = json::Value::array();
    for (size_t i = 0; i < c.frames.size() && i < 64; ++i) fr.push(str(c.frames[i], 200));
    k.set("frames", fr);
    if (c.uptimeSec >= 0) k.set("uptimeSec", num(c.uptimeSec, 1));
    o.set("crash", k);
    return o;
}

// Crash grouping key: type, name and the first frames with a module (FNV-1a 64, hex). The server computes the same.
inline std::string crashSignature(const CrashRecord& c, size_t topFrames = 6) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](std::string_view s) { for (unsigned char ch : s) { h ^= ch; h *= 1099511628211ull; } h ^= 0xff; h *= 1099511628211ull; };
    mix(c.type);
    mix(c.name);
    size_t used = 0;
    for (const auto& f : c.frames) {
        if (used == topFrames) break;
        std::string_view v = f;
        const size_t sp = v.find(' ');
        mix(scrubPaths(sp == std::string_view::npos ? v : v.substr(0, sp)));
        ++used;
    }
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

// Text format written by CrashCapture (one "key value" pair per line, frames as "frame <text>"), parsed here so the
// signal handler only has to write bytes.
inline bool parseCrashFile(std::string_view text, CrashRecord& out) {
    out = CrashRecord{};
    bool magic = false;
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string_view::npos) e = text.size();
        std::string_view line = text.substr(p, e - p);
        p = e + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t sp = line.find(' ');
        std::string_view key = line.substr(0, sp), val = sp == std::string_view::npos ? std::string_view() : line.substr(sp + 1);
        if (key == "aiverse-crash") magic = true;
        else if (key == "session") out.session = std::string(val);
        else if (key == "type") out.type = std::string(val);
        else if (key == "name") out.name = std::string(val);
        else if (key == "message") out.message = scrubPaths(val);
        else if (key == "uptime") out.uptimeSec = std::atof(std::string(val).c_str());
        else if (key == "frame" && out.frames.size() < 64) out.frames.push_back(scrubPaths(val));
    }
    return magic && !out.type.empty();
}

}  // namespace aiverse::telemetry
