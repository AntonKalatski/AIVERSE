#pragma once
#include <cstdint>

namespace aiverse::gfx {

// Optional background compute admission, not a GPU time guarantee.
// Owner-thread only. Fixed device policy prevents individual clients from
// relaxing shared limits. A reservation is charged even if encoding fails.
// Never release a reservation merely because its client is destroyed.
class GpuBackgroundWorkBudget {
public:
    static constexpr uint64_t kMinFrameGap=8;
    static constexpr uint64_t kWindowFrames=128;
    static constexpr uint32_t kMaxAttempts=16;
    static constexpr uint64_t kMaxLogicalWork=65536;
    static constexpr uint64_t kMaxReadbackBytes=512u*1024u;

    enum class Result : uint8_t { Accepted, Invalid, Busy, Cadence, Exhausted };
    struct Stats {
        uint64_t accepted=0,invalid=0,busy=0,cadence=0,exhausted=0;
        uint64_t lastFrame=0,lastFence=0;
    };

    Result reserve(uint64_t frame,uint64_t fence,uint64_t completed,
                   uint64_t logicalWork,uint64_t readbackBytes){
        if(!frame||!fence||fence<=completed||!logicalWork||
           logicalWork>kMaxLogicalWork||!readbackBytes||readbackBytes>kMaxReadbackBytes||
           frame<stats_.lastFrame||fence<stats_.lastFence){
            ++stats_.invalid;return Result::Invalid;
        }
        if(stats_.lastFence&&completed<stats_.lastFence){
            ++stats_.busy;return Result::Busy;
        }
        if(stats_.lastFrame&&frame-stats_.lastFrame<kMinFrameGap){
            ++stats_.cadence;return Result::Cadence;
        }
        if(!windowStart_||frame-windowStart_>=kWindowFrames){
            windowStart_=frame;attempts_=0;
        }
        if(attempts_>=kMaxAttempts){++stats_.exhausted;return Result::Exhausted;}
        ++attempts_;++stats_.accepted;
        stats_.lastFrame=frame;stats_.lastFence=fence;
        return Result::Accepted;
    }
    const Stats& stats()const{return stats_;}
private:
    Stats stats_{};
    uint64_t windowStart_=0;
    uint32_t attempts_=0;
};

} // namespace aiverse::gfx
