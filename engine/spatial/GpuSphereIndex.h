#pragma once
#include "GpuComputeKernel.h"
#include "GpuFixedPoint.h"
#include "SphereIndex.h"

namespace aiverse::spatial {

// GPU twins of SphereIndex (SPATIUM stage 48), one thread per query, exact 64-bit squared chords:
//  - cap:     every point within the query chord, rows [count, ascending ids...] (the maxResults smallest ids,
//             count is the full count), equal to SphereIndex::cap. Cells are tested by their bounding spheres.
//  - nearest: the k (<= kGpuSphereMaxK) smallest (squared chord, id), one uvec4 per slot {id, d2 low, d2 high, 0},
//             unused slots id 0xffffffff; equal to SphereIndex::nearest. Cells are skipped once their bounding
//             sphere is farther than the current k-th point (a conservative float bound; results stay exact).
inline constexpr uint32_t kGpuSphereMaxK=32;
struct alignas(16) GpuSphereParams {
    std::array<uint32_t,4> info{};          // queries, max results (cap) or k (nearest), cells, 0
};
struct GpuSphereBuffers {
    gfx::BufferHandle cells,first,points,queries,out;
};
struct GpuSpherePacket {
    std::vector<std::array<int32_t,4>> cells;   // centre xyz, bounding radius
    std::vector<uint32_t> first;                // cellCount + 1
    std::vector<std::array<int32_t,4>> points;  // dir xyz, id (bit cast)
};
inline GpuSpherePacket packGpuSphereIndex(const SphereIndex& index){
    GpuSpherePacket p;
    for(const auto& b:index.cellBounds())p.cells.push_back({b.centre[0],b.centre[1],b.centre[2],b.radius});
    p.first=index.cellFirst();
    for(const auto& pt:index.points())p.points.push_back({pt.dir[0],pt.dir[1],pt.dir[2],int32_t(pt.id)});
    return p;
}

namespace gpu_sphere_detail {
inline constexpr char kDecl[]=R"S(
uvec2 sqDiff(int a,int b){uint d=a>=b?uint(a-b):uint(b-a);return mul32(d,d);}
uvec2 chord2(ivec4 a,ivec4 b){return xAdd(xAdd(sqDiff(a.x,b.x),sqDiff(a.y,b.y)),sqDiff(a.z,b.z));}
bool uLe(uvec2 a,uvec2 b){return !uLt(b,a);}
)S";
inline constexpr char kCap[]=R"S(
    if(i>=p.info.x)return;
    ivec4 q=queries[i];
    uint chord=uint(q.w);
    uvec2 c2=mul32(chord,chord);
    uint cap=p.info.y,row=i*(cap+1u),count=0u;
    if(q.x!=0||q.y!=0||q.z!=0){
        for(uint c=0u;c<p.info.z;++c){
            ivec4 b=cells[c];
            uint r=uint(b.w)+chord;
            if(!uLe(chord2(b,q),mul32(r,r)))continue;
            for(uint j=first[c];j<first[c+1u];++j){
                ivec4 pt=points[j];
                if(!uLe(chord2(pt,q),c2))continue;
                uint id=uint(pt.w);uint kept=min(count,cap);
                if(kept<cap||results[row+kept]>id){
                    uint pos=row+(kept<cap?kept+1u:kept);
                    while(pos>row+1u&&results[pos-1u]>id){results[pos]=results[pos-1u];--pos;}
                    results[pos]=id;
                }
                ++count;
            }
        }
    }
    results[row]=count;
)S";
// The running k best live in the thread's own output row (no private arrays: Adreno, Galaxy A05s, lost the device
// with dynamically indexed local arrays); entries {id, d2 low, d2 high, 0} in (d2, id) order.
inline constexpr char kNearest[]=R"S(
    if(i>=p.info.x)return;
    ivec4 q=queries[i];
    uint k=p.info.y,row=i*k,n=0u;
    for(uint s=0u;s<k;++s)results[row+s]=uvec4(0xffffffffu,0u,0u,0u);
    if(q.x!=0||q.y!=0||q.z!=0){
        for(uint c=0u;c<p.info.z;++c){
            ivec4 b=cells[c];
            if(n==k){
                uvec4 kth=results[row+k-1u];
                uint s=uint(sqrt(float(kth.z)*4294967296.0+float(kth.y)))+2u;
                uint r=uint(b.w)+s;
                if(!uLe(chord2(b,q),mul32(r,r)))continue;
            }
            for(uint j=first[c];j<first[c+1u];++j){
                ivec4 pt=points[j];
                uvec2 d=chord2(pt,q);uint id=uint(pt.w);
                if(n==k){
                    uvec4 w=results[row+k-1u];
                    bool better=uLt(d,w.yz);
                    if(!better&&d.x==w.y&&d.y==w.z&&id<w.x)better=true;
                    if(!better)continue;
                }
                uint pos=k-1u;
                if(n<k){pos=n;n=n+1u;}
                for(uint t=0u;t<k;++t){   // insertion, at most k moves
                    if(pos==0u)break;
                    uvec4 w=results[row+pos-1u];
                    bool before=uLt(d,w.yz);
                    if(!before&&d.x==w.y&&d.y==w.z&&id<w.x)before=true;
                    if(!before)break;
                    results[row+pos]=w;pos=pos-1u;
                }
                results[row+pos]=uvec4(id,d.x,d.y,0u);
            }
        }
    }
)S";
inline std::string source(bool metal,bool nearest){
    return gpuKernelSource(metal,{{"ivec4","cells"},{"uint","first"},{"ivec4","points"},{"ivec4","queries"},
                                  {nearest?"uvec4":"uint","results",false}},
                           "uvec4 info;",std::string(kGpuFixedFunctions)+kDecl,nearest?kNearest:kCap);
}
} // namespace gpu_sphere_detail

class GpuSphereIndex {
    GpuKernelSet set_;
    bool check(gfx::Device& d,const GpuSphereBuffers& b,const GpuSphereParams& p,size_t outBytes){
        using gpu_query_detail::bufferFits;
        return set_.ready(d)&&d.frameSerial()&&p.info[0]&&p.info[1]&&p.info[2]&&
               gpuBuffersDistinct({b.cells,b.first,b.points,b.queries,b.out})&&
               bufferFits(d,b.cells,size_t(p.info[2])*16)&&bufferFits(d,b.first,(size_t(p.info[2])+1)*4)&&
               bufferFits(d,b.queries,size_t(p.info[0])*16)&&bufferFits(d,b.out,outBytes);
    }
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,5);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_sphere_detail::source(true,false),gpu_sphere_detail::source(false,false),5},
                                  {gpu_sphere_detail::source(true,true),gpu_sphere_detail::source(false,true),5}},
                               "SPATIUM GPU sphere index");
    }
    // queries: int4 (q xyz raw, chord raw); out: queries*(maxResults+1) uints.
    bool cap(gfx::Device& d,const GpuSphereBuffers& b,const GpuSphereParams& p){
        if(p.info[1]>4096||!check(d,b,p,size_t(p.info[0])*(p.info[1]+1)*4))return false;
        return set_.encode(d,0,{b.cells,b.first,b.points,b.queries,b.out},&p,sizeof p,p.info[0]);
    }
    // queries: int4 (q xyz raw, unused); out: queries*k uvec4.
    bool nearest(gfx::Device& d,const GpuSphereBuffers& b,const GpuSphereParams& p){
        if(p.info[1]>kGpuSphereMaxK||!check(d,b,p,size_t(p.info[0])*p.info[1]*16))return false;
        return set_.encode(d,1,{b.cells,b.first,b.points,b.queries,b.out},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
