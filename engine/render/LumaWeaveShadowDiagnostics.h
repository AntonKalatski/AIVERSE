// Diagnostic readback is independent of direct lighting completion.
// Never wait for counters or mistake a queue-ordered frame for GPU completion.
#pragma once
#include "LumaWeaveShadowGpuUpload.h"
#include <atomic>
#include <memory>

namespace aiverse::render {
struct LumaVsmCounterReport {
    ShadowVisibilityStamp stamp{};
    uint64_t serial=0,maximumEvaluations=0;
    LumaVsmGpuCounters counters{};
    bool available=false;
};
class LumaVsmCounterReadbacks {
public:
    bool queue(gfx::Device& d,const LumaVsmGpuBinding& binding,uint64_t serial,uint64_t maxEvaluations){
        collect(d);
        if(!binding.valid()||!binding.counterWord||!serial||!maxEvaluations||
           maxEvaluations>1000000000ULL||binding.stamp.frameFence!=d.gpuSubmissionFence())return false;
        size_t slot=0;
        while(slot<pending_.size()&&pending_[slot])++slot;
        if(slot==pending_.size()){++dropped_;return false;}
        std::shared_ptr<State> state;
        try{state=std::make_shared<State>();}catch(...){++dropped_;return false;}
        state->report.stamp=binding.stamp;state->report.serial=serial;
        state->report.maximumEvaluations=maxEvaluations;
        if(!d.readBufferRangeAsync(binding.sidecar,size_t(binding.counterWord)*16,
                sizeof(LumaVsmGpuCounters),[state](std::vector<uint8_t> bytes){
                    if(bytes.size()==sizeof(LumaVsmGpuCounters)){
                        std::memcpy(&state->report.counters,bytes.data(),bytes.size());
                        state->report.available=state->report.counters.valid(state->report.maximumEvaluations);
                    }
                    state->ready.store(true,std::memory_order_release);
                })){
            ++dropped_;return false;
        }
        pending_[slot]=std::move(state);return true;
    }
    void collect(const gfx::Device& d){
        const auto completed=d.gpuCompletedFence();
        for(auto& state:pending_){
            if(!state||!state->ready.load(std::memory_order_acquire)||
               state->report.stamp.frameFence>completed)continue;
            if(state->report.serial>latest_.serial)latest_=state->report;
            state.reset();
        }
    }
    const LumaVsmCounterReport& latest()const{return latest_;}
    uint64_t dropped()const{return dropped_;}
    void clear(){pending_={};latest_={};dropped_=0;}
private:
    struct State{LumaVsmCounterReport report{};std::atomic<bool> ready{false};};
    std::array<std::shared_ptr<State>,3> pending_{};
    LumaVsmCounterReport latest_{};
    uint64_t dropped_=0;
};
} // namespace aiverse::render
