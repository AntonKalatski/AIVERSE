#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuMortonBvhTypes.h"
#include "MortonKeyMergeShader.h"
#include "GpuWideBvhQuery.h"
#include "GpuRadixSort.h"

namespace aiverse::spatial {
namespace gpu_morton_detail {
enum class Pass : uint32_t { Keys,Merge,Scatter,Leaves,Roots,Count };
inline constexpr char kMath[]=R"S(
WideNode emptyNode(){
    WideNode n;n.bounds.lo=vec4(0.0f);n.bounds.hi=vec4(0.0f);n.info=uvec4(0u);
    return n;
}
WideNode mergeNode(WideNode n,WideNode child,bool first){
    n.info.w|=child.info.w;
    n.bounds.lo=first?child.bounds.lo:min(n.bounds.lo,child.bounds.lo);
    n.bounds.hi=first?child.bounds.hi:max(n.bounds.hi,child.bounds.hi);
    return n;
}
uint rootNodes(uint n){
    if(n==1u)return 1u;
    if(n<=8u)return 1u+n;
    return 1u+n+(n+7u)/8u-(n%8u==1u?1u:0u);
}
)S";
inline constexpr const char* kBodies[]={
R"S(
 if(i>=p.info.x)return;
 Bounds b=source[i];
 uint key=0xffffffffu;
 if(validBounds(b)){
    vec3 center=b.lo.xyz*0.5f+b.hi.xyz*0.5f;
    vec3 extent=max(p.hi.xyz-p.lo.xyz,vec3(1e-12f));
    uvec3 q=uvec3(clamp((center-p.lo.xyz)/extent,vec3(0.0f),vec3(1.0f))*1023.0f);
    key=spreadMorton(q.x)|(spreadMorton(q.y)<<1u)|(spreadMorton(q.z)<<2u);
 }
 outputKeys[i]=uvec2(key,i);
)S",
R"S(
 if(i>=p.info.x)return;
 uint width=p.info.y;
 SPATIUM_MORTON_MERGE(i,p.info.x,width,inputKeys,outputKeys,0u,0u)
)S",
R"S(
 if(i>=p.info.x)return;
 uint j=inputKeys[i].y;
 GridEntry e;
 e.bounds.lo=vec4(1.0f);e.bounds.hi=vec4(0.0f);e.info=uvec4(j,0u,0u,0u);
 if(j<p.info.x)e.bounds=source[j];
 entries[i]=e;
)S",
R"S(
 if(i>=p.info.y)return;
 uint first=i*8u,count=min(8u,p.info.x-first);
 WideNode leaf=emptyNode();
 leaf.info=uvec4(first,count,0u,0u);
 for(uint j=0u;j<count;++j){
    GridEntry e=entries[first+j];
    WideNode child=emptyNode();
    if(validBounds(e.bounds)){
        child.bounds.lo=vec4(e.bounds.lo.xyz,0.0f);
        child.bounds.hi=vec4(e.bounds.hi.xyz,0.0f);
    }else child.info.w=1u;
    leaf=mergeNode(leaf,child,j==0u);
 }
 leaves[i]=leaf;
)S",
R"S(
 if(i>=p.info.z)return;
 uint first=i*64u,count=min(64u,p.info.y-first);
 uint start=p.info.z+i*73u,end=start+rootNodes(count);
 WideNode directory=emptyNode();
 directory.info=uvec4(start,0u,end,0u);
 nodes[i]=directory;
 if(count==1u){
    WideNode leaf=leaves[first];leaf.info.z=end;nodes[start]=leaf;return;
 }
 WideNode root=emptyNode();
 uint at=start+1u,groupSize=count<=8u?1u:8u;
 for(uint g=0u;g<count;g+=groupSize){
    uint n=min(groupSize,count-g),groupAt=at;
    if(n>1u)++at;
    WideNode parent=emptyNode();
    for(uint j=0u;j<n;++j){
        WideNode leaf=leaves[first+g+j];
        leaf.info.z=at+1u;
        nodes[at++]=leaf;
        parent=mergeNode(parent,leaf,j==0u);
    }
    if(n>1u){parent.info.z=at;nodes[groupAt]=parent;}
    root=mergeNode(root,parent,g==0u);
 }
 root.info.z=end;nodes[start]=root;
)S"
};
inline constexpr const char* kGlslBindings[]={
R"S(layout(std430,binding=0) readonly buffer A{Bounds source[];};
layout(std430,binding=1) writeonly buffer B{uvec2 outputKeys[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{uvec2 inputKeys[];};
layout(std430,binding=1) writeonly buffer B{uvec2 outputKeys[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{Bounds source[];};
layout(std430,binding=1) readonly buffer B{uvec2 inputKeys[];};
layout(std430,binding=2) writeonly buffer C{GridEntry entries[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{GridEntry entries[];};
layout(std430,binding=1) writeonly buffer B{WideNode leaves[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{WideNode leaves[];};
layout(std430,binding=1) writeonly buffer B{WideNode nodes[];};)S"
};
inline constexpr const char* kMslBindings[]={
"device const Bounds* source [[buffer(0)]],device uint2* outputKeys [[buffer(1)]],",
"device const uint2* inputKeys [[buffer(0)]],device uint2* outputKeys [[buffer(1)]],",
"device const Bounds* source [[buffer(0)]],device const uint2* inputKeys [[buffer(1)]],device GridEntry* entries [[buffer(2)]],",
"device const GridEntry* entries [[buffer(0)]],device WideNode* leaves [[buffer(1)]],",
"device const WideNode* leaves [[buffer(0)]],device WideNode* nodes [[buffer(1)]],"
};
inline constexpr char kTypes[]=R"S(
struct Bounds { vec4 lo,hi; };
struct Params { vec4 lo,hi; vec4 planes[6]; uvec4 info; };
struct BuildParams { vec4 lo,hi; uvec4 info; };
struct GridEntry { Bounds bounds; uvec4 info; };
struct WideNode { Bounds bounds; uvec4 info; };
)S";
inline std::string source(Pass pass,bool metal){
    const auto n=uint32_t(pass);
    std::string s=metal?AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
#define uvec3 uint3
#define uvec4 uint4
#define floatBitsToUint as_type<uint>
)S"):R"S(#version 450
layout(local_size_x=64) in;
)S";
    s+=kTypes;s+=gpu_query_detail::kPredicate;s+=kMortonKeyMergeShader;s+=kMath;
    if(metal){
        s+="\nkernel void cs_main(";s+=kMslBindings[n];
        s+="constant BuildParams& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s+="\n";s+=kGlslBindings[n];
        s+="\nlayout(std140,binding=8) uniform BuildUniforms{BuildParams p;};\nvoid main(){uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=kBodies[n];s+="\n}";return s;
}
struct alignas(16) BuildParams {
    GpuBounds domain{};
    std::array<uint32_t,4> info{};
};
static_assert(sizeof(BuildParams)==48);
} // namespace gpu_morton_detail

// Borrowed buffers. Build/refit output uses the existing wide traversal ABI.
// The owner must pin every source/scratch/output handle through completion
// and preserve the sorted key buffer for topology-stable refits.
struct GpuMortonBuffers {
    gfx::BufferHandle source{},keysA{},keysB{},leaves{},entries{},nodes{};
    // Optional: gpuRadixScratchBytes(count) bytes. When set, keys are sorted
    // by the stable GPU radix sort (8 linear passes) instead of the
    // log2(n)-pass merge sort. Same (key, ordinal) order either way.
    gfx::BufferHandle radixScratch{};
};
struct GpuMortonPermutation {
    const gfx::Device* device=nullptr;
    gfx::BufferHandle keys{};
    uint32_t count=0;
    uint64_t topologyRevision=0;
    bool valid()const{return device&&keys.valid()&&count&&topologyRevision;}
};

class GpuMortonBvhBuilder {
    using Pass=gpu_morton_detail::Pass;
    std::array<gfx::ComputeHandle,size_t(Pass::Count)> kernels_{};
    gfx::Device* owner_=nullptr;
    GpuRadixSort radix_;
    bool radixReady_=false;
    bool encode(gfx::Device& d,Pass pass,gfx::BufferHandle a,gfx::BufferHandle b,
                gfx::BufferHandle c,const gpu_morton_detail::BuildParams& p,uint32_t threads){
        if(!d.beginCompute(kernels_[size_t(pass)]))return false;
        d.setComputeBuffer(0,a);d.setComputeBuffer(1,b);
        if(pass==Pass::Scatter)d.setComputeBuffer(2,c);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
    bool admit(gfx::Device& d,const GpuMortonBuffers& b,const MortonBvhPlan& p)const{
        if(owner_!=&d||!supported(d)||!d.frameSerial()||!p.valid||!p.entries)return false;
        for(auto kernel:kernels_)if(!kernel.valid())return false;
        const gfx::BufferHandle handles[]={b.source,b.keysA,b.keysB,b.leaves,b.entries,b.nodes};
        const size_t sizes[]={size_t(p.entries)*sizeof(GpuBounds),size_t(p.entries)*sizeof(MortonKey),
            size_t(p.entries)*sizeof(MortonKey),size_t(p.leaves)*sizeof(GpuWideNode),
            size_t(p.entries)*sizeof(GpuGridEntry),size_t(p.nodes)*sizeof(GpuWideNode)};
        for(size_t i=0;i<6;++i){
            if(!gpu_query_detail::bufferFits(d,handles[i],sizes[i]))return false;
            for(size_t j=0;j<i;++j)if(handles[i]==handles[j])return false;
        }
        return true;
    }
    bool materialize(gfx::Device& d,const GpuMortonBuffers& b,const MortonBvhPlan& plan,
                     gfx::BufferHandle keys){
        gpu_morton_detail::BuildParams p{};
        p.info={plan.entries,plan.leaves,plan.roots,plan.nodes};
        return encode(d,Pass::Scatter,b.source,keys,b.entries,p,plan.entries)&&
               encode(d,Pass::Leaves,b.entries,b.leaves,{},p,plan.leaves)&&
               encode(d,Pass::Roots,b.leaves,b.nodes,{},p,plan.roots);
    }
public:
    GpuMortonBvhBuilder()=default;
    GpuMortonBvhBuilder(const GpuMortonBvhBuilder&)=delete;
    GpuMortonBvhBuilder& operator=(const GpuMortonBvhBuilder&)=delete;
    static bool supported(const gfx::Device& d){return GpuFlatQuery::supported(d);}
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernels_.back().valid())return true;
        owner_=&d;
        for(size_t i=0;i<kernels_.size();++i){
            const auto pass=Pass(i);
            const auto m=gpu_morton_detail::source(pass,true),g=gpu_morton_detail::source(pass,false);
            kernels_[i]=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),
                "SPATIUM Morton BVH build",pass==Pass::Scatter?7u:3u);
            if(!kernels_[i].valid()){shutdown(d);return false;}
        }
        radixReady_=radix_.initialize(d);
        return true;
    }
    bool radixReady()const noexcept{return radixReady_;}
    // Domain affects sorting quality only. Exact leaf bounds determine hits.
    // False means no publication: partial encoding may already have occurred.
    // Budget is logical estimated work, not GPU cycles.
    bool build(gfx::Device& d,const GpuMortonBuffers& b,uint32_t count,
               const GpuBounds& domain,uint64_t topologyRevision,uint64_t workBudget,
               GpuMortonPermutation& out){
        out={};
        const auto plan=planMortonBvh(count);
        if(!validGpuBounds(domain)||!topologyRevision||plan.buildWork>workBudget||!admit(d,b,plan))return false;
        gpu_morton_detail::BuildParams p{};
        p.domain=domain;p.info={count,0,0,0};
        if(!encode(d,Pass::Keys,b.source,b.keysA,{},p,count))return false;
        auto input=b.keysA,output=b.keysB;
        if(b.radixScratch.valid()){
            for(auto h:{b.source,b.keysA,b.keysB,b.leaves,b.entries,b.nodes})if(h==b.radixScratch)return false;
            gfx::BufferHandle sorted{};
            if(!radixReady_||!radix_.sort(d,b.keysA,b.keysB,b.radixScratch,count,32,sorted))return false;
            input=sorted;
        }else for(uint32_t width=1;width<count;width*=2){
            p.info[1]=width;
            if(!encode(d,Pass::Merge,input,output,{},p,count))return false;
            std::swap(input,output);
        }
        if(!materialize(d,b,plan,input))return false;
        out={&d,input,count,topologyRevision};return true;
    }
    // Refit preserves original ordinal permutation, skips key generation
    // and sorting; source count/identity must be certified by the caller.
    bool refit(gfx::Device& d,const GpuMortonBuffers& b,uint32_t count,
               const GpuMortonPermutation& perm,uint64_t topologyRevision,uint64_t workBudget){
        const auto plan=planMortonBvh(count);
        if(!perm.valid()||perm.device!=&d||perm.count!=count||
           perm.topologyRevision!=topologyRevision||
           (perm.keys!=b.keysA&&perm.keys!=b.keysB)||
           plan.refitWork>workBudget||!admit(d,b,plan))return false;
        return materialize(d,b,plan,perm.keys);
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto& kernel:kernels_){if(kernel.valid())d.destroyCompute(kernel);kernel={};}
        radix_.shutdown(d);radixReady_=false;
        owner_=nullptr;
    }
};
} // namespace aiverse::spatial
