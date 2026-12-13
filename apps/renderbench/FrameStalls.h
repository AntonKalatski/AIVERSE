// Frame-stall profiler for renderbench --walk (and AIVERSE_FRAME_STALLS=1 in other modes).
//
// Owner-thread only. Every frame interval (draw start -> next draw start: the frame body plus the
// platform's endFrame / present / acquire / events) is put into a histogram; a frame longer than
// thresholdMs (default 25, AIVERSE_STALL_MS) is logged to stderr with the named owner-thread
// scopes that ran in it (stream publish per resource, release, VIVID / range uploads, light grid,
// GI, encode, pipeline/shader creation from Device::pipelineBuildStats) and the worker-side times
// the publishes report as notes (prepare, cooked read, build: they ran on workers, not in the frame).
// The report ("frameStalls" in the run JSON) carries the histogram, per-scope totals and maxima, and
// the worst frames with their breakdown. Presentation diagnostics only: never simulation state.
#pragma once
#include "engine/data/Json.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::bench {

// Process start (dynamic initialisation of the program, before main): startup timings are relative to it.
inline const std::chrono::steady_clock::time_point kProcessStart = std::chrono::steady_clock::now();
inline double secondsSinceProcessStart() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - kProcessStart).count();
}

struct FrameStalls {
    using Clock = std::chrono::steady_clock;
    struct Item { std::string name; double ms = 0; std::string note; };
    struct Totals { double totalMs = 0, maxMs = 0; uint64_t count = 0, stallFrames = 0; };
    static constexpr std::array<double, 8> kEdges{8.34, 16.7, 25, 33.4, 50, 100, 250, 1000};

    bool enabled = false, log = true;
    double thresholdMs = 25;
    size_t maxStallRecords = 256;
    std::vector<Item> items;            // scopes of the frame being drawn
    std::vector<Item> notes;            // worker-side information attached to this frame (not counted)
    bool startupFrame = false;          // this frame settled / started a view: kept out of the walk histogram
    Clock::time_point drawStart{}, drawEnd{}, origin = Clock::now();
    uint64_t frames = 0, stallFrames = 0, startupStalls = 0;
    std::array<uint64_t, kEdges.size() + 1> histogram{}, startupHistogram{};
    double maxMs = 0, maxOwnerStreamMs = 0;
    std::map<std::string, Totals> totals;
    std::vector<std::pair<double, Json>> worst;   // (ms, record), kept sorted, maxStallRecords
    std::vector<float> intervals;                 // every non-startup interval (percentiles)
    // AIVERSE_FRAME_TRACE=<file>: one JSON line per frame (interval, body, scopes, the host's context such as
    // the camera pose, the device frame serial) for offline analysis; GPU pass lines are added by the host.
    FILE* trace = nullptr;
    // Every finished non-startup frame: interval and merged scopes (walk stats overlay, WalkStats.h).
    std::function<void(double, const std::vector<std::pair<std::string, double>>&)> onFrame;
    std::string context;                          // JSON object text set by the host for the frame being drawn
    uint64_t serial = 0;                          // device frame serial of the frame being drawn
    ~FrameStalls() { if(trace) std::fclose(trace); }
    void traceLine(const std::string& line) { if(trace) { std::fputs(line.c_str(), trace); std::fputc('\n', trace); } }

    void configure(bool walk) {
        const char* env = std::getenv("AIVERSE_FRAME_STALLS");
        enabled = walk || (env && *env == '1');
        if(env && *env == '0') enabled = false;
        if(const char* path = std::getenv("AIVERSE_FRAME_TRACE"); enabled && path && *path && !trace) trace = std::fopen(path, "w");
        if(const char* t = std::getenv("AIVERSE_STALL_MS")) { const double v = std::atof(t); if(v > 1) thresholdMs = v; }
    }
    // Named owner-thread work of this frame. Several adds of one name are summed in the breakdown.
    void add(const std::string& name, double ms, std::string note = {}) {
        if(!enabled || !(ms >= 0)) return;
        items.push_back({name, ms, std::move(note)});
    }
    void note(const std::string& name, std::string text) { if(enabled) notes.push_back({name, 0, std::move(text)}); }
    struct Scope {
        FrameStalls* owner; std::string name; Clock::time_point t0;
        Scope(FrameStalls* o, std::string n) : owner(o), name(std::move(n)), t0(Clock::now()) {}
        Scope(const Scope&) = delete; Scope& operator=(const Scope&) = delete;
        ~Scope() { if(owner) owner->add(name, std::chrono::duration<double, std::milli>(Clock::now() - t0).count()); }
    };
    Scope scope(std::string name) { return Scope(enabled ? this : nullptr, std::move(name)); }
    std::unique_ptr<Scope> scopePtr(std::string name) { return std::make_unique<Scope>(enabled ? this : nullptr, std::move(name)); }

