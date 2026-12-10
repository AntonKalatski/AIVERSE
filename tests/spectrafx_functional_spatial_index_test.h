#pragma once
#include "engine/fx/SpectraFunctionalSpatialIndex.h"
#include "examples/spectrafx/functional_fire.h"
namespace aiverse::spectra::functional::tests {
inline uint64_t exactPackedCandidates(const GpuProgram& p,float3 q){
    uint64_t bits=0;
    for(unsigned i=0;i<p.count;++i){const auto& a=p.parts[i];
        const float x=(q.x-a.centerShape.x)/a.radiusStrength.x,y=(q.y-a.centerShape.y)/a.radiusStrength.y,z=(q.z-a.centerShape.z)/a.radiusStrength.z;
        if(std::abs(x)<a.flags.y&&std::abs(y)<1&&std::abs(z)<a.flags.z)bits|=uint64_t(1)<<i;
    }return bits;
}
inline uint64_t unpackSpatialBits(render::float4 v){return uint64_t(v.x)|(uint64_t(v.y)<<16u)|(uint64_t(v.z)<<32u)|(uint64_t(v.w)<<48u);}
inline uint64_t shaderSpatialCandidates(const render::float4* rows,float3 p,unsigned count){
    const float3 q{(p.x-rows[0].x)/rows[1].x,(p.y-rows[0].y)/rows[1].y,(p.z-rows[0].z)/rows[1].z};
    if(!(q.x>=0&&q.x<=1&&q.y>=0&&q.y<=1&&q.z>=0&&q.z<=1))return allPartBits(count);
    const auto axis=[](float v){return unsigned(std::clamp(std::floor(v*4),0.f,3.f));};
    return unpackSpatialBits(rows[2+spatialCell(axis(q.x),axis(q.y),axis(q.z))])&allPartBits(count);
}
// Frozen pre-SPATIUM builder: compare every mask and packed domain, not only
// conservative query inclusion. Keep this independent of the shared helper.
inline bool legacyBuildSpatialIndex33B(const GpuProgram& p,SpatialIndex& out){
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
    const float l[]={grid.lo.x,grid.lo.y,grid.lo.z},s[]={grid.span.x,grid.span.y,grid.span.z};
    for(unsigned i=0;i<p.count;++i){
        const float a[]={lower[i].x,lower[i].y,lower[i].z},b[]={upper[i].x,upper[i].y,upper[i].z};
        unsigned first[3],last[3];
        for(unsigned k=0;k<3;++k){
            const double x=(double(a[k])-l[k])/s[k]*4.0,y=(double(b[k])-l[k])/s[k]*4.0;
            first[k]=unsigned(std::clamp(std::floor(x-.0001),0.,3.));
            last[k]=unsigned(std::clamp(std::floor(y+.0001),0.,3.));
        }
        for(unsigned z=first[2];z<=last[2];++z)for(unsigned y=first[1];y<=last[1];++y)for(unsigned x=first[0];x<=last[0];++x)
            grid.cells[spatialCell(x,y,z)]|=uint64_t(1)<<i;
    }
    grid.ready=true;out=grid;return true;
}
template<class Check> void checkSpatialBuilderParity33B(const GpuProgram& p,Check check){
    SpatialIndex actual,legacy;
    const bool a=buildSpatialIndex(p,actual),b=legacyBuildSpatialIndex33B(p,legacy);
    check(a==b&&actual.ready==legacy.ready&&actual.cells==legacy.cells);
    check(actual.lo.x==legacy.lo.x&&actual.lo.y==legacy.lo.y&&actual.lo.z==legacy.lo.z);
    check(actual.span.x==legacy.span.x&&actual.span.y==legacy.span.y&&actual.span.z==legacy.span.z);
    std::array<render::float4,kSpatialRows> ar{},br{};
    packSpatialIndex(actual,ar.data());packSpatialIndex(legacy,br.data());
    for(unsigned i=0;i<kSpatialRows;++i)
        check(ar[i].x==br[i].x&&ar[i].y==br[i].y&&ar[i].z==br[i].z&&ar[i].w==br[i].w);
}
template<class Check> void spatialIndexContracts(Check check){
    {
        using aiverse::spatial::clampedNormalizedFloatCellRange;
        const std::array<double,3> origin{-4,-4,-4},span{8,8,8};
        std::array<unsigned,3> first{9,9,9},last{9,9,9};
        check(clampedNormalizedFloatCellRange(std::array<double,3>{-2,0,2},
            std::array<double,3>{-2,0,2},origin,span,4,.0001,first,last));
        check(first==std::array<unsigned,3>{0,1,2}&&last==std::array<unsigned,3>{1,2,3});
        const auto savedFirst=first,savedLast=last;
        check(!clampedNormalizedFloatCellRange(origin,origin,origin,span,0,.0001,first,last));
        check(!clampedNormalizedFloatCellRange(origin,origin,origin,std::array<double,3>{8,0,8},4,.0001,first,last));
        check(!clampedNormalizedFloatCellRange(origin,origin,origin,span,4,
            std::numeric_limits<double>::quiet_NaN(),first,last));
        check(first==savedFirst&&last==savedLast);
    }
    check(allPartBits(0)==0&&allPartBits(64)==~uint64_t(0));
    for(unsigned i=0;i<64;++i)check(unpackSpatialBits(packSpatialBits(uint64_t(1)<<i))==(uint64_t(1)<<i));
    check(unpackSpatialBits(packSpatialBits(~uint64_t(0)))==~uint64_t(0));
    GpuProgram program;SpatialIndex grid;
    checkSpatialBuilderParity33B(program,check);
    check(!buildSpatialIndex(program,grid)&&!grid.ready);
    check(spatialCandidates(grid,{},64)==~uint64_t(0));
    Definition sparse;Part p;p.duration=5;p.density=1;p.strength={1,1,1,.5f};p.radius={.14f,.14f,.14f};
    for(unsigned i=0;i<64;++i){p.center={float(i%4),float((i/4)%4),float(i/16)};sparse.parts[sparse.count++]=p;}
    std::array<render::float4,kSpatialRows> rows{};
    check(compileGpuProgram(sparse,1,3,program)&&buildSpatialIndex(program,grid));packSpatialIndex(grid,rows.data());
    for(unsigned i=0;i<64;++i){const auto q=sparse.parts[i].center;const auto mask=shaderSpatialCandidates(rows.data(),q,64);check(mask==(uint64_t(1)<<i));}
    check(shaderSpatialCandidates(rows.data(),{-100,0,0},64)==~uint64_t(0));
    check(shaderSpatialCandidates(rows.data(),{std::numeric_limits<float>::quiet_NaN(),0,0},64)==~uint64_t(0));
    const Definition defs[]={examples::fire(),examples::fireNetwork(),sparse};
    for(const auto& def:defs)for(float t:{1.8f,2.1f,2.4f})for(float level:{0.f,.5f,1.f,1.5f,2.f,2.5f,3.f}){
        check(compileGpuProgramContinuous(def,t,level,program)&&buildSpatialIndex(program,grid));packSpatialIndex(grid,rows.data());
        checkSpatialBuilderParity33B(program,check);
        for(int z=0;z<=24;++z)for(int y=0;y<=24;++y)for(int x=0;x<=24;++x){
            // Sample all grid planes, including boundaries. Query is post-transport.
            const float3 q=grid.lo+float3{grid.span.x*x/24,grid.span.y*y/24,grid.span.z*z/24};
            const auto full=exactPackedCandidates(program,q),mask=shaderSpatialCandidates(rows.data(),q,program.count);
            check((full&~mask)==0);
            check((full&~spatialCandidates(grid,q,program.count))==0);
        }
        for(unsigned i=0;i<program.count;++i){const auto& a=program.parts[i];const float3 c{a.centerShape.x,a.centerShape.y,a.centerShape.z};
            const float3 r{a.radiusStrength.x*a.flags.y,a.radiusStrength.y,a.radiusStrength.z*a.flags.z};
            for(int z=-1;z<=1;++z)for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
                const float3 q=c+float3{r.x*x*.999999f,r.y*y*.999999f,r.z*z*.999999f};
                check((exactPackedCandidates(program,q)&~shaderSpatialCandidates(rows.data(),q,program.count))==0);
            }
        }
    }
    check(compileGpuProgram(examples::fireNetwork(),2.1f,3,program)&&buildSpatialIndex(program,grid)&&!spatialIndexWorthwhile(grid,program.count));
    check(compileGpuProgram(sparse,1,3,program)&&buildSpatialIndex(program,grid)&&spatialIndexWorthwhile(grid,program.count));
    Definition dense=sparse;for(auto& part:dense.parts){part.center={0,0,0};part.radius={1,1,1};}
    check(compileGpuProgram(dense,1,3,program)&&buildSpatialIndex(program,grid)&&!spatialIndexWorthwhile(grid,program.count));
    // Large coordinates and sub-unit parts must fail conservatively or retain candidates.
    sparse.origin={999999,999999,999999};
    check(compileGpuProgram(sparse,1,3,program)&&buildSpatialIndex(program,grid));packSpatialIndex(grid,rows.data());
    for(unsigned i=0;i<program.count;++i){const auto a=program.parts[i].centerShape;const float3 q{a.x,a.y,a.z};check((exactPackedCandidates(program,q)&~shaderSpatialCandidates(rows.data(),q,program.count))==0);}
    checkSpatialBuilderParity33B(program,check);
    program.parts[0].radiusStrength.x=0;check(!buildSpatialIndex(program,grid)&&!grid.ready);
    checkSpatialBuilderParity33B(program,check);
}
}
