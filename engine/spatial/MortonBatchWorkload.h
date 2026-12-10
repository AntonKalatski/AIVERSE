#pragma once
#include "GpuQueryTypes.h"
#include "MortonMeasuredRoute.h"
#include <span>

namespace aiverse::spatial {

// Cost classification only. Never use these counts as a visibility mask
// or a parity certificate. Count exact candidates and screen-size bands
// for all bounds, including outside bounds (legacy may refine them).
struct MortonBatchWorkload {
    uint32_t count=0,candidates=0;
    std::array<uint32_t,5> footprint{}; // <=32, <=128, <=512, larger, near/uncertain
    bool valid()const{
        uint64_t sum=0;for(auto n:footprint)sum+=n;
        return count&&count<=4096&&candidates<=count&&sum==count;
    }
    bool operator==(const MortonBatchWorkload&)const=default;
};

inline bool classifyMortonBatchWorkload(std::span<const GpuBounds> bounds,
    const GpuQueryParams& query,const float (&vp)[16],uint32_t width,uint32_t height,
    MortonBatchWorkload& out){
    if(bounds.empty()||bounds.size()>4096||query.info[0]!=bounds.size()||
       query.info[1]!=uint32_t(QueryMode::Frustum)||!validGpuQuery(query)||
       !width||!height||width>32768||height>32768)return false;
    for(float v:vp)if(!std::isfinite(v))return false;
    MortonBatchWorkload next{};next.count=uint32_t(bounds.size());
    for(const auto& b:bounds){
        if(!validGpuBounds(b))return false;
        if(gpuQueryVisible(b,query))++next.candidates;
        double minX=0,maxX=0,minY=0,maxY=0;
        bool uncertain=false;
        for(uint32_t c=0;c<8;++c){
            const double x=(c&1)?b.hi[0]:b.lo[0],y=(c&2)?b.hi[1]:b.lo[1],
                z=(c&4)?b.hi[2]:b.lo[2];
            const double w=vp[3]*x+vp[7]*y+vp[11]*z+vp[15];
            const double depth=vp[2]*x+vp[6]*y+vp[10]*z+vp[14];
            if(!std::isfinite(w)||!std::isfinite(depth)||w<=1e-8||depth<=0){
                uncertain=true;break;
            }
            const double px=(vp[0]*x+vp[4]*y+vp[8]*z+vp[12])/w;
            const double py=(vp[1]*x+vp[5]*y+vp[9]*z+vp[13])/w;
            if(!std::isfinite(px)||!std::isfinite(py)){uncertain=true;break;}
            if(!c){minX=maxX=px;minY=maxY=py;}
            else{minX=std::min(minX,px);maxX=std::max(maxX,px);
                 minY=std::min(minY,py);maxY=std::max(maxY,py);}
        }
        const double pixels=std::max((maxX-minX)*width,(maxY-minY)*height)*.5;
        const size_t band=uncertain||!std::isfinite(pixels)?4:
            pixels<=32?0:pixels<=128?1:pixels<=512?2:3;
        ++next.footprint[band];
    }
    out=next;return true;
}

// Small fixed bank; full identity is checked by the render owner, not a
// hash of these classes. Lookup never evicts. Only trial insertion can
// replace the least recently used class. Each class keeps its own baseline,
// maintenance estimates, exploration phase and hysteresis.
class MortonBatchCostBank {
public:
    static constexpr size_t kCapacity=8;
    struct Entry {
        MortonBatchWorkload workload{};
        MortonMeasuredRoute policy;
        uint64_t used=0;
        bool nextSpatial=false;
    };
    void reset(){entries_={};}
    Entry* find(const MortonBatchWorkload& key){
        if(!key.valid())return nullptr;
        for(auto& e:entries_)if(e.workload==key)return &e;
        return nullptr;
    }
    Entry* prepare(const MortonBatchWorkload& key,uint64_t frame,bool create){
        if(!key.valid()||!frame)return nullptr;
        auto* e=find(key);
        if(!e&&create){
            e=&*std::min_element(entries_.begin(),entries_.end(),
                [](const Entry& a,const Entry& b){return a.used<b.used;});
            *e={};e->workload=key;
        }
        if(!e)return nullptr;
        if(frame<e->used){e->policy.reset();e->nextSpatial=false;}
        e->used=frame;
        if(!e->policy.prepare(timingKey(key),frame))return nullptr;
        return e;
    }
    static MortonTimingKey timingKey(const MortonBatchWorkload& key){return {1,1,key.count};}
private:
    std::array<Entry,kCapacity> entries_{};
};

} // namespace aiverse::spatial
