#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace aiverse::render::strata {

// Process-local cost identity. The host epoch must additionally change with
// non-probed draws, lighting, render policy, build and other workload state.
// Never persist these borrowed identity values or treat cost as parity proof.
struct MetalFrameCostKey {
    uint64_t workloadEpoch=0,geometryRevision=0,materialRevision=0;
    uint32_t width=0,height=0,originals=0,probes=0;
    const void* device=nullptr;
    const void* scope=nullptr;
    const void* source=nullptr;
    const void* renderer=nullptr;
    uint32_t capacity=0;
    float errorPixels=0;
    bool clipDepthZeroToOne=false;
    std::array<uint32_t,16> projection{};
    std::array<std::array<uint32_t,16>,16> worlds{};
    std::array<uint32_t,16> tokens{};
    bool operator==(const MetalFrameCostKey&)const=default;
    void setProjection(const float (&matrix)[16]){
        for(uint32_t i=0;i<16;++i)projection[i]=std::bit_cast<uint32_t>(matrix[i]);
    }
    bool setProbe(uint32_t ordinal,uint32_t token,const float (&matrix)[16]){
        if(ordinal>=probes||ordinal>=worlds.size()||!token)return false;
        tokens[ordinal]=token;
        for(uint32_t i=0;i<16;++i)worlds[ordinal][i]=std::bit_cast<uint32_t>(matrix[i]);
        return true;
    }
    bool valid()const{
        if(!workloadEpoch||!geometryRevision||!materialRevision||!width||!height||
           width>32768||height>32768||!originals||originals>16||!probes||probes>originals||
           !device||!scope||!source||!renderer||!capacity||capacity>256||
           !std::isfinite(errorPixels)||errorPixels<=0)return false;
        bool nonzero=false;
        for(auto bits:projection){
            const float v=std::bit_cast<float>(bits);
            if(!std::isfinite(v))return false;
            nonzero=nonzero||v!=0.f;
        }
        if(!nonzero)return false;
        for(uint32_t i=0;i<probes;++i){
            if(!tokens[i])return false;
            for(uint32_t j=0;j<i;++j)if(tokens[i]==tokens[j])return false;
            for(auto bits:worlds[i])if(!std::isfinite(std::bit_cast<float>(bits)))return false;
        }
        return true;
    }
};
enum class MetalFrameRoute : uint8_t { Legacy, SpatialIcb };
struct MetalFrameCostSample {
    MetalFrameCostKey key{};
    MetalFrameRoute route=MetalFrameRoute::Legacy;
    uint64_t frame=0;
    double cpuMs=0,gpuMs=0;
    uint32_t submitted=0,hostFallbacks=0;
    bool physical=false,complete=false;
    bool valid()const{
        return key.valid()&&frame&&physical&&complete&&!hostFallbacks&&
            std::isfinite(cpuMs)&&cpuMs>0&&cpuMs<=60000&&
            std::isfinite(gpuMs)&&gpuMs>0&&gpuMs<=60000&&
            ((route==MetalFrameRoute::Legacy&&submitted==0)||
             (route==MetalFrameRoute::SpatialIcb&&submitted==key.probes));
    }
};

// Paired normalized costs, not the sum of overlapping CPU and GPU clocks.
// Keep one exact workload. Delayed, mixed or incomplete pairs cannot train.
class MetalFrameCostPolicy {
public:
    static constexpr uint32_t kMinimumPairs=5;
    static constexpr uint64_t kMaxPairGap=8,kMaxAge=240;
    void reset(){*this={};}
    bool record(const MetalFrameCostSample& legacy,const MetalFrameCostSample& spatial){
        if(!legacy.valid()||!spatial.valid()||legacy.route!=MetalFrameRoute::Legacy||
           spatial.route!=MetalFrameRoute::SpatialIcb||legacy.key!=spatial.key||
           legacy.frame==spatial.frame)return false;
        const auto first=legacy.frame<spatial.frame?legacy.frame:spatial.frame;
        const auto last=legacy.frame>spatial.frame?legacy.frame:spatial.frame;
        if(last-first>kMaxPairGap||first<=lastFrame_)return false;
        const double cpu=spatial.cpuMs/legacy.cpuMs,gpu=spatial.gpuMs/legacy.gpuMs;
        if(!std::isfinite(cpu)||!std::isfinite(gpu)||cpu<=0||gpu<=0)return false;
        if(key_!=legacy.key||!pairs_||first-lastFrame_>kMaxAge){
            key_=legacy.key;pairs_=1;cpuRatio_=cpu;gpuRatio_=gpu;
        }else{
            cpuRatio_+=(cpu-cpuRatio_)*.25;gpuRatio_+=(gpu-gpuRatio_)*.25;
            if(pairs_<UINT32_MAX)++pairs_;
        }
        lastFrame_=last;return true;
    }
    bool prefer(const MetalFrameCostKey& key,uint64_t now,bool independentAcceptance)const{
        return independentAcceptance&&key.valid()&&key==key_&&pairs_>=kMinimumPairs&&
            now>=lastFrame_&&now-lastFrame_<=kMaxAge&&
            cpuRatio_<=1.02&&gpuRatio_<=1.02&&(cpuRatio_<.85||gpuRatio_<.85);
    }
    uint32_t pairs()const{return pairs_;}
    double cpuRatio()const{return cpuRatio_;}
    double gpuRatio()const{return gpuRatio_;}
private:
    MetalFrameCostKey key_{};
    uint64_t lastFrame_=0;
    uint32_t pairs_=0;
    double cpuRatio_=0,gpuRatio_=0;
};

} // namespace aiverse::render::strata
