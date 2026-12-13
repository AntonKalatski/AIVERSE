#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuMortonMaintenanceTypes.h"
#include "GpuMortonBvhBuild.h"

namespace aiverse::spatial {
namespace gpu_morton_maintenance_detail {
enum class Pass : uint32_t { Inverse,Clear,Mark,Leaves,Ancestors,Compress,Count };
inline constexpr char kMath[]=R"S(
uint leafNode(uint leaf,uint leavesCount,uint rootsCount){
    uint r=leaf/64u,local=leaf%64u;
    uint count=min(64u,leavesCount-r*64u);
    uint start=rootsCount+r*73u;
    if(count==1u)return start;
    if(count<=8u)return start+1u+local;
    uint g=local/8u*8u;
    return start+1u+g+g/8u+(min(8u,count-g)>1u?1u:0u)+(local-g);
}
struct PackedNode {uvec4 a,b;};
PackedNode packWide(WideNode n,Bounds frame){
    PackedNode result;
    result.a=uvec4(0u);result.b=n.info;
    if(n.info.w!=0u)return result;
    if(!validBounds(frame)||!validBounds(n.bounds)){result.b.w=1u;return result;}
    for(uint a=0u;a<3u;++a){
        float lo=frame.lo[a],hi=frame.hi[a],extent=hi-lo;
        if(n.bounds.lo[a]<lo||n.bounds.hi[a]>hi){result.b.w=1u;return result;}
        uint low=0u,high=65535u;
        if(extent>1e-30f){
            float qlo=clamp((n.bounds.lo[a]-lo)/extent,0.0f,1.0f)*65535.0f;
            float qhi=clamp((n.bounds.hi[a]-lo)/extent,0.0f,1.0f)*65535.0f;
            low=uint(max(0.0f,floor(qlo)-2.0f));
            high=uint(min(65535.0f,ceil(qhi)+2.0f));
        }
        // Verify containment with half of decoder padding. The remaining
        // margin protects against different FMA/FTZ evaluation in traversal.
        float pad=(abs(lo)+abs(hi)+abs(extent))*1e-6f+5e-31f;
        float decodedLo=lo+extent*(float(low)*(1.0f/65535.0f))-pad;
        float decodedHi=lo+extent*(float(high)*(1.0f/65535.0f))+pad;
        if(!(decodedLo<=n.bounds.lo[a]&&decodedHi>=n.bounds.hi[a])){
            result.b.w=1u;return result;
        }
        result.a[a]=low|(high<<16u);
    }
    return result;
}
)S";
inline constexpr const char* kBodies[]={
R"S(
 if(i>=p.info.x)return;
 uint id=keys[i].y;
 if(id<p.info.x)inverse[id]=i;
)S",
R"S(
 if(i<=p.info.y)flags[i]=0u;
)S",
R"S(
 if(i>=p.info.w)return;
 uint id=dirty[i];
 if(id>=p.info.x){MARK_FLAG(0u);return;}
 uint pos=inverse[id];
 if(pos>=p.info.x){MARK_FLAG(0u);return;}
 if(entries[pos].info.x!=id){MARK_FLAG(0u);return;}
 MARK_FLAG(1u+pos/8u);
)S",
R"S(
 if(i>=p.info.y)return;
 if(flags[0]==0u&&flags[i+1u]==0u)return;
 uint first=i*8u,count=min(8u,p.info.x-first);
 uint at=leafNode(i,p.info.y,p.info.z);
 WideNode leaf=emptyNode();
 leaf.info=uvec4(first,count,at+1u,0u);
 for(uint j=0u;j<count;++j){
    GridEntry e=entries[first+j];
    e.bounds.lo=vec4(1.0f);e.bounds.hi=vec4(0.0f);
    if(e.info.x<p.info.x)e.bounds=source[e.info.x];
    entries[first+j]=e;
    WideNode child=emptyNode();
    if(validBounds(e.bounds)){
        child.bounds.lo=vec4(e.bounds.lo.xyz,0.0f);
        child.bounds.hi=vec4(e.bounds.hi.xyz,0.0f);
    }else child.info.w=1u;
    leaf=mergeNode(leaf,child,j==0u);
 }
 nodes[at]=leaf;
)S",
R"S(
 if(i>=p.info.z)return;
 uint first=i*64u,count=min(64u,p.info.y-first);
 bool forceAll=flags[0]!=0u,changed=forceAll;
 for(uint j=0u;j<count;++j)changed=changed||flags[first+j+1u]!=0u;
 if(!changed||count==1u)return;
 uint start=p.info.z+i*73u,end=start+rootNodes(count);
 WideNode root=emptyNode();
 uint groupSize=count<=8u?1u:8u;
 for(uint g=0u;g<count;g+=groupSize){
    uint n=min(groupSize,count-g),leafAt=leafNode(first+g,p.info.y,p.info.z);
    WideNode parent=emptyNode();
    if(n==1u)parent=nodes[leafAt];
    else{
        bool groupChanged=forceAll;
        for(uint j=0u;j<n;++j)groupChanged=groupChanged||flags[first+g+j+1u]!=0u;
        if(groupChanged){
            for(uint j=0u;j<n;++j)parent=mergeNode(parent,nodes[leafAt+j],j==0u);
            parent.info.z=leafAt+n;nodes[leafAt-1u]=parent;
        }else parent=nodes[leafAt-1u];
    }
    root=mergeNode(root,parent,g==0u);
 }
 root.info.z=end;nodes[start]=root;
)S",
R"S(
 if(i>=p.info.z)return;
 uint count=min(64u,p.info.y-i*64u);
 uint start=p.info.z+i*73u,end=start+rootNodes(count);
 Bounds frame=nodes[start].bounds;
 PackedNode directory;
 directory.a=uvec4(floatBitsToUint(frame.lo.x),floatBitsToUint(frame.lo.y),
                     floatBitsToUint(frame.lo.z),floatBitsToUint(frame.hi.x));
 directory.b=uvec4(floatBitsToUint(frame.hi.y),floatBitsToUint(frame.hi.z),start,end);
 packedNodes[i]=directory;
 for(uint at=start;at<end;++at)packedNodes[at]=packWide(nodes[at],frame);
)S"
};
inline constexpr const char* kGlslBindings[]={
R"S(layout(std430,binding=0) readonly buffer A{uvec2 keys[];};
layout(std430,binding=1) writeonly buffer B{uint inverse[];};)S",
R"S(layout(std430,binding=0) writeonly buffer A{uint flags[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{uint dirty[];};
layout(std430,binding=1) readonly buffer B{uint inverse[];};
layout(std430,binding=2) readonly buffer C{GridEntry entries[];};
layout(std430,binding=3) buffer D{uint flags[];};
#define MARK_FLAG(n) atomicOr(flags[n],1u)
)S",
R"S(layout(std430,binding=0) readonly buffer A{uint flags[];};
layout(std430,binding=1) readonly buffer B{Bounds source[];};
layout(std430,binding=2) buffer C{GridEntry entries[];};
layout(std430,binding=3) buffer D{WideNode nodes[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{uint flags[];};
layout(std430,binding=1) buffer B{WideNode nodes[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{WideNode nodes[];};
layout(std430,binding=1) writeonly buffer B{PackedNode packedNodes[];};)S"
};
inline constexpr const char* kMslBindings[]={
"device const uint2* keys [[buffer(0)]],device uint* inverse [[buffer(1)]],",
"device uint* flags [[buffer(0)]],",
"device const uint* dirty [[buffer(0)]],device const uint* inverse [[buffer(1)]],device const GridEntry* entries [[buffer(2)]],device atomic_uint* flags [[buffer(3)]],",
"device const uint* flags [[buffer(0)]],device const Bounds* source [[buffer(1)]],device GridEntry* entries [[buffer(2)]],device WideNode* nodes [[buffer(3)]],",
"device const uint* flags [[buffer(0)]],device WideNode* nodes [[buffer(1)]],",
"device const WideNode* nodes [[buffer(0)]],device PackedNode* packedNodes [[buffer(1)]],"
};
inline constexpr uint32_t kMasks[]={3,1,15,15,3,3};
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
#define MARK_FLAG(n) atomic_fetch_or_explicit(flags+(n),1u,memory_order_relaxed)
)S"):R"S(#version 450
layout(local_size_x=64) in;
)S";
    s+=gpu_morton_detail::kTypes;s+=gpu_query_detail::kPredicate;
    s+=gpu_morton_detail::kMath;s+=kMath;
    if(metal){
        s+="\nkernel void cs_main(";s+=kMslBindings[n];
        s+="constant BuildParams& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s+="\n";s+=kGlslBindings[n];
        s+="\nlayout(std140,binding=8) uniform BuildUniforms{BuildParams p;};\nvoid main(){uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=kBodies[n];s+="\n}";return s;
}
} // namespace gpu_morton_maintenance_detail

