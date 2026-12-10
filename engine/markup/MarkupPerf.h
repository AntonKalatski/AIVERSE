#pragma once
// MARKUP Stage 8A: performance frame ("why is it slow here"). Bounded snapshot
// of the marked frame's existing renderer statistics: Renderer3D CPU render
// sections and draw calls of the same paused frame, plus the device's opt-in
// GPU pass timeline (gfx::Device::takeGpuPassTimeline) for exactly that frame
// serial when the backend supports it. Region contributors come from the
// GPU pixel ownership report (pixels and replayed opaque draws per entity).
// No new profiler, no stall; unsupported data is reported as unavailable.
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::markup {

// Local clip diagnostics: payload and host wall times only; not GPU timings,
// process RSS, or a release-performance comparison. No allocations or new readbacks.
struct ClipPerfCounters {
    std::uint64_t requested=0,accepted=0,rejected=0,timedOut=0;
    std::size_t peakReadbackBytes=0,peakRingBytes=0;
    double lastReadbackMs=0,lastDownscaleMs=0,peakDownscaleMs=0;
    void request() noexcept {++requested;}
    void timeout() noexcept {++timedOut;}
    void reject() noexcept {++rejected;}
    void complete(std::size_t readbackBytes,double readbackMs,double downscaleMs,
                  std::size_t ringBytes,bool stored) noexcept {
        if(stored)++accepted;else ++rejected;
        peakReadbackBytes=std::max(peakReadbackBytes,readbackBytes);
        peakRingBytes=std::max(peakRingBytes,ringBytes);
        if(std::isfinite(readbackMs)&&readbackMs>=0)lastReadbackMs=readbackMs;
        if(std::isfinite(downscaleMs)&&downscaleMs>=0){
            lastDownscaleMs=downscaleMs;peakDownscaleMs=std::max(peakDownscaleMs,downscaleMs);
        }
    }
};

struct PerfEntry { std::string label; double ms=0; };
struct PerfFrame {
    static constexpr std::size_t MaxEntries=64, MaxLabel=64;
    std::uint64_t serial=0;
    std::string backend;
    std::vector<PerfEntry> cpu;    // Renderer3D render sections, this frame
    std::uint32_t drawCalls=0;
    bool gpuAvailable=false;
    double gpuFrameMs=0;           // first encoder start .. last encoder end
    std::uint32_t gpuEncoders=0,gpuDropped=0;
    std::vector<PerfEntry> gpu;    // per label, summed encoder time (overlap possible)
};

inline std::string perfLabel(const char* s) {
    std::string out=s?s:"";
    if(out.size()>PerfFrame::MaxLabel)out.resize(PerfFrame::MaxLabel);
    for(auto& c:out)if(static_cast<unsigned char>(c)<0x20||c=='"')c='?';
    return out.empty()?std::string("unnamed"):out;
}
// Merge same-label entries and keep the most expensive within the cap.
inline std::vector<PerfEntry> perfAggregate(const std::vector<PerfEntry>& in) {
    std::map<std::string,double> sum;
    for(const auto& e:in)if(e.ms>=0&&e.ms<1e7)sum[perfLabel(e.label.c_str())]+=e.ms;
    std::vector<PerfEntry> out;
    for(auto& [k,v]:sum)out.push_back({k,v});
    std::sort(out.begin(),out.end(),[](const PerfEntry& a,const PerfEntry& b){
        return a.ms!=b.ms?a.ms>b.ms:a.label<b.label;
    });
    if(out.size()>PerfFrame::MaxEntries)out.resize(PerfFrame::MaxEntries);
    return out;
}

inline std::string perfReport(const PerfFrame& f) {
    char line[160];
    std::string s="\nPerformance of the marked frame (serial "+std::to_string(f.serial)+
        (f.backend.empty()?"":", "+f.backend)+"; paused frame, same scene and view):\n";
    double cpu=0;for(const auto& e:f.cpu)cpu+=e.ms;
    std::snprintf(line,sizeof line,"CPU render sections: %.3f ms total, draw calls %u\n",cpu,f.drawCalls);s+=line;
    for(const auto& e:f.cpu){std::snprintf(line,sizeof line,"  cpu %s %.3f ms\n",e.label.c_str(),e.ms);s+=line;}
    if(!f.gpuAvailable)s+="GPU pass timeline: unavailable for this frame/backend\n";
    else {
        std::snprintf(line,sizeof line,"GPU frame span %.3f ms, %u encoders%s (pass times can overlap)\n",
                      f.gpuFrameMs,f.gpuEncoders,f.gpuDropped?", some encoders dropped":"");s+=line;
        for(const auto& e:f.gpu){std::snprintf(line,sizeof line,"  gpu %s %.3f ms\n",e.label.c_str(),e.ms);s+=line;}
    }
    s+="Overdraw: not measured. Per-entity contributors: see GPU pixel ownership (pixels, opaqueDraws).\n";
    return s;
}

} // namespace aiverse::markup
