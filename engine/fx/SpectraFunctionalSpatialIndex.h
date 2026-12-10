// Conservative packed-part broad phase, evaluated AFTER shared transport.
#pragma once
#include "SpectraFunctionalGpuData.h"
#include "../spatial/FloatCellRange.h"
#include <limits>
namespace aiverse::spectra::functional {
inline constexpr unsigned kSpatialAxis=4,kSpatialCells=64,kSpatialRows=66,kSpatialMinParts=24;
struct SpatialIndex {
    float3 lo{},span{};
    std::array<uint64_t,kSpatialCells> cells{};
    bool ready=false;
};
inline uint64_t allPartBits(unsigned count){return count>=64?~uint64_t(0):(uint64_t(1)<<count)-1;}
inline unsigned spatialCell(unsigned x,unsigned y,unsigned z){return x+4*y+16*z;}
inline unsigned spatialAxis(float p,float lo,float span){
    return unsigned(std::clamp(std::floor((p-lo)/span*4.f),0.f,3.f));
}
// Pad packed world boxes against floating-point edge disagreement. This
// is a broad phase only; the original normalized part test still decides.
inline bool buildSpatialIndex(const GpuProgram& p,SpatialIndex& out){
    SpatialIndex grid;
    if(!p.count||p.count>kMaxParts){out=grid;return false;}
    std::array<float3,kMaxParts> lower{},upper{};
    float3 hi{};
    for(unsigned i=0;i<p.count;++i){
        const auto& q=p.parts[i];
        const float3 c{q.centerShape.x,q.centerShape.y,q.centerShape.z};
        const float3 r{q.radiusStrength.x*q.flags.y,q.radiusStrength.y,q.radiusStrength.z*q.flags.z};
        if(!volume::bounded(c,1e7f)||!volume::bounded(r,1e7f)||r.x<=0||r.y<=0||r.z<=0){out=grid;return false;}
        const float eps=16.f*std::numeric_limits<float>::epsilon()*std::max({1.f,std::abs(c.x),std::abs(c.y),std::abs(c.z),r.x,r.y,r.z});
        const float3 pad{eps,eps,eps};
        lower[i]=c-r-pad;upper[i]=c+r+pad;
        if(!i){grid.lo=lower[i];hi=upper[i];}
        else{grid.lo=render::min3(grid.lo,lower[i]);hi=render::max3(hi,upper[i]);}
    }
    grid.span=hi-grid.lo;
    if(!volume::bounded(grid.span,4e7f)||grid.span.x<=0||grid.span.y<=0||grid.span.z<=0){out=grid;return false;}
    const std::array<double,3> l{grid.lo.x,grid.lo.y,grid.lo.z},s{grid.span.x,grid.span.y,grid.span.z};
    for(unsigned i=0;i<p.count;++i){
        const std::array<double,3> a{lower[i].x,lower[i].y,lower[i].z},b{upper[i].x,upper[i].y,upper[i].z};
        std::array<unsigned,3> first{},last{};
        if(!aiverse::spatial::clampedNormalizedFloatCellRange(a,b,l,s,kSpatialAxis,.0001,first,last)){
            out=SpatialIndex{};return false;
        }
        for(unsigned z=first[2];z<=last[2];++z)for(unsigned y=first[1];y<=last[1];++y)for(unsigned x=first[0];x<=last[0];++x)
            grid.cells[spatialCell(x,y,z)]|=uint64_t(1)<<i;
    }
    grid.ready=true;out=grid;return true;
}
inline uint64_t spatialCandidates(const SpatialIndex& grid,float3 p,unsigned count){
    const auto full=allPartBits(count);
    if(!grid.ready||!volume::bounded(p,4e7f))return full;
    const auto q=p-grid.lo;
    // Out-of-domain and uncertain coordinates use the safe full scan.
    if(q.x<0||q.y<0||q.z<0||q.x>grid.span.x||q.y>grid.span.y||q.z>grid.span.z)return full;
    return grid.cells[spatialCell(spatialAxis(p.x,grid.lo.x,grid.span.x),spatialAxis(p.y,grid.lo.y,grid.span.y),spatialAxis(p.z,grid.lo.z,grid.span.z))]&full;
}
inline unsigned spatialBitCount(uint64_t bits){unsigned n=0;while(bits){bits&=bits-1;++n;}return n;}
// Conservative heuristic, not a measured GPU cost model. Small effects
// and densely overlapping boxes are cheaper to leave on the original path.
inline bool spatialIndexWorthwhile(const SpatialIndex& grid,unsigned count){
    if(!grid.ready||count<kSpatialMinParts||count>kMaxParts)return false;
    unsigned total=0;for(auto bits:grid.cells)total+=spatialBitCount(bits);
    return total*2u<=count*kSpatialCells;
}
inline render::float4 packSpatialBits(uint64_t bits){
    return {float(bits&65535u),float((bits>>16u)&65535u),float((bits>>32u)&65535u),float((bits>>48u)&65535u)};
}
// Numeric 16-bit lanes, never bit-cast NaNs through floating-point storage.
inline void packSpatialIndex(const SpatialIndex& grid,render::float4* rows){
    rows[0]={grid.lo.x,grid.lo.y,grid.lo.z,0};
    rows[1]={grid.span.x,grid.span.y,grid.span.z,0};
    for(unsigned i=0;i<kSpatialCells;++i)rows[2+i]=packSpatialBits(grid.cells[i]);
}
} // namespace aiverse::spectra::functional
