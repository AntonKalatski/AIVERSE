#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuPlocTypes.h"
#include "GpuRayQuery.h"
#include <bit>
#include <cmath>

namespace aiverse::spatial {

// SPATIUM stage 44: compressed 8-wide BVH (CWBVH-style, Ylitie et al. 2017).
// One 80-byte node holds up to eight children: a float32 origin, one
// power-of-two scale per axis and 8-bit child bounds (low rounded down, high
// rounded up, verified after decoding). Child leaves reference up to three
// exact GpuGridEntry rows, so hits/overlaps are tested on the original
// bounds and results equal brute force.
//
// Words of GpuCwbvhNode::w:
//   0..2  origin x,y,z (float bits)
//   3     exponent bytes x,y,z (e+128; scale = 2^e) | internal-child mask<<24
//   4     first child node (internal children are contiguous, in slot order)
//   5     first entry (leaf children are contiguous, in slot order)
//   6..7  meta byte per slot: bit7 bypass (always visit: invalid or
//         unquantizable bounds below), bits5..6 leaf entry count (1..3,
//         0 for internal/empty), bits0..4 leaf entry offset from word 5
//   8..13 low  codes x (8,9) y (10,11) z (12,13): slot s in byte s&3 of word +(s>>2)
//   14..19 high codes x, y, z likewise
// Decoding child bound = origin + float(code)*scale: the product is exact,
// so FMA contraction cannot change it. The cook checks both IEEE and
// flush-to-zero decoding, so every backend decodes a conservative box.
inline constexpr uint32_t kCwbvhWidth=8,kCwbvhLeafEntries=3,kCwbvhStackDepth=32,kCwbvhWords=20;
inline constexpr uint32_t kCwbvhMetaBypass=0x80u;
inline constexpr int kCwbvhMinExponent=-100,kCwbvhMaxExponent=100;
struct alignas(16) GpuCwbvhNode {
    std::array<uint32_t,kCwbvhWords> w{};
};
static_assert(sizeof(GpuCwbvhNode)==80);
// Trusted packet: only cookCompressedWideBvh output. GPU traversal needs
// depth<=kCwbvhStackDepth (gpuTraversable).
struct GpuCwbvhPacket {
    std::vector<GpuCwbvhNode> nodes;
    std::vector<GpuGridEntry> entries;
    uint32_t depth=0,bypassChildren=0,children=0;
    bool trusted=false;
    bool gpuTraversable()const{return trusted&&!nodes.empty()&&depth<=kCwbvhStackDepth;}
    size_t nodeBytes()const{return nodes.size()*sizeof(GpuCwbvhNode);}
};

inline uint32_t cwbvhMeta(const GpuCwbvhNode& n,uint32_t slot){return (n.w[6+(slot>>2)]>>(8*(slot&3)))&255u;}
inline uint32_t cwbvhInternalMask(const GpuCwbvhNode& n){return n.w[3]>>24;}
inline uint32_t cwbvhCode(const GpuCwbvhNode& n,uint32_t word,uint32_t slot){
    return (n.w[word+(slot>>2)]>>(8*(slot&3)))&255u;
}
inline float cwbvhScale(const GpuCwbvhNode& n,uint32_t axis){
    return std::bit_cast<float>((((n.w[3]>>(8*axis))&255u)-1u)<<23);
}
inline GpuBounds cwbvhChildBounds(const GpuCwbvhNode& n,uint32_t slot){
    GpuBounds b{};
    for(uint32_t a=0;a<3;++a){
        const float o=std::bit_cast<float>(n.w[a]),s=cwbvhScale(n,a);
        b.lo[a]=o+float(cwbvhCode(n,8+2*a,slot))*s;
        b.hi[a]=o+float(cwbvhCode(n,14+2*a,slot))*s;
    }
    return b;
}
inline uint32_t cwbvhChildIndex(const GpuCwbvhNode& n,uint32_t slot){
    return n.w[4]+uint32_t(std::popcount(cwbvhInternalMask(n)&((1u<<slot)-1u)));
}

namespace cwbvh_detail {
inline void setByte(uint32_t& word,uint32_t slot,uint32_t value){
    const uint32_t shift=8*(slot&3);
    word=(word&~(255u<<shift))|((value&255u)<<shift);
}
inline void setCode(GpuCwbvhNode& n,uint32_t word,uint32_t slot,uint32_t v){setByte(n.w[word+(slot>>2)],slot,v);}
// Decoded value under IEEE and under flush-to-zero arithmetic.
inline std::array<float,2> decode(float origin,uint32_t code,float scale){
    const float exact=origin+float(code)*scale;
    const float ftz=plocFtz(plocFtz(origin)+plocFtz(float(code)*scale));
    return {exact,ftz};
}
struct Info {GpuBounds b{};bool any=false,invalid=false;uint32_t entries=0;};
} // namespace cwbvh_detail

// Cook a compressed 8-wide BVH from a binary PLOC tree (CPU or GPU
// readback, any refit state). Expansion follows Bvh.h's wide PLOC emit:
// repeatedly open the largest-area child holding more than three entries.
inline GpuCwbvhPacket cookCompressedWideBvh(const GpuPlocTree& tree,std::span<const GpuBounds> rows){
    using namespace cwbvh_detail;
    const uint32_t n=tree.entries;
    if(!n||rows.size()!=n||tree.nodes.size()!=2*size_t(n)-1||tree.root!=plocRoot(n))
        throw std::invalid_argument("invalid CWBVH source tree");
    std::vector<Info> info(tree.nodes.size());
    for(uint32_t x=0;x<tree.nodes.size();++x){
        const auto& node=tree.nodes[x];
        auto& i=info[x];
        if(x<n){
            if(node.link[0]>=n)throw std::invalid_argument("invalid CWBVH leaf");
            const auto& b=rows[node.link[0]];
            i.entries=1;
            if(validGpuBounds(b)){i.b=b;i.any=true;}else i.invalid=true;
            continue;
        }
        if(node.link[0]>=x||node.link[1]>=x)throw std::invalid_argument("invalid CWBVH topology");
        const auto& l=info[node.link[0]];const auto& r=info[node.link[1]];
        i.entries=l.entries+r.entries;i.invalid=l.invalid||r.invalid;i.any=l.any||r.any;
        if(l.any&&r.any){
            for(size_t a=0;a<3;++a){i.b.lo[a]=std::min(l.b.lo[a],r.b.lo[a]);i.b.hi[a]=std::max(l.b.hi[a],r.b.hi[a]);}
        }else i.b=l.any?l.b:r.b;
    }
    auto area=[&](uint32_t x){
        if(!info[x].any)return 0.0;
        const auto& b=info[x].b;
        const double e0=double(b.hi[0])-b.lo[0],e1=double(b.hi[1])-b.lo[1],e2=double(b.hi[2])-b.lo[2];
        return e0*e1+e1*e2+e2*e0;
    };
    auto isInternal=[&](uint32_t x){return x>=n&&info[x].entries>kCwbvhLeafEntries;};
    GpuCwbvhPacket out;
    out.entries.reserve(n);
    auto gather=[&](auto&& self,uint32_t x)->void{
        if(x<n){out.entries.push_back({rows[tree.nodes[x].link[0]],{tree.nodes[x].link[0],0,0,0}});return;}
        self(self,tree.nodes[x].link[0]);self(self,tree.nodes[x].link[1]);
    };
    auto cook=[&](auto&& self,uint32_t at,uint32_t x,uint32_t level)->void{
        out.depth=std::max(out.depth,level);
        std::vector<uint32_t> kids;
        if(isInternal(x))kids={tree.nodes[x].link[0],tree.nodes[x].link[1]};else kids={x};
        while(kids.size()<kCwbvhWidth){
            size_t pick=SIZE_MAX;double best=0;
            for(size_t k=0;k<kids.size();++k)
                if(isInternal(kids[k])&&(pick==SIZE_MAX||area(kids[k])>best)){pick=k;best=area(kids[k]);}
            if(pick==SIZE_MAX)break;
            const uint32_t c=kids[pick];
            kids[pick]=tree.nodes[c].link[0];
            kids.insert(kids.begin()+ptrdiff_t(pick)+1,tree.nodes[c].link[1]);
        }
        GpuCwbvhNode node{};
        // Frame: union of children that will use quantized bounds.
        GpuBounds frame{};bool have=false;
        for(auto k:kids)if(!info[k].invalid&&info[k].any){
            if(!have){frame=info[k].b;have=true;continue;}
            for(size_t a=0;a<3;++a){frame.lo[a]=std::min(frame.lo[a],info[k].b.lo[a]);frame.hi[a]=std::max(frame.hi[a],info[k].b.hi[a]);}
        }
        std::array<float,3> scale{};
        for(uint32_t a=0;a<3;++a){
            int e=kCwbvhMinExponent;
            const float o=have?frame.lo[a]:0.f;
            if(have){
                const double extent=double(frame.hi[a])-double(frame.lo[a]);
                // 254 codes for the extent: one spare code absorbs rounding.
                while(e<kCwbvhMaxExponent&&std::ldexp(254.0,e)<extent)++e;
            }
            node.w[a]=std::bit_cast<uint32_t>(o);
            node.w[3]|=uint32_t(e+128)<<(8*a);
            scale[a]=std::ldexp(1.f,e);
        }
        uint32_t imask=0,internal=0;
        const uint32_t entryBase=uint32_t(out.entries.size());
        node.w[5]=entryBase;
        for(uint32_t slot=0;slot<kids.size();++slot){
            const uint32_t k=kids[slot];
            ++out.children;
            bool bypass=info[k].invalid||!info[k].any||!have;
            if(!bypass)for(uint32_t a=0;a<3&&!bypass;++a){
                const float o=std::bit_cast<float>(node.w[a]),s=scale[a];
                const float lo=info[k].b.lo[a],hi=info[k].b.hi[a];
                auto below=[&](uint32_t q){const auto d=decode(o,q,s);return d[0]<=lo&&d[1]<=lo;};
                auto above=[&](uint32_t q){const auto d=decode(o,q,s);return d[0]>=hi&&d[1]>=hi;};
                int ql=int(std::clamp(std::floor((double(lo)-double(o))/double(s)),0.0,255.0));
                int qh=int(std::clamp(std::ceil((double(hi)-double(o))/double(s)),0.0,255.0));
                while(ql>0&&!below(uint32_t(ql)))--ql;
                while(qh<255&&!above(uint32_t(qh)))++qh;
                if(!below(uint32_t(ql))||!above(uint32_t(qh))||ql>qh){bypass=true;break;}
                setCode(node,8+2*a,slot,uint32_t(ql));
                setCode(node,14+2*a,slot,uint32_t(qh));
            }
            if(bypass){
                ++out.bypassChildren;
                for(uint32_t a=0;a<3;++a){setCode(node,8+2*a,slot,0);setCode(node,14+2*a,slot,255);}
            }
            uint32_t meta=bypass?kCwbvhMetaBypass:0u;
            if(isInternal(k)){imask|=1u<<slot;++internal;}
            else{
                const uint32_t offset=uint32_t(out.entries.size())-entryBase;
                gather(gather,k);
                meta|=(info[k].entries<<5)|offset;
            }
            setByte(node.w[6+(slot>>2)],slot,meta);
        }
        node.w[3]|=imask<<24;
        const uint32_t childBase=uint32_t(out.nodes.size());
        node.w[4]=childBase;
        out.nodes.resize(out.nodes.size()+internal);
        out.nodes[at]=node;
        uint32_t rank=0;
        for(uint32_t slot=0;slot<kids.size();++slot)
            if(imask&(1u<<slot))self(self,childBase+rank++,kids[slot],level+1);
    };
    out.nodes.resize(1);
    cook(cook,0,tree.root,1);
    if(out.entries.size()!=n)throw std::logic_error("CWBVH entry mismatch");
    out.trusted=true;
    return out;
}
inline GpuCwbvhPacket buildCompressedWideBvh(std::span<const GpuBounds> rows,const GpuBounds& domain){
    return cookCompressedWideBvh(buildPlocCpu(rows,domain),rows);
}

struct CwbvhStats {size_t visitedNodes=0,testedEntries=0;};
// CPU closest hit, the same algorithm as the GPU kernel: one stack entry
// per level holding the parent and its not yet visited hit internal
// children; the nearest still-hit child (re-tested against the current
// best t, ties to the lowest slot) is visited next. Equal to
// gpuRayReference (closest t, then lowest original index).
inline GpuRayHit cwbvhRayCpu(const GpuCwbvhPacket& p,const GpuRay& r,CwbvhStats* stats=nullptr){
    if(!p.trusted)throw std::invalid_argument("untrusted CWBVH packet");
    GpuRayHit hit{};
    float bestT=r.dir[3];
    std::array<std::array<uint32_t,2>,kCwbvhStackDepth> stack{};
    uint32_t sp=0,cur=0;
    bool have=!p.nodes.empty();
    for(size_t step=0;have&&step<=p.nodes.size();++step){
        const auto& n=p.nodes[cur];
        if(stats)++stats->visitedNodes;
        const uint32_t imask=cwbvhInternalMask(n);
        uint32_t hitMask=0;
        for(uint32_t slot=0;slot<kCwbvhWidth;++slot){
            const uint32_t meta=cwbvhMeta(n,slot),count=(meta>>5)&3u;
            const bool internal=(imask>>slot)&1u;
            if(!internal&&!count)continue;
            float t;
            if(!(meta&kCwbvhMetaBypass)&&!gpuRaySlab(r,cwbvhChildBounds(n,slot),bestT,t))continue;
            if(internal){hitMask|=1u<<slot;continue;}
            for(uint32_t k=0;k<count;++k){
                const uint32_t e=n.w[5]+(meta&31u)+k;
                if(e>=p.entries.size())throw std::invalid_argument("invalid CWBVH entry");
                const auto& en=p.entries[e];
                if(stats)++stats->testedEntries;
                if(gpuRaySlab(r,en.bounds,bestT,t)&&(hit.index==0xffffffffu||t<bestT||(t==bestT&&en.info[0]<hit.index))){
                    hit.index=en.info[0];bestT=t;
                }
            }
        }
        if(hitMask){
            if(sp==kCwbvhStackDepth)throw std::logic_error("CWBVH stack overflow");
            stack[sp++]={cur,hitMask};
        }
        have=false;
        while(sp&&!have){
            auto& top=stack[sp-1];
            const auto& parent=p.nodes[top[0]];
            uint32_t mask=top[1],pick=kCwbvhWidth;
            float pickT=0;
            for(uint32_t slot=0;slot<kCwbvhWidth;++slot){
                if(!((mask>>slot)&1u))continue;
                float t=r.origin[3];
                if(!(cwbvhMeta(parent,slot)&kCwbvhMetaBypass)&&!gpuRaySlab(r,cwbvhChildBounds(parent,slot),bestT,t)){
                    mask&=~(1u<<slot);continue;
                }
                if(pick==kCwbvhWidth||t<pickT){pick=slot;pickT=t;}
            }
            if(pick==kCwbvhWidth){--sp;continue;}
            mask&=~(1u<<pick);
            cur=cwbvhChildIndex(parent,pick);
            if(mask)top[1]=mask;else --sp;
            if(cur>=p.nodes.size())throw std::invalid_argument("invalid CWBVH child");
            have=true;
        }
    }
    if(have)throw std::invalid_argument("CWBVH traversal did not terminate");
    if(hit.index!=0xffffffffu)hit.t=bestT;
    return hit;
}
// CPU AABB/frustum query: exact entry predicate (fail-open for invalid
// bounds, like gpuQueryVisible); quantized boxes only prune.
inline CwbvhStats queryCwbvhCpu(const GpuCwbvhPacket& p,const GpuQueryParams& q,std::vector<uint32_t>& out){
    if(!p.trusted||!validGpuQuery(q))throw std::invalid_argument("invalid CWBVH query");
    CwbvhStats stats{};
    std::vector<uint32_t> result,todo;
    if(!p.nodes.empty())todo.push_back(0);
    while(!todo.empty()){
        const uint32_t at=todo.back();todo.pop_back();
        if(at>=p.nodes.size())throw std::invalid_argument("invalid CWBVH child");
        const auto& n=p.nodes[at];
        ++stats.visitedNodes;
        const uint32_t imask=cwbvhInternalMask(n);
        for(uint32_t slot=0;slot<kCwbvhWidth;++slot){
            const uint32_t meta=cwbvhMeta(n,slot),count=(meta>>5)&3u;
            const bool internal=(imask>>slot)&1u;
            if(!internal&&!count)continue;
            if(!(meta&kCwbvhMetaBypass)&&!wideNodeVisible({cwbvhChildBounds(n,slot),{0,0,0,0}},q))continue;
            if(internal){todo.push_back(cwbvhChildIndex(n,slot));continue;}
            for(uint32_t k=0;k<count;++k){
                const uint32_t e=n.w[5]+(meta&31u)+k;
                if(e>=p.entries.size())throw std::invalid_argument("invalid CWBVH entry");
                ++stats.testedEntries;
                if(gpuQueryVisible(p.entries[e].bounds,q))result.push_back(p.entries[e].info[0]);
            }
        }
    }
    std::sort(result.begin(),result.end());
    if(std::adjacent_find(result.begin(),result.end())!=result.end())
        throw std::invalid_argument("duplicate CWBVH result");
    out.swap(result);
    return stats;
}

namespace gpu_cwbvh_detail {
inline constexpr char kChildBox[]=R"S(
Box childBox(CW_ARG uint nb,uint slot){
    Box b;b.lo=vec4(0.0f);b.hi=vec4(0.0f);
    uint ew=cw[nb+3u],sh=8u*(slot&3u),hw=slot>>2u;
    for(uint a=0u;a<3u;++a){
        float o=uintBitsToFloat(cw[nb+a]);
        float s=uintBitsToFloat((((ew>>(8u*a))&255u)-1u)<<23u);
        float ql=float((cw[nb+8u+2u*a+hw]>>sh)&255u);
        float qh=float((cw[nb+14u+2u*a+hw]>>sh)&255u);
        b.lo[a]=o+ql*s;b.hi[a]=o+qh*s;
    }
    return b;
}
)S";
// p.info = (rays, entries, nodes, depth). Error -> index 0xfffffffe.
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Ray r=rays[i];
    uint best=0xffffffffu;
    float bestT=r.dir.w;
    uint stN[32];uint stM[32];
    uint sp=0u,cur=0u;
    bool have=p.info.z>0u,failed=false;
    for(uint step=0u;have&&step<=p.info.z;++step){
        uint nb=cur*20u;
        uint imask=cw[nb+3u]>>24u,m0=cw[nb+6u],m1=cw[nb+7u],eb=cw[nb+5u];
        uint hitMask=0u;
        for(uint slot=0u;slot<8u;++slot){
            uint meta=((slot<4u?m0:m1)>>(8u*(slot&3u)))&255u,count=(meta>>5u)&3u;
            bool internal=((imask>>slot)&1u)!=0u;
            if(!internal&&count==0u)continue;
            float t;
            if((meta&128u)==0u&&!slab(r,childBox(CW nb,slot),bestT,t))continue;
            if(internal){hitMask|=1u<<slot;continue;}
            for(uint k=0u;k<count;++k){
                uint e=eb+(meta&31u)+k;
                if(e>=p.info.y){failed=true;break;}
                Entry en=entries[e];
                if(slab(r,en.bounds,bestT,t)&&(best==0xffffffffu||t<bestT||(t==bestT&&en.info.x<best))){best=en.info.x;bestT=t;}
            }
        }
        if(hitMask!=0u){
            if(sp>=32u){failed=true;break;}
            stN[sp]=cur;stM[sp]=hitMask;++sp;
        }
        have=false;
        while(sp>0u&&!have){
            uint top=sp-1u,parent=stN[top],mask=stM[top],pb=parent*20u,pick=8u;
            float pickT=0.0f;
            for(uint slot=0u;slot<8u;++slot){
                if(((mask>>slot)&1u)==0u)continue;
                uint meta=(cw[pb+6u+(slot>>2u)]>>(8u*(slot&3u)))&255u;
                float t=r.origin.w;
                if((meta&128u)==0u&&!slab(r,childBox(CW pb,slot),bestT,t)){mask&=~(1u<<slot);continue;}
                if(pick==8u||t<pickT){pick=slot;pickT=t;}
            }
            if(pick==8u){--sp;continue;}
            mask&=~(1u<<pick);
            cur=cw[pb+4u]+uint(bitCount((cw[pb+3u]>>24u)&((1u<<pick)-1u)));
            if(mask!=0u)stM[top]=mask;else --sp;
            if(cur>=p.info.z){failed=true;break;}
            have=true;
        }
        if(failed)break;
    }
    if(failed||have)hits[i]=uvec2(0xfffffffeu,0u);
    else hits[i]=uvec2(best,best==0xffffffffu?0u:floatBitsToUint(bestT));
)S";
inline std::string source(bool metal){
    std::string s;
    if(metal){
        s=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec2 uint2
#define uvec4 uint4
#define vec4 float4
#define floatBitsToUint as_type<uint>
#define uintBitsToFloat as_type<float>
#define bitCount popcount
#define thread_t thread
#define CW_ARG device const uint* cw,
#define CW cw,
struct Box { float4 lo,hi; };
struct Entry { Box bounds; uint4 info; };
struct Ray { float4 origin,dir; };
struct Params { uint4 info; };
)S");
        s+=gpu_ray_detail::kSlab;s+=kChildBox;
        s+="kernel void cs_main(device const uint* cw [[buffer(0)]],device const Entry* entries [[buffer(1)]],device const Ray* rays [[buffer(2)]],device uint2* hits [[buffer(3)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s=R"S(#version 450
layout(local_size_x=64) in;
#define CW_ARG
#define CW
struct Box { vec4 lo,hi; };
struct Entry { Box bounds; uvec4 info; };
struct Ray { vec4 origin,dir; };
struct Params { uvec4 info; };
layout(std140,binding=8) uniform CwbvhUniforms { Params p; };
layout(std430,binding=0) readonly buffer N{uint cw[];};
layout(std430,binding=1) readonly buffer E{Entry entries[];};
layout(std430,binding=2) readonly buffer R{Ray rays[];};
layout(std430,binding=3) writeonly buffer H{uvec2 hits[];};
)S";
        s+=gpu_radix_detail::replaceAll(gpu_ray_detail::kSlab,"thread_t float& t","out float t");
        s+=kChildBox;
        s+="void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=kBody;s+="}\n";
    return s;
}
} // namespace gpu_cwbvh_detail

