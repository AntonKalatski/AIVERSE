#pragma once
#include "Delaunay2.h"
#include "GpuComputeKernel.h"

namespace aiverse::spatial {

// GPU twin of the 2D Delaunay triangulation (SPATIUM stage 45). One thread
// per point walks its Delaunay fan exactly like delaunayFanReference(): start
// at the nearest neighbour, step counter-clockwise to the neighbour whose
// circle through (point, current) is empty, close the fan or turn back
// clockwise at the convex hull. Orientation and incircle are exact (64-bit
// products through the shared I64 helpers, |coordinate| <=
// kGpuDelaunayCoordLimit). A thread writes the triangles whose smallest index
// is its own point, so the union is the triangulation with no duplicates.
// Bit-identical to delaunayFanReference(), and equal to Delaunay2 for points
// in general position (no four cocircular); a repeated point defers to its
// first copy, as in Delaunay2. A fan longer than the cap sets
// bit 31 of the count (the host re-runs that point with the reference).
// Dispatch in point ranges (info.z first, info.w count) to keep each submission short on mobile GPUs: one
// thread is O(n) per step, and 2000+ points in one submission hung Adreno (Galaxy A05s).
// O(n) per step: intended for up to ~16k points (navmesh seeds, Voronoi
// sites, scattering); larger sets use the CPU Delaunay2.
inline constexpr uint32_t kGpuDelaunayMaxFan=64;
struct alignas(16) GpuDelaunayParams {
    std::array<uint32_t,4> info{}; // points, cap (triangles per point, <= kGpuDelaunayMaxFan), first point, points in this dispatch (0: to the end)
};

namespace gpu_delaunay_detail {
inline constexpr char kDecl[]=R"S(
int orient2(ivec2 a,ivec2 b,ivec2 c){
    return i64sign(i64sub(i64mul(b.x-a.x,c.y-a.y),i64mul(b.y-a.y,c.x-a.x)));
}
int incircle2(ivec2 a,ivec2 b,ivec2 c,ivec2 d){
    int ax=a.x-d.x,ay=a.y-d.y,bx=b.x-d.x,by=b.y-d.y,cx=c.x-d.x,cy=c.y-d.y;
    int al=ax*ax+ay*ay,bl=bx*bx+by*by,cl=cx*cx+cy*cy;
    I64 r=i64sub(i64mul(al,bx*cy-by*cx),i64mul(bl,ax*cy-ay*cx));
    return i64sign(i64add(r,i64mul(cl,ax*by-ay*bx)));
}
)S";
inline constexpr char kBody[]=R"S(
    uint n=p.info.x,cap=p.info.y,pt=i+p.info.z;
    if(i>=p.info.w)return;
    if(pt>=n)return;
    ivec2 pi=pts[pt].xy;
    uint j0=0xffffffffu;int best=0;bool shadowed=false;
    for(uint m=0u;m<n;++m){
        ivec2 q=pts[m].xy;
        if(m==pt)continue;
        if(q.x==pi.x&&q.y==pi.y){if(m<pt)shadowed=true;continue;}
        int dx=q.x-pi.x,dy=q.y-pi.y,dd=dx*dx+dy*dy;
        if(j0==0xffffffffu||dd<best){best=dd;j0=m;}
    }
    uint cnt=0u;bool over=false;
    if(j0!=0xffffffffu&&!shadowed){
        uint cur=j0;bool closed=false;uint s=0u;
        for(s=0u;s<64u;++s){
            uint k=0xffffffffu;
            for(uint m=0u;m<n;++m){
                if(m==pt||m==cur||orient2(pi,pts[cur].xy,pts[m].xy)<=0)continue;
                if(k==0xffffffffu||incircle2(pi,pts[cur].xy,pts[k].xy,pts[m].xy)>0)k=m;
            }
            if(k==0xffffffffu)break;
            if(pt<cur&&pt<k){if(cnt<cap)tris[pt*cap+cnt]=uvec2(cur,k);else over=true;++cnt;}
            cur=k;
            if(cur==j0){closed=true;break;}
        }
        if(s==64u)over=true;
        if(!closed){
            cur=j0;
            for(s=0u;s<64u;++s){
                uint k=0xffffffffu;
                for(uint m=0u;m<n;++m){
                    if(m==pt||m==cur||orient2(pi,pts[cur].xy,pts[m].xy)>=0)continue;
                    if(k==0xffffffffu||incircle2(pi,pts[k].xy,pts[cur].xy,pts[m].xy)>0)k=m;
                }
                if(k==0xffffffffu)break;
                if(pt<k&&pt<cur){if(cnt<cap)tris[pt*cap+cnt]=uvec2(k,cur);else over=true;++cnt;}
                cur=k;
            }
            if(s==64u)over=true;
        }
    }
    counts[pt]=min(cnt,cap)|(over?0x80000000u:0u);
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"ivec2","pts"},{"uvec2","tris",false},{"uint","counts",false}},"uvec4 info;",kDecl,kBody);
}
} // namespace gpu_delaunay_detail

// Host decode: CCW triangles (smallest index first), sorted, like
// delaunayFanReference(). Points whose count has bit 31 set are listed in `overflow`.
inline std::vector<DelaunayTriangle> gpuDelaunayTriangles(std::span<const uint32_t> counts,std::span<const std::array<uint32_t,2>> tris,
                                                          uint32_t cap,std::vector<uint32_t>* overflow=nullptr){
    std::vector<DelaunayTriangle> out;
    for(uint32_t i=0;i<counts.size();++i){
        if(counts[i]&0x80000000u){if(overflow)overflow->push_back(i);}
        const uint32_t c=counts[i]&0x7fffffffu;
        for(uint32_t k=0;k<c;++k)out.push_back({i,tris[size_t(i)*cap+k][0],tris[size_t(i)*cap+k][1]});
    }
    std::sort(out.begin(),out.end());
    return out;
}

class GpuDelaunay2 {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,3);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_delaunay_detail::source(true),gpu_delaunay_detail::source(false),3}},"SPATIUM GPU Delaunay fan");
    }
    // points: ivec2 (|x| <= kGpuDelaunayCoordLimit); tris: uvec2 per point * cap; counts: uint per point (all n points:
    // a ranged dispatch writes only its own points' rows).
    bool dispatch(gfx::Device& d,gfx::BufferHandle points,gfx::BufferHandle tris,gfx::BufferHandle counts,const GpuDelaunayParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||p.info[1]>kGpuDelaunayMaxFan||p.info[0]>kMaxGpuQueryEntries||
           !gpuBuffersDistinct({points,tris,counts}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,points,size_t(p.info[0])*8)||!bufferFits(d,tris,size_t(p.info[0])*p.info[1]*8)||!bufferFits(d,counts,size_t(p.info[0])*4))return false;
        if(p.info[2]>=p.info[0]||(p.info[3]&&p.info[3]>p.info[0]-p.info[2]))return false;
        GpuDelaunayParams q=p;
        if(!q.info[3])q.info[3]=p.info[0]-p.info[2];
        return set_.encode(d,0,{points,tris,counts},&q,sizeof q,q.info[3]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
