// GPU pass timeline statistics for renderbench (AIVERSE_GPU_PASSES=1): reads the device's per-encoder GPU
// timeline (gfx::Device::takeGpuPassTimeline, Metal stage-boundary timestamps) every frame, sums the encoders
// of one label per frame and reports per label the mean / p50 / p95 / max GPU milliseconds over the frames
// in which the label ran, plus the frame span (first encoder start .. last encoder end). With
// AIVERSE_FRAME_TRACE every completed frame is also written as a {"gpu":serial,...} line next to the CPU
// frame lines (FrameStalls), so an offline script can join them by device frame serial.
// Diagnostics only: no stall, no effect on rendering.
#pragma once
#include "engine/data/Json.h"
#include "engine/gfx/Gfx.h"
#include "FrameStalls.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace aiverse::bench {

struct GpuPassStats {
    bool requested = false, enabled = false, tried = false;
    uint64_t frames = 0, dropped = 0;
    std::vector<float> frameMs;
    std::map<std::string, std::vector<float>> perLabel;   // per frame where the label ran: summed ms
    std::map<std::string, uint64_t> encoders;
    std::function<void(const std::map<std::string, float>&)> onFrame;   // walk stats overlay

    void configure() {
        const char* env = std::getenv("AIVERSE_GPU_PASSES");
        requested = requested || (env && *env == '1');   // the walk stats overlay may have asked already
    }
    void poll(gfx::Device& d, FrameStalls& stalls, bool count) {
        if(!requested) return;
        if(!tried) { tried = true; enabled = d.enableGpuPassTimeline(true);
            std::fprintf(stderr, "gpu passes: %s\n", enabled ? "per-encoder GPU timeline on" : "not supported by this device"); }
        if(!enabled) return;
        for(const auto& f : d.takeGpuPassTimeline()) {
            // Encoders overlap on the GPU: each elementary interval of the frame is shared equally by the encoders
            // running in it, so a label's share sums to the frame's busy time (no double counting).
            std::map<std::string, float> sum;
            {
                struct Ev { double t; int delta; size_t i; };
                std::vector<Ev> ev;ev.reserve(f.passes.size()*2);
                for(size_t i=0;i<f.passes.size();++i){ev.push_back({f.passes[i].startMs,+1,i});ev.push_back({f.passes[i].startMs+f.passes[i].ms,-1,i});}
                std::sort(ev.begin(),ev.end(),[](const Ev& a,const Ev& b){return a.t<b.t||(a.t==b.t&&a.delta<b.delta);});
                std::vector<size_t> active;double last=ev.empty()?0:ev.front().t;
                for(const auto& e:ev){
                    if(!active.empty()&&e.t>last){const float share=float((e.t-last)/double(active.size()));for(size_t i:active)sum[f.passes[i].label]+=share;}
                    last=e.t;
                    if(e.delta>0)active.push_back(e.i);else active.erase(std::find(active.begin(),active.end(),e.i));
                }
            }
            if(onFrame) onFrame(sum);
            for(const auto& p : f.passes) ++encoders[p.label];
            dropped += f.dropped;
            if(count) {
                ++frames; frameMs.push_back(float(f.frameMs));
                for(const auto& [k, v] : sum) perLabel[k].push_back(v);
            }
            if(stalls.trace) {
                std::string line;
                char buf[128];
                std::snprintf(buf, sizeof buf, "{\"gpu\":%llu,\"ms\":%.3f,\"enc\":%u,\"p\":{", (unsigned long long)f.frame, f.frameMs, f.encoders);
                line = buf;
                bool first = true;
                for(const auto& [k, v] : sum) {
                    std::snprintf(buf, sizeof buf, "%s\"%s\":%.3f", first ? "" : ",", k.c_str(), double(v));
                    line += buf; first = false;
                }
                line += "}}";
                stalls.traceLine(line);
            }
        }
    }
    static Json summary(std::vector<float> v, uint64_t total) {
        Json o = Json::object();
        if(v.empty()) return o;
        std::sort(v.begin(), v.end());
        double s = 0; for(float x : v) s += x;
        auto q = [&](double f) { return double(v[std::min(v.size() - 1, size_t(f * double(v.size())))]); };
        o.set("frames", Json::number(int64_t(v.size())));
        o.set("meanMs", Json::number(s / double(v.size()), 3));
        o.set("perFrameMs", Json::number(total ? s / double(total) : 0.0, 3));   // averaged over all timed frames
        o.set("p50Ms", Json::number(q(.5), 3)); o.set("p95Ms", Json::number(q(.95), 3));
        o.set("maxMs", Json::number(double(v.back()), 3));
        return o;
    }
    Json report() const {
        Json out = Json::object();
        out.set("requested", Json::fromBool(requested));
        out.set("enabled", Json::fromBool(enabled));
        if(!enabled) return out;
        out.set("note", Json::string("GPU time share per label: stage-boundary timestamps per encoder, overlapping encoders share each interval equally (labels sum to the busy part of frameSpan)"));
        out.set("frames", Json::number(int64_t(frames)));
        out.set("droppedEncoders", Json::number(int64_t(dropped)));
        out.set("frameSpan", summary(frameMs, frames));
        Json labels = Json::object();
        for(const auto& [k, v] : perLabel) { auto s = summary(v, frames); s.set("encoders", Json::number(int64_t(encoders.at(k)))); labels.set(k, s); }
        out.set("labels", labels);
        return out;
    }
};

} // namespace aiverse::bench
