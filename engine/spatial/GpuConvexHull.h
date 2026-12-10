#pragma once
#include "ConvexHull3.h"
#include "GpuComputeKernel.h"

namespace aiverse::spatial {

// GPU twin of quickhull3 for batches of small point sets (SPATIUM stage 45:
// collision hulls of many props, decomposition parts). One thread per point
// triple tests the exact plane through it against every point of its set
// (64-bit products via the shared I64 helpers): a triple lies on the hull
// when no point is strictly on one side. gpuHullPlanes() turns the flagged
// triples into the same unique gcd-normalised planes as hullPlanes(), so the
// GPU and CPU hulls are compared plane set to plane set, bit for bit.
// Coordinates within +-kGpuHullCoordLimit (products fit the exact range).
inline constexpr int32_t kGpuHullCoordLimit=1<<13;
struct alignas(16) GpuHullParams {
    std::array<uint32_t,4> info{}; // triples, sets
};
// triples: uvec4 (i, j, k, set) with i<j<k local indices; sets: uvec2 (first point, count).
inline std::vector<std::array<uint32_t,4>> gpuHullTriples(std::span<const std::array<uint32_t,2>> sets){
    std::vector<std::array<uint32_t,4>> t;
    for(uint32_t s=0;s<sets.size();++s){
        const uint32_t n=sets[s][1];
        for(uint32_t i=0;i<n;++i)for(uint32_t j=i+1;j<n;++j)for(uint32_t k=j+1;k<n;++k)t.push_back({i,j,k,s});
    }
    return t;
}
// Per set: unique planes from the flags (1: (i,j,k) outward, 2: (i,k,j) outward).
inline std::vector<std::vector<HullPlane>> gpuHullPlanes(std::span<const HullPoint> points,std::span<const std::array<uint32_t,2>> sets,
                                                        std::span<const std::array<uint32_t,4>> triples,std::span<const uint32_t> flags){
    std::vector<std::vector<HullPlane>> out(sets.size());
    for(size_t t=0;t<triples.size();++t){
        if(!flags[t])continue;
        const auto& tr=triples[t];const uint32_t f=sets[tr[3]][0];
        const auto& a=points[f+tr[0]];const auto& b=points[f+tr[1]];const auto& c=points[f+tr[2]];
        out[tr[3]].push_back(flags[t]==1?hullFacePlane(a,b,c):hullFacePlane(a,c,b));
    }
    for(auto& v:out){std::sort(v.begin(),v.end());v.erase(std::unique(v.begin(),v.end()),v.end());}
    return out;
}

namespace gpu_hull_detail {
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    uvec4 t=triples[i];
    uvec2 s=sets[t.w];
    ivec4 a=pts[s.x+t.x],b=pts[s.x+t.y],c=pts[s.x+t.z];
    ivec3 u=b.xyz-a.xyz,v=c.xyz-a.xyz;
    ivec3 n=ivec3(u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x);
    uint flag=0u;
    if(n.x!=0||n.y!=0||n.z!=0){
        bool pos=false,neg=false;
        for(uint m=0u;m<s.y&&!(pos&&neg);++m){
            ivec3 d=pts[s.x+m].xyz-a.xyz;
            I64 dot=i64add(i64add(i64mul(d.x,n.x),i64mul(d.y,n.y)),i64mul(d.z,n.z));
            int sg=i64sign(dot);
            if(sg>0)pos=true;
            if(sg<0)neg=true;
        }
        if(!pos&&neg)flag=1u;
        else if(pos&&!neg)flag=2u;
    }
    flags[i]=flag;
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"ivec4","pts"},{"uvec2","sets"},{"uvec4","triples"},{"uint","flags",false}},"uvec4 info;","",kBody);
}
} // namespace gpu_hull_detail

class GpuConvexHull {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_hull_detail::source(true),gpu_hull_detail::source(false),4}},"SPATIUM GPU convex hull");
    }
    bool dispatch(gfx::Device& d,gfx::BufferHandle points,gfx::BufferHandle sets,gfx::BufferHandle triples,gfx::BufferHandle flags,const GpuHullParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||!gpuBuffersDistinct({points,sets,triples,flags}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,triples,size_t(p.info[0])*16)||!bufferFits(d,flags,size_t(p.info[0])*4)||!bufferFits(d,sets,size_t(p.info[1])*8))return false;
        return set_.encode(d,0,{points,sets,triples,flags},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
