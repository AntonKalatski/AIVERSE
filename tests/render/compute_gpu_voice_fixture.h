#pragma once
#include "compute_gpu_common.h"
#include "engine/voice/GpuDenoise.h"
#include <chrono>
#include <cmath>

// voice.denoise (Tolerance): the GPU twin of denoiseBinUpdate() against the CPU over a batch of streams and hops.
namespace aiverse::computegpu::test {
inline void runVoiceDenoise(gfx::Device& d){
    using namespace aiverse::voice;
    if(!GpuDenoise::supported(d)){std::cout<<"COMPUTE GPU voice denoise SKIP\n";return;}
    GpuDenoise gpu;require(gpu.initialize(d),"compile voice denoise kernel",d);
    struct Case{const char* name;uint32_t streams,hops;DenoiseParams p;};
    DenoiseParams strong{};strong.strengthDb=40.f;strong.alphaDD=0.9f;strong.noiseRise=1.01f;
    const Case cases[]={{"default",64,64,{}},{"strong",16,48,strong},{"single hop",8,1,{}}};
    for(const auto& c:cases){
        const uint32_t n=c.streams*uint32_t(kDenoiseBins);
        Rng r(0x7f3a11u^n^c.hops);
        auto uni=[&]{return float(double(r.next()>>11)*(1.0/9007199254740992.0));};
        std::vector<GpuDenoiseState> st(n);
        for(auto& s:st){
            const float lvl=std::pow(10.f,-(2.f+6.f*uni()));
            s.noise=r.next()%4?1.f:lvl;s.smoothed=r.next()%4?1.f:lvl*(1.f+uni());
            s.prevGain=0.1f+0.9f*uni();s.prevGamma=uni()*20.f;
        }
        // Per-stream noise floor 40..100 dB below full scale, exponential bin powers, speech bursts on some hops.
        std::vector<float> floorOf(c.streams);
        for(auto& f:floorOf)f=std::pow(10.f,-(4.f+6.f*uni()));
        std::vector<float> pw(size_t(n)*c.hops);
        for(uint32_t h=0;h<c.hops;++h)for(uint32_t i=0;i<n;++i){
            const uint32_t s=i/uint32_t(kDenoiseBins),k=i%uint32_t(kDenoiseBins);
            float v=-floorOf[s]*std::log(std::max(uni(),1e-7f));
            const bool talk=((h/6+s)%3)==0&&k>8&&k<260;
            if(talk)v+=floorOf[s]*std::pow(10.f,1.f+3.f*uni());
            if(r.next()%97==0)v=0.f;                     // digital silence
            if(r.next()%113==0)v=1e3f;                   // clipping burst
            pw[size_t(h)*n+i]=v;
        }
        const auto params=gpuDenoiseParams(c.p,n,c.hops);
        require(params.has_value(),std::string("denoise params ")+c.name,d);
        Buffers b(d);
        const auto sb=b.upload(st),pb=b.upload(pw),gb=b.make(pw.size()*4);
        submit(d,[&]{return gpu.dispatch(d,sb,pb,gb,*params);});
        const auto gGpu=b.read<float>(gb,pw.size());
        const auto sGpu=b.read<GpuDenoiseState>(sb,n);
        std::vector<float> gCpu;
        const auto t0=std::chrono::steady_clock::now();
        denoiseBatchReference(st,pw,gCpu,c.hops,c.p);
        const double cpuMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
        double gainErr=0,stateErr=0;
        auto rel=[](float a,float b){return std::abs(double(a)-double(b))/std::max(1e-30,std::max(std::abs(double(a)),std::abs(double(b))));};
        for(size_t i=0;i<gCpu.size();++i)gainErr=std::max(gainErr,std::abs(double(gGpu[i])-double(gCpu[i])));
        for(uint32_t i=0;i<n;++i){
            stateErr=std::max({stateErr,rel(sGpu[i].noise,st[i].noise),rel(sGpu[i].smoothed,st[i].smoothed),
                               rel(sGpu[i].prevGain,st[i].prevGain),rel(sGpu[i].prevGamma,st[i].prevGamma)});
        }
        require(gainErr<=1e-4,std::string("voice denoise gain error ")+std::to_string(gainErr)+" ("+c.name+")",d);
        require(stateErr<=1e-3,std::string("voice denoise state error ")+std::to_string(stateErr)+" ("+c.name+")",d);
        std::cout<<"  voice denoise "<<c.name<<": "<<c.streams<<" streams x "<<kDenoiseBins<<" bins x "<<c.hops
                 <<" hops, max gain err "<<gainErr<<", max rel state err "<<stateErr<<", CPU ref "<<cpuMs<<" ms\n";
    }
    // Options the CPU would not accept are rejected before dispatch.
    DenoiseParams bad{};bad.alphaDD=1.5f;
    require(!gpuDenoiseParams(bad,16,1).has_value(),"bad alphaDD rejected",d);
    require(!gpuDenoiseParams({},0,1).has_value(),"empty batch rejected",d);
    gpu.shutdown(d);
    std::cout<<"COMPUTE GPU voice denoise parity PASS (Tolerance: gain <= 1e-4, state <= 1e-3)\n";
}
} // namespace aiverse::computegpu::test