// Trusted receipt from a built Morton snapshot. Caller retains the original
// permutation and all buffers, and must invalidate receipt on topology
// change, buffer reuse or destruction. Exclusive write lease is mandatory.
struct GpuMortonDirtyBinding {
    GpuMortonPermutation permutation{};
    gfx::BufferHandle inverse{},entries{},nodes{};
    bool valid()const{return permutation.valid()&&inverse.valid()&&entries.valid()&&nodes.valid();}
};
struct GpuMortonDirtyBuffers {
    gfx::BufferHandle source{},dirtyOrdinals{},flags{};
};

class GpuMortonMaintenance {
    using Pass=gpu_morton_maintenance_detail::Pass;
    std::array<gfx::ComputeHandle,size_t(Pass::Count)> kernels_{};
    gfx::Device* owner_=nullptr;
    bool ready(gfx::Device& d)const{
        return owner_==&d&&kernels_.back().valid()&&supported(d)&&d.frameSerial();
    }
    static bool distinctFits(gfx::Device& d,std::span<const gfx::BufferHandle> h,
                             std::span<const size_t> bytes){
        for(size_t i=0;i<h.size();++i){
            if(!gpu_query_detail::bufferFits(d,h[i],bytes[i]))return false;
            for(size_t j=0;j<i;++j)if(h[i]==h[j])return false;
        }
        return true;
    }
    bool encode(gfx::Device& d,Pass pass,std::span<const gfx::BufferHandle> h,
                const MortonBvhPlan& plan,uint32_t dirty,uint32_t threads){
        if(!d.beginCompute(kernels_[size_t(pass)]))return false;
        for(size_t i=0;i<h.size();++i)d.setComputeBuffer(int(i),h[i]);
        gpu_morton_detail::BuildParams p{};
        p.info={plan.entries,plan.leaves,plan.roots,dirty};
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
public:
    GpuMortonMaintenance()=default;
    GpuMortonMaintenance(const GpuMortonMaintenance&)=delete;
    GpuMortonMaintenance& operator=(const GpuMortonMaintenance&)=delete;
    static bool supported(const gfx::Device& d){return GpuGridQuery::supported(d);}
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernels_.back().valid())return true;
        owner_=&d;
        for(size_t i=0;i<kernels_.size();++i){
            const auto pass=Pass(i);
            const auto m=gpu_morton_maintenance_detail::source(pass,true);
            const auto g=gpu_morton_maintenance_detail::source(pass,false);
            kernels_[i]=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),
                "SPATIUM Morton maintenance",gpu_morton_maintenance_detail::kMasks[i]);
            if(!kernels_[i].valid()){shutdown(d);return false;}
        }
        return true;
    }
    bool prepare(gfx::Device& d,const GpuMortonBuffers& built,
                 const GpuMortonPermutation& perm,gfx::BufferHandle inverse,
                 GpuMortonDirtyBinding& out){
        out={};
        const auto p=planMortonBvh(perm.count);
        if(!ready(d)||!perm.valid()||perm.device!=&d||!p.valid||
           (perm.keys!=built.keysA&&perm.keys!=built.keysB))return false;
        const gfx::BufferHandle h[]={perm.keys,inverse,built.entries,built.nodes};
        const size_t bytes[]={size_t(p.entries)*8,size_t(p.entries)*4,
                              size_t(p.entries)*48,size_t(p.nodes)*48};
        if(!distinctFits(d,h,bytes))return false;
        // The inverse write must not overwrite any live build allocation.
        if(inverse==built.source||inverse==built.keysA||inverse==built.keysB||inverse==built.leaves)return false;
        if(!encode(d,Pass::Inverse,std::span(h).first(2),p,0,p.entries))return false;
        out={perm,inverse,built.entries,built.nodes};return true;
    }
    // Dirty ordinal list is complete for this source revision; duplicates
    // are safe. Invalid ordinals or an inconsistent inverse force a full
    // leaf refresh. All writes are exclusive and ordered in the same RHI
    // queue. On a partial encode failure, invalidate this snapshot.
    bool refit(gfx::Device& d,const GpuMortonDirtyBinding& binding,
               const GpuMortonDirtyBuffers& b,uint32_t dirtyCount,
               uint64_t topologyRevision,uint64_t workBudget){
        const auto p=planMortonBvh(binding.permutation.count);
        if(!ready(d)||!binding.valid()||binding.permutation.device!=&d||!p.valid||
           binding.permutation.topologyRevision!=topologyRevision||dirtyCount>p.entries)return false;
        if(!dirtyCount)return true;
        const auto cost=planMortonMaintenance(p,dirtyCount);
        if(cost.work>workBudget)return false;
        const gfx::BufferHandle h[]={b.source,b.dirtyOrdinals,b.flags,binding.inverse,
            binding.entries,binding.nodes,binding.permutation.keys};
        const size_t bytes[]={size_t(p.entries)*32,size_t(dirtyCount)*4,size_t(cost.flagBytes),
            size_t(cost.inverseBytes),size_t(p.entries)*48,size_t(p.nodes)*48,size_t(p.entries)*8};
        if(!distinctFits(d,h,bytes))return false;
        const gfx::BufferHandle clear[]={b.flags};
        const gfx::BufferHandle mark[]={b.dirtyOrdinals,binding.inverse,binding.entries,b.flags};
        const gfx::BufferHandle leaves[]={b.flags,b.source,binding.entries,binding.nodes};
        const gfx::BufferHandle ancestors[]={b.flags,binding.nodes};
        return encode(d,Pass::Clear,clear,p,dirtyCount,p.leaves+1)&&
               encode(d,Pass::Mark,mark,p,dirtyCount,dirtyCount)&&
               encode(d,Pass::Leaves,leaves,p,dirtyCount,p.leaves)&&
               encode(d,Pass::Ancestors,ancestors,p,dirtyCount,p.roots);
    }
    // Compress the trusted Morton topology. Only node records change; the
    // original exact entry buffer is reused by GpuQuantizedBvhQuery.
    bool compress(gfx::Device& d,const GpuMortonDirtyBinding& binding,
                  gfx::BufferHandle output,uint64_t topologyRevision,uint64_t workBudget){
        const auto p=planMortonBvh(binding.permutation.count);
        if(!ready(d)||!binding.valid()||binding.permutation.device!=&d||!p.valid||
           binding.permutation.topologyRevision!=topologyRevision||p.nodes>workBudget||
           output==binding.entries||output==binding.inverse||output==binding.permutation.keys)return false;
        const gfx::BufferHandle h[]={binding.nodes,output};
        const size_t bytes[]={size_t(p.nodes)*sizeof(GpuWideNode),size_t(p.nodes)*sizeof(GpuQuantizedNode)};
        if(!distinctFits(d,h,bytes))return false;
        return encode(d,Pass::Compress,h,p,0,p.roots);
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto& kernel:kernels_){if(kernel.valid())d.destroyCompute(kernel);kernel={};}
        owner_=nullptr;
    }
};
} // namespace aiverse::spatial
