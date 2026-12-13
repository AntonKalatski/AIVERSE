#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuPlocTypes.h"
#include "GpuRadixSort.h"
#include "GpuWideBvhQuery.h"

namespace aiverse::spatial {

// SPATIUM stage 44: GPU PLOC build and refit (RHI compute: Metal, Vulkan,
// GLES 3.1). Morton keys (no division, see GpuPlocTypes.h) are sorted by the
// stable GpuRadixSort, then a fixed number of encoded PLOC iterations run
// over all clusters (threads beyond the live cluster count exit early):
//   Nearest  - best neighbour within kPlocRadius by integer merged-area cost
//              (ties: plocPairTie)
//   Flags    - keep flag per cluster (mutual pair: only the lower survives)
//   Scan     - exclusive prefix sum (GpuRadixSort's scan kernels)
//   Merge    - mutual pairs create node base+(j-scan[j]); order-preserving
//              compaction to the other cluster array
//   State    - one thread: live clusters, next node id, iteration id range
// A one-thread Finish pass merges any clusters left after the encoded
// iterations pairwise, so the result is always one root. Flatten converts
// the binary tree to the GpuWideNode forest ABI (GpuPlocWide). Everything
// is value-identical to buildPlocCpu / flattenPlocCpu / refitPlocCpu.
struct alignas(16) GpuPlocCounts {
    uint32_t clusters=0,allocated=0,wideNodes=0,roots=0;
};
static_assert(sizeof(GpuPlocCounts)==16);
struct GpuPlocPlan {
    uint32_t entries=0,nodes=0,iterations=0,directoryCapacity=0,wideCapacity=0;
    uint32_t scanLevels=0;
    std::array<uint32_t,kRadixMaxLevels> scanOffset{},scanLength{};
    // Work buffer (uint words): [0,region) scan levels / radix scratch,
    // nearest[n], clusters A[n], clusters B[n], state (GpuPlocCounts, then
    // one {first,end,0,0} id range per iteration and one for Finish).
    uint32_t nearestOffset=0,clusterA=0,clusterB=0,stateOffset=0,workWords=0;
    uint64_t workBytes=0,nodeBytes=0,wideBytes=0,entryBytes=0,keyBytes=0,sourceBytes=0;
    uint64_t buildWork=0,refitWork=0;
    size_t countsOffset()const{return size_t(stateOffset)*4;}
    bool valid=false;
};
inline GpuPlocPlan planGpuPloc(uint32_t count,uint32_t iterations=0){
    GpuPlocPlan p{};
    if(!count||count>kPlocMaxEntries)return p;
    if(!iterations)iterations=plocDefaultIterations(count);
    if(iterations>4096)return p;
    p.entries=count;p.nodes=2*count-1;p.iterations=iterations;
    p.directoryCapacity=plocDirectoryCapacity(count);
    p.wideCapacity=p.directoryCapacity+p.nodes;
    uint64_t length=count,offset=0;
    for(;;){
        if(p.scanLevels==kRadixMaxLevels)return GpuPlocPlan{};
        p.scanOffset[p.scanLevels]=uint32_t(offset);p.scanLength[p.scanLevels]=uint32_t(length);++p.scanLevels;
        offset+=length;
        if(length<=kRadixPairsPerGroup)break;
        length=(length+kRadixPairsPerGroup-1)/kRadixPairsPerGroup;
    }
    const uint64_t region=std::max<uint64_t>(offset,planGpuRadixSort(count).scratchWords);
    const uint64_t words=region+3ull*count+4ull+4ull*(iterations+1ull);
    if(words>UINT32_MAX/4)return GpuPlocPlan{};
    p.nearestOffset=uint32_t(region);p.clusterA=p.nearestOffset+count;p.clusterB=p.clusterA+count;
    p.stateOffset=p.clusterB+count;p.workWords=uint32_t(words);
    p.workBytes=words*4;p.nodeBytes=uint64_t(p.nodes)*sizeof(GpuPlocNode);
    p.wideBytes=uint64_t(p.wideCapacity)*sizeof(GpuWideNode);
    p.entryBytes=uint64_t(count)*sizeof(GpuGridEntry);
    p.keyBytes=uint64_t(count)*sizeof(MortonKey);p.sourceBytes=uint64_t(count)*sizeof(GpuBounds);
    // Logical estimate (not GPU cycles): radix 8 passes, per iteration
    // 2*radius cost evaluations plus flags/scan/merge, flatten walk-ups.
    p.refitWork=uint64_t(count)+uint64_t(iterations+1)*count+uint64_t(p.nodes)*24;
    p.buildWork=p.refitWork+uint64_t(count)*(2+8*3)+uint64_t(iterations)*count*(2*kPlocRadius+6);
    p.valid=true;
    return p;
}

namespace gpu_ploc_detail {
enum class Pass:uint32_t{Keys,Init,Nearest,Flags,Merge,State,Finish,Flatten,RefitLeaves,RefitRange,Count};
inline constexpr char kTypes[]=R"S(
struct Bounds { vec4 lo,hi; };
struct PlocNode { Bounds bounds; uvec4 link; uvec4 cost; uvec4 size; };
struct WideNode { Bounds bounds; uvec4 info; };
struct GridEntry { Bounds bounds; uvec4 info; };
struct PlocParams { vec4 lo; vec4 keyScale; vec4 costScale; uvec4 info; uvec4 off; };
)S";
// info = (entries, directory capacity, iteration/range index, parity|mode)
// off  = (nearest, clusters A, clusters B, state) word offsets.
inline constexpr char kMath[]=R"S(
float ftz(float x){return abs(x)<1.17549435e-38f?0.0f:x;}
bool validBox(Bounds b){
    for(uint k=0u;k<3u;++k)
        if((floatBitsToUint(b.lo[k])&0x7fffffffu)>0x7f7fffffu ||
           (floatBitsToUint(b.hi[k])&0x7fffffffu)>0x7f7fffffu ||
           !(abs(b.lo[k])<=1e15f && abs(b.hi[k])<=1e15f && b.lo[k]<=b.hi[k]))
            return false;
    return true;
}
uint spreadBits(uint x){
    x&=1023u;
    x=(x|(x<<16u))&0x030000ffu;
    x=(x|(x<<8u))&0x0300f00fu;
    x=(x|(x<<4u))&0x030c30c3u;
    return (x|(x<<2u))&0x09249249u;
}
float frameCoord(float v,float lo,float s){return ftz(ftz(ftz(v)-lo)*s);}
uint keyAxis(Bounds b,uint a,float lo,float s){
    float c=ftz(ftz(ftz(b.lo[a])+ftz(b.hi[a]))*0.5f);
    return uint(clamp(frameCoord(c,lo,s),0.0f,1023.0f));
}
uint packCost(Bounds b,uint a,float lo,float s){
    uint l=uint(clamp(floor(frameCoord(b.lo[a],lo,s)),0.0f,32767.0f));
    uint h=uint(clamp(ceil(frameCoord(b.hi[a],lo,s)),0.0f,32767.0f));
    return l|(h<<16u);
}
uint pairCost(uvec4 a,uvec4 b){
    uint e0=max(a.x>>16u,b.x>>16u)-min(a.x&65535u,b.x&65535u);
    uint e1=max(a.y>>16u,b.y>>16u)-min(a.y&65535u,b.y&65535u);
    uint e2=max(a.z>>16u,b.z>>16u)-min(a.z&65535u,b.z&65535u);
    return e0*e1+e1*e2+e2*e0;
}
float contentLo(PlocNode n,uint k){return (n.link.w&3u)==3u?1e30f:n.bounds.lo[k];}
float contentHi(PlocNode n,uint k){return (n.link.w&3u)==3u?-1e30f:n.bounds.hi[k];}
Bounds unionBox(PlocNode a,PlocNode b){
    Bounds u;u.lo=vec4(0.0f);u.hi=vec4(0.0f);
    for(uint k=0u;k<3u;++k){
        u.lo[k]=min(contentLo(a,k),contentLo(b,k));
        u.hi[k]=max(contentHi(a,k),contentHi(b,k));
    }
    return u;
}
PlocNode makeParent(PlocNode a,PlocNode b,uint ia,uint ib){
    PlocNode n;
    n.bounds=unionBox(a,b);
    n.link=uvec4(ia,ib,0xffffffffu,(a.link.w|b.link.w)&1u);
    n.cost=uvec4(0u);
    for(uint k=0u;k<3u;++k)
        n.cost[k]=min(a.cost[k]&65535u,b.cost[k]&65535u)|(max(a.cost[k]>>16u,b.cost[k]>>16u)<<16u);
    n.cost.w=a.cost.w+b.cost.w;
    uint s=n.cost.w<=8u?1u:1u+a.size.x+b.size.x;
    n.size=uvec4(s,s<=127u?s:a.size.y+b.size.y,s<=127u?1u:a.size.z+b.size.z,0u);
    return n;
}
PlocNode refitNode(PlocNode x,PlocNode a,PlocNode b){
    x.bounds=unionBox(a,b);
    x.link.w=(a.link.w|b.link.w)&1u;
    return x;
}
)S";
inline constexpr const char* kBodies[]={
// Keys
R"S(
 if(i>=p.info.x)return;
 Bounds b=source[i];
 uint key=0xffffffffu;
 if(validBox(b))
    key=spreadBits(keyAxis(b,0u,p.lo.x,p.keyScale.x))|(spreadBits(keyAxis(b,1u,p.lo.y,p.keyScale.y))<<1u)|
        (spreadBits(keyAxis(b,2u,p.lo.z,p.keyScale.z))<<2u);
 keys[i]=uvec2(key,i);
)S",
// Init
R"S(
 uint n=p.info.x;
 if(i>=n)return;
 uint j=keys[i].y;
 if(j>=n)j=i;
 Bounds b=source[j];
 bool ok=validBox(b);
 PlocNode leaf;
 leaf.bounds=b;
 leaf.link=uvec4(j,0xffffffffu,0xffffffffu,ok?2u:3u);
 if(ok)leaf.cost=uvec4(packCost(b,0u,p.lo.x,p.costScale.x),packCost(b,1u,p.lo.y,p.costScale.y),
                       packCost(b,2u,p.lo.z,p.costScale.z),1u);
 else leaf.cost=uvec4(2147418112u,2147418112u,2147418112u,1u);
 leaf.size=uvec4(1u,1u,1u,0u);
 nodes[i]=leaf;
 work[p.off.y+i]=i;
 if(i==0u){work[p.off.w]=n;work[p.off.w+1u]=n;work[p.off.w+2u]=0u;work[p.off.w+3u]=0u;}
)S",
// Nearest
R"S(
 uint m=work[p.off.w];
 if(i>=m)return;
 uint cin=p.info.w==0u?p.off.y:p.off.z;
 uvec4 ci=nodes[work[cin+i]].cost;
 uint lo=i>8u?i-8u:0u,hi=min(m-1u,i+8u),best=0xffffffffu,bestTie=0xffffffffu,pick=i;
 for(uint j=lo;j<=hi;++j){
    if(j==i)continue;
    uint c=pairCost(ci,nodes[work[cin+j]].cost);
    uint pl=min(i,j),tie=((max(i,j)-pl)<<22u)|((pl&1u)<<21u)|pl;
    if(c<best||(c==best&&tie<bestTie)){best=c;bestTie=tie;pick=j;}
 }
 work[p.off.x+i]=pick;
)S",
// Flags
R"S(
 if(i>=p.info.x)return;
 uint m=work[p.off.w],keep=0u;
 if(i<m){
    uint j=work[p.off.x+i];
    bool mutual=j!=i&&work[p.off.x+j]==i;
    keep=(mutual&&i>j)?0u:1u;
 }
 work[i]=keep;
)S",
// Merge
R"S(
 uint m=work[p.off.w];
 if(i>=m)return;
 uint cin=p.info.w==0u?p.off.y:p.off.z,cout=p.info.w==0u?p.off.z:p.off.y;
 uint j=work[p.off.x+i];
 bool mutual=j!=i&&work[p.off.x+j]==i;
 if(mutual&&i>j)return;
 uint pos=work[i],a=work[cin+i];
 if(!mutual){work[cout+pos]=a;return;}
 uint b=work[cin+j];
 uint id=work[p.off.w+1u]+(j-work[j]);
 nodes[id]=makeParent(nodes[a],nodes[b],a,b);
 nodes[a].link.z=id;
 nodes[b].link.z=id;
 work[cout+pos]=id;
)S",
// State (one thread)
R"S(
 if(i!=0u)return;
 uint st=p.off.w,m=work[st],base=work[st+1u],merged=0u;
 if(m>1u){
    uint last=m-1u,j=work[p.off.x+last];
    bool mutual=j!=last&&work[p.off.x+j]==last;
    uint survivors=work[last]+((mutual&&last>j)?0u:1u);
    merged=m-survivors;
    work[st]=survivors;work[st+1u]=base+merged;
 }
 work[st+4u+4u*p.info.z]=base;work[st+5u+4u*p.info.z]=base+merged;
)S",
// Finish (one thread)
R"S(
 if(i!=0u)return;
 uint st=p.off.w,m=work[st],next=work[st+1u],start=next;
 uint c=p.info.w==0u?p.off.y:p.off.z;
 for(uint r=0u;r<32u&&m>1u;++r){
    for(uint k=0u;k+1u<m;k+=2u){
        uint a=work[c+k],b=work[c+k+1u];
        nodes[next]=makeParent(nodes[a],nodes[b],a,b);
        nodes[a].link.z=next;nodes[b].link.z=next;
        work[c+k/2u]=next;++next;
    }
    if((m&1u)!=0u)work[c+m/2u]=work[c+m-1u];
    m=(m+1u)/2u;
 }
 work[st]=m;work[st+1u]=next;
 work[st+4u+4u*p.info.z]=start;work[st+5u+4u*p.info.z]=next;
)S",
// Flatten
R"S(
 uint n=p.info.x,total=2u*n-1u,cap=p.info.y;
 if(i>=total)return;
 uint root=n<=1u?0u:2u*n-2u;
 uvec4 rs=nodes[root].size;
 if(i<cap&&i>=rs.z){
    WideNode z;z.bounds.lo=vec4(0.0f);z.bounds.hi=vec4(0.0f);z.info=uvec4(0u);wide[i]=z;
 }
 if(i==root){work[p.off.w+2u]=cap+rs.y;work[p.off.w+3u]=rs.z;}
 PlocNode x=nodes[i];
 bool isRoot=i==root;
 bool emitted=x.size.x<=127u&&(isRoot||nodes[x.link.z].cost.w>8u);
 if(i>=n&&!emitted)return;
 uint off=0u,eoff=0u,roff=0u,c=i;
 for(uint g=0u;g<total&&c!=root;++g){
    uint par=nodes[c].link.z;
    if(par>=total)break;
    uvec4 pl=nodes[par].link;
    if(c==pl.y){
        uint l=pl.x;
        eoff+=nodes[l].cost.w;off+=nodes[l].size.y;roff+=nodes[l].size.z;
    }
    if(nodes[par].size.x<=127u)++off;
    c=par;
 }
 if(i<n){GridEntry e;e.bounds=x.bounds;e.info=uvec4(x.link.x,0u,0u,0u);entries[eoff]=e;}
 if(!emitted)return;
 uint pos=cap+off,flag=x.link.w&1u;
 WideNode w;w.bounds=x.bounds;
 if(x.cost.w<=8u)w.info=uvec4(eoff,x.cost.w,pos+1u,flag);
 else w.info=uvec4(0u,0u,pos+x.size.x,flag);
 wide[pos]=w;
 if(isRoot||nodes[x.link.z].size.x>127u){
    WideNode d;d.bounds.lo=vec4(0.0f);d.bounds.hi=vec4(0.0f);d.info=uvec4(pos,0u,pos+x.size.x,0u);wide[roff]=d;
 }
)S",
// RefitLeaves
R"S(
 if(i>=p.info.x)return;
 uint j=nodes[i].link.x;
 if(j>=p.info.x)return;
 Bounds b=source[j];
 nodes[i].bounds=b;
 nodes[i].link.w=validBox(b)?2u:3u;
)S",
// RefitRange: range p.info.z; p.info.w!=0 -> sequential (Finish range)
R"S(
 uint st=p.off.w,first=work[st+4u+4u*p.info.z],end=work[st+5u+4u*p.info.z];
 uint total=2u*p.info.x-1u;
 if(end>total)return;
 if(p.info.w!=0u){
    if(i!=0u)return;
    for(uint id=first;id<end;++id){
        PlocNode x=nodes[id];
        nodes[id]=refitNode(x,nodes[x.link.x],nodes[x.link.y]);
    }
    return;
 }
 uint id=first+i;
 if(id>=end)return;
 PlocNode x=nodes[id];
 nodes[id]=refitNode(x,nodes[x.link.x],nodes[x.link.y]);
)S"
};
inline constexpr const char* kGlslBindings[]={
R"S(layout(std430,binding=0) readonly buffer A{Bounds source[];};
layout(std430,binding=1) writeonly buffer B{uvec2 keys[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{Bounds source[];};
layout(std430,binding=1) readonly buffer B{uvec2 keys[];};
layout(std430,binding=2) writeonly buffer C{PlocNode nodes[];};
layout(std430,binding=3) buffer D{uint work[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{PlocNode nodes[];};
layout(std430,binding=1) buffer B{uint work[];};)S",
R"S(layout(std430,binding=0) buffer A{uint work[];};)S",
R"S(layout(std430,binding=0) buffer A{PlocNode nodes[];};
layout(std430,binding=1) buffer B{uint work[];};)S",
R"S(layout(std430,binding=0) buffer A{uint work[];};)S",
R"S(layout(std430,binding=0) buffer A{PlocNode nodes[];};
layout(std430,binding=1) buffer B{uint work[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{PlocNode nodes[];};
layout(std430,binding=1) writeonly buffer B{WideNode wide[];};
layout(std430,binding=2) writeonly buffer C{GridEntry entries[];};
layout(std430,binding=3) buffer D{uint work[];};)S",
R"S(layout(std430,binding=0) readonly buffer A{Bounds source[];};
layout(std430,binding=1) buffer B{PlocNode nodes[];};)S",
R"S(layout(std430,binding=0) buffer A{PlocNode nodes[];};
layout(std430,binding=1) readonly buffer B{uint work[];};)S"
};
inline constexpr const char* kMslBindings[]={
"device const Bounds* source [[buffer(0)]],device uint2* keys [[buffer(1)]],",
"device const Bounds* source [[buffer(0)]],device const uint2* keys [[buffer(1)]],device PlocNode* nodes [[buffer(2)]],device uint* work [[buffer(3)]],",
"device const PlocNode* nodes [[buffer(0)]],device uint* work [[buffer(1)]],",
"device uint* work [[buffer(0)]],",
"device PlocNode* nodes [[buffer(0)]],device uint* work [[buffer(1)]],",
"device uint* work [[buffer(0)]],",
"device PlocNode* nodes [[buffer(0)]],device uint* work [[buffer(1)]],",
"device const PlocNode* nodes [[buffer(0)]],device WideNode* wide [[buffer(1)]],device GridEntry* entries [[buffer(2)]],device uint* work [[buffer(3)]],",
"device const Bounds* source [[buffer(0)]],device PlocNode* nodes [[buffer(1)]],",
"device PlocNode* nodes [[buffer(0)]],device const uint* work [[buffer(1)]],"
};
inline constexpr uint32_t kBufferCounts[]={2,4,2,1,2,1,2,4,2,2};
static_assert(std::size(kBodies)==size_t(Pass::Count)&&std::size(kGlslBindings)==size_t(Pass::Count)&&
              std::size(kMslBindings)==size_t(Pass::Count)&&std::size(kBufferCounts)==size_t(Pass::Count));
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
#define uintBitsToFloat as_type<float>
)S"):R"S(#version 450
layout(local_size_x=64) in;
)S";
    s+=kTypes;s+=kMath;
    if(metal){
        s+="\nkernel void cs_main(";s+=kMslBindings[n];
        s+="constant PlocParams& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s+="\n";s+=kGlslBindings[n];
        s+="\nlayout(std140,binding=8) uniform PlocUniforms{PlocParams p;};\nvoid main(){uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=kBodies[n];s+="\n}\n";return s;
}
struct alignas(16) Params {
    std::array<float,4> lo{},keyScale{},costScale{};
    std::array<uint32_t,4> info{},off{};
};
static_assert(sizeof(Params)==80);
} // namespace gpu_ploc_detail

