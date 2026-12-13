#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace aiverse::render {
// Diagnostic only. Workload identity must be independently certified by
// the benchmark owner (same scene revision, camera, projection, extent,
// lights, post effects, backend and configuration). Never infer it from
// camera entity ID or triangle count alone. No production host consumes
// this recommendation until native image/lifetime acceptance passes.
enum class SunVsmCostMode : uint8_t { Original=1, Exact=2, CoarseConventional=3, CoarseDirectional=4 };
struct SunVsmCostSample {
    uint64_t workload=0,frame=0;
    SunVsmCostMode mode=SunVsmCostMode::Exact;
    double cpuMs=0,gpuMs=0;
    uint64_t cameraTriangles=0;
    size_t retainedRecords=0;
    bool gpuValid=false,matched=false,admitted=false,clean=false,qualityApproved=false;
};
constexpr size_t sunVsmCostIndex(SunVsmCostMode mode) noexcept {
    const auto n=static_cast<unsigned>(mode);
    return n>=1&&n<=4?n-1:4;
}
struct SunVsmCostSummary {
    double cpuMs=0,gpuMs=0;
    uint64_t cameraTriangles=0;
    size_t retainedRecords=0;
    bool ready=false;
};
class SunVsmCostWindow {
public:
    static constexpr size_t kSamples=8;
    explicit SunVsmCostWindow(uint64_t workload=0,uint64_t serial=0) noexcept
        :workload_(workload),serial_(serial){}
    uint64_t workload()const noexcept{return workload_;}
    uint64_t serial()const noexcept{return serial_;}
    bool add(const SunVsmCostSample& s)noexcept{
        const auto i=sunVsmCostIndex(s.mode);
        if(i>=lanes_.size()||!workload_||!serial_||s.workload!=workload_||
           !s.frame||!s.gpuValid||!s.matched||!s.admitted||!s.clean||!s.qualityApproved||
           !std::isfinite(s.cpuMs)||!std::isfinite(s.gpuMs)||
           s.cpuMs<=0||s.gpuMs<=0||!s.cameraTriangles)return false;
        auto& lane=lanes_[i];
        // One sample per frame/mode, strictly monotonic. Delayed or duplicate
        // samples cannot fill a window twice. No sliding reuse of evidence.
        if(lane.count>=kSamples||s.frame<=lane.lastFrame)return false;
        lane.samples[lane.count++]=s;lane.lastFrame=s.frame;
        return true;
    }
    SunVsmCostSummary summary(SunVsmCostMode mode)const noexcept{
        const auto i=sunVsmCostIndex(mode);
        if(i>=lanes_.size()||lanes_[i].count!=kSamples)return {};
        std::array<double,kSamples> cpu{},gpu{};
        std::array<uint64_t,kSamples> triangles{};
        size_t records=0;
        for(size_t n=0;n<kSamples;++n){
            const auto& s=lanes_[i].samples[n];cpu[n]=s.cpuMs;gpu[n]=s.gpuMs;
            triangles[n]=s.cameraTriangles;records=std::max(records,s.retainedRecords);
        }
        std::sort(cpu.begin(),cpu.end());std::sort(gpu.begin(),gpu.end());
        std::sort(triangles.begin(),triangles.end());
        return {cpu[3]*.5+cpu[4]*.5,gpu[3]*.5+gpu[4]*.5,triangles[4],records,true};
    }
    uint64_t firstFrame()const noexcept{
        uint64_t first=0;
        for(const auto& lane:lanes_)if(lane.count&&(!first||lane.samples[0].frame<first))first=lane.samples[0].frame;
        return first;
    }
    uint64_t lastFrame()const noexcept{
        uint64_t last=0;for(const auto& lane:lanes_)last=std::max(last,lane.lastFrame);return last;
    }
private:
    struct Lane{std::array<SunVsmCostSample,kSamples> samples{};size_t count=0;uint64_t lastFrame=0;};
    std::array<Lane,4> lanes_{};
    uint64_t workload_=0,serial_=0;
};

class SunVsmCostPolicy {
public:
    static constexpr unsigned kConfirmWindows=3,kHoldWindows=2;
    SunVsmCostMode current()const noexcept{return current_;}
    // A recommendation is not shader admission. Caller must independently
    // approve quality for every sample and revoke permission on scene change,
    // refusal, device loss, or any unsafe rendering path.
    SunVsmCostMode evaluate(const SunVsmCostWindow& window,bool nativeApproved,
                            uint64_t nowFrame)noexcept{
        if(!nativeApproved||!window.workload()||!window.serial()||!nowFrame||
           !window.firstFrame()||window.lastFrame()>nowFrame||
           nowFrame-window.firstFrame()>240){
            reset();return current_;
        }
        if(workload_!=window.workload()){reset();workload_=window.workload();}
        // Distinct complete non-overlapping evidence windows, including
        // across serial changes. No repeated evaluation of the same samples.
        if(window.serial()<=lastSerial_||window.firstFrame()<=lastFrame_)return current_;
        const auto exact=window.summary(SunVsmCostMode::Exact);
        const auto current=window.summary(current_);
        if(!exact.ready||!current.ready){resetChoice();return current_;}
        lastSerial_=window.serial();lastFrame_=window.lastFrame();
        if(hold_){--hold_;return current_;}
        const auto score=[](const SunVsmCostSummary& s){return std::max(s.cpuMs,s.gpuMs);};
        auto best=current_;double bestScore=score(current);
        for(auto mode:{SunVsmCostMode::Original,SunVsmCostMode::Exact,
                       SunVsmCostMode::CoarseConventional,SunVsmCostMode::CoarseDirectional}){
            const auto s=window.summary(mode);
            // CPU/GPU can overlap: use max as a conservative bottleneck
            // proxy, not a measured total latency. Require >=10% gain and
            // <=5% regression on either independent timing component.
            if(!s.ready||s.cpuMs>current.cpuMs*1.05||s.gpuMs>current.gpuMs*1.05||
               score(s)>score(current)*.90||score(s)>=bestScore)continue;
            // Do not prefer a coarse route without actual camera reduction.
            if((mode==SunVsmCostMode::CoarseConventional||mode==SunVsmCostMode::CoarseDirectional)&&
               s.cameraTriangles>=exact.cameraTriangles)continue;
            best=mode;bestScore=score(s);
        }
        if(best==current_){candidate_=current_;streak_=0;return current_;}
        if(best!=candidate_){candidate_=best;streak_=1;}else ++streak_;
        if(streak_>=kConfirmWindows){current_=candidate_;streak_=0;hold_=kHoldWindows;}
        return current_;
    }
    void reset()noexcept{workload_=lastSerial_=lastFrame_=0;resetChoice();}
private:
    void resetChoice()noexcept{current_=candidate_=SunVsmCostMode::Exact;streak_=hold_=0;}
    SunVsmCostMode current_=SunVsmCostMode::Exact,candidate_=SunVsmCostMode::Exact;
    uint64_t workload_=0,lastSerial_=0,lastFrame_=0;
    unsigned streak_=0,hold_=0;
};
} // namespace aiverse::render