    // Draw start: closes the previous interval (its body scopes were collected while it was drawn).
    void beginDraw() {
        if(!enabled) return;
        const auto now = Clock::now();
        if(drawStart != Clock::time_point{}) finish(now);
        items.clear(); notes.clear(); startupFrame = false; context.clear(); serial = 0;
        drawStart = now; drawEnd = {};
    }
    void endDraw() { if(enabled) drawEnd = Clock::now(); }

    static size_t bucket(double ms) {
        size_t i = 0;
        while(i < kEdges.size() && ms >= kEdges[i]) ++i;
        return i;
    }
    void finish(Clock::time_point now) {
        const double interval = std::chrono::duration<double, std::milli>(now - drawStart).count();
        const double body = drawEnd != Clock::time_point{} ? std::chrono::duration<double, std::milli>(drawEnd - drawStart).count() : interval;
        ++frames;
        (startupFrame ? startupHistogram : histogram)[bucket(interval)]++;
        if(!startupFrame) { intervals.push_back(float(interval)); maxMs = std::max(maxMs, interval); }
        // Merge scopes of one name (several publishes in a frame are listed in the note).
        std::vector<Item> merged;
        for(const auto& it : items) {
            auto m = std::find_if(merged.begin(), merged.end(), [&](const Item& x) { return x.name == it.name; });
            if(m == merged.end()) merged.push_back(it);
            else { m->ms += it.ms; if(!it.note.empty()) m->note += (m->note.empty() ? "" : "; ") + it.note; }
        }
        double attributed = 0, stream = 0;
        for(const auto& m : merged) {
            auto& t = totals[m.name];
            t.totalMs += m.ms; t.maxMs = std::max(t.maxMs, m.ms); ++t.count;
            if(m.name.rfind("stream", 0) == 0) stream += m.ms;
            // Nested scopes (a ".sub" inside its parent) are not added twice to the attributed sum.
            if(m.name.find('/') == std::string::npos) attributed += m.ms;
        }
        if(!startupFrame) maxOwnerStreamMs = std::max(maxOwnerStreamMs, stream);
        if(onFrame && !startupFrame) { std::vector<std::pair<std::string, double>> cpu; cpu.reserve(merged.size());
            for(const auto& m : merged) cpu.emplace_back(m.name, m.ms); onFrame(interval, cpu); }
        if(trace) {
            std::string line;
            char buf[160];
            std::snprintf(buf, sizeof buf, "{\"f\":%llu,\"serial\":%llu,\"t\":%.3f,\"ms\":%.3f,\"body\":%.3f,\"startup\":%s",
                          (unsigned long long)frames, (unsigned long long)serial, std::chrono::duration<double>(drawStart - origin).count(),
                          interval, body, startupFrame ? "true" : "false");
            line = buf;
            if(!context.empty()) line += ",\"ctx\":" + context;
            line += ",\"s\":{";
            for(size_t i = 0; i < merged.size(); ++i) {
                std::snprintf(buf, sizeof buf, "%s\"%s\":%.3f", i ? "," : "", merged[i].name.c_str(), merged[i].ms);
                line += buf;
            }
            line += "}}";
            traceLine(line);
        }
        if(interval <= thresholdMs) return;
        if(startupFrame) ++startupStalls; else ++stallFrames;
        for(const auto& m : merged) ++totals[m.name].stallFrames;
        std::sort(merged.begin(), merged.end(), [](const Item& a, const Item& b) { return a.ms > b.ms; });
        const double outside = std::max(0.0, interval - body), other = std::max(0.0, body - attributed);
        Json r = Json::object();
        r.set("frame", Json::number(int64_t(frames)));
        r.set("t", Json::number(std::chrono::duration<double>(drawStart - origin).count(), 3));
        r.set("ms", Json::number(interval, 3));
        r.set("bodyMs", Json::number(body, 3));
        r.set("outsideDrawMs", Json::number(outside, 3));        // endFrame/present/acquire/events of the platform loop
        r.set("unattributedMs", Json::number(other, 3));
        r.set("ownerStreamMs", Json::number(stream, 3));
        r.set("startup", Json::fromBool(startupFrame));
        Json parts = Json::array();
        for(const auto& m : merged) {
            Json p = Json::object();
            p.set("name", Json::string(m.name)); p.set("ms", Json::number(m.ms, 3));
            if(!m.note.empty()) p.set("note", Json::string(m.note));
            parts.push(p);
        }
        r.set("owner", parts);
        if(!notes.empty()) {
            Json w = Json::array();
            for(const auto& n : notes) { Json p = Json::object(); p.set("name", Json::string(n.name)); p.set("note", Json::string(n.note)); w.push(p); }
            r.set("workers", w);
        }
        if(log) {
            std::string line;
            char buf[96];
            for(const auto& m : merged) {
                if(m.ms < 0.5 && merged.size() > 6) continue;
                std::snprintf(buf, sizeof buf, "%s%s %.1f", line.empty() ? "" : " | ", m.name.c_str(), m.ms);
                line += buf;
                if(!m.note.empty()) line += " [" + m.note + "]";
            }
            std::fprintf(stderr, "stall: frame %llu t=%.2f s %.1f ms%s (body %.1f, outside draw %.1f, unattributed %.1f, owner streaming %.1f): %s\n",
                         (unsigned long long)frames, std::chrono::duration<double>(drawStart - origin).count(), interval,
                         startupFrame ? " [startup]" : "", body, outside, other, stream, line.empty() ? "-" : line.c_str());
            for(const auto& n : notes) std::fprintf(stderr, "stall:   worker %s: %s\n", n.name.c_str(), n.note.c_str());
        }
        worst.emplace_back(interval, std::move(r));
        std::sort(worst.begin(), worst.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if(worst.size() > maxStallRecords) worst.resize(maxStallRecords);
    }

    Json report() const {
        Json out = Json::object();
        out.set("enabled", Json::fromBool(enabled));
        if(!enabled) return out;
        out.set("thresholdMs", Json::number(thresholdMs, 3));
        out.set("frames", Json::number(int64_t(frames)));
        out.set("stallFrames", Json::number(int64_t(stallFrames)));
        out.set("startupStallFrames", Json::number(int64_t(startupStalls)));
        out.set("maxMs", Json::number(maxMs, 3));
        out.set("maxOwnerStreamMs", Json::number(maxOwnerStreamMs, 3));
        auto hist = [](const auto& h) {
            Json a = Json::array();
            for(size_t i = 0; i < h.size(); ++i) {
                Json b = Json::object();
                char label[48];
                if(i == 0) std::snprintf(label, sizeof label, "<%.1f", kEdges[0]);
                else if(i == kEdges.size()) std::snprintf(label, sizeof label, ">=%.0f", kEdges.back());
                else std::snprintf(label, sizeof label, "%.1f-%.1f", kEdges[i - 1], kEdges[i]);
                b.set("ms", Json::string(label)); b.set("frames", Json::number(int64_t(h[i])));
                a.push(b);
            }
            return a;
        };
        out.set("histogram", hist(histogram));                 // walking frames (startup / settle frames apart)
        out.set("startupHistogram", hist(startupHistogram));
        if(!intervals.empty()) {
            auto v = intervals; std::sort(v.begin(), v.end());
            auto q = [&](double f) { return double(v[std::min(v.size() - 1, size_t(f * double(v.size())))]); };
            out.set("p50Ms", Json::number(q(.5), 3)); out.set("p95Ms", Json::number(q(.95), 3));
            out.set("p99Ms", Json::number(q(.99), 3)); out.set("p999Ms", Json::number(q(.999), 3));
        }
        Json scopes = Json::array();
        for(const auto& [name, t] : totals) {
            Json s = Json::object();
            s.set("name", Json::string(name)); s.set("frames", Json::number(int64_t(t.count)));
            s.set("totalMs", Json::number(t.totalMs, 3)); s.set("maxMs", Json::number(t.maxMs, 3));
            s.set("inStallFrames", Json::number(int64_t(t.stallFrames)));
            scopes.push(s);
        }
        out.set("scopes", scopes);
        Json list = Json::array();
        for(const auto& [ms, r] : worst) list.push(r);
        out.set("worst", list);
        return out;
    }
};

} // namespace aiverse::bench
