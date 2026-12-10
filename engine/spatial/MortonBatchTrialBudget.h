#pragma once
#include <cstdint>
#include <limits>

namespace aiverse::spatial {

// Logical admission, not a hard GPU milliseconds guarantee. Count attempts
// before encoding, including failures. The owner retains all pending fences.
struct MortonBatchTrialLimits {
    uint32_t minFrameGap=8;
    uint32_t maxAttemptsPerWindow=16;
    uint32_t windowFrames=128;
    uint32_t maxInstances=16;
    uint64_t maxNodeVisits=65536;
    uint64_t maxReadbackBytes=512u*1024u;
    bool valid()const{
        return minFrameGap&&windowFrames&&maxAttemptsPerWindow&&
            maxAttemptsPerWindow<=windowFrames&&maxInstances>=2&&maxInstances<=16&&
            maxNodeVisits&&maxReadbackBytes;
    }
};
class MortonBatchTrialBudget {
public:
    bool reserve(uint64_t frame,uint32_t instances,uint64_t nodes,uint32_t capacity,
                 const MortonBatchTrialLimits& limits){
        if(!limits.valid()||!frame||frame<=lastAttempt_||
           instances<2||instances>limits.maxInstances||!nodes||
           !capacity||capacity>2048)return false;
        // Bound tree visits per instance and all three readbacks (counters,
        // selected ranges and indexed commands). No unchecked multiplication.
        if(nodes>limits.maxNodeVisits/instances)return false;
        const uint64_t bytesPerInstance=16+uint64_t(capacity)*(32+20);
        if(bytesPerInstance>limits.maxReadbackBytes/instances)return false;
        if(lastAttempt_&&frame-lastAttempt_<limits.minFrameGap)return false;
        if(!windowStart_||frame-windowStart_>=limits.windowFrames){
            windowStart_=frame;attempts_=0;
        }
        if(attempts_>=limits.maxAttemptsPerWindow)return false;
        ++attempts_;lastAttempt_=frame;return true;
    }
    void reset(){windowStart_=lastAttempt_=0;attempts_=0;}
    uint64_t lastAttempt()const{return lastAttempt_;}
private:
    uint64_t windowStart_=0,lastAttempt_=0;
    uint32_t attempts_=0;
};

} // namespace aiverse::spatial
