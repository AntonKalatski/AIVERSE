#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "ClusteredLightGrid.h"
#include "GpuRadixSort.h"
#include <string>

namespace aiverse::spatial {

// GPU clustered light assignment (SPATIUM stage 44), same algorithm and test
// as ClusteredLightGrid.h. Deterministic two-pass CSR, no atomics:
//   1. count: one thread per cluster tests every light, writes its count
//   2. exclusive scan of the counts (the GpuRadixSort scan/add kernels)
//   3. fill: the SAME pipeline re-tests in ascending light order and writes
//      indices at offset+k (< capacity), the range, and (last cluster) the
//      header. Count and fill share one compiled kernel (uniform mode), so
//      the counts agree with the written lists on every device.
// O(clusters*lights) tests; intended for up to a few thousand lights.
// Output buffer (uint words):
//   [0] total  [1] overflow (total > capacity)  [2] capacity  [3] clusters
//   [4 + 2c] offset, [5 + 2c] full count of cluster c
//   [4 + 2*clusters + k] light index k of the global list (k < capacity)
// GPU lists equal the CPU reference except where the light lies within the
// documented margin of a cluster: exact(0) <= GPU <= reference(2) as sets.
struct GpuClusterScanPlan {
    uint32_t levels=0,words=0;
    std::array<uint32_t,kRadixMaxLevels> offset{},length{};
    bool valid=false;
};
inline GpuClusterScanPlan planGpuClusterScan(uint32_t count){
    GpuClusterScanPlan p;
    if(!count||count>kClusterMaxClusters)return p;
    uint64_t length=count,offset=0;
    for(;;){
        if(p.levels==kRadixMaxLevels)return GpuClusterScanPlan{};
        p.offset[p.levels]=uint32_t(offset);p.length[p.levels]=uint32_t(length);++p.levels;
        offset+=length;
        if(length<=kRadixPairsPerGroup)break;
        length=(length+kRadixPairsPerGroup-1)/kRadixPairsPerGroup;
    }
    p.words=uint32_t(offset);p.valid=true;
    return p;
}
inline size_t gpuClusterScanBytes(uint32_t clusters){return size_t(planGpuClusterScan(clusters).words)*4;}
inline size_t gpuClusterOutputBytes(uint32_t clusters,uint32_t capacity){
    return (size_t(4)+size_t(2)*clusters+capacity)*4;
}
struct alignas(16) GpuClusterParams {
    std::array<uint32_t,4> info{}; // clusters, lights, capacity, mode (0 count, 1 fill)
};
struct GpuClusterLightBuffers {
    gfx::BufferHandle bounds;  // GpuBounds per cluster (buildClusterBounds)
    gfx::BufferHandle lights;  // GpuClusterLight per light
    gfx::BufferHandle scan;    // gpuClusterScanBytes(clusters)
    gfx::BufferHandle output;  // gpuClusterOutputBytes(clusters, capacity)
};
// Parses an output buffer (GPU readback) into the CPU representation.
inline ClusterLightLists parseGpuClusterOutput(std::span<const uint32_t> words,uint32_t clusters,uint32_t capacity){
    ClusterLightLists out;
    if(words.size()<4+size_t(2)*clusters+capacity||words[3]!=clusters||words[2]!=capacity)return out;
    out.total=words[0];out.overflow=words[1]!=0;
    out.ranges.resize(clusters);
    for(uint32_t c=0;c<clusters;++c)out.ranges[c]={words[4+2*c],words[5+2*c]};
    const size_t stored=std::min<size_t>(out.total,capacity);
    out.indices.assign(words.begin()+4+2*clusters,words.begin()+4+2*clusters+stored);
    out.valid=true;
    return out;
}

namespace gpu_cluster_detail {
// Same operation order as clusterLightTouches.
inline constexpr char kTest[]=R"S(
bool touches(Box b,Light l){
    float m=1e-5f;
    float r=l.sphere.w,scale=r,dist2=0.0f;
    for(int k=0;k<3;++k){
        float c=l.sphere[k];
        float d=min(max(c,b.lo[k]),b.hi[k])-c;
        dist2+=d*d;
        scale+=abs(c);
    }
    float rr=r+m*scale;
    if(dist2>rr*rr)return false;
    if(l.cone.y==0.0f)return true;
    float vx=(b.lo.x+b.hi.x)*0.5f-l.apex.x,vy=(b.lo.y+b.hi.y)*0.5f-l.apex.y,vz=(b.lo.z+b.hi.z)*0.5f-l.apex.z;
    float ex=(b.hi.x-b.lo.x)*0.5f,ey=(b.hi.y-b.lo.y)*0.5f,ez=(b.hi.z-b.lo.z)*0.5f;
    float rs=sqrt(ex*ex+ey*ey+ez*ez);
    float ax=l.axis.x,ay=l.axis.y,az=l.axis.z;
    float along=vx*ax+vy*ay+vz*az;
    float cx=vy*az-vz*ay,cy=vz*ax-vx*az,cz=vx*ay-vy*ax;
    float perp=sqrt(cx*cx+cy*cy+cz*cz);
    float mc=m*(abs(vx)+abs(vy)+abs(vz)+rs+l.apex.w);
    if(along>l.apex.w+rs+mc)return false;
    if(along<-(rs+mc))return false;
    if(l.axis.w*perp-along*l.cone.x>rs+mc)return false;
    return true;
}
)S";
static_assert(kClusterLightMargin==1e-5f,"keep the shader margin literal in sync");
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Box b=bounds[i];
    if(p.info.w==0u){
        uint n=0u;
        for(uint j=0u;j<p.info.y;++j)if(touches(b,lights[j]))n+=1u;
        scan[i]=n;
        return;
    }
    uint off=scan[i],n=0u,base=4u+2u*p.info.x;
    for(uint j=0u;j<p.info.y;++j){
        if(!touches(b,lights[j]))continue;
        uint at=off+n;
        if(at<p.info.z)outWords[base+at]=j;
        n+=1u;
    }
    outWords[4u+2u*i]=off;
    outWords[5u+2u*i]=n;
    if(i+1u==p.info.x){
        uint total=off+n;
        outWords[0]=total;
        outWords[1]=total>p.info.z?1u:0u;
        outWords[2]=p.info.z;
        outWords[3]=p.info.x;
    }
)S";
inline std::string source(bool metal){
    std::string s;
    if(metal){
        s=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Box { float4 lo,hi; };
struct Light { float4 sphere,apex,axis,cone; };
struct Params { uint4 info; };
)S");
        s+=kTest;
        s+="kernel void cs_main(device const Box* bounds [[buffer(0)]],device const Light* lights [[buffer(1)]],device uint* scan [[buffer(2)]],device uint* outWords [[buffer(3)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s=R"S(#version 450
layout(local_size_x=64) in;
struct Box { vec4 lo,hi; };
struct Light { vec4 sphere,apex,axis,cone; };
struct Params { uvec4 info; };
layout(std140,binding=8) uniform ClusterUniforms { Params p; };
layout(std430,binding=0) readonly buffer B{Box bounds[];};
layout(std430,binding=1) readonly buffer L{Light lights[];};
layout(std430,binding=2) buffer S{uint scan[];};
layout(std430,binding=3) writeonly buffer O{uint outWords[];};
)S";
        s+=kTest;
        s+="void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=kBody;
    s+="}\n";
    return s;
}
} // namespace gpu_cluster_detail

