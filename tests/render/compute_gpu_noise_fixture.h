#pragma once
#include "compute_gpu_common.h"
#include "libraries/include/aiverselib/algorithms/GpuNoise.h"

namespace aiverse::computegpu::test {
namespace noise {
using namespace aiverse::lib::algorithms;
template<std::size_t N> std::vector<std::array<int64_t,N>> points(uint64_t seed,size_t count){
    Rng r(seed);
    std::vector<std::array<int64_t,N>> out(count);
    const int64_t edge=int64_t(1)<<46;
    for(size_t i=0;i<count;++i){
        for(auto& v:out[i]){
            const auto pick=r.next()%16;
            if(pick<10)v=r.range(-200*noiseOne,200*noiseOne);          // ordinary
            else if(pick<12)v=r.range(-4,4)*noiseOne+r.range(-2,2);   // lattice boundaries
            else if(pick<14)v=r.range(edge-50*noiseOne,edge);         // near the coordinate limit
            else if(pick<15)v=-r.range(edge-50*noiseOne,edge);
            else v=(r.next()&1?1:-1)*r.range(edge+1,edge+noiseOne);   // invalid
        }
    }
    return out;
}
template<std::size_t N> void runCase(gfx::Device& d,GpuNoise& gpu,const GpuNoiseRequest& req,const char* name,
                                     size_t count,size_t& totalPoints,size_t& totalValid){
    const auto params=gpuNoiseParams(req,uint32_t(count));
    require(params.has_value(),std::string("valid options for ")+name,d);
    const auto pts=points<N>(req.seed^0x51ull^count,count);
    const auto packed=gpuNoisePackPoints<N>(pts);
    Buffers b(d);
    const auto pb=b.upload(packed),ob=b.make(count*40);
    submit(d,[&]{return gpu.dispatch(d,N,pb,ob,*params);});
    const auto got=gpuNoiseDecode(b.read<int64_t>(ob,count*5));
    size_t valid=0;
    for(size_t i=0;i<count;++i){
        const auto want=gpuNoiseReference<N>(req,pts[i]);
        if(!(got[i]==want)){
            std::string msg=std::string("GPU noise ")+name+" N="+std::to_string(N)+" point "+std::to_string(i)+
                " gpu ok="+std::to_string(got[i].ok)+" v="+std::to_string(got[i].value)+" d0="+std::to_string(got[i].v[0])+
                " cpu ok="+std::to_string(want.ok)+" v="+std::to_string(want.value)+" d0="+std::to_string(want.v[0]);
            require(false,msg,d);
        }
        valid+=want.ok;
    }
    totalPoints+=count;totalValid+=valid;
    std::cout<<"  noise "<<name<<" N="<<N<<": "<<count<<" points bit-identical ("<<valid<<" valid)\n";
}
} // namespace noise

inline void runNoise(gfx::Device& d){
    using namespace aiverse::lib::algorithms;
    if(!GpuNoise::supported(d)){std::cout<<"COMPUTE GPU noise SKIP\n";return;}
    GpuNoise gpu;require(gpu.initialize(d),"compile noise kernels",d);
    size_t total=0,valid=0;
    auto both=[&](GpuNoiseRequest r,const char* name,size_t count){
        r.dimensions=2;noise::runCase<2>(d,gpu,r,name,count,total,valid);
        r.dimensions=3;noise::runCase<3>(d,gpu,r,name,count,total,valid);
    };
    GpuNoiseRequest r{};r.seed=0x1234abcd5678ef01ull;
    r.kind=GpuNoiseKind::Value;both(r,"value",4096);
    r.period={7,13,5};both(r,"value periodic",2048);r.period={};
    r.kind=GpuNoiseKind::Gradient;both(r,"gradient",4096);
    r.period={16,3,9};both(r,"gradient periodic",2048);r.period={};
    r.kind=GpuNoiseKind::Simplex;both(r,"simplex",4096);
    r.kind=GpuNoiseKind::SimplexSkew;both(r,"simplex skew",2048);
    r.period={11,6,4};both(r,"simplex skew periodic",2048);r.period={};
    r.kind=GpuNoiseKind::Cellular;both(r,"cellular",1024);
    r.period={5,8,3};both(r,"cellular periodic",512);r.period={};
    r.kind=GpuNoiseKind::Fractal;
    for(auto basis:{NoiseBasis::Value,NoiseBasis::Gradient,NoiseBasis::Simplex})
        for(auto mode:{NoiseFractalMode::FBm,NoiseFractalMode::Turbulence,NoiseFractalMode::Ridged,NoiseFractalMode::Billow}){
            r.fractal={5,2,30000,basis,mode};
            both(r,"fractal",1024);
        }
    r.fractal={7,3,40000,NoiseBasis::Gradient,NoiseFractalMode::FBm};r.period={6,10,4};both(r,"fractal periodic lac3",1024);r.period={};
    r.fractal={3,2,32768,NoiseBasis::Gradient,NoiseFractalMode::FBm};
    r.kind=GpuNoiseKind::Curl;both(r,"curl",1024);
    r.kind=GpuNoiseKind::Vector;both(r,"vector",1024);
    r.kind=GpuNoiseKind::DomainWarp;
    r.warp.carrier={3,2,32768,NoiseBasis::Gradient,NoiseFractalMode::FBm};
    r.warp.displacement={2,2,32768,NoiseBasis::Value,NoiseFractalMode::FBm};
    r.warp.strengthQ16=3*noiseOne/2;both(r,"domain warp",1024);
    r.warp.strengthQ16=-5*noiseOne;r.warp.carrier.basis=NoiseBasis::Simplex;both(r,"domain warp simplex",1024);
    r.warp.strengthQ16=0;both(r,"domain warp zero",512);
    // Options the CPU rejects are rejected before dispatch.
    GpuNoiseRequest bad=r;bad.kind=GpuNoiseKind::Simplex;bad.period={4,4,4};
    require(!gpuNoiseParams(bad,16).has_value(),"periodic simplex rejected",d);
    bad.kind=GpuNoiseKind::Fractal;bad.period={};bad.fractal.octaves=0;
    require(!gpuNoiseParams(bad,16).has_value(),"zero octaves rejected",d);
    gpu.shutdown(d);
    std::cout<<"COMPUTE GPU integer noise parity PASS ("<<total<<" points, "<<valid<<" valid, all bit-identical)\n";
}
} // namespace aiverse::computegpu::test
