#pragma once
#include "GpuQueryTypes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::spatial {

// Jump Flooding Algorithm (JFA) on 2D (nz = 1) and 3D cell grids, SPATIUM
// stage 44. Produces per cell the nearest seed id (discrete Voronoi) and the
// squared Euclidean cell distance to it (unsigned distance field; distance =
// sqrt(dist2) * cellSize). Seeds are integer cell coordinates; seed id = its
// index. Seeds outside the grid are ignored.
//
// Passes: init (each seed cell takes the smallest seed id in it), then one
// pass per step k: each cell takes the best of its own value and the values
// at p + k*o, o in {-1,0,1}^3 (in-grid only). Best = smallest (dist2, id),
// so ties resolve to the smaller seed id and the result does not depend on
// evaluation order. Steps: N/2, N/4, ..., 1 with N = next power of two of
// the largest dimension; variants add 1+JFA (a step-1 pass first), JFA+1
// (a step-1 pass last) or JFA+2 (steps 2,1 last).
// Distances are exact integers (dims <= 32768 keep 3*(dim-1)^2 < 2^32), so
// GpuJumpFlood.h produces bit-identical ids and dist2 to jumpFloodReference.
// JFA is approximate: compare against nearestSeedBruteForce for error stats.
inline constexpr uint32_t kJumpFloodNone=0xffffffffu;
inline constexpr uint32_t kJumpFloodMaxDim=32768u;

struct JumpFloodGrid {
    uint32_t nx=0,ny=0,nz=1;
    uint32_t cells()const{return nx*ny*nz;}
};
struct alignas(16) GpuJumpFloodSeed {
    std::array<uint32_t,4> cell{}; // xyz, w unused
};
static_assert(sizeof(GpuJumpFloodSeed)==16);
enum class JumpFloodVariant : uint32_t { Standard=0, OnePlus=1, PlusOne=2, PlusTwo=3 };

inline bool validJumpFloodGrid(const JumpFloodGrid& g){
    return g.nx&&g.ny&&g.nz&&g.nx<=kJumpFloodMaxDim&&g.ny<=kJumpFloodMaxDim&&g.nz<=kJumpFloodMaxDim&&
           uint64_t(g.nx)*g.ny*g.nz<=kMaxGpuQueryEntries;
}
inline std::vector<uint32_t> jumpFloodSteps(const JumpFloodGrid& g,JumpFloodVariant v=JumpFloodVariant::Standard){
    std::vector<uint32_t> steps;
    if(!validJumpFloodGrid(g))return steps;
    const uint32_t n=std::max({g.nx,g.ny,g.nz});
    uint32_t p=1;while(p<n)p<<=1;
    if(v==JumpFloodVariant::OnePlus)steps.push_back(1);
    for(uint32_t k=p/2;k>=1;k/=2)steps.push_back(k);
    if(v==JumpFloodVariant::PlusTwo)steps.push_back(2);
    if(v==JumpFloodVariant::PlusOne||v==JumpFloodVariant::PlusTwo)steps.push_back(1);
    return steps;
}
inline bool jumpFloodSeedInside(const JumpFloodGrid& g,const GpuJumpFloodSeed& s){
    return s.cell[0]<g.nx&&s.cell[1]<g.ny&&s.cell[2]<g.nz;
}
inline uint32_t jumpFloodDist2(uint32_t x,uint32_t y,uint32_t z,const GpuJumpFloodSeed& s){
    const uint32_t dx=x>s.cell[0]?x-s.cell[0]:s.cell[0]-x,dy=y>s.cell[1]?y-s.cell[1]:s.cell[1]-y,
                   dz=z>s.cell[2]?z-s.cell[2]:s.cell[2]-z;
    return dx*dx+dy*dy+dz*dz;
}

struct JumpFloodResult {
    std::vector<uint32_t> ids;   // nearest seed id per cell, kJumpFloodNone if no seed
    std::vector<uint32_t> dist2; // squared cell distance, kJumpFloodNone if no seed
    bool valid=false;
};

namespace jump_flood_detail {
inline void distances(const JumpFloodGrid& g,std::span<const GpuJumpFloodSeed> seeds,JumpFloodResult& r){
    r.dist2.assign(r.ids.size(),kJumpFloodNone);
    for(uint32_t z=0,i=0;z<g.nz;++z)for(uint32_t y=0;y<g.ny;++y)for(uint32_t x=0;x<g.nx;++x,++i)
        if(r.ids[i]!=kJumpFloodNone)r.dist2[i]=jumpFloodDist2(x,y,z,seeds[r.ids[i]]);
}
} // namespace jump_flood_detail

