#pragma once
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuConvexHull.h"
#include "engine/spatial/GpuDelaunay2.h"
#include <cstdlib>
#include "engine/spatial/GpuMeshVoxelizer.h"
#include <cmath>

namespace aiverse::spatial::test45 {
inline void runConvexHull(gfx::Device& d){
    if(!GpuConvexHull::supported(d)){std::cout<<"SPATIUM GPU convex hull SKIP\n";return;}
    GpuConvexHull gh;require(gh.initialize(d),"compile convex hull kernel",d);
    Rng r(4501);
    std::vector<HullPoint> pts;std::vector<std::array<uint32_t,2>> sets;
    for(uint32_t s=0;s<300;++s){
        const uint32_t n=4+r.next()%24;const int32_t R=s%5==0?4:(s%5==1?kGpuHullCoordLimit:2000);
        sets.push_back({uint32_t(pts.size()),n});
        for(uint32_t k=0;k<n;++k)pts.push_back({r.range(-R,R),r.range(-R,R),s%7==0?0:r.range(-R,R)});   // s%7: flat sets
    }
    const auto triples=gpuHullTriples(sets);
    std::vector<std::array<int32_t,4>> p4;for(const auto& q:pts)p4.push_back({q[0],q[1],q[2],0});
    Buffers b(d);
    const auto pb=b.upload(p4),sb=b.upload(sets),tb=b.upload(triples),fb=b.make(triples.size()*4);
    GpuHullParams hp{};hp.info={uint32_t(triples.size()),uint32_t(sets.size()),0,0};
    submit(d,[&]{return gh.dispatch(d,pb,sb,tb,fb,hp);});
    const auto flags=b.read<uint32_t>(fb,triples.size());
    const auto gpu=gpuHullPlanes(pts,sets,triples,flags);
    size_t planes=0,flat=0;
    for(uint32_t s=0;s<sets.size();++s){
        const std::span<const HullPoint> sp(pts.data()+sets[s][0],sets[s][1]);
        const auto h=quickhull3(sp);
        if(h.flat){++flat;continue;}   // a flat set has two opposite planes on the GPU and no CPU hull
        const auto cpu=hullPlanes(sp,h);
        require(cpu==gpu[s],"GPU hull planes set "+std::to_string(s),d);
        planes+=cpu.size();
    }
    gh.shutdown(d);
    std::cout<<"SPATIUM GPU convex hull parity PASS ("<<sets.size()<<" sets, "<<triples.size()<<" triples, "<<planes<<" planes identical, "<<flat<<" flat sets)\n";
}
inline void runVoxelizer(gfx::Device& d){
    if(!GpuMeshVoxelizer::supported(d)){std::cout<<"SPATIUM GPU voxelizer SKIP\n";return;}
    GpuMeshVoxelizer gv;require(gv.initialize(d),"compile voxelizer kernel",d);
    // Closed meshes: a UV sphere and a torus (non-convex, with a hole), both watertight.
    std::vector<std::array<float,3>> pos;std::vector<uint32_t> idx;
    auto grid=[&](uint32_t nu,uint32_t nv,auto f,bool poles){
        const uint32_t base=uint32_t(pos.size());
        for(uint32_t v=0;v<=nv;++v)for(uint32_t u=0;u<nu;++u)pos.push_back(f(float(u)/float(nu),float(v)/float(nv)));
        for(uint32_t v=0;v<nv;++v)for(uint32_t u=0;u<nu;++u){
            const uint32_t a=base+v*nu+u,b2=base+v*nu+(u+1)%nu,c=a+nu,e=b2+nu;
            if(poles&&v==0){idx.insert(idx.end(),{a,e,c});continue;}
            if(poles&&v==nv-1){idx.insert(idx.end(),{a,b2,c});continue;}
            idx.insert(idx.end(),{a,b2,e,a,e,c});
        }
    };
    const float pi=3.14159265f;
    grid(48,24,[&](float u,float v){const float t=u*2*pi,ph=v*pi;return std::array<float,3>{20+14*std::sin(ph)*std::cos(t),32+14*std::sin(ph)*std::sin(t),32-14*std::cos(ph)};},false);
    grid(64,32,[&](float u,float v){const float t=u*2*pi,s=v*2*pi;return std::array<float,3>{(20+6*std::cos(s))*std::cos(t)+70,(20+6*std::cos(s))*std::sin(t)+32,32+6*std::sin(s)};},false);
    // The sphere grid repeats each pole vertex per column: degenerate triangles project to zero area and are skipped.
    VoxelGrid g;g.nx=100;g.ny=64;g.nz=64;g.voxel=1;
    const auto m=snapMeshToVoxels(pos,idx,g);
    voxelizeSolid(m,g);
    std::vector<std::array<int32_t,4>> v4;for(const auto& q:m.vertices)v4.push_back({q[0],q[1],q[2],0});
    std::vector<std::array<uint32_t,4>> t4;for(const auto& t:m.triangles)t4.push_back({t[0],t[1],t[2],0});
    const uint32_t cols=g.nx*g.ny;
    Buffers b(d);
    const auto vb=b.upload(v4),tb=b.upload(t4),sb=b.make(size_t(cols)*g.nz*4),fb=b.make(size_t(cols)*4);
    GpuVoxelizeParams vp{};vp.info={g.nx,g.ny,g.nz,uint32_t(t4.size())};
    submit(d,[&]{return gv.dispatch(d,vb,tb,sb,fb,vp);});
    const auto solid=b.read<uint32_t>(sb,size_t(cols)*g.nz);const auto flags=b.read<uint32_t>(fb,cols);
    for(uint32_t c=0;c<cols;++c)require(flags[c]==0,"GPU voxelizer column overflow",d);
    size_t inside=0;
    for(size_t k=0;k<solid.size();++k){require(solid[k]==g.solid[k],"GPU voxelizer voxel "+std::to_string(k),d);inside+=solid[k];}
    // Sanity: solid volume near the analytic sphere + torus volume.
    const double analytic=4.0/3.0*pi*14*14*14+2*pi*pi*20*6*6;
    require(std::abs(double(inside)-analytic)<0.05*analytic,"voxel volume vs analytic",d);
    const auto parts=decomposeVoxels(g);
    gv.shutdown(d);
    std::cout<<"SPATIUM GPU voxelizer parity PASS ("<<g.nx<<"x"<<g.ny<<"x"<<g.nz<<", "<<t4.size()<<" triangles, "<<inside<<" solid voxels bit-identical; analytic "
             <<size_t(analytic)<<"; decomposition "<<parts.size()<<" hulls)\n";
}
inline void runDelaunay(gfx::Device& d){
    if(!GpuDelaunay2::supported(d)){std::cout<<"SPATIUM GPU Delaunay SKIP\n";return;}
    GpuDelaunay2 gd;require(gd.initialize(d),"compile Delaunay kernel",d);
    for(uint32_t sc=0;sc<3;++sc){
        Rng r(4600+sc);
        const uint32_t n=sc==0?64:(sc==1?2000:4000);
        const int32_t R=sc==2?kGpuDelaunayCoordLimit:3000;
        std::vector<DelaunayPoint> pts(n);
        for(auto& q:pts){q={r.range(-R,R),r.range(-R,R)};}
        if(sc==2)for(uint32_t k=0;k<n;k+=97)pts[k]=pts[(k*7+3)%n];   // duplicates
        const uint32_t cap=32;
        Buffers b(d);
        const auto pb=b.upload(pts),tb=b.make(size_t(n)*cap*8),cb=b.make(size_t(n)*4);
        for(uint32_t first=0;first<n;first+=256){   // short submissions (mobile): 256 points each
            GpuDelaunayParams dp{};dp.info={n,cap,first,std::min(256u,n-first)};
            if(std::getenv("AIVERSE_GPU_DUMP"))std::cout<<"DUMP Delaunay n="<<n<<" points "<<first<<"+"<<dp.info[3]<<std::endl;
            submit(d,[&]{return gd.dispatch(d,pb,tb,cb,dp);});
        }
        const auto counts=b.read<uint32_t>(cb,n);const auto tris=b.read<std::array<uint32_t,2>>(tb,size_t(n)*cap);
        std::vector<uint32_t> overflow;
        const auto gpu=gpuDelaunayTriangles(counts,tris,cap,&overflow);
        require(overflow.empty(),"GPU Delaunay fan overflow",d);
        const auto fan=delaunayFanReference(pts);
        require(gpu==fan,"GPU Delaunay vs fan reference case "+std::to_string(sc),d);
        Delaunay2 cpu;cpu.build(pts);
        const auto full=cpu.triangles();
        // Equal for general position; with cocircular quadruples both are valid Delaunay triangulations.
        size_t same=0;for(const auto& t:gpu)same+=std::binary_search(full.begin(),full.end(),t);
        require(gpu.size()==full.size(),"GPU Delaunay triangle count vs Bowyer-Watson",d);
        std::cout<<"SPATIUM GPU Delaunay parity PASS (n="<<n<<", "<<gpu.size()<<" triangles bit-identical to the fan reference, "<<same<<"/"<<full.size()<<" equal to Bowyer-Watson)\n";
    }
    gd.shutdown(d);
}
} // namespace aiverse::spatial::test45
