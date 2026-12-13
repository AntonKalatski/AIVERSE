#pragma once
#include "spatium_gpu45_common.h"
#include "engine/nav/GpuNavFunnel.h"

// NAV GPU twin of the navigation-mesh funnel core: corners must equal
// funnelCorners (NavMesh.h) bit for bit on winding corridors.
namespace aiverse::nav::test {
using spatial::test45::Buffers;
using spatial::test45::Rng;
using spatial::test45::require;
using spatial::test45::submit;

inline void runFunnel(gfx::Device& d){
    if(!GpuNavFunnel::supported(d)){std::cout<<"NAV GPU funnel SKIP\n";return;}
    GpuNavFunnel fn;require(fn.initialize(d),"compile funnel kernel",d);
    Rng r(4950);
    const uint32_t Q=512;
    std::vector<std::array<uint32_t,4>> gates,queries;
    std::vector<std::vector<std::pair<uint32_t,uint8_t>>> want(Q);
    uint32_t slots=0,cornersTotal=0;
    auto fx=[&](int lo,int hi){return Fixed::fromRaw(int64_t(lo)*Fixed::kOne+int64_t(r.next()%uint32_t(int64_t(hi-lo)*Fixed::kOne)));};
    for(uint32_t q=0;q<Q;++q){
        const uint32_t n=2+r.next()%60;
        std::vector<FunnelGate> g;
        Fixed x=fx(-50,50),c=fx(-50,50);
        g.push_back({{x,c},{x,c}});
        for(uint32_t k=1;k+1<n;++k){
            x=x+fx(1,4);
            c=c+fx(-3,3);
            const Fixed w=q%5==0?Fixed::fromRatio(1,8):fx(0,3)+Fixed::fromRatio(1,4);
            g.push_back({{x,c+w},{x,c-w}});
        }
        x=x+fx(1,4);
        const Fixed goal=c+fx(-2,2);
        g.push_back({{x,goal},{x,goal}});
        funnelCorners(g,want[q]);
        queries.push_back({uint32_t(gates.size()/2),uint32_t(g.size()),slots,uint32_t(g.size())});
        slots+=uint32_t(g.size());
        for(const auto& gt:g){gates.push_back(gpuFunnelVec(gt.l));gates.push_back(gpuFunnelVec(gt.r));}
        cornersTotal+=uint32_t(want[q].size());
    }
    Buffers b(d);GpuFunnelBuffers fb;
    fb.gates=b.upload(gates);fb.queries=b.upload(queries);fb.corners=b.make(size_t(slots)*4);fb.results=b.make(size_t(Q)*16);
    GpuFunnelParams p;p.info={Q,0,0,0};
    submit(d,[&]{return fn.encode(d,fb,p);});
    const auto res=b.read<std::array<uint32_t,4>>(fb.results,Q);
    const auto cs=b.read<uint32_t>(fb.corners,slots);
    for(uint32_t q=0;q<Q;++q){
        require(res[q][1]==0&&res[q][0]==want[q].size(),"funnel GPU corner count vs CPU",d);
        for(size_t k=0;k<want[q].size();++k)
            require(cs[queries[q][2]+k]==(want[q][k].first|(uint32_t(want[q][k].second)<<31)),"funnel GPU corners vs CPU",d);
    }
    fn.shutdown(d);
    std::cout<<"NAV GPU funnel parity PASS ("<<Q<<" corridors, "<<cornersTotal<<" corners bit-identical)\n";
}
} // namespace aiverse::nav::test