// Exact CPU replica of the GPU passes (oracle for GpuJumpFlood).
inline JumpFloodResult jumpFloodReference(const JumpFloodGrid& g,std::span<const GpuJumpFloodSeed> seeds,
                                          JumpFloodVariant v=JumpFloodVariant::Standard){
    JumpFloodResult r;
    if(!validJumpFloodGrid(g)||seeds.size()>=kJumpFloodNone)return r;
    std::vector<uint32_t> a(g.cells(),kJumpFloodNone),b(g.cells());
    for(uint32_t s=0;s<seeds.size();++s){
        if(!jumpFloodSeedInside(g,seeds[s]))continue;
        auto& c=a[seeds[s].cell[0]+g.nx*(seeds[s].cell[1]+g.ny*seeds[s].cell[2])];
        c=std::min(c,s);
    }
    for(uint32_t k:jumpFloodSteps(g,v)){
        const int64_t step=k;
        for(uint32_t z=0,i=0;z<g.nz;++z)for(uint32_t y=0;y<g.ny;++y)for(uint32_t x=0;x<g.nx;++x,++i){
            uint32_t best=kJumpFloodNone,bestD=kJumpFloodNone;
            for(int dz=-1;dz<=1;++dz){
                const int64_t qz=int64_t(z)+dz*step;if(qz<0||qz>=int64_t(g.nz))continue;
                for(int dy=-1;dy<=1;++dy){
                    const int64_t qy=int64_t(y)+dy*step;if(qy<0||qy>=int64_t(g.ny))continue;
                    for(int dx=-1;dx<=1;++dx){
                        const int64_t qx=int64_t(x)+dx*step;if(qx<0||qx>=int64_t(g.nx))continue;
                        const uint32_t s=a[size_t(qx)+size_t(g.nx)*(size_t(qy)+size_t(g.ny)*size_t(qz))];
                        if(s==kJumpFloodNone)continue;
                        const uint32_t d=jumpFloodDist2(x,y,z,seeds[s]);
                        if(d<bestD||(d==bestD&&s<best)){best=s;bestD=d;}
                    }
                }
            }
            b[i]=best;
        }
        a.swap(b);
    }
    r.ids=std::move(a);
    jump_flood_detail::distances(g,seeds,r);
    r.valid=true;
    return r;
}

// Exact nearest seed by brute force, same (dist2, id) order. O(cells*seeds).
inline JumpFloodResult nearestSeedBruteForce(const JumpFloodGrid& g,std::span<const GpuJumpFloodSeed> seeds){
    JumpFloodResult r;
    if(!validJumpFloodGrid(g)||seeds.size()>=kJumpFloodNone)return r;
    r.ids.assign(g.cells(),kJumpFloodNone);r.dist2.assign(g.cells(),kJumpFloodNone);
    for(uint32_t z=0,i=0;z<g.nz;++z)for(uint32_t y=0;y<g.ny;++y)for(uint32_t x=0;x<g.nx;++x,++i)
        for(uint32_t s=0;s<seeds.size();++s){
            if(!jumpFloodSeedInside(g,seeds[s]))continue;
            const uint32_t d=jumpFloodDist2(x,y,z,seeds[s]);
            if(d<r.dist2[i]||(d==r.dist2[i]&&s<r.ids[i])){r.ids[i]=s;r.dist2[i]=d;}
        }
    r.valid=true;
    return r;
}

struct JumpFloodErrorStats {
    uint64_t cells=0;
    uint64_t wrongDistance=0; // dist2 differs from the exact nearest
    uint64_t wrongId=0;       // id differs (includes equal-distance seeds)
    double maxDistanceError=0,meanDistanceError=0; // in cells, over all cells
    double errorRate()const{return cells?double(wrongDistance)/double(cells):0.0;}
};
inline JumpFloodErrorStats compareJumpFlood(const JumpFloodResult& approx,const JumpFloodResult& exact){
    JumpFloodErrorStats s;
    if(!approx.valid||!exact.valid||approx.ids.size()!=exact.ids.size())return s;
    s.cells=approx.ids.size();
    double sum=0;
    for(size_t i=0;i<approx.ids.size();++i){
        s.wrongId+=approx.ids[i]!=exact.ids[i];
        if(approx.dist2[i]==exact.dist2[i])continue;
        ++s.wrongDistance;
        if(approx.dist2[i]==kJumpFloodNone||exact.dist2[i]==kJumpFloodNone){s.maxDistanceError=INFINITY;sum=INFINITY;continue;}
        const double e=std::sqrt(double(approx.dist2[i]))-std::sqrt(double(exact.dist2[i]));
        s.maxDistanceError=std::max(s.maxDistanceError,e);sum+=e;
    }
    s.meanDistanceError=s.cells?sum/double(s.cells):0.0;
    return s;
}

} // namespace aiverse::spatial