// Borrowed buffers; the owner pins them through completion. `work` is also
// the radix-sort scratch. wide/entries receive the flattened forest
// (plan.wideCapacity GpuWideNode, plan.entries GpuGridEntry). Counts
// (GpuPlocCounts) are at plan.countsOffset() in `work`: wideNodes and
// roots are the tree={nodes,roots} values for GpuRayQuery/GpuWideBvhQuery.
struct GpuPlocBuffers {
    gfx::BufferHandle source{},keysA{},keysB{},nodes{},work{},wide{},entries{};
};
// Refit token: topology lives in `nodes`, iteration id ranges in `work`.
struct GpuPlocTopology {
    const gfx::Device* device=nullptr;
    gfx::BufferHandle nodes{},work{};
    uint32_t count=0,iterations=0;
    uint64_t topologyRevision=0;
    bool valid()const{return device&&nodes.valid()&&work.valid()&&count&&iterations&&topologyRevision;}
};

class GpuPlocBuilder {
    using Pass=gpu_ploc_detail::Pass;
    std::array<gfx::ComputeHandle,size_t(Pass::Count)> kernels_{};
    gfx::ComputeHandle scan_{},add_{};
    gfx::Device* owner_=nullptr;
    GpuRadixSort radix_;
    bool encode(gfx::Device& d,Pass pass,std::initializer_list<gfx::BufferHandle> buffers,
                const gpu_ploc_detail::Params& p,uint32_t threads){
        if(!d.beginCompute(kernels_[size_t(pass)]))return false;
        uint32_t slot=0;for(auto h:buffers)d.setComputeBuffer(slot++,h);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
    bool encodeScan(gfx::Device& d,gfx::BufferHandle work,const GpuPlocPlan& plan){
        for(uint32_t l=0;l<plan.scanLevels;++l){
            gpu_radix_detail::Params r{};
            r.b={plan.scanOffset[l],plan.scanLength[l],l+1<plan.scanLevels?plan.scanOffset[l+1]:0xffffffffu,0};
            if(!d.beginCompute(scan_))return false;
            d.setComputeBuffer(0,work);d.setComputeUniforms(&r,sizeof r);
            const bool ok=d.dispatchChecked((plan.scanLength[l]+255u)/256u*64u);d.endCompute();
            if(!ok)return false;
        }
        for(uint32_t l=plan.scanLevels-1;l-->0;){
            gpu_radix_detail::Params r{};
            r.b={plan.scanOffset[l],plan.scanLength[l],plan.scanOffset[l+1],0};
            if(!d.beginCompute(add_))return false;
            d.setComputeBuffer(0,work);d.setComputeUniforms(&r,sizeof r);
            const bool ok=d.dispatchChecked(plan.scanLength[l]);d.endCompute();
            if(!ok)return false;
        }
        return true;
    }
    static gpu_ploc_detail::Params params(const GpuPlocPlan& plan){
        gpu_ploc_detail::Params p{};
        p.info={plan.entries,plan.directoryCapacity,0,0};
        p.off={plan.nearestOffset,plan.clusterA,plan.clusterB,plan.stateOffset};
        return p;
    }
    bool ready(const gfx::Device& d)const{
        if(owner_!=&d||!supported(d)||!d.frameSerial()||!scan_.valid()||!add_.valid())return false;
        for(auto k:kernels_)if(!k.valid())return false;
        return true;
    }
    static bool distinct(std::initializer_list<gfx::BufferHandle> list){
        for(auto a=list.begin();a!=list.end();++a)
            for(auto b=list.begin();b!=a;++b)if(*a==*b)return false;
        return true;
    }
    bool flatten(gfx::Device& d,const GpuPlocBuffers& b,const GpuPlocPlan& plan){
        return encode(d,Pass::Flatten,{b.nodes,b.wide,b.entries,b.work},params(plan),plan.nodes);
    }
public:
    GpuPlocBuilder()=default;
    GpuPlocBuilder(const GpuPlocBuilder&)=delete;
    GpuPlocBuilder& operator=(const GpuPlocBuilder&)=delete;
    // Init and Flatten bind four storage buffers.
    static bool supported(const gfx::Device& d){
        return GpuRadixSort::supported(d)&&
               (d.info().backend!=gfx::Backend::GLES3||d.supportsGlesComputeResources(4,0));
    }
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernels_.back().valid())return true;
        owner_=&d;
        for(size_t i=0;i<kernels_.size();++i){
            const auto pass=Pass(i);
            const auto m=gpu_ploc_detail::source(pass,true),g=gpu_ploc_detail::source(pass,false);
            kernels_[i]=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM GPU PLOC",
                (1u<<gpu_ploc_detail::kBufferCounts[i])-1u);
            if(!kernels_[i].valid()){shutdown(d);return false;}
        }
        using RP=gpu_radix_detail::Pass;
        const auto sm=gpu_radix_detail::source(RP::Scan,true),sg=gpu_radix_detail::source(RP::Scan,false);
        const auto am=gpu_radix_detail::source(RP::Add,true),ag=gpu_radix_detail::source(RP::Add,false);
        scan_=gpu_query_detail::createKernel(d,sm.c_str(),sg.c_str(),"SPATIUM GPU PLOC scan",1u);
        add_=gpu_query_detail::createKernel(d,am.c_str(),ag.c_str(),"SPATIUM GPU PLOC scan add",1u);
        if(!scan_.valid()||!add_.valid()||!radix_.initialize(d)){shutdown(d);return false;}
        return true;
    }
    // Encodes the whole build (no CPU sync). Domain affects ordering and
    // merge cost only; node bounds are exact. False = no publication
    // (partial encoding may have happened). iterations=0 picks the default.
    bool build(gfx::Device& d,const GpuPlocBuffers& b,uint32_t count,const GpuBounds& domain,
               uint32_t iterations,uint64_t topologyRevision,uint64_t workBudget,GpuPlocTopology& out){
        out={};
        const auto plan=planGpuPloc(count,iterations);
        if(!plan.valid||!topologyRevision||plan.buildWork>workBudget||!validGpuBounds(domain)||!ready(d))return false;
        if(!distinct({b.source,b.keysA,b.keysB,b.nodes,b.work,b.wide,b.entries}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.source,plan.sourceBytes)||!bufferFits(d,b.keysA,plan.keyBytes)||
           !bufferFits(d,b.keysB,plan.keyBytes)||!bufferFits(d,b.nodes,plan.nodeBytes)||
           !bufferFits(d,b.work,plan.workBytes)||!bufferFits(d,b.wide,plan.wideBytes)||
           !bufferFits(d,b.entries,plan.entryBytes))return false;
        const auto frame=plocFrame(domain);
        auto p=params(plan);
        p.lo=frame.lo;p.keyScale=frame.keyScale;p.costScale=frame.costScale;
        if(!encode(d,Pass::Keys,{b.source,b.keysA},p,count))return false;
        gfx::BufferHandle sorted{};
        if(!radix_.sort(d,b.keysA,b.keysB,b.work,count,32,sorted))return false;
        if(!encode(d,Pass::Init,{b.source,sorted,b.nodes,b.work},p,count))return false;
        for(uint32_t k=0;k<plan.iterations;++k){
            p.info[2]=k;p.info[3]=k&1u;
            if(!encode(d,Pass::Nearest,{b.nodes,b.work},p,count)||
               !encode(d,Pass::Flags,{b.work},p,count)||
               !encodeScan(d,b.work,plan)||
               !encode(d,Pass::Merge,{b.nodes,b.work},p,count)||
               !encode(d,Pass::State,{b.work},p,1))return false;
        }
        p.info[2]=plan.iterations;p.info[3]=plan.iterations&1u;
        if(!encode(d,Pass::Finish,{b.nodes,b.work},p,1)||!flatten(d,b,plan))return false;
        out={&d,b.nodes,b.work,count,plan.iterations,topologyRevision};
        return true;
    }
    // Animated leaves: same topology, new source rows by original index.
    // Replays the build's per-iteration id ranges bottom-up (no atomics),
    // then re-flattens. Value-identical to refitPlocCpu + flattenPlocCpu.
    bool refit(gfx::Device& d,const GpuPlocBuffers& b,uint32_t count,const GpuPlocTopology& topo,
               uint64_t topologyRevision,uint64_t workBudget){
        const auto plan=planGpuPloc(count,topo.iterations);
        if(!plan.valid||!topo.valid()||topo.device!=&d||topo.count!=count||
           topo.topologyRevision!=topologyRevision||topo.nodes!=b.nodes||topo.work!=b.work||
           plan.refitWork>workBudget||!ready(d))return false;
        if(!distinct({b.source,b.nodes,b.work,b.wide,b.entries}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.source,plan.sourceBytes)||!bufferFits(d,b.nodes,plan.nodeBytes)||
           !bufferFits(d,b.work,plan.workBytes)||!bufferFits(d,b.wide,plan.wideBytes)||
           !bufferFits(d,b.entries,plan.entryBytes))return false;
        auto p=params(plan);
        if(!encode(d,Pass::RefitLeaves,{b.source,b.nodes},p,count))return false;
        for(uint32_t k=0;k<=plan.iterations;++k){
            p.info[2]=k;p.info[3]=k==plan.iterations?1u:0u;
            if(!encode(d,Pass::RefitRange,{b.nodes,b.work},p,k==plan.iterations?1u:count))return false;
        }
        return flatten(d,b,plan);
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto& k:kernels_){if(k.valid())d.destroyCompute(k);k={};}
        if(scan_.valid())d.destroyCompute(scan_);
        if(add_.valid())d.destroyCompute(add_);
        scan_={};add_={};
        radix_.shutdown(d);
        owner_=nullptr;
    }
};

} // namespace aiverse::spatial
