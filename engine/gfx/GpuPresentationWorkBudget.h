#pragma once
#include <cstdint>

namespace aiverse::gfx {

// Owner-thread, per-Device admission for optional presentation work.
// Logical units only: not a GPU time, memory or in-flight allocation limit.
// No refund on failed encoding; existing resource owners retain their fences.
class GpuPresentationWorkBudget {
public:
    static constexpr uint32_t kMaxItems=16,kMaxCommandSlots=1024;
    static constexpr uint64_t kMaxNodeVisits=262144,kMaxRangePairs=131072;
    enum class Result : uint8_t { Accepted, Invalid, Exhausted };
    struct Work {
        uint32_t items=0,commandSlots=0;
        uint64_t nodeVisits=0,rangePairs=0;
    };
    // Whole-group conservative charge. Each item can traverse every source
    // node and compare every pair of selected ranges in the serial guard.
    static Work plan(uint32_t items,uint32_t capacity,uint64_t nodes){
        if(!items||items>kMaxItems||!capacity||capacity>256||!nodes||nodes>kMaxNodeVisits)return {};
        const uint32_t slots=capacity<2?2:capacity;
        return {items,items*slots,items*nodes,uint64_t(items)*capacity*(capacity-1)/2};
    }
    Result reserve(uint64_t frame,uint64_t fence,uint64_t completed,const Work& work){
        if(!frame||!fence||fence<=completed||!work.items||!work.commandSlots||!work.nodeVisits||
           frame<frame_||fence<fence_||(frame==frame_&&fence!=fence_)||
           (frame>frame_&&fence<=fence_))return Result::Invalid;
        if(frame!=frame_){frame_=frame;fence_=fence;used_={};}
        if(work.items>kMaxItems-used_.items||work.commandSlots>kMaxCommandSlots-used_.commandSlots||
           work.nodeVisits>kMaxNodeVisits-used_.nodeVisits||work.rangePairs>kMaxRangePairs-used_.rangePairs)
            return Result::Exhausted;
        used_.items+=work.items;used_.commandSlots+=work.commandSlots;
        used_.nodeVisits+=work.nodeVisits;used_.rangePairs+=work.rangePairs;
        return Result::Accepted;
    }
    const Work& used()const{return used_;}
private:
    uint64_t frame_=0,fence_=0;
    Work used_{};
};

} // namespace aiverse::gfx
