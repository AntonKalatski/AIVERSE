#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "NavMesh.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

using spatial::GpuKernelBinding;
using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;
using spatial::kGpuFixedFunctions;
namespace gpu_query_detail = spatial::gpu_query_detail;

// GPU twin of the navigation-mesh funnel core (funnelCorners in NavMesh.h):
// one thread string-pulls one gate chain in the same Q47.16 fixed point
// (GpuFixedPoint.h), so the corner list is bit-identical to the CPU's.
// Gates: 2 x uvec4 per gate (left, right; Fixed raw lo/hi words, x then z).
// Queries: (first gate, gate count, first output slot, output capacity).
// Corners: uint per corner, gate index | side << 31 (side 1 = right end).
// Results: (corner count, overflow flag, 0, 0) per query.
struct alignas(16) GpuFunnelParams {std::array<uint32_t,4> info{};};   // queries, 0, 0, 0
inline std::array<uint32_t,4> gpuFunnelVec(Vec2 v){
    const uint64_t x=uint64_t(q16(v.x)),y=uint64_t(q16(v.y));
    return {uint32_t(x),uint32_t(x>>32),uint32_t(y),uint32_t(y>>32)};
}

namespace gpu_funnel_detail {
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    uvec4 q=queries[i];
    uint first=q.x,count=q.y,outBase=q.z,cap=q.w,n=0u,overflow=0u;
    if(count==0u){results[i]=uvec4(0u,0u,0u,0u);return;}
    uvec4 apex=gates[2u*first],L=apex,R=apex;
    uint ai=0u,li=0u,ri=0u;
    for(uint k=1u;k<count;++k){
        uvec4 gl=gates[2u*(first+k)],gr=gates[2u*(first+k)+1u];
        if(!xNegative(fCross(vSub(R,apex),vSub(gr,apex)))){
            if(all(equal(apex,R))||!xPositive(fCross(vSub(L,apex),vSub(gr,apex)))){R=gr;ri=k;}
            else{
                if(n<cap)corners[outBase+n]=li;else overflow=1u;
                n=n+1u;
                apex=L;ai=li;R=L;ri=li;k=ai;
                continue;
            }
        }
        if(!xPositive(fCross(vSub(L,apex),vSub(gl,apex)))){
            if(all(equal(apex,L))||!xNegative(fCross(vSub(R,apex),vSub(gl,apex)))){L=gl;li=k;}
            else{
                if(n<cap)corners[outBase+n]=ri|0x80000000u;else overflow=1u;
                n=n+1u;
                apex=R;ai=ri;L=R;li=ri;k=ai;
                continue;
            }
        }
    }
    results[i]=uvec4(n,overflow,0u,0u);
)S";
inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 info;";
    const std::initializer_list<GpuKernelBinding> b{{"uvec4","gates"},{"uvec4","queries"},{"uint","corners",false},{"uvec4","results",false}};
    const std::string fn=std::string("// @functions\n")+kGpuFixedFunctions+
        "uvec2 fCross(uvec4 a,uvec4 b){return xSub(xMul(vX(a),vY(b)),xMul(vY(a),vX(b)));}\n";
    return {{gpuKernelSource(true,b,params,fn,kBody),gpuKernelSource(false,b,params,fn,kBody),4}};
}
} // namespace gpu_funnel_detail

struct GpuFunnelBuffers {
    gfx::BufferHandle gates;    // 2 x uvec4 per gate
    gfx::BufferHandle queries;  // uvec4 per query
    gfx::BufferHandle corners;  // uint, per-query slots
    gfx::BufferHandle results;  // uvec4 per query
};
class GpuNavFunnel {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,gpu_funnel_detail::sources(),"NAV GPU funnel");
    }
    bool encode(gfx::Device& d,const GpuFunnelBuffers& b,const GpuFunnelParams& p){
        if(!p.info[0]||p.info[0]>kMaxGpuQueryEntries||!gpuBuffersDistinct({b.gates,b.queries,b.corners,b.results}))return false;
        return set_.encode(d,0,{b.gates,b.queries,b.corners,b.results},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::nav
