#pragma once
// Walk performance overlay (recipe walk.stats, --stats, web ?stats; issue #484): frame pacing p50 / p95 over the
// last frames, the CPU sections of the frame (FrameStalls scopes: render, gi.update, scene.submit, ...) and, where
// the device has a per-pass GPU timeline (GpuPassStats, AIVERSE_GPU_PASSES=1), GPU milliseconds per pass. When a
// counter is not available it says so instead of showing zeros (WebGL2 has no per-pass GPU timeline).
// Diagnostics only: reads timings the host already collects; no effect on rendering.
#include <algorithm>
#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::bench {
struct WalkStats {
    size_t window = 120;                                   // frames kept
    std::deque<float> intervals;                           // ms between frames
    std::map<std::string, std::deque<float>> sections;     // CPU ms per section, per frame (0 when absent)
    std::map<std::string, std::deque<float>> gpu;          // GPU ms per pass label, per GPU frame
    size_t gpuFrames = 0;

    static double percentile(std::vector<float> v, double q) {
        if(v.empty()) return 0;
        std::sort(v.begin(), v.end());
        return double(v[std::min(v.size() - 1, size_t(q * double(v.size())))]);
    }
    static void push(std::deque<float>& d, float x, size_t n) { d.push_back(x); while(d.size() > n) d.pop_front(); }

    // One finished frame: its interval and its merged CPU scopes (top-level names only).
    void frame(double intervalMs, const std::vector<std::pair<std::string, double>>& cpu) {
        push(intervals, float(intervalMs), window);
        for(auto& [name, d] : sections) {
            auto it = std::find_if(cpu.begin(), cpu.end(), [&](const auto& c) { return c.first == name; });
            push(d, it == cpu.end() ? 0.f : float(it->second), window);
        }
        for(const auto& [name, ms] : cpu) {
            if(name.find('/') != std::string::npos || sections.count(name)) continue;
            auto& d = sections[name];
            d.assign(intervals.size() - 1, 0.f);
            push(d, float(ms), window);
        }
    }
    void gpuFrame(const std::map<std::string, float>& perLabel) {
        ++gpuFrames;
        for(const auto& [name, ms] : perLabel) push(gpu[name], ms, window);
    }
    struct Row { std::string name; double mean = 0, p95 = 0; };
    static std::vector<Row> rows(const std::map<std::string, std::deque<float>>& m, size_t top) {
        std::vector<Row> out;
        for(const auto& [name, d] : m) {
            if(d.empty()) continue;
            double s = 0; for(float x : d) s += x;
            out.push_back({name, s / double(d.size()), percentile({d.begin(), d.end()}, .95)});
        }
        std::sort(out.begin(), out.end(), [](const Row& a, const Row& b) { return a.mean > b.mean; });
        if(out.size() > top) out.resize(top);
        return out;
    }
    // Text lines for the overlay (also used by the test).
    std::vector<std::string> lines(bool gpuTimeline, size_t top = 6) const {
        std::vector<std::string> out;
        char buf[160];
        std::vector<float> v(intervals.begin(), intervals.end());
        const double p50 = percentile(v, .5), p95 = percentile(v, .95);
        std::snprintf(buf, sizeof buf, "frame p50 %.1f ms (%.0f fps)  p95 %.1f ms  [%zu frames]", p50, p50 > 0 ? 1000.0 / p50 : 0.0, p95, v.size());
        out.push_back(buf);
        double cpuSum = 0; for(const auto& r : rows(sections, sections.size())) cpuSum += r.mean;
        std::snprintf(buf, sizeof buf, "CPU (mean / p95 ms), sections sum %.1f ms; the rest of the frame is GPU, browser or vsync:", cpuSum);
        out.push_back(buf);
        for(const auto& r : rows(sections, top)) { std::snprintf(buf, sizeof buf, "  %-18s %6.2f / %6.2f", r.name.c_str(), r.mean, r.p95); out.push_back(buf); }
        if(!gpuTimeline) out.push_back("GPU per pass: not available on this device (no per-pass GPU timeline)");
        else if(gpu.empty()) out.push_back("GPU per pass: waiting for results");
        else {
            out.push_back("GPU per pass (mean / p95 ms):");
            for(const auto& r : rows(gpu, top)) { std::snprintf(buf, sizeof buf, "  %-18s %6.2f / %6.2f", r.name.c_str(), r.mean, r.p95); out.push_back(buf); }
        }
        return out;
    }
};
}  // namespace aiverse::bench