class GpuClusteredLights {
    using RadixPass=gpu_radix_detail::Pass;
    gfx::ComputeHandle assign_{},scan_{},add_{};
    gfx::Device* owner_=nullptr;
    template<class P>
    bool encode(gfx::Device& d,gfx::ComputeHandle k,std::initializer_list<gfx::BufferHandle> buffers,const P& p,uint32_t threads){
        if(!d.beginCompute(k))return false;
        uint32_t slot=0;for(auto h:buffers)d.setComputeBuffer(slot++,h);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
public:
    GpuClusteredLights()=default;
    GpuClusteredLights(const GpuClusteredLights&)=delete;
    GpuClusteredLights& operator=(const GpuClusteredLights&)=delete;
    static bool supported(const gfx::Device& d){
        return GpuFlatQuery::supported(d)&&(d.info().backend!=gfx::Backend::GLES3||d.supportsGlesComputeResources(4,0));
    }
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&assign_.valid())return true;
        owner_=&d;
        const auto m=gpu_cluster_detail::source(true),g=gpu_cluster_detail::source(false);
        assign_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM GPU clustered lights",15u);
        const auto sm=gpu_radix_detail::source(RadixPass::Scan,true),sg=gpu_radix_detail::source(RadixPass::Scan,false);
        scan_=gpu_query_detail::createKernel(d,sm.c_str(),sg.c_str(),"SPATIUM GPU cluster scan",1u);
        const auto am=gpu_radix_detail::source(RadixPass::Add,true),ag=gpu_radix_detail::source(RadixPass::Add,false);
        add_=gpu_query_detail::createKernel(d,am.c_str(),ag.c_str(),"SPATIUM GPU cluster scan add",1u);
        if(!assign_.valid()||!scan_.valid()||!add_.valid()){shutdown(d);return false;}
        return true;
    }
    // Encodes count, scan and fill (no completion). bounds must hold
    // buildClusterBounds(config); lights validClusterLight records.
    // False: nothing usable was written, fall back to the CPU binner.
    bool assign(gfx::Device& d,const GpuClusterLightBuffers& b,const ClusterGridConfig& c,uint32_t lightCount){
        if(owner_!=&d||!assign_.valid()||!scan_.valid()||!add_.valid()||!d.frameSerial()||
           !validClusterGridConfig(c)||!lightCount||lightCount>kClusterMaxLights)return false;
        const uint32_t clusters=c.clusters();
        const auto plan=planGpuClusterScan(clusters);
        if(!plan.valid)return false;
        const gfx::BufferHandle all[]={b.bounds,b.lights,b.scan,b.output};
        for(size_t i=0;i<4;++i)for(size_t j=0;j<i;++j)if(all[i]==all[j])return false;
        if(!gpu_query_detail::bufferFits(d,b.bounds,size_t(clusters)*sizeof(GpuBounds))||
           !gpu_query_detail::bufferFits(d,b.lights,size_t(lightCount)*sizeof(GpuClusterLight))||
           !gpu_query_detail::bufferFits(d,b.scan,size_t(plan.words)*4)||
           !gpu_query_detail::bufferFits(d,b.output,gpuClusterOutputBytes(clusters,c.capacity)))return false;
        GpuClusterParams p{};
        p.info={clusters,lightCount,c.capacity,0};
        if(!encode(d,assign_,{b.bounds,b.lights,b.scan,b.output},p,clusters))return false;
        gpu_radix_detail::Params sp{};
        for(uint32_t l=0;l<plan.levels;++l){
            sp.b={plan.offset[l],plan.length[l],l+1<plan.levels?plan.offset[l+1]:0xffffffffu,0};
            if(!encode(d,scan_,{b.scan},sp,(plan.length[l]+255u)/256u*64u))return false;
        }
        for(uint32_t l=plan.levels-1;l-->0;){
            sp.b={plan.offset[l],plan.length[l],plan.offset[l+1],0};
            if(!encode(d,add_,{b.scan},sp,plan.length[l]))return false;
        }
        p.info[3]=1;
        return encode(d,assign_,{b.bounds,b.lights,b.scan,b.output},p,clusters);
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto* k:{&assign_,&scan_,&add_}){if(k->valid())d.destroyCompute(*k);*k={};}
        owner_=nullptr;
    }
};

} // namespace aiverse::spatial