struct alignas(16) GpuCwbvhParams {
    std::array<uint32_t,4> info{}; // rays, entries, nodes, depth
};
// Batched closest-hit rays against a cooked GpuCwbvhPacket (GpuRay in,
// GpuRayHit out, same conventions as GpuRayQuery). index 0xfffffffe marks a
// malformed packet / stack overflow (never for trusted packets).
class GpuCwbvhRayQuery {
    gfx::ComputeHandle kernel_{};
    gfx::Device* owner_=nullptr;
public:
    GpuCwbvhRayQuery()=default;
    GpuCwbvhRayQuery(const GpuCwbvhRayQuery&)=delete;
    GpuCwbvhRayQuery& operator=(const GpuCwbvhRayQuery&)=delete;
    static bool supported(const gfx::Device& d){return GpuRayQuery::supported(d);}
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernel_.valid())return true;
        owner_=&d;
        const auto m=gpu_cwbvh_detail::source(true),g=gpu_cwbvh_detail::source(false);
        kernel_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM GPU CWBVH ray",15u);
        if(!kernel_.valid()){shutdown(d);return false;}
        return true;
    }
    bool dispatch(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle entries,gfx::BufferHandle rays,
                  gfx::BufferHandle hits,const GpuCwbvhParams& p){
        if(owner_!=&d||!kernel_.valid()||!d.frameSerial()||!p.info[0]||p.info[0]>kMaxGpuQueryEntries||
           !p.info[1]||!p.info[2]||!p.info[3]||p.info[3]>kCwbvhStackDepth)return false;
        const gfx::BufferHandle h[]={nodes,entries,rays,hits};
        for(size_t i=0;i<4;++i)for(size_t j=0;j<i;++j)if(h[i]==h[j])return false;
        if(!gpu_query_detail::bufferFits(d,nodes,size_t(p.info[2])*sizeof(GpuCwbvhNode))||
           !gpu_query_detail::bufferFits(d,entries,size_t(p.info[1])*sizeof(GpuGridEntry))||
           !gpu_query_detail::bufferFits(d,rays,size_t(p.info[0])*sizeof(GpuRay))||
           !gpu_query_detail::bufferFits(d,hits,size_t(p.info[0])*sizeof(GpuRayHit)))return false;
        if(!d.beginCompute(kernel_))return false;
        for(uint32_t i=0;i<4;++i)d.setComputeBuffer(i,h[i]);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(p.info[0]);d.endCompute();return ok;
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        if(kernel_.valid())d.destroyCompute(kernel_);
        kernel_={};owner_=nullptr;
    }
};

} // namespace aiverse::spatial
